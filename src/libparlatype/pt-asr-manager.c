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

/**
 * PtAsrManager:
 *
 * Manages things.
 *
 * Still in development.
 *
 * Since: 5.0
 */

#define G_LOG_DOMAIN "pt-asr-manager"

#include "config.h"

#include "pt-asr-manager.h"

#include "pt-speech-recognizer.h"

#include <adwaita.h>
#include <gio/gio.h>
#include <libpeas.h>

struct _PtAsrManager
{
  GObject parent_instance;

  PtPlayer           *player;
  PtTextView         *text_view;
  PeasEngine         *engine;
  PeasPluginInfo     *plugin_info;
  PtSpeechRecognizer *plugin;
  gboolean            have_asr;
};

enum
{
  PROP_0,
  PROP_PLAYER,
  PROP_TEXT_VIEW,
  PROP_HAVE_ASR,
  PROP_PLUGIN_LOADED,
  N_PROPERTIES
};

static GParamSpec *obj_properties[N_PROPERTIES];

G_DEFINE_TYPE (PtAsrManager, pt_asr_manager, G_TYPE_OBJECT)

/**
 * pt_asr_manager_stop_transcribing:
 * @self: a `PtAsrManager`
 *
 * Stop transcribing.
 */
void
pt_asr_manager_stop_transcribing (PtAsrManager *self)
{
  g_return_if_fail (PT_IS_ASR_MANAGER (self));
  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (self->plugin));

  pt_player_stop_transcription (self->player);
  pt_player_set_mode (self->player, PT_MODE_PLAYBACK);
  pt_speech_recognizer_stop (PT_SPEECH_RECOGNIZER (self->plugin));
}

/**
 * pt_asr_manager_start_transcribing:
 * @self: a `PtAsrManager`
 *
 * Start transcribing.
 *
 * Returns: TRUE on success, FALSE if the player could not be switched to
 * #PT_MODE_ASR
 */
gboolean
pt_asr_manager_start_transcribing (PtAsrManager *self)
{
  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), FALSE);
  g_return_val_if_fail (PT_IS_SPEECH_RECOGNIZER (self->plugin), FALSE);

  if (!pt_player_set_mode (self->player, PT_MODE_ASR))
    return FALSE;

  pt_speech_recognizer_start (PT_SPEECH_RECOGNIZER (self->plugin));
  pt_player_transcribe (self->player);
  return TRUE;
}

/**
 * pt_asr_manager_unload_plugin:
 * @self: a `PtAsrManager`
 *
 * Unloads a currently loaded plugin.
 */
void
pt_asr_manager_unload_plugin (PtAsrManager *self)
{
  g_return_if_fail (PT_IS_ASR_MANAGER (self));
  g_return_if_fail (PT_IS_SPEECH_RECOGNIZER (self->plugin) || self->plugin == NULL);

  if (self->plugin == NULL || self->plugin_info == NULL)
    {
      return;
    }

  pt_speech_recognizer_unload (self->plugin);
  g_clear_object (&self->plugin);
  peas_engine_unload_plugin (self->engine, self->plugin_info);
  self->plugin_info = NULL;
}

/**
 * pt_asr_manager_load_plugin:
 * @self: a `PtAsrManager`
 * @config: a config to load
 * @options_group: a place for plugins to put options in
 * @error: error location
 *
 * Loads the plugin referenced by name in PtConfig. Then it creates the actual extension,
 * a PtSpeechRecognizer, applies all properties of PtConfig to the extension
 * and makes it ready for action.
 *
 * An existing PtSpeechRecognizer is always unloaded and destroyed before. This is because
 * even if the plugin is the same, properties like the model to use might be different.
 *
 * Steps of loading process:
 *
 * * peas_engine_load_plugin() instantiates plugin if not loaded yet
 * * peas_engine_create_extension() creates a PtSpeechRecognizer object
 * * PtConfig is applied to PtSpeechRecognizer
 * * PtSpeechRecognizer's load method is called
 *
 * Returns: true on success
 */
gboolean
pt_asr_manager_load_plugin (PtAsrManager        *self,
                            PtConfig            *config,
                            AdwPreferencesGroup *options_group,
                            GError             **error)
{
  char           *plugin_name;
  PeasPluginInfo *plugin_info;
  gboolean        old_state;
  gboolean        loaded;
  GObject        *extension = NULL;

  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), FALSE);
  g_return_val_if_fail (PT_IS_CONFIG (config), FALSE);
  g_return_val_if_fail (ADW_IS_PREFERENCES_GROUP (options_group), FALSE);
  g_return_val_if_fail (self->engine != NULL, FALSE);
  g_return_val_if_fail (self->player != NULL, FALSE);
  g_return_val_if_fail (self->text_view != NULL, FALSE);

  old_state = PT_IS_SPEECH_RECOGNIZER (self->plugin);

  plugin_name = pt_config_get_plugin (config);
  plugin_info = peas_engine_get_plugin_info (self->engine, plugin_name);

  if (plugin_info == NULL)
    {
      g_set_error (error, PT_ERROR, PT_ERROR_PLUGIN_NOT_FOUND,
                   "Plugin %s not found", plugin_name);
      return FALSE;
    }

  /* Always remove existing extension because that's less error prone
   * than applying a new configuration over the old one. */
  if (self->plugin != NULL)
    {
      pt_speech_recognizer_unload (self->plugin);
      g_clear_object (&self->plugin);
    }

  loaded = peas_plugin_info_is_loaded (plugin_info);

  if (!loaded)
    {
      /* Unload previous plugin first */
      if (self->plugin_info != NULL)
        {
          peas_engine_unload_plugin (self->engine, self->plugin_info);
          self->plugin_info = NULL;
        }
      loaded = peas_engine_load_plugin (self->engine, plugin_info);
    }

  if (loaded)
    extension = peas_engine_create_extension (self->engine, plugin_info, PT_TYPE_SPEECH_RECOGNIZER, NULL);

  if (extension == NULL)
    {
      g_set_error (error, PT_ERROR, PT_ERROR_PLUGIN_NOT_LOADABLE,
                   "Plugin %s could not be loaded", plugin_name);
      goto error;
    }

  if (!pt_config_configure_plugin (config, G_OBJECT (extension), error))
    {
      g_object_unref (extension);
      goto error;
    }

  self->plugin_info = plugin_info;
  self->plugin = PT_SPEECH_RECOGNIZER (extension);

  pt_speech_recognizer_load (self->plugin, self->player, self->text_view, options_group);

  if (!old_state)
    g_object_notify_by_pspec (G_OBJECT (self), obj_properties[PROP_PLUGIN_LOADED]);

  return TRUE;

error:
  peas_engine_unload_plugin (self->engine, plugin_info);
  self->plugin_info = NULL;

  if (old_state)
    g_object_notify_by_pspec (G_OBJECT (self), obj_properties[PROP_PLUGIN_LOADED]);

  return FALSE;
}

/**
 * pt_asr_manager_plugin_is_available:
 * @self: a `PtAsrManager`
 * @config: a PtConfig
 *
 * Reads the plugin name of the config and checks whether this plugin is available
 * on the system.
 *
 * Returns: TRUE for an available plugin.
 */
gboolean
pt_asr_manager_plugin_is_available (PtAsrManager *self,
                                    PtConfig     *config)
{
  char           *plugin_name;
  gboolean        success;
  PeasPluginInfo *info;

  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), FALSE);
  g_return_val_if_fail (PT_IS_CONFIG (config), FALSE);
  g_return_val_if_fail (self->engine != NULL, FALSE);

  plugin_name = pt_config_get_plugin (config);
  if (plugin_name == NULL)
    return FALSE;

  info = peas_engine_get_plugin_info (self->engine, plugin_name);
  success = info != NULL;

  if (!success)
    {
      g_debug ("Plugin %s not available for %s", plugin_name, pt_config_get_path (config));
    }

  return success;
}

/**
 * pt_asr_manager_have_asr:
 * @self: a `PtAsrManager`
 *
 * See #PtAsrManager::have-asr.
 * on the system.
 *
 * Returns: True if ASR is available.
 */
gboolean
pt_asr_manager_have_asr (PtAsrManager *self)
{
  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), FALSE);
  return self->have_asr;
}

/**
 * pt_asr_manager_plugin_loaded:
 * @self: a `PtAsrManager`
 *
 * See #PtAsrManager::plugin-loaded.
 * on the system.
 *
 * Returns: True if ASR is available.
 */
gboolean
pt_asr_manager_plugin_loaded (PtAsrManager *self)
{
  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), FALSE);
  return PT_IS_SPEECH_RECOGNIZER (self->plugin);
}

/**
 * pt_asr_manager_get_speech_recognizer:
 * @self: a `PtAsrManager`
 *
 * Gets the currently loaded speech recognizer.
 *
 * Returns: (transfer none) (nullable): the speech recognizer or NULL
 *
 * Since: 5.0
 */
PtSpeechRecognizer *
pt_asr_manager_get_speech_recognizer (PtAsrManager *self)
{
  g_return_val_if_fail (PT_IS_ASR_MANAGER (self), NULL);
  return self->plugin;
}

static void
pt_asr_manager_dispose (GObject *object)
{
  PtAsrManager *self = PT_ASR_MANAGER (object);

  pt_asr_manager_unload_plugin (self);
  g_clear_object (&self->player);
  g_clear_object (&self->text_view);

  G_OBJECT_CLASS (pt_asr_manager_parent_class)->dispose (object);
}

static void
pt_asr_manager_set_property (GObject      *object,
                             unsigned int  property_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
  PtAsrManager *self = PT_ASR_MANAGER (object);

  switch (property_id)
    {
    case PROP_PLAYER:
      self->player = g_value_dup_object (value);
      break;
    case PROP_TEXT_VIEW:
      self->text_view = g_value_dup_object (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
pt_asr_manager_get_property (GObject     *object,
                             unsigned int property_id,
                             GValue      *value,
                             GParamSpec  *pspec)
{
  PtAsrManager *self = PT_ASR_MANAGER (object);

  switch (property_id)
    {
    case PROP_PLAYER:
      g_value_set_object (value, self->player);
      break;
    case PROP_TEXT_VIEW:
      g_value_set_object (value, self->text_view);
      break;
    case PROP_HAVE_ASR:
      g_value_set_boolean (value, self->have_asr);
      break;
    case PROP_PLUGIN_LOADED:
      g_value_set_boolean (value, PT_IS_SPEECH_RECOGNIZER (self->plugin));
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
pt_asr_manager_init (PtAsrManager *self)
{
  unsigned int n_items;

  self->engine = peas_engine_get_default ();
  peas_engine_add_search_path (self->engine,
                               "resource:///plugins",
                               "resource:///plugins");
  peas_engine_add_search_path (self->engine,
                               LIBDIR "/parlatype/plugins",
                               LIBDIR "/parlatype/plugins");
  peas_engine_enable_loader (self->engine, "python");
  peas_engine_rescan_plugins (self->engine);
  n_items = g_list_model_get_n_items (G_LIST_MODEL (self->engine));
  self->have_asr = FALSE;

  for (unsigned int i = 0; i < n_items; i++)
    {
      PeasPluginInfo *plugin_info = g_list_model_get_item (G_LIST_MODEL (self->engine), i);
      const char     *module_name = peas_plugin_info_get_module_name (plugin_info);
      const char     *category = peas_plugin_info_get_external_data (plugin_info, "Category");
      g_info ("Found plugin %s in category %s", module_name, category);

      if (!self->have_asr && g_strcmp0 (category, "asr") == 0)
        {
          self->have_asr = TRUE;
        }

      g_object_unref (plugin_info);
    }
}

static void
pt_asr_manager_class_init (PtAsrManagerClass *klass)
{
  G_OBJECT_CLASS (klass)->set_property = pt_asr_manager_set_property;
  G_OBJECT_CLASS (klass)->get_property = pt_asr_manager_get_property;
  G_OBJECT_CLASS (klass)->dispose = pt_asr_manager_dispose;

  /**
   * PtAsrManager:player:
   *
   * A reference on a PtPlayer is needed, so that ASR plugins get audio input.
   */
  obj_properties[PROP_PLAYER] =
      g_param_spec_object (
          "player", NULL, NULL,
          PT_TYPE_PLAYER,
          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  /**
   * PtAsrManager:text-view:
   *
   * A reference on text view for output.
   */
  obj_properties[PROP_TEXT_VIEW] =
      g_param_spec_object (
          "text-view", NULL, NULL,
          PT_TYPE_TEXT_VIEW,
          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  /**
   * PtAsrManager:have-asr:
   *
   * If TRUE there are ASR plugins available, if FALSE the program has no ASR capabilities.
   * This is checked only once on startup and doesn't change anymore.
   */
  obj_properties[PROP_HAVE_ASR] =
      g_param_spec_boolean (
          "have-asr", NULL, NULL,
          FALSE,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  /**
   * PtAsrManager:plugin-loaded:
   *
   * If TRUE there is a valid config selected.
   */
  obj_properties[PROP_PLUGIN_LOADED] =
      g_param_spec_boolean (
          "plugin-loaded", NULL, NULL,
          FALSE,
          G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (
      G_OBJECT_CLASS (klass),
      N_PROPERTIES,
      obj_properties);
}

/**
 * pt_asr_manager_new:
 * @player: a player to get audio data from
 * @text_view: a text view to output recognized text
 *
 * Creates a new `PtAsrManager`.
 *
 * Returns: a new #PtAsrManager
 */
PtAsrManager *
pt_asr_manager_new (PtPlayer   *player,
                    PtTextView *text_view)
{
  g_return_val_if_fail (PT_IS_PLAYER (player), NULL);
  g_return_val_if_fail (PT_IS_TEXT_VIEW (text_view), NULL);

  return g_object_new (PT_TYPE_ASR_MANAGER,
                       "player", player,
                       "text-view", text_view,
                       NULL);
}
