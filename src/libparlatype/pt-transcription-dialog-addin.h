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

#pragma once

#include "pt-transcription-dialog.h"
#include <gio/gio.h>

G_BEGIN_DECLS

#define PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN (pt_transcription_dialog_addin_get_type ())
G_DECLARE_INTERFACE (PtTranscriptionDialogAddin, pt_transcription_dialog_addin, PT, TRANSCRIPTION_DIALOG_ADDIN, GObject)

struct _PtTranscriptionDialogAddinInterface
{
  GTypeInterface parent_interface;

  void (*load)   (PtTranscriptionDialogAddin *self,
                  PtTranscriptionDialog      *dialog);
  void (*unload) (PtTranscriptionDialogAddin *self,
                  PtTranscriptionDialog      *dialog);
};

void pt_transcription_dialog_addin_load   (PtTranscriptionDialogAddin *self,
                                           PtTranscriptionDialog      *dialog);

void pt_transcription_dialog_addin_unload (PtTranscriptionDialogAddin *self,
                                           PtTranscriptionDialog      *dialog);

G_END_DECLS
