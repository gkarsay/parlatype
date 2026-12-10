/* Copyright (c) 2014 Alpha Cephei Inc.
 * Copyright (c) 2007 Carnegie Mellon University.  All rights
 * reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *
 * This work was supported in part by funding from the Defense Advanced
 * Research Projects Agency and the National Science Foundation of the
 * United States of America, and the CMU Sphinx Speech Consortium.
 *
 * THIS SOFTWARE IS PROVIDED BY CARNEGIE MELLON UNIVERSITY ``AS IS'' AND
 * ANY EXPRESSED OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL CARNEGIE MELLON UNIVERSITY
 * NOR ITS EMPLOYEES BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Based on work of David Huggins-Daines <dhuggins@cs.cmu.edu>
 * Adapted for Parlatype by Gabor Karsay <gabor.karsay@gmx.at>
 */

/* This plugin has several issues:
 * - Timestamps and probability/confidence are not implemented yet.
 * - Pocketsphinx is not a good choice for general ASR.
 */

#define G_LOG_DOMAIN "ptp-pocketsphinx"

#include "config.h"

#include "ptp-pocketsphinx.h"

#include "contrib/gnome-languages.h"
#include "parlatype.h"

#include <glib/gi18n.h>
#include <gst/app/gstappsink.h>
#include <gst/audio/audio.h>
#include <pocketsphinx.h>
#include <pocketsphinx/err.h>

struct _PtpPocketsphinx
{
  GObject parent_instance;

  PtTextView          *text_view;
  GstElement          *appsink;
  GstAdapter          *adapter;
  AdwPreferencesGroup *options_group;
  GtkWidget           *lang_switcher;
  char                *language;

  ps_decoder_t    *ps;
  ps_endpointer_t *ep;
  ps_config_t     *config;
  size_t           frame_size;

  gboolean busy;
  gulong   sample_handler, eos_handler;

  gint64 last_result_time;
  char  *last_result; /* String of last partial result. */

  unsigned int source_handler;
};

typedef struct
{
  PtpPocketsphinx *self;
  char            *text;
  gint32           prob;
  gboolean         final;
} TextData;

enum
{
  PROP_0,
  PROP_HMM_DIR,
  PROP_LM_FILE,
  PROP_LMCTL_FILE,
  PROP_DICT_FILE,
  PROP_MLLR_FILE,
  PROP_FSG_FILE,
  PROP_ALLPHONE_FILE,
  PROP_KWS_FILE,
  PROP_JSGF_FILE,
  PROP_FWDFLAT,
  PROP_BESTPATH,
  PROP_MAXHMMPF,
  PROP_MAXWPF,
  PROP_BEAM,
  PROP_WBEAM,
  PROP_PBEAM,
  PROP_DSRATIO,
  PROP_LATDIR,
  PROP_LM_NAME,
  PROP_DECODER,
  PROP_BUSY,
  N_PROPERTIES,
  PROP_LANGUAGE /* overridden property */
};

static GParamSpec *obj_properties[N_PROPERTIES];
static void        pt_speech_recognizer_iface_init (PtSpeechRecognizerInterface *iface);

static void
wrap_ps_free (void *ps)
{
  (void) ps_free ((ps_decoder_t *) ps);
}

/*
 * Boxing of ps_decoder_t.
 */
GType
ps_decoder_get_type (void)
{
  static GType ps_decoder_type = 0;

  if (G_UNLIKELY (ps_decoder_type == 0))
    {
      ps_decoder_type = g_boxed_type_register_static ("PSDecoder",
                                                      /* Conveniently, these should just work. */
                                                      (GBoxedCopyFunc) ps_retain,
                                                      (GBoxedFreeFunc) wrap_ps_free);
    }

  return ps_decoder_type;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (PtpPocketsphinx, ptp_pocketsphinx, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_SPEECH_RECOGNIZER, pt_speech_recognizer_iface_init))

static gboolean
insert_text_cb (TextData *data)
{

  if (data->final)
    {
      pt_text_view_insert_asr_final (data->self->text_view, data->text);
    }
  else
    {
      pt_text_view_insert_asr_hypothesis (data->self->text_view, data->text);
    }
  g_free (data->text);
  g_free (data);
  return G_SOURCE_REMOVE;
}

static void
ptp_pocketsphinx_finalize_utt (PtpPocketsphinx *self)
{
  const char *hyp = NULL;
  int32       score;
  TextData   *data;

  ps_end_utt (self->ps);
  hyp = ps_get_hyp (self->ps, &score);

  /* Always return something to let PtTextView know we are not in hypothesis mode anymore. */
  if (hyp == NULL)
    hyp = "";

  data = g_new (TextData, 1);
  data->self = self;
  data->text = g_strdup_printf ("%s ", hyp);
  data->prob = ps_get_prob (self->ps);
  data->final = TRUE;
  self->source_handler = g_idle_add (G_SOURCE_FUNC (insert_text_cb), data);
}

static GstFlowReturn
new_sample_cb (GstAppSink *sink,
               gpointer    user_data)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (user_data);
  GstSample       *sample;
  GstBuffer       *buffer;

  sample = gst_app_sink_pull_sample (sink);
  if (sample == NULL)
    return gst_app_sink_is_eos (sink) ? GST_FLOW_EOS : GST_FLOW_ERROR;

  buffer = gst_sample_get_buffer (sample);

  gst_adapter_push (self->adapter, gst_buffer_ref (buffer));
  while (gst_adapter_available (self->adapter) >= self->frame_size)
    {
      const int16 *frame = gst_adapter_map (self->adapter, self->frame_size);
      gboolean     prev_in_speech = ps_endpointer_in_speech (self->ep);
      const int16 *speech = ps_endpointer_process (self->ep, frame);
      if (speech != NULL)
        {
          if (!prev_in_speech)
            ps_start_utt (self->ps);

          ps_process_raw (self->ps,
                          speech,
                          self->frame_size / 2,
                          FALSE, FALSE);

          if (!ps_endpointer_in_speech (self->ep))
            {
              ptp_pocketsphinx_finalize_utt (self);
            }
          else
            {
              gint64 current_time = g_get_monotonic_time ();
              if (self->last_result_time == 0 || current_time - self->last_result_time > G_TIME_SPAN_MILLISECOND * 100)
                {
                  int32       score;
                  char const *hyp;

                  hyp = ps_get_hyp (self->ps, &score);
                  self->last_result_time = current_time;
                  if (hyp && strlen (hyp) > 0)
                    {
                      if (self->last_result == NULL || 0 != strcmp (self->last_result, hyp))
                        {
                          TextData *data;
                          g_free (self->last_result);
                          self->last_result = g_strdup (hyp);
                          data = g_new (TextData, 1);
                          data->self = self;
                          data->text = g_strdup_printf ("%s ", hyp);
                          data->final = FALSE;
                          self->source_handler = g_idle_add (G_SOURCE_FUNC (insert_text_cb), data);
                        }
                    }
                }
            }
        }
      gst_adapter_unmap (self->adapter);
      gst_adapter_flush (self->adapter, self->frame_size);
    }

  gst_sample_unref (sample);

  return GST_FLOW_OK;
}

static void
ptp_pocketsphinx_stop (PtSpeechRecognizer *recognizer)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (recognizer);

  g_clear_signal_handler (&self->sample_handler, self->appsink);
  g_clear_signal_handler (&self->eos_handler, self->appsink);

  gst_adapter_clear (self->adapter);
  g_clear_pointer (&self->last_result, g_free);
  self->last_result_time = 0;

  self->busy = FALSE;
  g_object_notify_by_pspec (G_OBJECT (self),
                            obj_properties[PROP_BUSY]);
}

static void
eos_cb (GstAppSink *sink,
        gpointer    user_data)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (user_data);
  /* TODO process remaining adapter data */
  ptp_pocketsphinx_finalize_utt (self);
  ptp_pocketsphinx_stop (PT_SPEECH_RECOGNIZER (self));
}

static void
ptp_pocketsphinx_start (PtSpeechRecognizer *recognizer)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (recognizer);

  self->sample_handler = g_signal_connect (self->appsink, "new-sample", G_CALLBACK (new_sample_cb), self);
  self->eos_handler = g_signal_connect (self->appsink, "eos", G_CALLBACK (eos_cb), self);

  self->busy = TRUE;
  g_object_notify_by_pspec (G_OBJECT (self),
                            obj_properties[PROP_BUSY]);
}

static void
ptp_pocketsphinx_load (PtSpeechRecognizer  *recognizer,
                       PtPlayer            *player,
                       PtTextView          *text_view,
                       AdwPreferencesGroup *options_group)
{
  PtpPocketsphinx *self;
  GstCaps         *caps;
  GtkStringList   *lang_list;
  char            *lang;

  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (recognizer));
  g_return_if_fail (PT_IS_PLAYER (player));
  g_return_if_fail (PT_IS_TEXT_VIEW (text_view));
  g_return_if_fail (ADW_IS_PREFERENCES_GROUP (options_group));

  self = PTP_POCKETSPHINX (recognizer);
  self->text_view = text_view;
  self->options_group = g_object_ref (options_group);
  self->appsink = pt_player_get_appsink (player);
  caps = gst_caps_new_simple ("audio/x-raw",
                              "format", G_TYPE_STRING, GST_AUDIO_NE (S16),
                              "channels", G_TYPE_INT, 1,
                              "rate", G_TYPE_INT, 16000, NULL);
  g_object_set (self->appsink, "caps", caps, NULL);
  gst_caps_unref (caps);

  /* Set Language list with a single element */
  self->lang_switcher = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->lang_switcher), _ ("Language"));
  adw_preferences_group_add (self->options_group, self->lang_switcher);

  lang_list = gtk_string_list_new (NULL);
  lang = gnome_get_language_from_locale (self->language, NULL);
  if (lang == NULL)
    lang = g_strdup (self->language);

  gtk_string_list_take (lang_list, lang);

  adw_combo_row_set_model (ADW_COMBO_ROW (self->lang_switcher), G_LIST_MODEL (lang_list));
  g_object_unref (lang_list);

  g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                    "MESSAGE", "plugin pocketsphinx loaded");
}

static void
ptp_pocketsphinx_unload (PtSpeechRecognizer *recognizer)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (recognizer);

  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (recognizer));

  if (self->options_group != NULL && self->lang_switcher != NULL)
    {
      adw_preferences_group_remove (self->options_group, self->lang_switcher);
      self->lang_switcher = NULL;
    }

  g_clear_object (&self->options_group);

  g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                    "MESSAGE", "plugin pocketsphinx unloaded");
}

static void
pt_speech_recognizer_iface_init (PtSpeechRecognizerInterface *iface)
{
  iface->load = ptp_pocketsphinx_load;
  iface->unload = ptp_pocketsphinx_unload;
  iface->start = ptp_pocketsphinx_start;
  iface->stop = ptp_pocketsphinx_stop;
}

static void
ptp_pocketsphinx_set_string (PtpPocketsphinx *self,
                             const char      *key,
                             const GValue    *value)
{
  if (value != NULL)
    {
      ps_config_set_str (self->config, key, g_value_get_string (value));
    }
  else
    {
      ps_config_set_str (self->config, key, NULL);
    }
}

static void
ptp_pocketsphinx_set_int (PtpPocketsphinx *self,
                          const char      *key,
                          const GValue    *value)
{
  ps_config_set_int (self->config, key, g_value_get_int (value));
}

static void
ptp_pocketsphinx_set_boolean (PtpPocketsphinx *self,
                              const char      *key,
                              const GValue    *value)
{
  ps_config_set_bool (self->config, key, g_value_get_boolean (value));
}

static void
ptp_pocketsphinx_set_double (PtpPocketsphinx *self,
                             const char      *key,
                             const GValue    *value)
{
  ps_config_set_float (self->config, key, g_value_get_double (value));
}

static void
ptp_pocketsphinx_set_property (GObject      *object,
                               unsigned int  property_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (object);

  switch (property_id)
    {

    case PROP_HMM_DIR:
      ptp_pocketsphinx_set_string (self, "hmm", value);
      break;
    case PROP_LM_FILE:
      /* FSG and LM are mutually exclusive. */
      ptp_pocketsphinx_set_string (self, "lm", value);
      ptp_pocketsphinx_set_string (self, "lmctl", NULL);
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      break;
    case PROP_LMCTL_FILE:
      /* FSG and LM are mutually exclusive. */
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "lmctl", value);
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      break;
    case PROP_DICT_FILE:
      ptp_pocketsphinx_set_string (self, "dict", value);
      break;
    case PROP_MLLR_FILE:
      ptp_pocketsphinx_set_string (self, "mllr", value);
      break;
    case PROP_FSG_FILE:
      /* FSG and LM are mutually exclusive */
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "lmctl", NULL);
      ptp_pocketsphinx_set_string (self, "fsg", value);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      break;
    case PROP_ALLPHONE_FILE:
      /* FSG and LM are mutually exclusive. */
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "lmctl", NULL);
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", value);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      break;
    case PROP_KWS_FILE:
      /* FSG and LM are mutually exclusive. */
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "lmctl", NULL);
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      ptp_pocketsphinx_set_string (self, "kws", value);
      break;
    case PROP_JSGF_FILE:
      /* FSG and LM are mutually exclusive. */
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "lmctl", NULL);
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", value);
      break;
    case PROP_FWDFLAT:
      ptp_pocketsphinx_set_boolean (self, "fwdflat", value);
      break;
    case PROP_BESTPATH:
      ptp_pocketsphinx_set_boolean (self, "bestpath", value);
      break;
    case PROP_MAXHMMPF:
      ptp_pocketsphinx_set_int (self, "maxhmmpf", value);
      break;
    case PROP_MAXWPF:
      ptp_pocketsphinx_set_int (self, "maxwpf", value);
      break;
    case PROP_BEAM:
      ptp_pocketsphinx_set_double (self, "beam", value);
      break;
    case PROP_PBEAM:
      ptp_pocketsphinx_set_double (self, "pbeam", value);
      break;
    case PROP_WBEAM:
      ptp_pocketsphinx_set_double (self, "wbeam", value);
      break;
    case PROP_DSRATIO:
      ptp_pocketsphinx_set_int (self, "ds", value);
      break;

    case PROP_LM_NAME:
      ptp_pocketsphinx_set_string (self, "fsg", NULL);
      ptp_pocketsphinx_set_string (self, "lm", NULL);
      ptp_pocketsphinx_set_string (self, "allphone", NULL);
      ptp_pocketsphinx_set_string (self, "kws", NULL);
      ptp_pocketsphinx_set_string (self, "jsgf", NULL);
      ptp_pocketsphinx_set_string (self, "lmname", value);

      /*
       * Chances are that lmctl is already loaded and all
       * corresponding searches are configured, so we simply
       * try to set the search
       */

      if (value != NULL && self->ps)
        {
          ps_activate_search (self->ps, g_value_get_string (value));
        }
      break;
    case PROP_LANGUAGE:
      g_free (self->language);
      self->language = g_value_dup_string (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      return;
    }

  /* If decoder was already initialized, reinit */
  if (self->ps && property_id && property_id != PROP_LM_NAME)
    ps_reinit (self->ps, self->config);
}

static void
ptp_pocketsphinx_get_property (GObject     *object,
                               unsigned int property_id,
                               GValue      *value,
                               GParamSpec  *pspec)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (object);

  switch (property_id)
    {
    case PROP_DECODER:
      g_value_set_boxed (value, self->ps);
      break;
    case PROP_HMM_DIR:
      g_value_set_string (value, ps_config_str (self->config, "hmm"));
      break;
    case PROP_LM_FILE:
      g_value_set_string (value, ps_config_str (self->config, "lm"));
      break;
    case PROP_LMCTL_FILE:
      g_value_set_string (value, ps_config_str (self->config, "lmctl"));
      break;
    case PROP_LM_NAME:
      g_value_set_string (value, ps_config_str (self->config, "lmname"));
      break;
    case PROP_DICT_FILE:
      g_value_set_string (value, ps_config_str (self->config, "dict"));
      break;
    case PROP_MLLR_FILE:
      g_value_set_string (value, ps_config_str (self->config, "mllr"));
      break;
    case PROP_FSG_FILE:
      g_value_set_string (value, ps_config_str (self->config, "fsg"));
      break;
    case PROP_ALLPHONE_FILE:
      g_value_set_string (value, ps_config_str (self->config, "allphone"));
      break;
    case PROP_KWS_FILE:
      g_value_set_string (value, ps_config_str (self->config, "kws"));
      break;
    case PROP_JSGF_FILE:
      g_value_set_string (value, ps_config_str (self->config, "jsgf"));
      break;
    case PROP_FWDFLAT:
      g_value_set_boolean (value, ps_config_bool (self->config, "fwdflat"));
      break;
    case PROP_BESTPATH:
      g_value_set_boolean (value, ps_config_bool (self->config, "bestpath"));
      break;
    case PROP_MAXHMMPF:
      g_value_set_int (value, ps_config_int (self->config, "maxhmmpf"));
      break;
    case PROP_MAXWPF:
      g_value_set_int (value, ps_config_int (self->config, "maxwpf"));
      break;
    case PROP_BEAM:
      g_value_set_double (value, ps_config_float (self->config, "beam"));
      break;
    case PROP_PBEAM:
      g_value_set_double (value, ps_config_float (self->config, "pbeam"));
      break;
    case PROP_WBEAM:
      g_value_set_double (value, ps_config_float (self->config, "wbeam"));
      break;
    case PROP_DSRATIO:
      g_value_set_int (value, ps_config_int (self->config, "ds"));
      break;
    case PROP_BUSY:
      g_value_set_boolean (value, self->busy);
      break;
    case PROP_LANGUAGE:
      g_value_set_string (value, self->language);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
ptp_pocketsphinx_finalize (GObject *object)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (object);

  ps_free (self->ps);
  ps_endpointer_free (self->ep);
  ps_config_free (self->config);
  g_clear_pointer (&self->last_result, g_free);
  g_free (self->language);

  G_OBJECT_CLASS (ptp_pocketsphinx_parent_class)->finalize (object);
}

static void
ptp_pocketsphinx_dispose (GObject *object)
{
  PtpPocketsphinx *self = PTP_POCKETSPHINX (object);

  g_clear_signal_handler (&self->sample_handler, self->appsink);
  g_clear_signal_handler (&self->eos_handler, self->appsink);
  g_clear_object (&self->adapter);

  G_OBJECT_CLASS (ptp_pocketsphinx_parent_class)->dispose (object);
}

static void
ptp_pocketsphinx_init (PtpPocketsphinx *self)
{
  self->adapter = gst_adapter_new ();

  /* Parse default command-line options. */
  self->config = ps_config_init (NULL);
  ps_default_search_args (self->config);
  self->ps = ps_init (self->config);
  g_assert (self->ps != NULL);

  self->ep = ps_endpointer_init (0, 0.0, 0,
                                 ps_config_int (self->config, "samprate"), 0);
  g_assert (self->ep != NULL);
  self->frame_size = ps_endpointer_frame_size (self->ep) * 2;
  self->busy = FALSE;
}

static void
ptp_pocketsphinx_class_init (PtpPocketsphinxClass *klass)
{
  G_OBJECT_CLASS (klass)->set_property = ptp_pocketsphinx_set_property;
  G_OBJECT_CLASS (klass)->get_property = ptp_pocketsphinx_get_property;
  G_OBJECT_CLASS (klass)->dispose = ptp_pocketsphinx_dispose;
  G_OBJECT_CLASS (klass)->finalize = ptp_pocketsphinx_finalize;

  g_object_class_override_property (G_OBJECT_CLASS (klass), PROP_LANGUAGE, "language");

  obj_properties[PROP_HMM_DIR] =
      g_param_spec_string ("hmm", "HMM Directory",
                           "Directory containing acoustic model parameters",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_LM_FILE] =
      g_param_spec_string ("lm", "LM File",
                           "Language model file",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_LMCTL_FILE] =
      g_param_spec_string ("lmctl", "LM Control File",
                           "Language model control file (for class LMs)",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_DICT_FILE] =
      g_param_spec_string ("dict", "Dictionary File",
                           "Dictionary File",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_MLLR_FILE] =
      g_param_spec_string ("mllr", "MLLR transformation file",
                           "Transformation to apply to means and variances",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_FSG_FILE] =
      g_param_spec_string ("fsg", "FSG File",
                           "Finite state grammar file",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_ALLPHONE_FILE] =
      g_param_spec_string ("allphone", "Allphone File",
                           "Phonetic language model file",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_KWS_FILE] =
      g_param_spec_string ("kws", "Keyphrases File",
                           "List of keyphrases for spotting",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_JSGF_FILE] =
      g_param_spec_string ("jsgf", "Grammar file",
                           "File with grammar in Java Speech Grammar Format (JSGF)",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_FWDFLAT] =
      g_param_spec_boolean ("fwdflat", "Flat Lexicon Search",
                            "Enable Flat Lexicon Search",
                            FALSE,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_BESTPATH] =
      g_param_spec_boolean ("bestpath", "Graph Search",
                            "Enable Graph Search",
                            FALSE,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_MAXHMMPF] =
      g_param_spec_int ("maxhmmpf", "Maximum HMMs per frame",
                        "Maximum number of HMMs searched per frame",
                        1, 100000, 1000,
                        G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_MAXWPF] =
      g_param_spec_int ("maxwpf", "Maximum words per frame",
                        "Maximum number of words searched per frame",
                        1, 100000, 10,
                        G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_BEAM] =
      g_param_spec_double ("beam", "Beam width applied to every frame in Viterbi search",
                           "Beam width applied to every frame in Viterbi search",
                           -1, 1, 1e-48,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_PBEAM] =
      g_param_spec_double ("pbeam", "Beam width applied to phone transitions",
                           "Beam width applied to phone transitions",
                           -1, 1, 1e-48,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_WBEAM] =
      g_param_spec_double ("wbeam", "Beam width applied to word exits",
                           "Beam width applied to phone transitions",
                           -1, 1, 7e-29,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_DSRATIO] =
      g_param_spec_int ("dsratio", "Frame downsampling ratio",
                        "Evaluate acoustic model every N frames",
                        1, 10, 1,
                        G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

  /* Could be changed on runtime when ps is already initialized */
  obj_properties[PROP_LM_NAME] =
      g_param_spec_string ("lmname", "LM Name",
                           "Language model name (to select LMs from lmctl)",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_LATDIR] =
      g_param_spec_string ("latdir", "Lattice Directory",
                           "Output Directory for Lattices",
                           NULL,
                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
  obj_properties[PROP_DECODER] =
      g_param_spec_boxed ("decoder", "Decoder object",
                          "The underlying decoder",
                          PS_DECODER_TYPE,
                          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  obj_properties[PROP_BUSY] =
      g_param_spec_boolean (
          "busy", NULL, NULL, FALSE,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (
      G_OBJECT_CLASS (klass),
      N_PROPERTIES,
      obj_properties);
}
