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

/**
 * PtTranscriptionDialog:
 *
 * A dialog for starting transcription.
 *
 * Since: 5.0
 */

#define G_LOG_DOMAIN "pt-transcription-dialog"

#include "config.h"

#include "pt-transcription-dialog.h"

#include "pt-config-list.h"
#include "pt-config-private.h"
#include "pt-config.h"
#include "pt-transcription-dialog-addin.h"

#include <glib/gi18n.h>
#include <libpeas.h>

struct _PtTranscriptionDialog
{
  AdwWindow parent_instance;

  AdwPreferencesGroup *options_group;
  AdwComboRow         *model_selector;
  AdwComboRow         *start_selector;
  GtkWidget           *transcribe_button;

  PtPlayer           *player;
  PtAsrManager       *asr_manager;
  PtConfigList       *config_list;
  GtkFilterListModel *filtered_list;

  PtTranscriptionDialogAddin *addin; /* addin of the loaded recognizer */
};

/* Items of start_selector */
enum
{
  START_FROM_POSITION,
  START_FROM_BEGINNING
};

enum
{
  PROP_0,
  PROP_PLAYER,
  PROP_ASR_MANAGER,
  PROP_CONFIG_LIST,
  N_PROPERTIES
};

static GParamSpec *obj_properties[N_PROPERTIES];

G_DEFINE_FINAL_TYPE (PtTranscriptionDialog, pt_transcription_dialog, ADW_TYPE_WINDOW)

static void
unload_addin (PtTranscriptionDialog *self)
{
  if (self->addin == NULL)
    return;

  pt_transcription_dialog_addin_unload (self->addin, self);
  g_clear_object (&self->addin);
}

static void
load_addin (PtTranscriptionDialog *self,
            PtConfig              *config)
{
  PeasEngine     *engine = peas_engine_get_default ();
  PeasPluginInfo *info;

  g_return_if_fail (self->addin == NULL);

  info = peas_engine_get_plugin_info (engine, pt_config_get_plugin (config));
  if (info == NULL || !peas_engine_provides_extension (engine, info, PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN))
    return;

  self->addin = PT_TRANSCRIPTION_DIALOG_ADDIN (
      peas_engine_create_extension (engine, info, PT_TYPE_TRANSCRIPTION_DIALOG_ADDIN, NULL));
  if (self->addin == NULL)
    return;

  g_debug ("Added PtTranscriptionDialogAddin for plugin %s", peas_plugin_info_get_module_name (info));
  pt_transcription_dialog_addin_load (self->addin, self);
}

static void
load_plugin (PtTranscriptionDialog *self,
             PtConfig              *config)
{
  GError *error = NULL;

  /* The addin may refer to the recognizer which is about to be replaced. */
  unload_addin (self);

  if (!pt_asr_manager_load_plugin (self->asr_manager, config, &error))
    {
      g_warning ("%s", error->message);
      g_error_free (error);
      return;
    }

  /* Addin must be loaded after speech recognizer.
   * PeasExtensionSet would load it too early. */
  load_addin (self, config);
}

static void
model_selector_changed (AdwComboRow *drop_down,
                        GParamSpec  *pspec,
                        gpointer     user_data)
{
  PtTranscriptionDialog *self = PT_TRANSCRIPTION_DIALOG (user_data);
  unsigned int           selected = adw_combo_row_get_selected (drop_down);

  if (selected == GTK_INVALID_LIST_POSITION)
    return;

  for (unsigned int i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->filtered_list)); i++)
    {
      PtConfig *item = g_list_model_get_item (G_LIST_MODEL (self->filtered_list), i);
      _pt_config_set_active (item, i == selected);
      if (i == selected)
        {
          pt_config_list_set_active (self->config_list, item);
          load_plugin (self, item);
        }
      g_object_unref (item);
    }
}

static void
start_selector_changed (AdwComboRow *start_selector,
                        GParamSpec  *pspec,
                        gpointer     user_data)
{
  PtTranscriptionDialog *self = PT_TRANSCRIPTION_DIALOG (user_data);
  gboolean               from_start;

  from_start = adw_combo_row_get_selected (start_selector) == START_FROM_BEGINNING;
  gtk_actionable_set_action_target (GTK_ACTIONABLE (self->transcribe_button), "b", from_start);
}

static void
setup_start_selector (PtTranscriptionDialog *self)
{
  g_autoptr (GtkStringList) options = gtk_string_list_new (NULL);

  /* Same order as in the enum */
  gtk_string_list_append (options, _ ("Current Position"));
  if (pt_player_has_selection (self->player))
    gtk_string_list_append (options, _ ("Beginning of Selection"));
  else
    gtk_string_list_append (options, _ ("Beginning"));

  adw_combo_row_set_model (self->start_selector, G_LIST_MODEL (options));

  /* Don't ask if both options are the same */
  gtk_widget_set_visible (GTK_WIDGET (self->start_selector),
                          pt_player_get_position (self->player) > pt_player_get_selection_start (self->player));
}

static void
transcribe_button_clicked (GtkButton *button,
                           gpointer   user_data)
{
  gtk_window_close (GTK_WINDOW (user_data));
}

static void
pt_transcription_dialog_dispose (GObject *object)
{
  PtTranscriptionDialog *self = PT_TRANSCRIPTION_DIALOG (object);

  /* Before disposing the template: the addin removes its rows from options_group. */
  unload_addin (self);
  gtk_widget_dispose_template (GTK_WIDGET (self), PT_TYPE_TRANSCRIPTION_DIALOG);
  g_clear_object (&self->filtered_list);
  g_clear_object (&self->player);
  g_clear_object (&self->asr_manager);
  g_clear_object (&self->config_list);

  G_OBJECT_CLASS (pt_transcription_dialog_parent_class)->dispose (object);
}

static void
pt_transcription_dialog_constructed (GObject *object)
{
  PtTranscriptionDialog *self = PT_TRANSCRIPTION_DIALOG (object);
  PtConfig              *config;
  unsigned int           n_configs;
  GtkExpression         *filter_expr;
  GtkBoolFilter         *filter;
  GtkExpression         *expression;

  G_OBJECT_CLASS (pt_transcription_dialog_parent_class)->constructed (object);

  setup_start_selector (self);

  /* Create filtered model for installed models only */
  filter_expr = gtk_property_expression_new (PT_TYPE_CONFIG, NULL, "is-installed");
  filter = gtk_bool_filter_new (filter_expr);
  self->filtered_list = gtk_filter_list_model_new (g_object_ref (G_LIST_MODEL (self->config_list)), GTK_FILTER (filter));
  gtk_filter_list_model_set_watch_items (self->filtered_list, FALSE);

  n_configs = g_list_model_get_n_items (G_LIST_MODEL (self->filtered_list));
  if (n_configs == 0)
    {
      /* Actually this shouldn't be possible, just in case ... */
      g_autoptr (GtkStringList) empty = gtk_string_list_new (NULL);
      gtk_string_list_append (empty, _ ("No Models Installed"));
      adw_combo_row_set_model (self->model_selector, G_LIST_MODEL (empty));
      return;
    }

  expression = gtk_property_expression_new (PT_TYPE_CONFIG, NULL, "name");
  adw_combo_row_set_expression (self->model_selector, expression);
  adw_combo_row_set_enable_search (self->model_selector, FALSE);
  adw_combo_row_set_model (self->model_selector, G_LIST_MODEL (self->filtered_list));
  gtk_expression_unref (expression);

  /* Select active config */
  for (unsigned int i = 0; i < n_configs; i++)
    {
      config = g_list_model_get_item (G_LIST_MODEL (self->filtered_list), i);
      if (pt_config_is_active (config))
        {
          adw_combo_row_set_selected (self->model_selector, i);
          break;
        }
      g_object_unref (config);

      /* If there was no config active, set first config */
      if (i == n_configs - 1)
        {
          config = g_list_model_get_item (G_LIST_MODEL (self->filtered_list), 0);
          adw_combo_row_set_selected (self->model_selector, 0);
          pt_config_list_set_active (self->config_list, config);
        }
    }

  load_plugin (self, config);
  g_signal_connect (self->model_selector, "notify::selected", G_CALLBACK (model_selector_changed), self);
  g_object_unref (config);
}

static void
pt_transcription_dialog_set_property (GObject      *object,
                                      unsigned int  property_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
  PtTranscriptionDialog *self = PT_TRANSCRIPTION_DIALOG (object);

  switch (property_id)
    {
    case PROP_PLAYER:
      self->player = g_value_dup_object (value);
      break;
    case PROP_ASR_MANAGER:
      self->asr_manager = g_value_dup_object (value);
      break;
    case PROP_CONFIG_LIST:
      self->config_list = g_value_dup_object (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
pt_transcription_dialog_init (PtTranscriptionDialog *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));
}

static void
pt_transcription_dialog_class_init (PtTranscriptionDialogClass *klass)
{
  GObjectClass   *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->set_property = pt_transcription_dialog_set_property;
  object_class->constructed = pt_transcription_dialog_constructed;
  object_class->dispose = pt_transcription_dialog_dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/xyz/parlatype/Parlatype/transcription-dialog.ui");

  gtk_widget_class_bind_template_child (widget_class, PtTranscriptionDialog, options_group);
  gtk_widget_class_bind_template_child (widget_class, PtTranscriptionDialog, model_selector);
  gtk_widget_class_bind_template_child (widget_class, PtTranscriptionDialog, start_selector);
  gtk_widget_class_bind_template_child (widget_class, PtTranscriptionDialog, transcribe_button);
  gtk_widget_class_bind_template_callback (widget_class, start_selector_changed);
  gtk_widget_class_bind_template_callback (widget_class, transcribe_button_clicked);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_Escape, GDK_NO_MODIFIER_MASK, "window.close", NULL);

  /**
   * PtTranscriptionDialog:player:
   *
   * PtPlayer to get the current position and selection.
   */
  obj_properties[PROP_PLAYER] =
      g_param_spec_object (
          "player", NULL, NULL,
          PT_TYPE_PLAYER,
          G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  /**
   * PtTranscriptionDialog:asr-manager:
   *
   * PtAsrManager for options.
   */
  obj_properties[PROP_ASR_MANAGER] =
      g_param_spec_object (
          "asr-manager", NULL, NULL,
          PT_TYPE_ASR_MANAGER,
          G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  /**
   * PtTranscriptionDialog:config-list:
   *
   * PtConfigList for available models.
   */
  obj_properties[PROP_CONFIG_LIST] =
      g_param_spec_object (
          "config-list", NULL, NULL,
          PT_TYPE_CONFIG_LIST,
          G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPERTIES, obj_properties);
}

/**
 * pt_transcription_dialog_get_options_group:
 * @self: a `PtTranscriptionDialog`
 *
 * Gets the group where a [iface@TranscriptionDialogAddin] can add
 * rows with options for the speech recognizer.
 *
 * Returns: (transfer none): the options group
 *
 * Since: 5.0
 */
AdwPreferencesGroup *
pt_transcription_dialog_get_options_group (PtTranscriptionDialog *self)
{
  g_return_val_if_fail (PT_IS_TRANSCRIPTION_DIALOG (self), NULL);
  return self->options_group;
}

/**
 * pt_transcription_dialog_get_speech_recognizer:
 * @self: a `PtTranscriptionDialog`
 *
 * Gets the currently loaded speech recognizer, e.g. to bind option rows to
 * its properties.
 *
 * Returns: (transfer none) (nullable): the speech recognizer or NULL
 *
 * Since: 5.0
 */
PtSpeechRecognizer *
pt_transcription_dialog_get_speech_recognizer (PtTranscriptionDialog *self)
{
  g_return_val_if_fail (PT_IS_TRANSCRIPTION_DIALOG (self), NULL);
  return pt_asr_manager_get_speech_recognizer (self->asr_manager);
}

/**
 * pt_transcription_dialog_new:
 * @player: a PtPlayer
 * @asr_manager: a PtAsrManager
 * @config_list: a PtConfigList
 *
 * Creates a new `PtTranscriptionDialog`.
 *
 * Returns: a new #PtTranscriptionDialog
 */
PtTranscriptionDialog *
pt_transcription_dialog_new (PtPlayer     *player,
                             PtAsrManager *asr_manager,
                             PtConfigList *config_list)
{
  g_return_val_if_fail (PT_IS_PLAYER (player), NULL);
  g_return_val_if_fail (PT_IS_ASR_MANAGER (asr_manager), NULL);
  g_return_val_if_fail (PT_IS_CONFIG_LIST (config_list), NULL);

  return g_object_new (PT_TYPE_TRANSCRIPTION_DIALOG,
                       "player", player,
                       "asr-manager", asr_manager,
                       "config-list", config_list,
                       NULL);
}
