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

/**
 * PtTranscriptionDialogAddin:
 *
 * Interface for speech recognition plugins which want to add options
 * to the transcription dialog.
 *
 * The addin is created by the dialog for the plugin of the currently loaded
 * [iface@SpeechRecognizer] only. It lives as long as the dialog shows that
 * recognizer's options: it is unloaded and destroyed when the dialog is
 * closed or another model is selected.
 *
 * The addin should only provide user interface, e.g. add rows to
 * [method@TranscriptionDialog.get_options_group] and bind them to properties
 * of [method@TranscriptionDialog.get_speech_recognizer]. Any state must be
 * kept in the speech recognizer, which outlives the dialog.
 *
 * Since: 5.0
 */

#define G_LOG_DOMAIN "pt-transcription-dialog-addin"

#include "config.h"

#include "pt-transcription-dialog-addin.h"

G_DEFINE_INTERFACE (PtTranscriptionDialogAddin, pt_transcription_dialog_addin, G_TYPE_OBJECT)

static void
pt_transcription_dialog_addin_real_load (PtTranscriptionDialogAddin *self,
                                         PtTranscriptionDialog      *dialog)
{
}

static void
pt_transcription_dialog_addin_real_unload (PtTranscriptionDialogAddin *self,
                                           PtTranscriptionDialog      *dialog)
{
}

static void
pt_transcription_dialog_addin_default_init (PtTranscriptionDialogAddinInterface *iface)
{
  iface->load = pt_transcription_dialog_addin_real_load;
  iface->unload = pt_transcription_dialog_addin_real_unload;
}

/**
 * pt_transcription_dialog_addin_load:
 * @self: a `PtTranscriptionDialogAddin`
 * @dialog: the dialog
 *
 * Called after the speech recognizer was loaded. Add widgets here.
 */
void
pt_transcription_dialog_addin_load (PtTranscriptionDialogAddin *self,
                                    PtTranscriptionDialog      *dialog)
{
  PtTranscriptionDialogAddinInterface *iface;

  g_return_if_fail (PT_IS_TRANSCRIPTION_DIALOG_ADDIN (self));
  g_return_if_fail (PT_IS_TRANSCRIPTION_DIALOG (dialog));

  iface = PT_TRANSCRIPTION_DIALOG_ADDIN_GET_IFACE (self);
  g_return_if_fail (iface->load != NULL);

  iface->load (self, dialog);
}

/**
 * pt_transcription_dialog_addin_unload:
 * @self: a `PtTranscriptionDialogAddin`
 * @dialog: the dialog
 *
 * Remove all widgets added in [method@TranscriptionDialogAddin.load] here.
 *
 * Called before the speech recognizer is replaced or when the dialog is
 * destroyed. Don't access the speech recognizer here, it might be gone already.
 */
void
pt_transcription_dialog_addin_unload (PtTranscriptionDialogAddin *self,
                                      PtTranscriptionDialog      *dialog)
{
  PtTranscriptionDialogAddinInterface *iface;

  g_return_if_fail (PT_IS_TRANSCRIPTION_DIALOG_ADDIN (self));
  g_return_if_fail (PT_IS_TRANSCRIPTION_DIALOG (dialog));

  iface = PT_TRANSCRIPTION_DIALOG_ADDIN_GET_IFACE (self);
  g_return_if_fail (iface->unload != NULL);

  iface->unload (self, dialog);
}
