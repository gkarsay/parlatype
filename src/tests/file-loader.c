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

#include "config.h"

#include <glib.h>
#include <gtk/gtk.h>
#include <parlatype.h>

static void
empty_timestamps (void)
{
  const char *xml =
      "<office:document xmlns:office=\"o\" xmlns:text=\"t\"><office:body><office:text>"
      "<text:p>a<text:span text:style-name=\"pt-timestamp\"/>1"
      "<text:span text:style-name=\"pt-timestamp\"></text:span>2</text:p>"
      "</office:text></office:body></office:document>";
  g_autofree char *path = NULL;
  g_autofree char *content = NULL;
  g_autoptr (GFile) file = NULL;
  g_autoptr (PtTextView) view = NULL;
  g_autoptr (GError) error = NULL;
  GtkTextBuffer *buffer;
  GtkTextIter    start, end;

  path = g_test_build_filename (G_TEST_BUILT, "file-loader-empty-timestamps.ptdx", NULL);
  g_file_set_contents (path, xml, -1, &error);
  g_assert_no_error (error);

  file = g_file_new_for_path (path);
  view = g_object_ref_sink (PT_TEXT_VIEW (pt_text_view_new ()));
  pt_text_view_load (view, file, &error);
  g_assert_no_error (error);

  /* The text after an empty timestamp is not a timestamp */
  buffer = gtk_text_view_get_buffer (GTK_TEXT_VIEW (view));
  gtk_text_buffer_get_bounds (buffer, &start, &end);
  content = gtk_text_buffer_get_text (buffer, &start, &end, TRUE);
  g_assert_cmpstr (content, ==, "a12");
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/file-loader/empty-timestamps", empty_timestamps);
  gtk_init ();

  return g_test_run ();
}
