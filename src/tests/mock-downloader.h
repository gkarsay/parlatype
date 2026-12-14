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

#include <glib-object.h>
#include <libpeas.h>

#define PT_TYPE_MOCK_DOWNLOADER (pt_mock_downloader_get_type ())
G_DECLARE_FINAL_TYPE (PtMockDownloader, pt_mock_downloader, PT, MOCK_DOWNLOADER, GObject)

void              pt_mock_downloader_register_types (PeasObjectModule *module);

PtMockDownloader *pt_mock_downloader_new (void);
