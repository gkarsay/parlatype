/* Copyright 2017 Gabor Karsay <gabor.karsay@gmx.at>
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
#include <gst/gst.h> /* error domain */
#include <pt-player.h>

/* Fixture ------------------------------------------------------------------ */

typedef struct
{
  PtPlayer *testplayer;
  char     *testuri;
} PtPlayerFixture;

static void
pt_player_fixture_set_up (PtPlayerFixture *fixture,
                          gconstpointer    user_data)
{
  g_autofree char *path = NULL;
  g_autoptr (GError) error = NULL;
  gboolean success;

  fixture->testplayer = pt_player_new ();

  path = g_test_build_filename (G_TEST_DIST, "data", "tick-10sec.ogg", NULL);
  fixture->testuri = g_filename_to_uri (path, NULL, &error);
  g_assert_no_error (error);

  success = pt_player_open_uri (fixture->testplayer, fixture->testuri);
  g_assert_true (success);
}

static void
pt_player_fixture_tear_down (PtPlayerFixture *fixture,
                             gconstpointer    user_data)
{
  g_clear_object (&fixture->testplayer);
  g_free (fixture->testuri);
}

/* Tests -------------------------------------------------------------------- */

static void
player_new (void)
{
  /* create new PtPlayer and test initial properties */

  g_autofree char *t_delimiter = NULL;
  g_autofree char *t_separator = NULL;
  g_autoptr (PtPlayer) testplayer = NULL;
  double   speed, volume;
  gboolean t_fixed;
  int      precision;
  gboolean repeat_all, repeat_selection;
  int      pause, back, forward;

  testplayer = pt_player_new ();
  g_assert_true (PT_IS_PLAYER (testplayer));
  g_object_set (testplayer,
                "pause", 0,
                "back", 10000,
                "forward", 10000,
                "repeat-all", FALSE,
                "repeat-selection", FALSE,
                NULL);
  g_object_get (testplayer,
                "speed", &speed,
                "volume", &volume,
                "timestamp-precision", &precision,
                "timestamp-fixed", &t_fixed,
                "timestamp-delimiter", &t_delimiter,
                "timestamp-fraction-sep", &t_separator,
                "pause", &pause,
                "back", &back,
                "forward", &forward,
                "repeat-all", &repeat_all,
                "repeat-selection", &repeat_selection,
                NULL);
  g_assert_cmpfloat (speed, ==, 1.0);
  g_assert_cmpfloat (volume, ==, 1.0);
  g_assert_false (t_fixed);
  g_assert_false (repeat_all);
  g_assert_false (repeat_selection);
  g_assert_cmpint (precision, ==, PT_PRECISION_SECOND_10TH);
  g_assert_cmpint (pause, ==, 0);
  g_assert_cmpint (back, ==, 10000);
  g_assert_cmpint (forward, ==, 10000);
  g_assert_cmpstr (t_delimiter, ==, "#");
  g_assert_cmpstr (t_separator, ==, ".");

  g_assert_cmpint (pt_player_get_pause (testplayer), ==, pause);
  g_assert_cmpint (pt_player_get_back (testplayer), ==, back);
  g_assert_cmpint (pt_player_get_forward (testplayer), ==, forward);
}

typedef struct
{
  GQuark     domain;
  int        code;
  GMainLoop *loop;
} ErrorCBData;

static void
error_cb (PtPlayer *player,
          GError   *error,
          gpointer  user_data)
{
  ErrorCBData *data = user_data;
  g_assert_error (error, data->domain, data->code);
  g_main_loop_quit (data->loop);
}

static void
player_open_fail (void)
{
  g_autoptr (PtPlayer) player = NULL;
  ErrorCBData data;
  gboolean    success;

  player = pt_player_new ();

  /* Code emits a message at log level "critical" which makes tests fail.
   * Therefore using g_test_subprocess() which captures stderr. */
  if (g_test_subprocess ())
    {
      g_autofree char *path = NULL;
      g_autofree char *uri = NULL;
      g_autoptr (GMainLoop) loop = NULL;
      g_autoptr (GFile) file = NULL;

      /* Don't abort on the expected critical messages */
      g_log_set_always_fatal (G_LOG_FATAL_MASK);

      /* Fails to open "foo" */
      loop = g_main_loop_new (g_main_context_default (), FALSE);
      data.loop = loop;
      data.domain = GST_RESOURCE_ERROR;
      data.code = GST_RESOURCE_ERROR_NOT_FOUND;
      g_signal_connect (player, "error", G_CALLBACK (error_cb), &data);
      success = pt_player_open_uri (player, "foo");
      g_main_loop_run (data.loop);
      g_assert_false (success);

      /* Fails to open a valid path, not existing file.
       * Error domain and code unchanged. */
      path = g_test_build_filename (G_TEST_DIST, "data", "foo", NULL);
      file = g_file_new_for_path (path);
      uri = g_file_get_uri (file);
      success = pt_player_open_uri (player, uri);
      g_main_loop_run (data.loop);
      g_assert_false (success);

      g_clear_object (&file);
      g_clear_pointer (&path, g_free);
      g_clear_pointer (&uri, g_free);

      /* Fails to open an existing file of wrong type */
      data.domain = GST_STREAM_ERROR;
      data.code = GST_STREAM_ERROR_WRONG_TYPE;
      path = g_test_build_filename (G_TEST_DIST, "data", "README", NULL);
      file = g_file_new_for_path (path);
      uri = g_file_get_uri (file);
      success = pt_player_open_uri (player, uri);
      g_main_loop_run (data.loop);
      g_assert_false (success);
      return;
    }

  g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
  g_test_trap_assert_passed ();
  g_test_trap_assert_stderr ("*CRITICAL*");
}

static void
player_error_state (void)
{
  /* An error while a file is open must stop the player */

  if (g_test_subprocess ())
    {
      g_autoptr (PtPlayer) player = NULL;
      g_autoptr (GMainLoop) loop = NULL;
      g_autofree char *path = NULL;
      g_autofree char *uri = NULL;
      ErrorCBData      data;

      /* Don't abort on the expected critical messages */
      g_log_set_always_fatal (G_LOG_FATAL_MASK);

      player = pt_player_new ();
      path = g_test_build_filename (G_TEST_DIST, "data", "tick-10sec.ogg", NULL);
      uri = g_filename_to_uri (path, NULL, NULL);
      g_assert_true (pt_player_open_uri (player, uri));
      while (pt_player_get_state (player) != PT_STATE_PAUSED)
        g_main_context_iteration (NULL, TRUE);

      loop = g_main_loop_new (g_main_context_default (), FALSE);
      data.loop = loop;
      data.domain = GST_RESOURCE_ERROR;
      data.code = GST_RESOURCE_ERROR_NOT_FOUND;
      g_signal_connect (player, "error", G_CALLBACK (error_cb), &data);
      g_assert_false (pt_player_open_uri (player, "foo"));
      g_main_loop_run (loop);

      g_assert_cmpint (pt_player_get_state (player), ==, PT_STATE_STOPPED);
      return;
    }

  g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
  g_test_trap_assert_passed ();
}

static void
player_open_ogg (PtPlayerFixture *fixture,
                 gconstpointer    user_data)
{
  /* open test file, get and check uri and filename */

  g_autofree char *getchar = NULL;

  getchar = pt_player_get_uri (fixture->testplayer);
  g_assert_cmpstr (getchar, ==, fixture->testuri);
  g_clear_pointer (&getchar, g_free);

  getchar = pt_player_get_filename (fixture->testplayer);
  g_assert_cmpstr (getchar, ==, "tick-10sec.ogg");
}

static void
player_close (PtPlayerFixture *fixture,
              gconstpointer    user_data)
{
  /* close the file, check that it stays closed and open it again */

  g_autofree char *uri = NULL;
  g_autofree char *filename = NULL;
  gboolean         success;

  pt_player_set_selection (fixture->testplayer, 1000, 2000);
  pt_player_close (fixture->testplayer);

  uri = pt_player_get_uri (fixture->testplayer);
  g_assert_null (uri);
  filename = pt_player_get_filename (fixture->testplayer);
  g_assert_null (filename);
  g_assert_cmpint (pt_player_get_state (fixture->testplayer), ==, PT_STATE_STOPPED);
  g_assert_cmpint (pt_player_get_position (fixture->testplayer), ==, -1);
  g_assert_false (pt_player_has_selection (fixture->testplayer));

  /* These must not open the previous file again */
  pt_player_play (fixture->testplayer);
  g_assert_cmpint (pt_player_get_position (fixture->testplayer), ==, -1);
  pt_player_pause (fixture->testplayer);
  g_assert_cmpint (pt_player_get_position (fixture->testplayer), ==, -1);

  /* Closing twice is allowed */
  pt_player_close (fixture->testplayer);

  success = pt_player_open_uri (fixture->testplayer, fixture->testuri);
  g_assert_true (success);
  uri = pt_player_get_uri (fixture->testplayer);
  g_assert_cmpstr (uri, ==, fixture->testuri);
}

static void
player_selections (PtPlayerFixture *fixture,
                   gconstpointer    user_data)
{
  /* set, get and clear a selection */

  gboolean selection;

  selection = pt_player_has_selection (fixture->testplayer);
  g_assert_false (selection);
  g_assert_cmpint (pt_player_get_selection_start (fixture->testplayer), ==, 0);

  pt_player_set_selection (fixture->testplayer, 1000, 2000);
  selection = pt_player_has_selection (fixture->testplayer);
  g_assert_true (selection);
  g_assert_cmpint (pt_player_get_selection_start (fixture->testplayer), ==, 1000);

  pt_player_clear_selection (fixture->testplayer);
  selection = pt_player_has_selection (fixture->testplayer);
  g_assert_false (selection);
  g_assert_cmpint (pt_player_get_selection_start (fixture->testplayer), ==, 0);
}

typedef struct
{
  GMainLoop *loop;
} LoopData;

static void
seek_done_cb (PtPlayer *player,
              gpointer  user_data)
{
  LoopData *data = user_data;
  g_main_loop_quit (data->loop);
}

static void
player_timestamps (PtPlayerFixture *fixture,
                   gconstpointer    user_data)
{
  g_autofree char *timestamp = NULL;
  g_autoptr (GMainLoop) loop = NULL;
  int      time;
  LoopData data;

  loop = g_main_loop_new (g_main_context_default (), FALSE);
  data.loop = loop;
  g_signal_connect (fixture->testplayer, "seek-done", G_CALLBACK (seek_done_cb), &data);

  /* test for delimiters */
  g_object_set (fixture->testplayer, "timestamp-delimiter", "#", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-delimiter", "(", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "(0:00.0)");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-delimiter", "[", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "[0:00.0]");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-delimiter", "None", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "0:00.0");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-delimiter", "something-else", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-delimiter", NULL, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);

  /* test for fraction separator */
  g_object_set (fixture->testplayer, "timestamp-fraction-sep", ".", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-fraction-sep", "-", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00-0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-fraction-sep", "something-else", NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-fraction-sep", NULL, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);

  /* Test all code paths of pt_player_export_timestamp */
  g_object_set (fixture->testplayer, "timestamp-fixed", TRUE, "timestamp-fraction-sep", ".", NULL);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#00:00:00#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND_10TH, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#00:00:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND_100TH, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#00:00:00.00#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-fixed", FALSE, NULL);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00#");
  g_clear_pointer (&timestamp, g_free);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 3600000);
  g_assert_cmpstr (timestamp, ==, "#0:00:00#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND_10TH, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.0#");
  g_clear_pointer (&timestamp, g_free);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 3600000);
  g_assert_cmpstr (timestamp, ==, "#0:00:00.0#");
  g_clear_pointer (&timestamp, g_free);
  g_object_set (fixture->testplayer, "timestamp-precision", PT_PRECISION_SECOND_100TH, NULL);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 1);
  g_assert_cmpstr (timestamp, ==, "#0:00.00#");
  g_clear_pointer (&timestamp, g_free);
  timestamp = pt_player_export_timestamp (fixture->testplayer, 0, 3600000);
  g_assert_cmpstr (timestamp, ==, "#0:00:00.00#");

  /* valid timestamps */
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#0:01.2#", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "0:01.2", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "(0:01.2)", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "[0:01.2]", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#0:01.21#", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#0:01#", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#00:00:01.2#", FALSE));

  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#0:01-2#", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "0:01-2", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "(0:01-2)", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "[0:01-2]", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#0:01-21#", FALSE));
  g_assert_true (pt_player_string_is_timestamp (fixture->testplayer, "#00:00:01-2#", FALSE));

  /* single/wrong delimiters */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:01.2", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "0:01.2#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "(0:01.2", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "[0:01.2)", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "@0:01.2", FALSE));

  /* too many digits */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:001.2#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:01.200#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#000:01.2#", FALSE));
  /* sec >= 60, min >= 60 */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:60.2#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:71.2#", FALSE));
  /* not enough digits */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#:01.2#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:1.2#", FALSE));
  /* wrong delimiters */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "(0.01.2)", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0.01.2#", FALSE));
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#0:01:2#", FALSE));
  /* too big, not valid in the test file */
  g_assert_false (pt_player_string_is_timestamp (fixture->testplayer, "#01:00.0#", TRUE));

  pt_player_jump_to_position (fixture->testplayer, 1000);
  g_main_loop_run (data.loop);

  time = pt_player_get_timestamp (fixture->testplayer);
  g_assert_cmpint (time, ==, 1000);

  pt_player_jump_to_position (fixture->testplayer, 0);
  g_main_loop_run (data.loop);

  time = pt_player_get_timestamp (fixture->testplayer);
  g_assert_cmpint (time, ==, 0);
}

static void
notify_speed_cb (PtPlayer   *player,
                 GParamSpec *pspec,
                 gpointer    user_data)
{
  LoopData *data = user_data;
  double    speed;

  g_object_get (player, "speed", &speed, NULL);
  g_assert_cmpfloat (speed, ==, 0.5);

  g_main_loop_quit (data->loop);
}

static gboolean
change_speed (gpointer user_data)
{
  PtPlayer *player = PT_PLAYER (user_data);
  pt_player_set_speed (player, 0.5);
  return G_SOURCE_REMOVE;
}
static void
player_speed (PtPlayerFixture *fixture,
              gconstpointer    user_data)
{
  /* set speed properties */

  g_autoptr (GMainLoop) loop = NULL;
  LoopData data;
  double   speed;

  pt_player_set_speed (fixture->testplayer, 0.7);
  g_object_get (fixture->testplayer, "speed", &speed, NULL);
  g_assert_cmpfloat (speed, ==, 0.7);

  /* check notify */
  loop = g_main_loop_new (g_main_context_default (), FALSE);
  data.loop = loop;
  g_signal_connect (fixture->testplayer, "notify::speed", G_CALLBACK (notify_speed_cb), &data);
  g_timeout_add (10, (GSourceFunc) change_speed, fixture->testplayer);
  g_main_loop_run (data.loop);
}

/*static void
notify_volume_cb (PtPlayer *player,
                  GParamSpec *pspec,
                  gpointer user_data)
{
  LoopData *data = user_data;
  double volume;

  g_object_get (player, "volume", &volume, NULL);
  g_assert_cmpfloat_with_epsilon (volume, 0.5, 0.01);

  g_main_loop_quit (data->loop);
}

static gboolean
change_volume (gpointer user_data)
{
  PtPlayer *player = PT_PLAYER (user_data);
  pt_player_set_volume (player, 0.5);
  return G_SOURCE_REMOVE;
}*/

#if 0
static void
player_volume (PtPlayerFixture *fixture,
               gconstpointer user_data)
{
  /* set volume properties */

  //LoopData data;
  double volume;

  pt_player_set_volume (fixture->testplayer, 0.7);

  g_object_get (fixture->testplayer, "volume", &volume, NULL);

  /* some audiosinks (pulsesink, directsoundsink) need a tolerance */
  g_assert_cmpfloat_with_epsilon (volume, 0.7, 0.01);

  /* mute doesn't change the volume */
  pt_player_set_mute (fixture->testplayer, TRUE);
  g_object_get (fixture->testplayer, "volume", &volume, NULL);
  g_assert_cmpfloat_with_epsilon (volume, 0.7, 0.01);
  g_assert_true (pt_player_get_mute (fixture->testplayer));

  pt_player_set_mute (fixture->testplayer, FALSE);
  g_object_get (fixture->testplayer, "volume", &volume, NULL);
  g_assert_cmpfloat_with_epsilon (volume, 0.7, 0.01);
  g_assert_false (pt_player_get_mute (fixture->testplayer));

  /* check notify - this does not work reliably */
  /*data.loop = g_main_loop_new (g_main_context_default (), FALSE);
  g_signal_connect (fixture->testplayer, "notify::volume", G_CALLBACK (notify_volume_cb), &data);
  g_timeout_add (10, (GSourceFunc) change_volume, fixture->testplayer);
  g_main_loop_run (data.loop);

  g_main_loop_unref (data.loop);*/
}
#endif

static void
player_timestrings (PtPlayerFixture *fixture,
                    gconstpointer    user_data)
{
  g_autofree char *timestring = NULL;
  g_autoptr (GMainLoop) loop = NULL;
  LoopData data;

  loop = g_main_loop_new (g_main_context_default (), FALSE);
  data.loop = loop;
  g_signal_connect (fixture->testplayer, "seek-done", G_CALLBACK (seek_done_cb), &data);

  /* check time strings at current position */
  pt_player_jump_to_position (fixture->testplayer, 1000);
  g_main_loop_run (data.loop);

  timestring = pt_player_get_current_time_string (fixture->testplayer, PT_PRECISION_SECOND);
  g_assert_cmpstr (timestring, ==, "0:01");
  g_clear_pointer (&timestring, g_free);

  timestring = pt_player_get_current_time_string (fixture->testplayer, PT_PRECISION_SECOND_10TH);
  g_assert_cmpstr (timestring, ==, "0:01.0");
  g_clear_pointer (&timestring, g_free);

  timestring = pt_player_get_current_time_string (fixture->testplayer, PT_PRECISION_SECOND_100TH);
  g_assert_cmpstr (timestring, ==, "0:01.00");
  g_clear_pointer (&timestring, g_free);

  /* check duration time strings for given test file */
  timestring = pt_player_get_duration_time_string (fixture->testplayer, PT_PRECISION_SECOND);
  g_assert_cmpstr (timestring, ==, "0:09");
  g_clear_pointer (&timestring, g_free);

  timestring = pt_player_get_duration_time_string (fixture->testplayer, PT_PRECISION_SECOND_10TH);
  g_assert_cmpstr (timestring, ==, "0:09.9");
  g_clear_pointer (&timestring, g_free);

  timestring = pt_player_get_duration_time_string (fixture->testplayer, PT_PRECISION_SECOND_100TH);
  g_assert_cmpstr (timestring, ==, "0:09.98");
}

#if 0
static void
player_config_loadable (void)
{
  g_autofree char *testpath = NULL;
  g_autoptr (PtPlayer) testplayer = NULL;
  g_autoptr (PtConfig) good = NULL;
  g_autoptr (PtConfig) bad = NULL;
  g_autoptr (GFile) testfile = NULL;
  gboolean  success;

  /* Create player */
  testplayer = pt_player_new ();
  g_assert_true (PT_IS_PLAYER (testplayer));
  pt_mock_plugin_register ();

  /* Create config with existing plugin */
  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-mock-plugin.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  good = pt_config_new (testfile);
  g_assert_true (pt_config_is_valid (good));
  g_clear_object (&testfile);
  g_clear_pointer (&testpath, g_free);

  /* Create config with missing plugin*/
  testpath = g_test_build_filename (G_TEST_DIST, "data", "config-test.asr", NULL);
  testfile = g_file_new_for_path (testpath);
  bad = pt_config_new (testfile);
  g_assert_true (pt_config_is_valid (bad));

  success = pt_player_config_is_loadable (testplayer, good);
  g_assert_true (success);

  success = pt_player_config_is_loadable (testplayer, bad);
  g_assert_false (success);
}
#endif

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/player/new", player_new);
  g_test_add_func ("/player/open-fail", player_open_fail);
  g_test_add_func ("/player/error-state", player_error_state);
  g_test_add ("/player/open-ogg", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_open_ogg,
              pt_player_fixture_tear_down);
  g_test_add ("/player/close", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_close,
              pt_player_fixture_tear_down);
  g_test_add ("/player/selections", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_selections,
              pt_player_fixture_tear_down);
  g_test_add ("/player/timestamps", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_timestamps,
              pt_player_fixture_tear_down);
  g_test_add ("/player/speed", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_speed,
              pt_player_fixture_tear_down);
  /* TODO doesn't work reliably, race condition? */
  // g_test_add ("/player/volume", PtPlayerFixture, NULL,
  //             pt_player_fixture_set_up, player_volume,
  //             pt_player_fixture_tear_down);
  g_test_add ("/player/timestrings", PtPlayerFixture, NULL,
              pt_player_fixture_set_up, player_timestrings,
              pt_player_fixture_tear_down);
  /* TODO implement this somewhere else */
  // g_test_add_func ("/player/config-loadable", player_config_loadable);

  return g_test_run ();
}
