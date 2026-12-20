/* Copyright 2026 Gabor Karsay <gabor.karsay@gmx.at>
 *
 * This program is free software: you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#define G_LOG_DOMAIN "ptp-whisper"
#define BUFFER_ELEMENTS 320000

#include "config.h"

#include "ptp-whisper.h"

#include "contrib/gnome-languages.h"
#include "parlatype.h"
#include "pt-window-addin.h"

#include <glib/gi18n.h>
#include <gst/app/gstappsink.h>
#include <gst/audio/audio.h>
#include <whisper.h>

struct _PtpWhisper
{
  GObject parent_instance;

  PtTextView          *text_view;
  GstElement          *appsink;
  AdwPreferencesGroup *options_group;
  GtkWidget           *lang_switcher;
  char                *language;
  gboolean             multilingual_model;

  /* Whisper */
  struct whisper_context    *whisper_ctx;
  struct whisper_full_params wparams;
  char                      *speech_model_path;
  float                     *buffer;
  unsigned int               buffer_index;
  GstClockTime               chunk_start; /* stream time of buffer[0] */

  gboolean model_loaded;
  gboolean busy;
  gulong   sample_handler, eos_handler;
};

typedef struct
{
  PtpWhisper *self;
  int64_t     timestamp;
  char       *text;
} TextData;

enum
{
  PROP_0,
  PROP_SPEECH_MODEL,
  PROP_BUSY,
  N_PROPERTIES,
  PROP_LANGUAGE /* overridden property */
};

static GParamSpec *obj_properties[N_PROPERTIES];
static void        pt_speech_recognizer_iface_init (PtSpeechRecognizerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PtpWhisper, ptp_whisper, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_SPEECH_RECOGNIZER, pt_speech_recognizer_iface_init))

static GMutex   log_lock;
static GString *log_line = NULL;
static gboolean log_line_is_error = FALSE;

static void
log_line_flush (void)
{
  if (log_line_is_error)
    g_warning ("%s", log_line->str);
  else
    g_debug ("%s", log_line->str);

  g_string_truncate (log_line, 0);
}

/* Route whisper.cpp and ggml output to the log: errors as warnings,
 * everything else as debug messages. Messages may come in several parts
 * (GGML_LOG_LEVEL_CONT), so collect them until a line is complete. */
static void
whisper_log_cb (enum ggml_log_level level,
                const char         *text,
                void               *user_data)
{
  gsize len;

  if (text == NULL)
    return;

  g_mutex_lock (&log_lock);

  if (log_line == NULL)
    log_line = g_string_new (NULL);

  /* Continuations keep the level of the line they continue, a new message
   * flushes an unfinished line. */
  if (level != GGML_LOG_LEVEL_CONT || log_line->len == 0)
    {
      if (log_line->len > 0)
        log_line_flush ();
      log_line_is_error = (level == GGML_LOG_LEVEL_ERROR);
    }

  if (!log_line_is_error && g_log_writer_default_would_drop (G_LOG_LEVEL_DEBUG, G_LOG_DOMAIN))
    {
      g_mutex_unlock (&log_lock);
      return;
    }

  g_string_append (log_line, text);
  len = log_line->len;
  if (len > 0 && log_line->str[len - 1] == '\n')
    {
      g_string_truncate (log_line, len - 1);
      log_line_flush ();
    }

  g_mutex_unlock (&log_lock);
}

static gboolean
ptp_whisper_load_model (PtpWhisper *self)
{
  struct whisper_context_params cparams;
  if (!self->whisper_ctx)
    {
      cparams = whisper_context_default_params ();
      self->whisper_ctx = whisper_init_from_file_with_params (self->speech_model_path, cparams);
    }

  if (!self->whisper_ctx)
    return FALSE;

  self->wparams = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);

  return TRUE;
}

static gboolean
insert_text_cb (TextData *data)
{
  pt_text_view_insert_timestamp (data->self->text_view, (int) data->timestamp);
  pt_text_view_insert_asr_final (data->self->text_view, (void *) data->text);
  g_free (data->text);
  g_object_unref (data->self);
  g_free (data);
  return G_SOURCE_REMOVE;
}

static void
ptp_whisper_get_segment_text (PtpWhisper *self)
{
  TextData *data;
  int64_t   t0;

  const int n_segments = whisper_full_n_segments (self->whisper_ctx);
  g_debug ("processing %d segments", n_segments);
  for (int i = 0; i < n_segments; ++i)
    {
      const char *text = whisper_full_get_segment_text (self->whisper_ctx, i);
      if (text == NULL || strlen (text) == 0)
        {
          continue;
        }
      /* Segment times are in 10 ms, relative to the processed chunk */
      t0 = GST_TIME_AS_MSECONDS (self->chunk_start) +
           whisper_full_get_segment_t0 (self->whisper_ctx, i) * 10;
      g_debug ("%" G_GINT64_FORMAT " ms - %s", t0, text);
      data = g_new (TextData, 1);
      data->self = g_object_ref (self);
      data->timestamp = t0;
      data->text = g_strdup (text);
      g_idle_add (G_SOURCE_FUNC (insert_text_cb), data);
    }
}

static void
ptp_whisper_finalize_utt (PtpWhisper *self)
{
  if (whisper_full_parallel (self->whisper_ctx, self->wparams, self->buffer, self->buffer_index, 1) != 0)
    {
      g_critical ("failed to process audio");
      return;
    }
  ptp_whisper_get_segment_text (self);
}

static GstFlowReturn
new_sample_cb (GstAppSink *sink,
               gpointer    user_data)
{
  PtpWhisper *self = PTP_WHISPER (user_data);

  gint16    *raw_ptr;
  GstSample *sample = gst_app_sink_pull_sample (sink);
  GstBuffer *buffer = gst_sample_get_buffer (sample);
  GstMapInfo info;
  gsize      n_samples;

  if (!gst_buffer_map (buffer, &info, GST_MAP_READ))
    {
      gst_sample_unref (sample);
      return GST_FLOW_ERROR;
    }

  n_samples = info.size / sizeof (gint16);
  if (self->buffer_index + n_samples > BUFFER_ELEMENTS)
    {
      if (whisper_full (self->whisper_ctx, self->wparams, self->buffer, self->buffer_index) != 0)
        {
          g_critical ("failed to process audio");
          gst_buffer_unmap (buffer, &info);
          gst_sample_unref (sample);
          return GST_FLOW_ERROR;
        }
      ptp_whisper_get_segment_text (self);
      /* Estimate for the next chunk, corrected below if possible */
      self->chunk_start += gst_util_uint64_scale (self->buffer_index, GST_SECOND, WHISPER_SAMPLE_RATE);
      self->buffer_index = 0;
    }

  if (self->buffer_index == 0)
    {
      GstSegment  *segment = gst_sample_get_segment (sample);
      GstClockTime pts = GST_BUFFER_PTS (buffer);
      guint64      stream_time = GST_CLOCK_TIME_NONE;

      if (segment != NULL && GST_CLOCK_TIME_IS_VALID (pts))
        stream_time = gst_segment_to_stream_time (segment, GST_FORMAT_TIME, pts);
      if (GST_CLOCK_TIME_IS_VALID (stream_time))
        self->chunk_start = stream_time;
    }

  raw_ptr = (gint16 *) info.data;
  for (unsigned int i = 0; i < n_samples; i++)
    {
      self->buffer[self->buffer_index] = raw_ptr[i] / 32768.0;
      self->buffer_index += 1;
    }

  gst_buffer_unmap (buffer, &info);
  gst_sample_unref (sample);

  return GST_FLOW_OK;
}

static void
ptp_whisper_stop (PtSpeechRecognizer *recognizer)
{
  PtpWhisper *self = PTP_WHISPER (recognizer);

  g_clear_signal_handler (&self->sample_handler, self->appsink);
  g_clear_signal_handler (&self->eos_handler, self->appsink);

  self->buffer_index = 0;
  self->chunk_start = 0;

  self->busy = FALSE;
  g_object_notify_by_pspec (G_OBJECT (self),
                            obj_properties[PROP_BUSY]);
}

static void
stop_cb (gpointer user_data)
{
  ptp_whisper_stop (PT_SPEECH_RECOGNIZER (user_data));
}

static void
eos_cb (GstAppSink *sink,
        gpointer    user_data)
{
  PtpWhisper *self = PTP_WHISPER (user_data);
  ptp_whisper_finalize_utt (self);
  g_idle_add_once (stop_cb, self);
}

static void
ptp_whisper_start (PtSpeechRecognizer *recognizer)
{
  PtpWhisper *self = PTP_WHISPER (recognizer);

  if (self->busy)
    return;

  if (!self->model_loaded)
    {
      self->model_loaded = ptp_whisper_load_model (self);
      if (!self->model_loaded)
        {
          g_printerr ("Model not loaded!\n");
          return;
        }
    }

  if (self->multilingual_model)
    self->wparams.language = whisper_lang_str (adw_combo_row_get_selected (ADW_COMBO_ROW (self->lang_switcher)));

  self->sample_handler = g_signal_connect (self->appsink, "new-sample", G_CALLBACK (new_sample_cb), self);
  self->eos_handler = g_signal_connect (self->appsink, "eos", G_CALLBACK (eos_cb), self);

  self->busy = TRUE;
  g_object_notify_by_pspec (G_OBJECT (self),
                            obj_properties[PROP_BUSY]);
}

static void
ptp_whisper_load (PtSpeechRecognizer  *recognizer,
                  PtPlayer            *player,
                  PtTextView          *text_view,
                  AdwPreferencesGroup *options_group)
{
  PtpWhisper    *self = PTP_WHISPER (recognizer);
  GstCaps       *caps;
  GtkStringList *lang_list;

  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (recognizer));
  g_return_if_fail (PT_IS_PLAYER (player));
  g_return_if_fail (PT_IS_TEXT_VIEW (text_view));
  g_return_if_fail (ADW_IS_PREFERENCES_GROUP (options_group));

  self->text_view = text_view;
  self->options_group = g_object_ref (options_group);
  self->appsink = pt_player_get_appsink (player);
  caps = gst_caps_new_simple ("audio/x-raw",
                              "format", G_TYPE_STRING, GST_AUDIO_NE (S16),
                              "channels", G_TYPE_INT, 1,
                              "rate", G_TYPE_INT, 16000, NULL);
  g_object_set (self->appsink, "caps", caps, NULL);
  gst_caps_unref (caps);

  self->lang_switcher = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->lang_switcher), _ ("Language"));
  adw_preferences_group_add (self->options_group, self->lang_switcher);

  lang_list = gtk_string_list_new (NULL);

  if (self->multilingual_model)
    {
      for (int i = 0; i <= whisper_lang_max_id (); i++)
        {
          char *lang = gnome_get_language_from_locale (whisper_lang_str (i), NULL);
          if (lang == NULL)
            {
              /* Get english string if there is no translation available */
              lang = g_strdup (whisper_lang_str_full (i));
            }
          gtk_string_list_take (lang_list, lang);
        }
    }
  else
    {
      char *lang = gnome_get_language_from_locale (self->language, NULL);
      if (lang == NULL)
        {
          lang = g_strdup (self->language);
        }
      gtk_string_list_take (lang_list, lang);
    }

  adw_combo_row_set_model (ADW_COMBO_ROW (self->lang_switcher), G_LIST_MODEL (lang_list));
  g_object_unref (lang_list);

  g_debug ("plugin whisper loaded");
}

static void
ptp_whisper_unload (PtSpeechRecognizer *recognizer)
{
  PtpWhisper *self = PTP_WHISPER (recognizer);

  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (recognizer));

  if (self->options_group != NULL && self->lang_switcher != NULL)
    {
      adw_preferences_group_remove (self->options_group, self->lang_switcher);
      self->lang_switcher = NULL;
    }

  g_clear_object (&self->options_group);

  g_debug ("plugin whisper unloaded");
}

static void
pt_speech_recognizer_iface_init (PtSpeechRecognizerInterface *iface)
{
  iface->load = ptp_whisper_load;
  iface->unload = ptp_whisper_unload;
  iface->start = ptp_whisper_start;
  iface->stop = ptp_whisper_stop;
}

static void
ptp_whisper_finalize (GObject *object)
{
  PtpWhisper *self = PTP_WHISPER (object);

  g_free (self->speech_model_path);
  whisper_free (self->whisper_ctx);
  g_free (self->buffer);
  g_free (self->language);

  G_OBJECT_CLASS (ptp_whisper_parent_class)->finalize (object);
}

static void
ptp_whisper_dispose (GObject *object)
{
  PtpWhisper *self = PTP_WHISPER (object);

  g_clear_signal_handler (&self->sample_handler, self->appsink);
  g_clear_signal_handler (&self->eos_handler, self->appsink);

  G_OBJECT_CLASS (ptp_whisper_parent_class)->dispose (object);
}

static void
ptp_whisper_set_property (GObject      *object,
                          unsigned int  property_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
  PtpWhisper *self = PTP_WHISPER (object);

  switch (property_id)
    {
    case PROP_SPEECH_MODEL:
      g_free (self->speech_model_path);
      self->speech_model_path = g_value_dup_string (value);
      break;
    case PROP_LANGUAGE:
      g_free (self->language);
      self->language = g_value_dup_string (value);
      self->multilingual_model = g_strcmp0 (self->language, "*") == 0;
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
ptp_whisper_get_property (GObject     *object,
                          unsigned int property_id,
                          GValue      *value,
                          GParamSpec  *pspec)
{
  PtpWhisper *self = PTP_WHISPER (object);

  switch (property_id)
    {
    case PROP_SPEECH_MODEL:
      g_value_set_string (value, self->speech_model_path);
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
ptp_whisper_init (PtpWhisper *self)
{
  self->model_loaded = FALSE;
  self->busy = FALSE;
  self->buffer = g_new0 (float, BUFFER_ELEMENTS);
  ggml_backend_load_all ();
}

static void
ptp_whisper_class_init (PtpWhisperClass *klass)
{
  G_OBJECT_CLASS (klass)->set_property = ptp_whisper_set_property;
  G_OBJECT_CLASS (klass)->get_property = ptp_whisper_get_property;
  G_OBJECT_CLASS (klass)->dispose = ptp_whisper_dispose;
  G_OBJECT_CLASS (klass)->finalize = ptp_whisper_finalize;

  whisper_log_set (whisper_log_cb, NULL);
  ggml_log_set (whisper_log_cb, NULL);

  g_object_class_override_property (G_OBJECT_CLASS (klass), PROP_LANGUAGE, "language");

  obj_properties[PROP_SPEECH_MODEL] =
      g_param_spec_string (
          "speech-model", NULL, NULL, NULL,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

  obj_properties[PROP_BUSY] =
      g_param_spec_boolean (
          "busy", NULL, NULL, FALSE,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (
      G_OBJECT_CLASS (klass),
      N_PROPERTIES,
      obj_properties);
}
