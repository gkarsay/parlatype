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

/* Adds pocketsphinx's options to the transcription dialog. Models know only
 * one language, so there is nothing to choose and nothing to bind. */

#define G_LOG_DOMAIN "ptp-pocketsphinx-options"

#include "config.h"

#include "ptp-pocketsphinx-options.h"

#include "contrib/gnome-languages.h"
#include "parlatype.h"
#include "pt-transcription-dialog-addin.h"
#include "ptp-pocketsphinx.h"

#include <glib/gi18n.h>

struct _PtpPocketsphinxOptions
{
  GObject parent_instance;

  GtkWidget *lang_switcher;
};

static void pt_transcription_dialog_addin_iface_init (PtTranscriptionDialogAddinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PtpPocketsphinxOptions, ptp_pocketsphinx_options, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN, pt_transcription_dialog_addin_iface_init))

static void
ptp_pocketsphinx_options_load (PtTranscriptionDialogAddin *addin,
                               PtTranscriptionDialog      *dialog)
{
  PtpPocketsphinxOptions *self = PTP_POCKETSPHINX_OPTIONS (addin);
  PtSpeechRecognizer     *recognizer;
  GtkStringList          *lang_list;
  char                   *model_language = NULL;
  char                   *lang;

  recognizer = pt_transcription_dialog_get_speech_recognizer (dialog);
  g_return_if_fail (PTP_IS_POCKETSPHINX (recognizer));

  g_object_get (recognizer, "language", &model_language, NULL);

  /* Set language list with a single element */
  lang_list = gtk_string_list_new (NULL);
  lang = gnome_get_language_from_locale (model_language, NULL);
  if (lang == NULL)
    lang = g_strdup (model_language);
  gtk_string_list_take (lang_list, lang);

  self->lang_switcher = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->lang_switcher), _ ("Language"));
  adw_combo_row_set_model (ADW_COMBO_ROW (self->lang_switcher), G_LIST_MODEL (lang_list));
  adw_preferences_group_add (pt_transcription_dialog_get_options_group (dialog), self->lang_switcher);

  g_object_unref (lang_list);
  g_free (model_language);
}

static void
ptp_pocketsphinx_options_unload (PtTranscriptionDialogAddin *addin,
                                 PtTranscriptionDialog      *dialog)
{
  PtpPocketsphinxOptions *self = PTP_POCKETSPHINX_OPTIONS (addin);

  if (self->lang_switcher != NULL)
    {
      adw_preferences_group_remove (pt_transcription_dialog_get_options_group (dialog), self->lang_switcher);
      self->lang_switcher = NULL;
    }
}

static void
pt_transcription_dialog_addin_iface_init (PtTranscriptionDialogAddinInterface *iface)
{
  iface->load = ptp_pocketsphinx_options_load;
  iface->unload = ptp_pocketsphinx_options_unload;
}

static void
ptp_pocketsphinx_options_init (PtpPocketsphinxOptions *self)
{
}

static void
ptp_pocketsphinx_options_class_init (PtpPocketsphinxOptionsClass *klass)
{
}
