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

static void
open_file (PtWindow *win,
           GFile    *file)
{
  g_autofree char *uri = NULL;

  if (pt_utils_is_document (file))
    {
      pt_window_load_document (win, file);
      return;
    }

  /* Assume audio file */
  uri = g_file_get_uri (file);
  pt_window_open_file (win, uri);
}

static gboolean
handle_uri (PtWindow *win,
            char     *data)
{
  GFile   *file;
  char   **split = NULL;
  gboolean success = FALSE;

  if (g_regex_match_simple ("^file:///.*", data, 0, 0))
    {

      /* Nautilus gives us a \r\n separated list */
      split = g_strsplit (data, "\r", 0);
      file = g_file_new_for_uri (split[0]);

      if (g_file_query_exists (file, NULL))
        {
          open_file (win, file);
          success = TRUE;
        }

      g_object_unref (file);
      g_strfreev (split);

      return success;
    }

  if (g_regex_match_simple ("^/.*/.*", data, 0, 0))
    {

      file = g_file_new_for_path (data);

      if (g_file_query_exists (file, NULL))
        {
          open_file (win, file);
          success = TRUE;
        }

      g_object_unref (file);

      return success;
    }

  return FALSE;
}

static gboolean
handle_dnd_data (PtWindow *win,
                 char     *data)
{
  g_debug ("Received drag and drop: '%s'", data);

  if (handle_uri (win, data))
    return TRUE;

  return FALSE;
}

static gboolean
drop_cb (GtkDropTarget *self,
         GValue        *value,
         double         x,
         double         y,
         gpointer       user_data)
{
  PtWindow *win = PT_WINDOW (user_data);

  if (!G_VALUE_HOLDS_STRING (value))
    return FALSE;

  return handle_dnd_data (win, (void *) g_value_get_string (value));
}

void
pt_window_setup_dnd (PtWindow *win)
{
  /* The whole window is a destination for drops */

  GtkDropTarget *target;
  target = gtk_drop_target_new (G_TYPE_STRING, GDK_ACTION_COPY);
  gtk_widget_add_controller (GTK_WIDGET (win), GTK_EVENT_CONTROLLER (target));
  g_signal_connect (target, "drop", G_CALLBACK (drop_cb), win);
}
