/* Copyright 2016 Gabor Karsay <gabor.karsay@gmx.at>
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

#include "config.h"

#include "pt-window-dnd.h"

#include "pt-utils.h"
#include "pt-window.h"

#include <gtk/gtk.h>

static gboolean
drop_cb (GtkDropTarget *self,
         const GValue  *value,
         double         x,
         double         y,
         gpointer       user_data)
{
  PtWindow *win = PT_WINDOW (user_data);
  g_autoptr (GSList) files = NULL;
  g_autofree char *uri = NULL;
  GFile           *file;

  files = gdk_file_list_get_files (g_value_get_boxed (value));
  if (files == NULL)
    return FALSE;

  /* Only one file at a time is supported, any others are ignored */
  file = files->data;
  uri = g_file_get_uri (file);
  g_debug ("Received drag and drop: '%s'", uri);

  /* Files without a local path can't be opened */
  if (g_file_peek_path (file) == NULL)
    return FALSE;

  if (pt_utils_is_document (file))
    pt_window_load_document (win, file);
  else
    pt_window_open_file (win, uri);

  return TRUE;
}

void
pt_window_setup_dnd (PtWindow *win)
{
  /* The whole window is a destination for drops */

  GtkDropTarget *target;
  target = gtk_drop_target_new (GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);

  /* Handle files before the text view does. */
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (target), GTK_PHASE_CAPTURE);

  gtk_widget_add_controller (GTK_WIDGET (win), GTK_EVENT_CONTROLLER (target));
  g_signal_connect (target, "drop", G_CALLBACK (drop_cb), win);
}
