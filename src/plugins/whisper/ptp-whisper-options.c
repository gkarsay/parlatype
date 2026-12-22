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

/* Adds whisper's options to the transcription dialog. The options are bound
 * to properties of PtpWhisper, which keeps the state. */

#define G_LOG_DOMAIN "ptp-whisper-options"

#include "config.h"

#include "ptp-whisper-options.h"

#include "contrib/gnome-languages.h"
#include "parlatype.h"
#include "pt-transcription-dialog-addin.h"
#include "ptp-whisper.h"

#include <glib/gi18n.h>
#include <whisper.h>

struct _PtpWhisperOptions
{
  GObject parent_instance;

  GtkWidget *lang_switcher;
  GBinding  *lang_binding;
};

static void pt_transcription_dialog_addin_iface_init (PtTranscriptionDialogAddinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PtpWhisperOptions, ptp_whisper_options, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN, pt_transcription_dialog_addin_iface_init))

static char *
get_language_name (const char *code,
                   const char *fallback)
{
  char *lang = gnome_get_language_from_locale (code, NULL);
  return lang ? lang : g_strdup (fallback);
}

/* recognizer "transcription-language" (whisper language code) → row "selected" (whisper language id) */
static gboolean
code_to_position (GBinding     *binding,
                  const GValue *from_value,
                  GValue       *to_value,
                  gpointer      user_data)
{
  int id = whisper_lang_id (g_value_get_string (from_value));

  if (id < 0)
    return FALSE;

  g_value_set_uint (to_value, (unsigned int) id);
  return TRUE;
}

/* row "selected" → recognizer "transcription-language" */
static gboolean
position_to_code (GBinding     *binding,
                  const GValue *from_value,
                  GValue       *to_value,
                  gpointer      user_data)
{
  unsigned int position = g_value_get_uint (from_value);

  if (position == GTK_INVALID_LIST_POSITION || position > (unsigned int) whisper_lang_max_id ())
    return FALSE;

  g_value_set_string (to_value, whisper_lang_str ((int) position));
  return TRUE;
}

static void
ptp_whisper_options_load (PtTranscriptionDialogAddin *addin,
                          PtTranscriptionDialog      *dialog)
{
  PtpWhisperOptions  *self = PTP_WHISPER_OPTIONS (addin);
  PtSpeechRecognizer *recognizer;
  GtkStringList      *lang_list;
  char               *model_language = NULL;

  recognizer = pt_transcription_dialog_get_speech_recognizer (dialog);
  g_return_if_fail (PTP_IS_WHISPER (recognizer));

  g_object_get (recognizer, "language", &model_language, NULL);
  lang_list = gtk_string_list_new (NULL);

  self->lang_switcher = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->lang_switcher), _ ("Language"));

  if (g_strcmp0 (model_language, "*") == 0)
    {
      /* Multilingual model: list position is whisper's language id */
      for (int i = 0; i <= whisper_lang_max_id (); i++)
        gtk_string_list_take (lang_list, get_language_name (whisper_lang_str (i), whisper_lang_str_full (i)));

      adw_combo_row_set_model (ADW_COMBO_ROW (self->lang_switcher), G_LIST_MODEL (lang_list));
      self->lang_binding = g_object_ref (
          g_object_bind_property_full (recognizer, "transcription-language",
                                       self->lang_switcher, "selected",
                                       G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE,
                                       code_to_position, position_to_code,
                                       NULL, NULL));
    }
  else
    {
      gtk_string_list_take (lang_list, get_language_name (model_language, model_language));
      adw_combo_row_set_model (ADW_COMBO_ROW (self->lang_switcher), G_LIST_MODEL (lang_list));
    }

  adw_preferences_group_add (pt_transcription_dialog_get_options_group (dialog), self->lang_switcher);

  g_object_unref (lang_list);
  g_free (model_language);
}

static void
ptp_whisper_options_unload (PtTranscriptionDialogAddin *addin,
                            PtTranscriptionDialog      *dialog)
{
  PtpWhisperOptions *self = PTP_WHISPER_OPTIONS (addin);

  /* Holding a reference, unbinding is safe even if the recognizer is gone. */
  if (self->lang_binding != NULL)
    {
      g_binding_unbind (self->lang_binding);
      g_clear_object (&self->lang_binding);
    }

  if (self->lang_switcher != NULL)
    {
      adw_preferences_group_remove (pt_transcription_dialog_get_options_group (dialog), self->lang_switcher);
      self->lang_switcher = NULL;
    }
}

static void
pt_transcription_dialog_addin_iface_init (PtTranscriptionDialogAddinInterface *iface)
{
  iface->load = ptp_whisper_options_load;
  iface->unload = ptp_whisper_options_unload;
}

static void
ptp_whisper_options_dispose (GObject *object)
{
  PtpWhisperOptions *self = PTP_WHISPER_OPTIONS (object);

  if (self->lang_binding != NULL)
    {
      g_binding_unbind (self->lang_binding);
      g_clear_object (&self->lang_binding);
    }

  G_OBJECT_CLASS (ptp_whisper_options_parent_class)->dispose (object);
}

static void
ptp_whisper_options_init (PtpWhisperOptions *self)
{
}

static void
ptp_whisper_options_class_init (PtpWhisperOptionsClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = ptp_whisper_options_dispose;
}
