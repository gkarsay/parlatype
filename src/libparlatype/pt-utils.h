/* Copyright 2025 Gabor Karsay <gabor.karsay@gmx.at>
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

#include <gtk/gtk.h>


enum
{
  PT_FILTER_NONE,
  PT_FILTER_ALL,
  PT_FILTER_AUDIO,
  PT_FILTER_TEXT,
  PT_FILTER_OPEN_DOCUMENT
};


GListModel *pt_file_filters_new           (int first_filter_type, ...);

char       *pt_utils_pretty_download_size (guint64             size);

gboolean    pt_utils_upgraded             (void);

gboolean    pt_utils_copy_configs_finish  (GAsyncResult       *result,
                                           GError            **error);

void        pt_utils_copy_configs_async   (const char         *source_folder,
                                           const char         *destination_folder,
                                           GCancellable       *cancellable,
                                           GAsyncReadyCallback callback,
                                           gpointer            user_data);

void        pt_utils_save_as              (GtkWindow           *parent,
                                           GCancellable        *cancellable,
                                           GAsyncReadyCallback  callback,
                                           gpointer             user_data);
