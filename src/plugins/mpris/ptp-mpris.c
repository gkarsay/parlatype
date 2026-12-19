/* Copyright (C) 2010  Jonathan Matthew  <jonathan@d14n.org>
 * Copyright 2021 Gabor Karsay <gabor.karsay@gmx.at>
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
 *
 * pt-mpris.c is taken from rhythmbox/plugins/mpris/rb-mpris-plugin.c
 * and slightly adapted for Parlatype.
 */

#include "config.h"

#include "ptp-mpris.h"

#include "mpris-spec.h"
#include "pt-window-addin.h"
#include "pt-window.h"

#include <parlatype.h>

#define ENTRY_OBJECT_PATH_PREFIX "/org/mpris/MediaPlayer2/Track/"

struct _PtpMpris
{
  GObject parent_instance;

  PtWindow *window;
  PtPlayer *player;

  GDBusConnection *connection;
  GDBusNodeInfo   *node_info;
  unsigned int     name_own_id;
  unsigned int     root_id;
  unsigned int     player_id;

  GHashTable  *player_property_changes;
  unsigned int property_emit_id;
  GMutex       lock;
};

static void pt_window_addin_iface_init (PtWindowAddinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PtpMpris, ptp_mpris, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_WINDOW_ADDIN, pt_window_addin_iface_init))

static void
emit_property_changes (PtpMpris *self, GHashTable *changes, const char *interface)
{
  GError          *error = NULL;
  GVariantBuilder *properties;
  GVariantBuilder *invalidated;
  GVariant        *parameters;
  gpointer         propname, propvalue;
  GHashTableIter   iter;

  /* build property changes */
  properties = g_variant_builder_new (G_VARIANT_TYPE ("a{sv}"));
  invalidated = g_variant_builder_new (G_VARIANT_TYPE ("as"));
  g_hash_table_iter_init (&iter, changes);
  while (g_hash_table_iter_next (&iter, &propname, &propvalue))
    {
      if (propvalue != NULL)
        {
          g_variant_builder_add (properties,
                                 "{sv}",
                                 propname,
                                 propvalue);
        }
      else
        {
          g_variant_builder_add (invalidated, "s", propname);
        }
    }

  parameters = g_variant_new ("(sa{sv}as)",
                              interface,
                              properties,
                              invalidated);
  g_variant_builder_unref (properties);
  g_variant_builder_unref (invalidated);
  g_dbus_connection_emit_signal (self->connection,
                                 NULL,
                                 MPRIS_OBJECT_NAME,
                                 "org.freedesktop.DBus.Properties",
                                 "PropertiesChanged",
                                 parameters,
                                 &error);
  if (error != NULL)
    {
      g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                        "MESSAGE", "Unable to send MPRIS property changes for %s: %s",
                        interface, error->message);
      g_clear_error (&error);
    }
}

static gboolean
emit_properties_idle (PtpMpris *self)
{
  /* Protect hash table from concurrent access. */
  g_mutex_lock (&self->lock);
  if (self->player_property_changes != NULL)
    {
      emit_property_changes (self, self->player_property_changes, MPRIS_PLAYER_INTERFACE);
      g_hash_table_destroy (self->player_property_changes);
      self->player_property_changes = NULL;
    }
  g_mutex_unlock (&self->lock);

  self->property_emit_id = 0;
  return FALSE;
}

static void
add_player_property_change (PtpMpris   *self,
                            const char *property,
                            GVariant   *value)
{
  /* Protect hash table from concurrent access. */
  g_mutex_lock (&self->lock);
  if (self->player_property_changes == NULL)
    {
      self->player_property_changes = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_variant_unref);
    }
  g_hash_table_insert (self->player_property_changes, g_strdup (property), g_variant_ref_sink (value));
  g_mutex_unlock (&self->lock);

  if (self->property_emit_id == 0)
    {
      self->property_emit_id = g_idle_add ((GSourceFunc) emit_properties_idle, self);
    }
}

static void
handle_root_method_call (GDBusConnection       *connection,
                         const char            *sender,
                         const char            *object_path,
                         const char            *interface_name,
                         const char            *method_name,
                         GVariant              *parameters,
                         GDBusMethodInvocation *invocation,
                         PtpMpris              *self)
{
  if (g_strcmp0 (object_path, MPRIS_OBJECT_NAME) != 0 ||
      g_strcmp0 (interface_name, MPRIS_ROOT_INTERFACE) != 0)
    {
      g_dbus_method_invocation_return_error (invocation,
                                             G_DBUS_ERROR,
                                             G_DBUS_ERROR_NOT_SUPPORTED,
                                             "Method %s.%s not supported",
                                             interface_name,
                                             method_name);
      return;
    }

  if (g_strcmp0 (method_name, "Raise") == 0)
    {
      gtk_window_present (GTK_WINDOW (self->window));
      g_dbus_method_invocation_return_value (invocation, NULL);
    }
  else if (g_strcmp0 (method_name, "Quit") == 0)
    {
      gtk_window_destroy (GTK_WINDOW (self->window));
      g_dbus_method_invocation_return_value (invocation, NULL);
    }
  else
    {
      g_dbus_method_invocation_return_error (invocation,
                                             G_DBUS_ERROR,
                                             G_DBUS_ERROR_NOT_SUPPORTED,
                                             "Method %s.%s not supported",
                                             interface_name,
                                             method_name);
    }
}

static GVariant *
get_root_property (GDBusConnection *connection,
                   const char      *sender,
                   const char      *object_path,
                   const char      *interface_name,
                   const char      *property_name,
                   GError         **error,
                   PtpMpris        *self)
{
  if (g_strcmp0 (object_path, MPRIS_OBJECT_NAME) != 0 ||
      g_strcmp0 (interface_name, MPRIS_ROOT_INTERFACE) != 0)
    {
      g_set_error (error,
                   G_DBUS_ERROR,
                   G_DBUS_ERROR_NOT_SUPPORTED,
                   "Property %s.%s not supported",
                   interface_name,
                   property_name);
      return NULL;
    }

  if (g_strcmp0 (property_name, "CanQuit") == 0)
    {
      return g_variant_new_boolean (TRUE);
    }
  else if (g_strcmp0 (property_name, "CanRaise") == 0)
    {
      return g_variant_new_boolean (TRUE);
    }
  else if (g_strcmp0 (property_name, "HasTrackList") == 0)
    {
      return g_variant_new_boolean (FALSE);
    }
  else if (g_strcmp0 (property_name, "Identity") == 0)
    {
      return g_variant_new_string ("Parlatype");
    }
  else if (g_strcmp0 (property_name, "DesktopEntry") == 0)
    {
      return g_variant_new_string (APP_ID);
    }
  else if (g_strcmp0 (property_name, "SupportedUriSchemes") == 0)
    {
      /* only file allowed currently, but not planning to support this later seriously */
      const char *fake_supported_schemes[] = {
        "file", NULL
      };
      return g_variant_new_strv (fake_supported_schemes, -1);
    }
  else if (g_strcmp0 (property_name, "SupportedMimeTypes") == 0)
    {
      /* nor this */
      const char *fake_supported_mimetypes[] = {
        "application/ogg", "audio/x-vorbis+ogg", "audio/x-flac", "audio/mpeg", NULL
      };
      return g_variant_new_strv (fake_supported_mimetypes, -1);
    }

  g_set_error (error,
               G_DBUS_ERROR,
               G_DBUS_ERROR_NOT_SUPPORTED,
               "Property %s.%s not supported",
               interface_name,
               property_name);
  return NULL;
}

static const GDBusInterfaceVTable root_vtable = {
  (GDBusInterfaceMethodCallFunc) handle_root_method_call,
  (GDBusInterfaceGetPropertyFunc) get_root_property,
  NULL
};

static void
handle_result (GDBusMethodInvocation *invocation, gboolean ret, GError *error)
{
  if (ret)
    {
      g_dbus_method_invocation_return_value (invocation, NULL);
    }
  else
    {
      if (error != NULL)
        {
          g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                            "MESSAGE", "returning error: %s", error->message);
          g_dbus_method_invocation_return_gerror (invocation, error);
          g_error_free (error);
        }
      else
        {
          g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                            "MESSAGE", "returning unknown error");
          g_dbus_method_invocation_return_error_literal (invocation,
                                                         G_DBUS_ERROR,
                                                         G_DBUS_ERROR_FAILED,
                                                         "Unknown error");
        }
    }
}

static void
build_track_metadata (PtpMpris        *self,
                      GVariantBuilder *builder,
                      PtPlayer        *player)
{
  char        *uri;
  PtMediaInfo *info;
  char        *str;
  GStrv        strv;

  uri = pt_player_get_uri (player);

  if (!uri)
    {
      g_variant_builder_add (builder, "{sv}", "mpris:trackid",
                             g_variant_new ("o", "/org/mpris/MediaPlayer2/TrackList/NoTrack"));
      return;
    }

  info = pt_player_get_media_info (player);

  str = pt_media_info_get_album (info);
  if (str)
    g_variant_builder_add (builder, "{sv}", "xesam:album",
                           g_variant_new_string (str));

  strv = pt_media_info_get_artist (info);
  if (strv)
    g_variant_builder_add (builder, "{sv}", "xesam:artist",
                           g_variant_new_strv ((void *) strv, -1));

  str = pt_media_info_get_title (info);
  if (str)
    g_variant_builder_add (builder, "{sv}", "xesam:title",
                           g_variant_new_string (str));

  g_variant_builder_add (builder, "{sv}", "mpris:trackid",
                         g_variant_new ("o", "/org/mpris/MediaPlayer2/Track/1"));
  g_variant_builder_add (builder, "{sv}", "xesam:url",
                         g_variant_new ("s", uri));
  g_variant_builder_add (builder, "{sv}", "mpris:length",
                         g_variant_new_int64 (pt_player_get_duration (player) / 1000));
  g_free (uri);
}

static void
handle_player_method_call (GDBusConnection       *connection,
                           const char            *sender,
                           const char            *object_path,
                           const char            *interface_name,
                           const char            *method_name,
                           GVariant              *parameters,
                           GDBusMethodInvocation *invocation,
                           PtpMpris              *self)

{
  GError  *error = NULL;
  gboolean ret;

  if (g_strcmp0 (object_path, MPRIS_OBJECT_NAME) != 0 ||
      g_strcmp0 (interface_name, MPRIS_PLAYER_INTERFACE) != 0)
    {
      g_dbus_method_invocation_return_error (invocation,
                                             G_DBUS_ERROR,
                                             G_DBUS_ERROR_NOT_SUPPORTED,
                                             "Method %s.%s not supported",
                                             interface_name,
                                             method_name);
      return;
    }

  if (g_strcmp0 (method_name, "Next") == 0)
    {
      /* CanGoNext is always false */
      handle_result (invocation, TRUE, error);
    }
  else if (g_strcmp0 (method_name, "Previous") == 0)
    {
      /* CanGoPrevious is always false */
      handle_result (invocation, TRUE, error);
    }
  else if (g_strcmp0 (method_name, "Pause") == 0)
    {
      pt_player_pause (self->player);
      handle_result (invocation, TRUE, error);
    }
  else if (g_strcmp0 (method_name, "PlayPause") == 0)
    {
      pt_player_play_pause (self->player);
      handle_result (invocation, TRUE, error);
    }
  else if (g_strcmp0 (method_name, "Stop") == 0)
    {
      pt_player_pause (self->player);
      pt_player_jump_to_position (self->player, 0);
      handle_result (invocation, TRUE, NULL);
    }
  else if (g_strcmp0 (method_name, "Play") == 0)
    {
      pt_player_play (self->player);
      handle_result (invocation, TRUE, error);
    }
  else if (g_strcmp0 (method_name, "Seek") == 0)
    {
      gint64 offset;
      g_variant_get (parameters, "(x)", &offset);
      pt_player_jump_relative (self->player, offset / 1000);
      g_dbus_method_invocation_return_value (invocation, NULL);
    }
  else if (g_strcmp0 (method_name, "SetPosition") == 0)
    {
      gint64      position;
      const char *trackid;

      g_variant_get (parameters, "(&ox)", &trackid, &position);

      if (g_str_has_prefix (trackid, ENTRY_OBJECT_PATH_PREFIX) == FALSE)
        {
          /* this can't possibly be the current playing track, so ignore it */
          g_dbus_method_invocation_return_value (invocation, NULL);
          return;
        }

      trackid += strlen (ENTRY_OBJECT_PATH_PREFIX);

      if (g_strcmp0 (trackid, "1") != 0)
        {
          /* client got the wrong entry, ignore it */
          g_dbus_method_invocation_return_value (invocation, NULL);
          return;
        }

      pt_player_jump_to_position (self->player, position / 1000);
      handle_result (invocation, TRUE, NULL);
    }
  else if (g_strcmp0 (method_name, "OpenUri") == 0)
    {
      char *uri;

      g_variant_get (parameters, "(&s)", &uri);
      ret = pt_player_open_uri (self->player, uri);
      handle_result (invocation, ret, NULL);
    }
  else
    {
      g_dbus_method_invocation_return_error (invocation,
                                             G_DBUS_ERROR,
                                             G_DBUS_ERROR_NOT_SUPPORTED,
                                             "Method %s.%s not supported",
                                             interface_name,
                                             method_name);
    }
}

static GVariant *
get_playback_status (PtpMpris *self)
{
  PtStateType state;

  g_object_get (self->player, "state", &state, NULL);

  switch (state)
    {
    case (PT_STATE_PLAYING):
      return g_variant_new_string ("Playing");
    case (PT_STATE_PAUSED):
      return g_variant_new_string ("Paused");
    case (PT_STATE_STOPPED):
      return g_variant_new_string ("Stopped");
    default:
      return NULL;
    }
}

static GVariant *
get_player_property (GDBusConnection *connection,
                     const char      *sender,
                     const char      *object_path,
                     const char      *interface_name,
                     const char      *property_name,
                     GError         **error,
                     PtpMpris        *self)
{
  PtStateType state;

  if (g_strcmp0 (object_path, MPRIS_OBJECT_NAME) != 0 ||
      g_strcmp0 (interface_name, MPRIS_PLAYER_INTERFACE) != 0)
    {
      g_set_error (error,
                   G_DBUS_ERROR,
                   G_DBUS_ERROR_NOT_SUPPORTED,
                   "Property %s.%s not supported",
                   interface_name,
                   property_name);
      return NULL;
    }

  if (g_strcmp0 (property_name, "PlaybackStatus") == 0)
    {
      return get_playback_status (self);
    }
  else if (g_strcmp0 (property_name, "Rate") == 0)
    {
      return g_variant_new_double (pt_player_get_speed (self->player));
    }
  else if (g_strcmp0 (property_name, "Metadata") == 0)
    {
      GVariantBuilder *builder;
      GVariant        *v;

      builder = g_variant_builder_new (G_VARIANT_TYPE ("a{sv}"));
      build_track_metadata (self, builder, self->player);
      v = g_variant_builder_end (builder);
      g_variant_builder_unref (builder);
      return v;
    }
  else if (g_strcmp0 (property_name, "Volume") == 0)
    {
      return g_variant_new_double (pt_player_get_volume (self->player));
    }
  else if (g_strcmp0 (property_name, "Position") == 0)
    {
      gint64 t;
      t = pt_player_get_position (self->player);
      if (t != -1)
        {
          return g_variant_new_int64 ((gint64) t * 1000);
        }
      else
        {
          g_set_error (error,
                       G_DBUS_ERROR,
                       G_DBUS_ERROR_NOT_SUPPORTED,
                       "Property %s.%s not supported",
                       interface_name,
                       property_name);
          return NULL;
        }
    }
  else if (g_strcmp0 (property_name, "MinimumRate") == 0)
    {
      return g_variant_new_double (0.5);
    }
  else if (g_strcmp0 (property_name, "MaximumRate") == 0)
    {
      return g_variant_new_double (2.0);
    }
  else if (g_strcmp0 (property_name, "CanGoNext") == 0)
    {
      return g_variant_new_boolean (FALSE);
    }
  else if (g_strcmp0 (property_name, "CanGoPrevious") == 0)
    {
      return g_variant_new_boolean (FALSE);
    }
  else if (g_strcmp0 (property_name, "CanPlay") == 0)
    {
      g_object_get (self->player, "state", &state, NULL);
      if (state == PT_STATE_STOPPED)
        return g_variant_new_boolean (FALSE);
      else
        return g_variant_new_boolean (TRUE);
    }
  else if (g_strcmp0 (property_name, "CanPause") == 0)
    {
      g_object_get (self->player, "state", &state, NULL);
      if (state == PT_STATE_STOPPED)
        return g_variant_new_boolean (FALSE);
      else
        return g_variant_new_boolean (TRUE);
    }
  else if (g_strcmp0 (property_name, "CanSeek") == 0)
    {
      g_object_get (self->player, "state", &state, NULL);
      if (state == PT_STATE_STOPPED)
        return g_variant_new_boolean (FALSE);
      else
        return g_variant_new_boolean (TRUE);
    }
  else if (g_strcmp0 (property_name, "CanControl") == 0)
    {
      return g_variant_new_boolean (TRUE);
    }

  g_set_error (error,
               G_DBUS_ERROR,
               G_DBUS_ERROR_NOT_SUPPORTED,
               "Property %s.%s not supported",
               interface_name,
               property_name);
  return NULL;
}

static gboolean
set_player_property (GDBusConnection *connection,
                     const char      *sender,
                     const char      *object_path,
                     const char      *interface_name,
                     const char      *property_name,
                     GVariant        *value,
                     GError         **error,
                     PtpMpris        *self)
{
  if (g_strcmp0 (object_path, MPRIS_OBJECT_NAME) != 0 ||
      g_strcmp0 (interface_name, MPRIS_PLAYER_INTERFACE) != 0)
    {
      g_set_error (error,
                   G_DBUS_ERROR,
                   G_DBUS_ERROR_NOT_SUPPORTED,
                   "%s:%s not supported",
                   object_path,
                   interface_name);
      return FALSE;
    }

  if (g_strcmp0 (property_name, "Rate") == 0)
    {
      pt_player_set_speed (self->player, g_variant_get_double (value));
      return TRUE;
    }
  else if (g_strcmp0 (property_name, "Volume") == 0)
    {
      pt_player_set_volume (self->player, g_variant_get_double (value));
      return TRUE;
    }

  g_set_error (error,
               G_DBUS_ERROR,
               G_DBUS_ERROR_NOT_SUPPORTED,
               "Property %s.%s not supported",
               interface_name,
               property_name);
  return FALSE;
}

static const GDBusInterfaceVTable player_vtable = {
  (GDBusInterfaceMethodCallFunc) handle_player_method_call,
  (GDBusInterfaceGetPropertyFunc) get_player_property,
  (GDBusInterfaceSetPropertyFunc) set_player_property,
};

static void
state_changed_cb (GObject *object, GParamSpec *pspec, PtpMpris *self)
{
  PtStateType state = pt_player_get_state (self->player);

  if (pt_player_get_mode (self->player) == PT_MODE_ASR)
    return;

  add_player_property_change (self, "PlaybackStatus",
                              get_playback_status (self));
  add_player_property_change (self, "CanPlay",
                              g_variant_new_boolean (state != PT_STATE_STOPPED));
  add_player_property_change (self, "CanPause",
                              g_variant_new_boolean (state != PT_STATE_STOPPED));
}

static void
speed_changed_cb (GObject *object, GParamSpec *pspec, PtpMpris *self)
{
  add_player_property_change (self, "Rate",
                              g_variant_new_double (pt_player_get_speed (self->player)));
}

static void
volume_changed_cb (GObject *object, GParamSpec *pspec, PtpMpris *self)
{
  add_player_property_change (self, "Volume",
                              g_variant_new_double (pt_player_get_volume (self->player)));
}

static void
metadata_property_change (PtpMpris *self)
{
  GVariantBuilder *builder;

  builder = g_variant_builder_new (G_VARIANT_TYPE ("a{sv}"));
  build_track_metadata (self, builder, self->player);
  add_player_property_change (self, "Metadata",
                              g_variant_builder_end (builder));
  g_variant_builder_unref (builder);
}

static void
uri_changed_cb (GObject *object, GParamSpec *pspec, PtpMpris *self)
{
  metadata_property_change (self);
}

static void
media_info_changed_cb (GObject *object, PtpMpris *self)
{
  metadata_property_change (self);
}

static void
name_acquired_cb (GDBusConnection *connection, const char *name, PtpMpris *self)
{
  g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                    "MESSAGE", "successfully acquired dbus name %s", name);
}

static void
name_lost_cb (GDBusConnection *connection, const char *name, PtpMpris *self)
{
  g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_DEBUG,
                    "MESSAGE", "lost dbus name %s", name);
}

static void
ptp_mpris_load (PtWindowAddin *addin,
                PtWindow      *window)
{
  PtpMpris           *self = PTP_MPRIS (addin);
  PtMediaInfo        *info;
  GDBusInterfaceInfo *ifaceinfo;
  GError             *error = NULL;

  self->window = window;
  self->player = pt_window_get_player (self->window);
  info = pt_player_get_media_info (self->player);

  self->connection = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
  if (error != NULL)
    {
      g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                        "MESSAGE", "Unable to connect to D-Bus session bus: %s", error->message);
      return;
    }

  /* parse introspection data */
  self->node_info = g_dbus_node_info_new_for_xml (mpris_introspection_xml, &error);
  if (error != NULL)
    {
      g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                        "MESSAGE", "Unable to read MPRIS interface specification: %s", error->message);
      return;
    }

  /* register root interface */
  ifaceinfo = g_dbus_node_info_lookup_interface (self->node_info, MPRIS_ROOT_INTERFACE);
  self->root_id = g_dbus_connection_register_object (self->connection,
                                                     MPRIS_OBJECT_NAME,
                                                     ifaceinfo,
                                                     &root_vtable,
                                                     self,
                                                     NULL,
                                                     &error);
  if (error != NULL)
    {
      g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                        "MESSAGE", "Unable to register MPRIS root interface: %s", error->message);
      g_error_free (error);
    }

  /* register player interface */
  ifaceinfo = g_dbus_node_info_lookup_interface (self->node_info, MPRIS_PLAYER_INTERFACE);
  self->player_id = g_dbus_connection_register_object (self->connection,
                                                       MPRIS_OBJECT_NAME,
                                                       ifaceinfo,
                                                       &player_vtable,
                                                       self,
                                                       NULL,
                                                       &error);
  if (error != NULL)
    {
      g_log_structured (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING,
                        "MESSAGE", "Unable to register MPRIS player interface: %s", error->message);
      g_error_free (error);
    }

  g_signal_connect_object (self->player,
                           "notify::volume",
                           G_CALLBACK (volume_changed_cb),
                           self, 0);

  g_signal_connect_object (self->player,
                           "notify::state",
                           G_CALLBACK (state_changed_cb),
                           self, 0);

  g_signal_connect_object (self->player,
                           "notify::speed",
                           G_CALLBACK (speed_changed_cb),
                           self, 0);

  g_signal_connect_object (self->player,
                           "notify::current-uri",
                           G_CALLBACK (uri_changed_cb),
                           self, 0);

  g_signal_connect_object (info,
                           "media-info-changed",
                           G_CALLBACK (media_info_changed_cb),
                           self, 0);

  self->name_own_id = g_bus_own_name (G_BUS_TYPE_SESSION,
                                      MPRIS_BUS_NAME_PREFIX "." APP_ID,
                                      G_BUS_NAME_OWNER_FLAGS_NONE,
                                      NULL,
                                      (GBusNameAcquiredCallback) name_acquired_cb,
                                      (GBusNameLostCallback) name_lost_cb,
                                      g_object_ref (self),
                                      g_object_unref);
}

static void
ptp_mpris_dispose (GObject *object)
{
  PtpMpris    *self = PTP_MPRIS (object);
  PtMediaInfo *info = pt_player_get_media_info (self->player);

  g_mutex_clear (&self->lock);
  g_clear_handle_id (&self->property_emit_id, g_source_remove);
  if (self->root_id != 0)
    {
      g_dbus_connection_unregister_object (self->connection, self->root_id);
      self->root_id = 0;
    }
  if (self->player_id != 0)
    {
      g_dbus_connection_unregister_object (self->connection, self->player_id);
      self->player_id = 0;
    }

  g_signal_handlers_disconnect_by_func (self->player,
                                        G_CALLBACK (volume_changed_cb),
                                        self);

  g_signal_handlers_disconnect_by_func (self->player,
                                        G_CALLBACK (state_changed_cb),
                                        self);

  g_signal_handlers_disconnect_by_func (self->player,
                                        G_CALLBACK (speed_changed_cb),
                                        self);

  g_signal_handlers_disconnect_by_func (self->player,
                                        G_CALLBACK (uri_changed_cb),
                                        self);

  g_signal_handlers_disconnect_by_func (self->player,
                                        G_CALLBACK (uri_changed_cb),
                                        self);

  g_signal_handlers_disconnect_by_func (info,
                                        G_CALLBACK (media_info_changed_cb),
                                        self);

  G_OBJECT_CLASS (ptp_mpris_parent_class)->dispose (object);
}

static void
pt_window_addin_iface_init (PtWindowAddinInterface *iface)
{
  iface->load = ptp_mpris_load;
  // iface->unload = ptp_mpris_unload;
}

static void
ptp_mpris_init (PtpMpris *self)
{
  g_mutex_init (&self->lock);
}

static void
ptp_mpris_class_init (PtpMprisClass *klass)
{
  G_OBJECT_CLASS (klass)->dispose = ptp_mpris_dispose;
}
