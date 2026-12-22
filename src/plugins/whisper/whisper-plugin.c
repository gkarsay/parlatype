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

#include "ptp-whisper-options.h"
#include "ptp-whisper.h"

#include <libpeas.h>
#include <parlatype.h>
#include <pt-transcription-dialog-addin.h>

void
ptp_whisper_register_types (PeasObjectModule *module)
{
  peas_object_module_register_extension_type (module,
                                              PT_TYPE_SPEECH_RECOGNIZER,
                                              PTP_TYPE_WHISPER);
  peas_object_module_register_extension_type (module,
                                              PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN,
                                              PTP_TYPE_WHISPER_OPTIONS);
}
