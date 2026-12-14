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

#include "mock-plugin.h"

#include <glib.h>
#include <libpeas.h>
#include <pt-config.h>
#include <pt-download.h>

/* Tests -------------------------------------------------------------------- */

static void
finished_fail_cb (PtDownload *download,
                  GError     *error,
                  gpointer    user_data)
{
  gboolean *done = user_data;
  g_assert_true (PT_IS_DOWNLOAD (download));
  g_assert_error (error, G_IO_ERROR, G_IO_ERROR_FAILED);
  *done = TRUE;
}

static void
finished_success_cb (PtDownload *download,
                     GError     *error,
                     gpointer    user_data)
{
  gboolean *done = user_data;
  g_assert_true (PT_IS_DOWNLOAD (download));
  g_assert_no_error (error);
  *done = TRUE;
}

static void
succeed (void)
{
  PeasPluginInfo *info;
  PtDownload     *download;
  PtDownloader   *downloader;
  gboolean        done = FALSE;
  g_autoptr (PtConfig) config = NULL;
  g_autofree char *testpath = NULL;
  g_autoptr (GFile) testfile = NULL;
  g_autoptr (GError) error = NULL;

  PeasEngine *engine = peas_engine_get_default ();
  peas_engine_add_search_path (engine, "resource:///plugins", "resource:///plugins");
  info = peas_engine_get_plugin_info (engine, "mock_downloader");
  g_assert_true (peas_engine_load_plugin (engine, info));

  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-download.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  download = pt_config_create_download (config, &error);
  g_assert_true (PT_IS_DOWNLOAD (download));
  g_assert_no_error (error);

  g_signal_connect (download, "finished", G_CALLBACK (finished_success_cb), &done);
  pt_download_start (download);

  while (!done)
    g_main_context_iteration (NULL, TRUE);

  /* download is freed by PtConfig, kinda counterintuitive */

  done = FALSE;
  download = pt_config_create_download (config, &error);
  downloader = pt_download_get_downloader (download);
  g_object_set (downloader, "succeed", FALSE, NULL);
  g_signal_connect (download, "finished", G_CALLBACK (finished_fail_cb), &done);
  pt_download_start (download);

  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/download/succeed", succeed);

  return g_test_run ();
}
