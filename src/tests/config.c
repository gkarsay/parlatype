/* Copyright 2021 Gabor Karsay <gabor.karsay@gmx.at>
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
#include <gtk/gtk.h>
#include <pt-config.h>

/* Tests -------------------------------------------------------------------- */

static void
construct (void)
{
  PtConfig *config;
  GFile    *testfile;
  GFile    *file;
  gchar    *testpath;
  gchar    *name;
  gboolean  is_valid;
  gboolean  is_installed;

  testpath = g_test_build_filename (G_TEST_BUILT, "config-test.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);
  g_assert_true (PT_IS_CONFIG (config));

  g_object_get (config,
                "file", &file,
                "name", &name,
                "is-valid", &is_valid,
                "is-installed", &is_installed,
                NULL);

  g_assert_true (testfile == file);
  g_assert_true (is_valid);
  g_assert_false (is_installed);
  g_assert_cmpstr (name, ==, "Test Model");

  g_object_unref (config);
  g_object_unref (file);
  g_free (name);
  g_object_unref (testfile);
  g_free (testpath);
}

static void
main_methods (void)
{
  PtConfig    *config;
  GFile       *testfile, *cmpfile;
  gchar       *testpath;
  const gchar *id, *name, *plugin, *base, *lang_code, *lang_name;
  gchar       *other;
  gboolean     installed, success;

  testpath = g_test_build_filename (G_TEST_BUILT, "config-test.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  cmpfile = pt_config_get_file (config);
  g_assert_true (cmpfile == testfile);

  name = pt_config_get_name (config);
  g_assert_cmpstr (name, ==, "Test Model");

  /* Change name */
  success = pt_config_set_name (config, "New Name");
  g_assert_true (success);
  name = pt_config_get_name (config);
  g_assert_cmpstr (name, ==, "New Name");

  /* Reset name again for future tests */
  success = pt_config_set_name (config, "Test Model");
  g_assert_true (success);
  name = pt_config_get_name (config);
  g_assert_cmpstr (name, ==, "Test Model");

  plugin = pt_config_get_plugin (config);
  g_assert_cmpstr (plugin, ==, "unknown-plugin");

  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, "/home/me/model");

  id = pt_config_get_id (config);
  g_assert_cmpstr (id, ==, "config-test");

  lang_code = pt_config_get_lang_code (config);
  g_assert_cmpstr (lang_code, ==, "de");

  lang_name = pt_config_get_lang_name (config);
  g_assert_cmpstr (lang_name, ==, "German");

  installed = pt_config_is_installed (config);
  g_assert_false (installed);

  other = pt_config_get_key (config, "does-not-exist");
  g_assert_null (other);

  other = pt_config_get_key (config, "Language");
  g_assert_cmpstr (other, ==, "de");
  g_free (other);

  g_object_unref (config);
  g_object_unref (testfile);
  g_free (testpath);
}

static void
base_folder (void)
{
  PtConfig    *config;
  GFile       *sourcefile, *testfile;
  char        *config_path;
  char        *sourcepath, *testpath;
  char        *modelfolderpath, *modelfilepath;
  const gchar *base;
  gboolean     installed, success;
  GError      *error = NULL;

  /* Setup testbed */

  config_path = g_build_filename (g_get_user_config_dir (), "parlatype", NULL);
  g_assert_cmpint (g_mkdir_with_parents (config_path, 0700), ==, 0);
  testpath = g_build_filename (config_path, "config-basefolder-test.asr", NULL);
  testfile = g_file_new_for_path (testpath);

  sourcepath = g_test_build_filename (G_TEST_DIST, "data", "config-basefolder-test.asr", NULL);
  sourcefile = g_file_new_for_path (sourcepath);
  if (!g_file_copy (sourcefile, testfile, G_FILE_COPY_NONE, NULL, NULL, NULL, &error))
    {
      g_printerr ("%s\n", error->message);
      g_error_free (error);
      g_assert_true (FALSE);
    }

  modelfolderpath = g_build_filename (g_get_user_data_dir (), "parlatype", "config-basefolder-test", NULL);
  g_assert_cmpint (g_mkdir_with_parents (modelfolderpath, 0700), ==, 0);
  modelfilepath = g_build_filename (modelfolderpath, "model.bin", NULL);
  if (!g_file_set_contents (modelfilepath, "test", -1, &error))
    {
      g_printerr ("%s\n", error->message);
      g_error_free (error);
      g_assert_true (FALSE);
    }

  g_free (config_path);
  g_free (sourcepath);
  g_object_unref (sourcefile);
  g_free (testpath);
  g_free (modelfilepath);

  /* Actual test */

  config = pt_config_new (testfile);
  g_object_unref (testfile);

  /* Base folder is initially set to the path specified in key file.
   * There is no check whether the model is actually installed there. */
  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, "/home/me/model");

  installed = pt_config_is_installed (config);
  g_assert_false (installed);

  /* Base folder can not be changed to a folder without model data. */
  success = pt_config_set_base_folder (config, "/home/me/somewhere_else");
  g_assert_false (success);
  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, "/home/me/model");

  /* Base folder can be reset with NULL. */
  success = pt_config_set_base_folder (config, NULL);
  g_assert_true (success);
  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, "");

  /* Base folder can be set to folder with model data. */
  success = pt_config_set_base_folder (config, modelfolderpath);
  g_assert_true (success);
  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, modelfolderpath);

  /* Base folder can be reset with "". */
  success = pt_config_set_base_folder (config, "");
  g_assert_true (success);
  base = pt_config_get_base_folder (config);
  g_assert_cmpstr (base, ==, "");

  g_object_unref (config);
  g_free (modelfolderpath);
}

static void
unknown_language (void)
{
  PtConfig    *config;
  GFile       *testfile;
  gchar       *testpath;
  const gchar *lang_code, *lang_name;

  testpath = g_test_build_filename (G_TEST_BUILT, "unknown-language.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  lang_code = pt_config_get_lang_code (config);
  g_assert_cmpstr (lang_code, ==, "xxx");

  lang_name = pt_config_get_lang_name (config);
  g_assert_cmpstr (lang_name, ==, "xxx");

  g_object_unref (config);
  g_object_unref (testfile);
  g_free (testpath);
}

static int
check_folder_for_configs (GFile *folder)
{
  GFileEnumerator *files;
  GFile           *file;
  PtConfig        *config;
  GError          *error = NULL;
  int              num_tested = 0;
  const char      *name;

  files = g_file_enumerate_children (folder,
                                     G_FILE_ATTRIBUTE_STANDARD_NAME,
                                     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                     NULL, /* cancellable */
                                     &error);
  g_assert_no_error (error);

  while (TRUE)
    {
      GFileInfo *info;
      g_file_enumerator_iterate (files, &info, &file, NULL, &error);
      g_assert_no_error (error);

      if (!info)
        break;

      name = g_file_info_get_name (info);
      if (g_str_has_suffix (name, ".asr"))
        {
          num_tested++;
          config = pt_config_new (file);
          g_print ("Testing %s ", name);
          if (g_str_has_prefix (name, "invalid"))
            g_assert_false (pt_config_is_valid (config));
          else
            g_assert_true (pt_config_is_valid (config));
          g_print ("OK\n");
          g_object_unref (config);
        }
    }

  g_object_unref (files);
  return num_tested;
}

static void
crafted_valid (void)
{
  gchar *path;
  GFile *folder;
  int    num_tested;

  path = g_test_build_filename (G_TEST_BUILT, G_DIR_SEPARATOR_S, NULL);
  folder = g_file_new_for_path (path);
  num_tested = check_folder_for_configs (folder);
  g_assert_cmpint (num_tested, >=, 13);

  g_object_unref (folder);
  g_free (path);
}

static void
dist_valid (void)
{
  gchar *path;
  GFile *folder;

  path = g_test_build_filename (G_TEST_DIST, "..", "plugins", "whisper", "asr", NULL);
  folder = g_file_new_for_path (path);
  check_folder_for_configs (folder);

  g_object_unref (folder);
  g_free (path);

  path = g_test_build_filename (G_TEST_DIST, "..", "plugins", "pocketsphinx", "asr", NULL);
  folder = g_file_new_for_path (path);
  check_folder_for_configs (folder);

  g_object_unref (folder);
  g_free (path);
}

static void
apply (void)
{
  PtConfig     *config;
  GFile        *testfile;
  gchar        *testpath;
  PtMockPlugin *plugin;
  gchar        *prop_file, *prop_string;
  gint          prop_int;
  gfloat        prop_float;
  gdouble       prop_double;
  gboolean      prop_bool;
  GError       *error = NULL;
  gboolean      success;

  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-apply.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);
  g_object_unref (testfile);
  g_free (testpath);

  plugin = pt_mock_plugin_new ();
  success = pt_config_configure_plugin (config, G_OBJECT (plugin), &error);
  g_assert_true (success);
  g_assert_no_error (error);

  g_object_get (plugin, "file", &prop_file,
                "string", &prop_string,
                "int", &prop_int,
                "float", &prop_float,
                "double", &prop_double,
                "bool", &prop_bool,
                NULL);

  g_assert_cmpstr (prop_file, ==, "/home/me/model/subdir/file.dat");
  g_assert_cmpstr (prop_string, ==, "Example");
  g_assert_cmpint (prop_int, ==, 42);
  g_assert_cmpfloat_with_epsilon (prop_float, 0.42, 0.00001);
  g_assert_cmpfloat_with_epsilon (prop_double, 0.42, 0.00001);
  g_assert_true (prop_bool);

  g_free (prop_file);
  g_free (prop_string);
  g_object_unref (config);

  /* Test for error 1 */
  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-apply-error1.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);
  g_object_unref (testfile);
  g_free (testpath);

  success = pt_config_configure_plugin (config, G_OBJECT (plugin), &error);
  g_assert_false (success);
  g_assert_error (error, PT_ERROR, PT_ERROR_PLUGIN_MISSING_PROPERTY);
  g_clear_error (&error);
  g_object_unref (config);

  /* Test for error 2 */
  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-apply-error2.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);
  g_object_unref (testfile);
  g_free (testpath);

  success = pt_config_configure_plugin (config, G_OBJECT (plugin), &error);
  g_assert_false (success);
  g_assert_error (error, PT_ERROR, PT_ERROR_PLUGIN_NOT_WRITABLE);
  g_clear_error (&error);
  g_object_unref (config);

  /* Test for error 3 */
  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-apply-error3.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);
  g_object_unref (testfile);
  g_free (testpath);

  success = pt_config_configure_plugin (config, G_OBJECT (plugin), &error);
  g_assert_false (success);
  g_assert_error (error, PT_ERROR, PT_ERROR_PLUGIN_WRONG_VALUE);
  g_clear_error (&error);
  g_object_unref (config);

  g_object_unref (plugin);
}

static void
get_download_size (void)
{
  PtConfig *config;
  GFile    *testfile;
  gchar    *testpath;
  guint64   size;

  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-with-download-size.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  size = pt_config_get_download_size (config);
  g_assert_cmpuint (size, ==, 42);

  g_object_unref (config);
  g_object_unref (testfile);
  g_free (testpath);

  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-with-big-download-size.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  size = pt_config_get_download_size (config);
  g_assert_cmpuint (size, ==, 42000000000);

  g_object_unref (config);
  g_object_unref (testfile);
  g_free (testpath);
}

static void
no_download_size (void)
{
  PtConfig *config;
  GFile    *testfile;
  gchar    *testpath;
  guint64   size;

  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-test.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  config = pt_config_new (testfile);

  size = pt_config_get_download_size (config);
  g_assert_cmpuint (size, ==, 0);

  g_object_unref (config);
  g_object_unref (testfile);
  g_free (testpath);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

  g_test_add_func ("/config/construct", construct);
  g_test_add_func ("/config/main_methods", main_methods);
  g_test_add_func ("/config/base_folder", base_folder);
  g_test_add_func ("/config/unknown_language", unknown_language);
  g_test_add_func ("/config/crafted_valid", crafted_valid);
  g_test_add_func ("/config/dist_valid", dist_valid);
  g_test_add_func ("/config/apply", apply);
  g_test_add_func ("/config/get_download_size", get_download_size);
  g_test_add_func ("/config/no_download_size", no_download_size);
  gtk_init ();

  return g_test_run ();
}
