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
 * PtTextView:
 *
 * Widget to display text.
 */

#define G_LOG_DOMAIN "pt-text-view"

#include "config.h"

#include "pt-text-view.h"

#include "pt-file-loader.h"
#include "pt-file-saver.h"
#include "pt-player.h"
#include "pt-text-buffer.h"
#include "pt-timestamp-button.h"

struct _PtTextView
{
  GtkTextView parent;

  PtTextBuffer         *buffer;
  GtkCssProvider       *css_provider;
  int                   font_size;
  PangoFontDescription *font_desc;
  int                   column_width;

  PtPlayer  *player;
  GSettings *settings;

  GFile *text;
  GFile *audio;

  GQueue   timestamps;
  gboolean timestamps_visible;

  GtkTextTag *hypothesis_tag;
  gboolean    hypothesis;
};

enum
{
  PROP_0,
  PROP_TEXT_FILE,
  PROP_AUDIO_FILE,
  PROP_HAS_TIMESTAMPS,
  PROP_TIMESTAMPS_VISIBLE,
  PROP_IS_MODIFIED,
  N_PROPS
};

G_DEFINE_FINAL_TYPE (PtTextView, pt_text_view, GTK_TYPE_TEXT_VIEW)

static GParamSpec *properties[N_PROPS];

static gboolean
possible_anchor (gunichar ch,
                 gpointer user_data)
{
  return ch == PT_TEXT_UNKNOWN_CHAR;
}

/* A timestamp button has the focus if the cursor is hidden. Give the focus
 * back to the text view and show the cursor again. */
static void
leave_timestamp_button (PtTextView *self)
{
  if (gtk_text_view_get_cursor_visible (GTK_TEXT_VIEW (self)))
    return;

  gtk_widget_grab_focus (GTK_WIDGET (self));
  gtk_text_view_set_editable (GTK_TEXT_VIEW (self), TRUE);
  gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (self), TRUE);
}

static gboolean
key_pressed (GtkEventController *controller,
             unsigned int        keyval,
             unsigned int        keycode,
             GdkModifierType     modifiers,
             PtTextView         *self)
{
  GtkTextIter            iter;
  GtkTextChildAnchor    *anchor;
  unsigned int           out_len;
  g_autofree GtkWidget **list = NULL;

  gtk_text_buffer_get_iter_at_mark (GTK_TEXT_BUFFER (self->buffer), &iter,
                                    gtk_text_buffer_get_insert (GTK_TEXT_BUFFER (self->buffer)));

  switch (keyval)
    {
    case GDK_KEY_Left:
      gtk_text_iter_backward_char (&iter);
      anchor = gtk_text_iter_get_child_anchor (&iter);
      if (anchor != NULL && gtk_text_view_get_cursor_visible (GTK_TEXT_VIEW (self)))
        {
          gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (self), FALSE);
          gtk_text_view_set_editable (GTK_TEXT_VIEW (self), FALSE);
          list = gtk_text_child_anchor_get_widgets (anchor, &out_len);
          gtk_widget_grab_focus (list[0]);
        }
      else
        {
          leave_timestamp_button (self);
        }
      break;
    case GDK_KEY_Right:
      anchor = gtk_text_iter_get_child_anchor (&iter);
      if (anchor != NULL && gtk_text_view_get_cursor_visible (GTK_TEXT_VIEW (self)))
        {
          gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (self), FALSE);
          gtk_text_view_set_editable (GTK_TEXT_VIEW (self), FALSE);
          list = gtk_text_child_anchor_get_widgets (anchor, &out_len);
          gtk_widget_grab_focus (list[0]);
        }
      else
        {
          leave_timestamp_button (self);
        }
      break;
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
      /* Propagate: the text view moves the cursor up or down */
      leave_timestamp_button (self);
      break;

    default:
      break;
    }

  return GDK_EVENT_PROPAGATE;
}

static void
pt_text_view_update_css (PtTextView *self)
{
  GString       *width_string;
  PangoLayout   *layout;
  PangoRectangle rect;

  char *css = g_strdup_printf ("pt_textview        {font-family: %s; "
                               "font-size: %dpt;} "
                               "pt_textview button {font-size: calc(%dpt * 0.6); "
                               "line-height: 0; "
                               "padding: 0; "
                               "margin-top: 0; "
                               "margin-bottom: 0; "
                               "margin-left: 0.5em; "
                               "margin-right: 0.5em;}",
                               pango_font_description_get_family (self->font_desc),
                               self->font_size,
                               self->font_size);
  gtk_css_provider_load_from_string (self->css_provider, css);
  g_free (css);

  /* Update width to be roughly 80 latin n characters.
   * This is not pixel perfect, size request and actual size can differ. */

  width_string = g_string_new ("");
  for (int i = 0; i < 84; i++)
    {
      g_string_append (width_string, "n");
    }

  layout = gtk_widget_create_pango_layout (GTK_WIDGET (self), width_string->str);
  pango_layout_get_pixel_extents (layout, &rect, NULL);
  self->column_width = rect.width;
  gtk_widget_set_size_request (GTK_WIDGET (self), rect.width, -1);

  g_string_free (width_string, TRUE);
  g_object_unref (layout);
}

static void
pt_text_view_size_allocate (GtkWidget *widget,
                            int        width,
                            int        height,
                            int        baseline)
{
  PtTextView *self = PT_TEXT_VIEW (widget);
  int         margin;

  /* Limit the text to the column width with a right margin instead of
   * aligning the view to the start. A non-filling scrollable child is
   * measured for the scrolled window's height, which is less than its
   * minimum height, and GTK warns about that.
   * See https://gitlab.gnome.org/GNOME/gtk/-/work_items/7716 */
  margin = self->column_width > 0 ? MAX (0, width - self->column_width) : 0;
  if (gtk_text_view_get_right_margin (GTK_TEXT_VIEW (self)) != margin)
    gtk_text_view_set_right_margin (GTK_TEXT_VIEW (self), margin);

  GTK_WIDGET_CLASS (pt_text_view_parent_class)->size_allocate (widget, width, height, baseline);
}

static void
pt_text_view_zoom (PtTextView *self,
                   int         amount)
{
  int                 new_size;
  gboolean            in_range;
  GSettingsSchema    *schema;
  GSettingsSchemaKey *key;
  GVariant           *value;

  if (amount == 0)
    {
      g_settings_reset (self->settings, "font-size");
      self->font_size = g_settings_get_int (self->settings, "font-size");
      pt_text_view_update_css (self);
      return;
    }

  new_size = self->font_size + amount;

  /* Check for supported range */
  value = g_variant_new ("i", new_size);

  g_object_get (self->settings, "settings-schema", &schema, NULL);
  key = g_settings_schema_get_key (schema, "font-size");
  in_range = g_settings_schema_key_range_check (key, value);

  g_settings_schema_unref (schema);
  g_settings_schema_key_unref (key);
  g_variant_unref (value);

  if (in_range && g_settings_set_int (self->settings, "font-size", new_size))
    {
      self->font_size = new_size;
      pt_text_view_update_css (self);
    }
}

static void
pt_text_view_action_zoom (GtkWidget  *widget,
                          const char *action_name,
                          GVariant   *param)
{
  PtTextView *self = PT_TEXT_VIEW (widget);

  if (g_strcmp0 (action_name, "view.zoom-in") == 0)
    pt_text_view_zoom (self, 1);
  else if (g_strcmp0 (action_name, "view.zoom-out") == 0)
    pt_text_view_zoom (self, -1);
  else if (g_strcmp0 (action_name, "view.zoom-default") == 0)
    pt_text_view_zoom (self, 0);
  else
    g_assert_not_reached ();
}

/**
 * pt_text_view_insert_asr_hypothesis:
 * @self: a `PtTextView`
 * @hypothesis: a string with a preliminary result from speech recognition
 *
 * If the last insert was an hypothesis, it will replaced with the new hypothesis or
 * eventually with a final result. Hypotheses are shown in a dimmed foreground color.
 */

void
pt_text_view_insert_asr_hypothesis (PtTextView *self,
                                    char       *hypothesis)
{
  GtkTextIter iter;

  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  if (!g_atomic_int_compare_and_exchange (&self->hypothesis, FALSE, TRUE))
    {
      gtk_text_buffer_undo (GTK_TEXT_BUFFER (self->buffer));
    }

  gtk_text_buffer_get_iter_at_mark (GTK_TEXT_BUFFER (self->buffer), &iter,
                                    gtk_text_buffer_get_insert (GTK_TEXT_BUFFER (self->buffer)));

  gtk_text_buffer_insert_with_tags (GTK_TEXT_BUFFER (self->buffer), &iter,
                                    hypothesis, -1,
                                    self->hypothesis_tag, NULL);
}

/**
 * pt_text_view_insert_asr_final:
 * @self: a `PtTextView`
 * @final: a final result from speech recognition
 *
 * Inserts text at the current position.
 */
void
pt_text_view_insert_asr_final (PtTextView *self,
                               char       *final)
{
  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  if (g_atomic_int_compare_and_exchange (&self->hypothesis, TRUE, FALSE))
    {
      gtk_text_buffer_undo (GTK_TEXT_BUFFER (self->buffer));
    }

  gtk_text_buffer_insert_at_cursor (GTK_TEXT_BUFFER (self->buffer), final, -1);
}

/**
 * pt_text_view_get_timestamps_visible:
 * @self: a `PtTextView`
 *
 * Retrieve visibility of timestamp buttons.
 *
 * Returns: Whether timestamp buttons are visible or hidden.
 */
gboolean
pt_text_view_get_timestamps_visible (PtTextView *self)
{
  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), FALSE);

  return self->timestamps_visible;
}

/**
 * pt_text_view_set_timestamps_visible:
 * @self: a `PtTextView`
 * @visible: whether timestamp buttons should be visible
 *
 * Sets or unsets the visibility of all timestamp buttons in the view.
 */
void
pt_text_view_set_timestamps_visible (PtTextView *self,
                                     gboolean    visible)
{
  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  if (self->timestamps_visible == visible)
    return;

  self->timestamps_visible = visible;

  for (const GList *list = self->timestamps.head; list; list = list->next)
    {
      GtkWidget *child = list->data;
      gtk_widget_set_visible (child, visible);
    }

  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TIMESTAMPS_VISIBLE]);
}

/*static gboolean hovering_over_link = FALSE;

static void
set_cursor_if_appropriate (PtTextView *self,
                           int         x,
                           int         y)
{
  GSList     *tags = NULL, *tagp = NULL;
  GtkTextIter iter;
  gboolean    hovering = FALSE;

  if (gtk_text_view_get_iter_at_location (GTK_TEXT_VIEW (self), &iter, x, y))
    {
      tags = gtk_text_iter_get_tags (&iter);
      for (tagp = tags; tagp != NULL; tagp = tagp->next)
        {
          GtkTextTag *tag = tagp->data;
          if (tag == self->timestamp_tag)
            {
              hovering = TRUE;
              break;
            }
        }
    }

  if (hovering != hovering_over_link)
    {
      hovering_over_link = hovering;

      if (hovering_over_link)
        gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "default");
      else
        gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "text");
    }

  if (tags)
    g_slist_free (tags);
}

static void
motion_cb (GtkEventControllerMotion *controller,
           double                    x,
           double                    y,
           PtTextView               *self)
{
  int tx, ty;

  gtk_text_view_window_to_buffer_coords (GTK_TEXT_VIEW (self),
                                         GTK_TEXT_WINDOW_WIDGET,
                                         x, y, &tx, &ty);

  set_cursor_if_appropriate (self, tx, ty);
}*/

static gboolean
on_scroll_scrolled_cb (GtkEventControllerScroll *scroll,
                       double                    dx,
                       double                    dy,
                       PtTextView               *self)
{
  GdkModifierType mods;

  mods = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (scroll));

  if ((mods & GDK_CONTROL_MASK) != 0)
    {
      pt_text_view_zoom (self, dy < 0 ? 1 : -1);
      return TRUE;
    }

  return FALSE;
}

static void
css_parsing_error (GtkCssProvider *self,
                   GtkCssSection  *section,
                   GError         *error,
                   gpointer        user_data)
{
  g_critical ("CSS error: %s\n", error->message);
}

static void
timestamp_clicked (GtkButton *button,
                   gpointer   user_data)
{
  PtTextView *self = PT_TEXT_VIEW (user_data);
  int         timestamp = pt_timestamp_button_get_timestamp (PT_TIMESTAMP_BUTTON (button));
  pt_player_goto_timestamp (self->player, timestamp);
}

static void
delete_range_cb (GtkTextBuffer     *buffer,
                 const GtkTextIter *start,
                 const GtkTextIter *end,
                 gpointer           user_data)
{
  /* If user deletes something, check if there are Timestamps in the range
   * and remove them from GQUeue self->timestamps. */

  PtTextView         *self = PT_TEXT_VIEW (user_data);
  GtkTextIter         search = *start;
  GtkTextChildAnchor *anchor;
  unsigned int        out_len;
  gboolean            check_me;
  GList              *link;

  check_me = gtk_text_iter_get_char (&search) == PT_TEXT_UNKNOWN_CHAR;

  do
    {
      if (check_me)
        {
          anchor = gtk_text_iter_get_child_anchor (&search);
          if (anchor != NULL)
            {
              g_autofree GtkWidget **widgets = NULL;

              widgets = gtk_text_child_anchor_get_widgets (anchor, &out_len);
              g_assert (out_len == 1);
              link = g_queue_find (&self->timestamps, widgets[0]);
              g_assert (link != NULL);
              g_queue_delete_link (&self->timestamps, link);
              if (g_queue_get_length (&self->timestamps) == 0)
                {
                  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HAS_TIMESTAMPS]);
                }
              g_debug ("timestamp removed, total: %d", g_queue_get_length (&self->timestamps));
            }
        }
      check_me = TRUE;
    }
  while (gtk_text_iter_forward_find_char (&search, possible_anchor, NULL, end) && !gtk_text_iter_equal (&search, end));
}

static void
insert_timestamp_button_cb (GObject            *object,
                            GtkTextChildAnchor *anchor,
                            int                 timestamp,
                            gpointer            user_data)
{
  PtTextView *self = PT_TEXT_VIEW (user_data);
  GtkWidget  *child = pt_timestamp_button_new (timestamp);
  gtk_widget_set_visible (child, self->timestamps_visible);
  gtk_text_view_add_child_at_anchor (GTK_TEXT_VIEW (self), child, anchor);
  g_signal_connect (child, "clicked", G_CALLBACK (timestamp_clicked), self);
  g_queue_push_head (&self->timestamps, child);
  g_debug ("timestamp added, total: %d", g_queue_get_length (&self->timestamps));
  if (g_queue_get_length (&self->timestamps) == 1)
    {
      g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_HAS_TIMESTAMPS]);
    }
}

static void
modified_changed_cb (GtkTextBuffer *buffer,
                     PtTextView    *self)
{
  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_IS_MODIFIED]);
}

/**
 * pt_text_view_insert_timestamp:
 * @self: a `PtTextView`
 * @timestamp: timestamp
 *
 * Inserts a `PtTimestampButton` at the current position for the given timestamp.
 */
void
pt_text_view_insert_timestamp (PtTextView *self,
                               int         timestamp)
{
  GtkTextChildAnchor *anchor;
  GtkTextIter         iter;

  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  gtk_text_buffer_get_iter_at_mark (GTK_TEXT_BUFFER (self->buffer), &iter,
                                    gtk_text_buffer_get_insert (GTK_TEXT_BUFFER (self->buffer)));

  if (timestamp < 0)
    return;

  /* Create a new anchor, never add more than one widget to an anchor */
  anchor = gtk_text_child_anchor_new ();
  gtk_text_buffer_insert_child_anchor (GTK_TEXT_BUFFER (self->buffer), &iter, anchor);

  insert_timestamp_button_cb (NULL, anchor, timestamp, self);
}

/**
 * pt_text_view_insert_current_timestamp:
 * @self: a `PtTextView`
 *
 * Inserts a `PtTimestampButton` at the current position for the current time.
 */
void
pt_text_view_insert_current_timestamp (PtTextView *self)
{
  int timestamp;

  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  timestamp = pt_player_get_timestamp (self->player);
  g_debug ("timestamp to insert: %d", timestamp);
  if (timestamp == -1)
    return;

  pt_text_view_insert_timestamp (self, timestamp);
}

static void
on_notify_dark_cb (PtTextView      *self,
                   GParamSpec      *pspec,
                   AdwStyleManager *style_manager)
{
  GdkRGBA rgba;

  gtk_widget_get_color (GTK_WIDGET (self), &rgba);
  rgba.alpha = 0.55;

  g_object_set (self->hypothesis_tag, "foreground-rgba", &rgba, NULL);
}

static void
on_notify_document_font_name_cb (PtTextView      *self,
                                 GParamSpec      *pspec,
                                 AdwStyleManager *style_manager)
{
  const char *font = adw_style_manager_get_document_font_name (style_manager);
  g_clear_pointer (&self->font_desc, pango_font_description_free);
  self->font_desc = pango_font_description_from_string (font);
  pt_text_view_update_css (self);
}

/**
 * pt_text_view_connect:
 * @self: a `PtTextView`
 * @player: a PtPlayer
 * @settings: a GSettings instance
 *
 * The player is used to jump to timestamp positions,
 * the settings are needed for the font size.
 */
void
pt_text_view_connect (PtTextView *self,
                      PtPlayer   *player,
                      GSettings  *settings)
{
  g_return_if_fail (PT_IS_TEXT_VIEW (self));
  g_return_if_fail (PT_IS_PLAYER (player));
  g_return_if_fail (G_IS_SETTINGS (settings));

  self->player = player;
  self->settings = settings;
  self->font_size = g_settings_get_int (self->settings, "font-size");
  pt_text_view_update_css (self);
}

static void
pt_text_view_copy_clipboard (GtkTextView *text_view)
{
  GdkClipboard *clipboard = gtk_widget_get_clipboard (GTK_WIDGET (text_view));
  PtTextView   *self = PT_TEXT_VIEW (text_view);

  pt_text_buffer_copy_clipboard (self->buffer, clipboard);
}

static void
pt_text_view_cut_clipboard (GtkTextView *text_view)
{
  GdkClipboard *clipboard = gtk_widget_get_clipboard (GTK_WIDGET (text_view));
  PtTextView   *self = PT_TEXT_VIEW (text_view);

  pt_text_buffer_cut_clipboard (self->buffer, clipboard, TRUE);
}

static void
pt_text_view_paste_clipboard (GtkTextView *text_view)
{
  GdkClipboard *clipboard = gtk_widget_get_clipboard (GTK_WIDGET (text_view));
  PtTextView   *self = PT_TEXT_VIEW (text_view);

  /*text_view->priv->scroll_after_paste = TRUE;*/

  pt_text_buffer_paste_clipboard (self->buffer,
                                  clipboard);
}

static void
pt_text_view_save_cb (GObject      *source_object,
                      GAsyncResult *res,
                      gpointer      user_data)
{
  PtFileSaver *saver = PT_FILE_SAVER (source_object);
  GTask       *task = user_data;
  PtTextView  *self;
  GFile       *file;
  GError      *error = NULL;

  if (!pt_file_saver_save_finish (saver, res, &error))
    {
      g_task_return_error (task, g_steal_pointer (&error));
      g_object_unref (task);
      return;
    }

  g_object_get (saver, "view", &self, "file", &file, NULL);

  pt_text_view_set_text_file (self, file);
  g_task_return_boolean (task, TRUE);
  g_object_unref (self);
  g_object_unref (file);
  g_object_unref (task);
}

/**
 * pt_text_view_save_finish:
 * @self: a `PtTextView`
 * @result: a `GAsyncResult`
 * @error:
 *
 * Finishes the [method@Pt.TextView.save_async] call.
 *
 * Returns: True on success.
 */
gboolean
pt_text_view_save_finish (PtTextView   *self,
                          GAsyncResult *result,
                          GError      **error)
{
  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), FALSE);
  g_return_val_if_fail (G_IS_TASK (result), FALSE);

  return g_task_propagate_boolean (G_TASK (result), error);
}

/**
 * pt_text_view_save_async:
 * @self: a `PtTextView`
 * @file: the file to save to
 * @cancellable: A `GCancellable` to cancel the operation.
 * @callback: A callback to call when the operation is complete.
 * @user_data: Data to pass to `callback`.
 *
 * Saves the contents of the view to a file.
 */
void
pt_text_view_save_async (PtTextView         *self,
                         GFile              *file,
                         GCancellable       *cancellable,
                         GAsyncReadyCallback callback,
                         gpointer            user_data)
{
  PtFileSaver *saver;
  GTask       *task;

  g_return_if_fail (PT_IS_TEXT_VIEW (self));
  g_return_if_fail (G_IS_FILE (file));
  g_return_if_fail (G_IS_CANCELLABLE (cancellable) || cancellable == NULL);

  task = g_task_new (self, cancellable, callback, user_data);

  saver = pt_file_saver_new (self, file);

  pt_file_saver_save_async (saver,
                            G_PRIORITY_DEFAULT,
                            NULL,
                            pt_text_view_save_cb,
                            g_steal_pointer (&task));

  g_object_unref (saver);
}

/**
 * pt_text_view_load:
 * @self: a `PtTextView`
 * @file: the text file to load
 * @error:
 *
 * Loads the contents of a text file into the view.
 *
 * Returns: True on success.
 */
gboolean
pt_text_view_load (PtTextView *self,
                   GFile      *file,
                   GError    **error)
{
  PtFileLoader *loader;
  gulong        handler_id;
  gboolean      success;

  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), FALSE);
  g_return_val_if_fail (G_IS_FILE (file), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  loader = pt_file_loader_new (self, file);
  handler_id = g_signal_connect (loader, "insert-timestamp-button", G_CALLBACK (insert_timestamp_button_cb), self);

  success = pt_file_loader_load (loader, error);

  g_signal_handler_disconnect (loader, handler_id);
  g_object_unref (loader);

  if (success)
    {
      pt_text_view_set_text_file (self, file);
    }

  return success;
}

/**
 * pt_text_view_get_audio_file:
 * @self: a `PtTextView`
 *
 * Retrieve the audio file.
 *
 * Returns: (transfer none): The audio file associated with the view.
 */
GFile *
pt_text_view_get_audio_file (PtTextView *self)
{
  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), NULL);

  return self->audio;
}

/**
 * pt_text_view_set_audio_file:
 * @self: a `PtTextView`
 * @file: an audio file linked to the view or %NULL
 *
 * Sets the audio file linked with the view.
 */
void
pt_text_view_set_audio_file (PtTextView *self,
                             GFile      *file)
{
  g_return_if_fail (PT_IS_TEXT_VIEW (self));
  g_return_if_fail (G_IS_FILE (file) || file == NULL);

  if (file == NULL && self->audio == NULL)
    return;

  if (file != NULL &&
      self->audio != NULL &&
      g_file_equal (file, self->audio))
    return;

  g_clear_object (&self->audio);

  if (file != NULL)
    self->audio = g_object_ref (file);

  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_AUDIO_FILE]);
}

/**
 * pt_text_view_get_text_file:
 * @self: a `PtTextView`
 *
 * Retrieves the associated text file.
 *
 * Returns: (transfer none): The text file used for saving the view.
 */
GFile *
pt_text_view_get_text_file (PtTextView *self)
{
  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), NULL);

  return self->text;
}

/**
 * pt_text_view_set_text_file:
 * @self: a `PtTextView`
 * @file: the text file representing the views content or %NULL
 *
 * Set whether the view is associated with a text file.
 */
void
pt_text_view_set_text_file (PtTextView *self,
                            GFile      *file)
{
  g_return_if_fail (PT_IS_TEXT_VIEW (self));
  g_return_if_fail (G_IS_FILE (file) || file == NULL);

  if (file == NULL && self->text == NULL)
    return;

  if (file != NULL &&
      self->text != NULL &&
      g_file_equal (file, self->text))
    return;

  g_clear_object (&self->text);

  if (file != NULL)
    self->text = g_object_ref (file);

  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TEXT_FILE]);
}

/**
 * pt_text_view_clear:
 * @self: a `PtTextView`
 *
 * Removes all text and any association with a text or audio file. Unsaved
 * changes are lost and can’t be restored with undo.
 */
void
pt_text_view_clear (PtTextView *self)
{
  GtkTextBuffer *buffer;

  g_return_if_fail (PT_IS_TEXT_VIEW (self));

  buffer = GTK_TEXT_BUFFER (self->buffer);
  gtk_text_buffer_begin_irreversible_action (buffer);
  gtk_text_buffer_set_text (buffer, "", 0);
  gtk_text_buffer_end_irreversible_action (buffer);
  gtk_text_buffer_set_modified (buffer, FALSE);

  pt_text_view_set_text_file (self, NULL);
  pt_text_view_set_audio_file (self, NULL);
}

/**
 * pt_text_view_get_is_modified:
 * @self: a `PtTextView`
 *
 * Retrieves whether the view was modified.
 *
 * Returns: %TRUE if the text view was modified since it was saved the last time.
 */
gboolean
pt_text_view_get_is_modified (PtTextView *self)
{
  g_return_val_if_fail (PT_IS_TEXT_VIEW (self), FALSE);

  return gtk_text_buffer_get_modified (GTK_TEXT_BUFFER (self->buffer));
}

static void
pt_text_view_set_property (GObject      *object,
                           unsigned int  prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
  PtTextView *self = PT_TEXT_VIEW (object);

  switch (prop_id)
    {
    case PROP_TEXT_FILE:
      pt_text_view_set_text_file (self, g_value_get_object (value));
      break;

    case PROP_AUDIO_FILE:
      pt_text_view_set_audio_file (self, g_value_get_object (value));
      break;

    case PROP_TIMESTAMPS_VISIBLE:
      pt_text_view_set_timestamps_visible (self, g_value_get_boolean (value));
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
pt_text_view_get_property (GObject     *object,
                           unsigned int prop_id,
                           GValue      *value,
                           GParamSpec  *pspec)
{
  PtTextView *self = PT_TEXT_VIEW (object);

  switch (prop_id)
    {
    case PROP_TEXT_FILE:
      g_value_set_object (value, self->text);
      break;

    case PROP_AUDIO_FILE:
      g_value_set_object (value, self->audio);
      break;

    case PROP_HAS_TIMESTAMPS:
      g_value_set_boolean (value, g_queue_get_length (&self->timestamps) > 0);
      break;

    case PROP_TIMESTAMPS_VISIBLE:
      g_value_set_boolean (value, self->timestamps_visible);
      break;

    case PROP_IS_MODIFIED:
      g_value_set_boolean (value, pt_text_view_get_is_modified (self));
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
      break;
    }
}

static void
pt_text_view_dispose (GObject *object)
{
  PtTextView *self = PT_TEXT_VIEW (object);

  g_clear_object (&self->buffer);
  g_clear_object (&self->css_provider);
  g_clear_pointer (&self->font_desc, pango_font_description_free);
  g_queue_clear (&self->timestamps);
  g_clear_object (&self->audio);
  g_clear_object (&self->text);

  G_OBJECT_CLASS (pt_text_view_parent_class)->dispose (object);
}

static void
pt_text_view_init (PtTextView *self)
{
  AdwStyleManager    *style_manager;
  GdkDisplay         *display;
  GtkEventController *controller;
  const char         *font;

  self->buffer = pt_text_buffer_new (NULL);
  gtk_text_view_set_buffer (GTK_TEXT_VIEW (self), GTK_TEXT_BUFFER (self->buffer));
  g_signal_connect (self->buffer, "insert-timestamp-button", G_CALLBACK (insert_timestamp_button_cb), self);
  g_signal_connect (self->buffer, "delete-range", G_CALLBACK (delete_range_cb), self);
  g_signal_connect (self->buffer, "modified-changed", G_CALLBACK (modified_changed_cb), self);

  self->hypothesis = FALSE;

  /* Controllers */
  controller = gtk_event_controller_key_new ();
  g_signal_connect (controller, "key-pressed", G_CALLBACK (key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);

  /*controller = gtk_event_controller_motion_new ();
  g_signal_connect (controller, "motion", G_CALLBACK (motion_cb), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);*/

  controller = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  gtk_event_controller_set_propagation_phase (controller, GTK_PHASE_CAPTURE);
  g_signal_connect (controller, "scroll", G_CALLBACK (on_scroll_scrolled_cb), self);
  gtk_widget_add_controller (GTK_WIDGET (self), controller);

  /* CSS */
  self->css_provider = gtk_css_provider_new ();
  g_signal_connect (self->css_provider, "parsing-error", G_CALLBACK (css_parsing_error), NULL);

  display = gdk_display_get_default ();
  gtk_style_context_add_provider_for_display (display, GTK_STYLE_PROVIDER (self->css_provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_SETTINGS);

  gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (self), GTK_WRAP_WORD);

  style_manager = adw_style_manager_get_default ();
  font = adw_style_manager_get_document_font_name (style_manager);
  self->font_desc = pango_font_description_from_string (font);
  g_signal_connect_object (style_manager,
                           "notify::document-font-name",
                           G_CALLBACK (on_notify_document_font_name_cb),
                           self,
                           G_CONNECT_SWAPPED);

  /* Hypothesis tag with dimmed foreground color, depending on dark style */
  self->hypothesis_tag = gtk_text_buffer_create_tag (GTK_TEXT_BUFFER (self->buffer),
                                                     "hypothesis", NULL);
  on_notify_dark_cb (self, NULL, style_manager);
  g_signal_connect_object (style_manager,
                           "notify::dark",
                           G_CALLBACK (on_notify_dark_cb),
                           self,
                           G_CONNECT_SWAPPED);
}

static void
pt_text_view_class_init (PtTextViewClass *klass)
{
  GObjectClass     *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass   *widget_class = GTK_WIDGET_CLASS (klass);
  GtkTextViewClass *text_view_class = GTK_TEXT_VIEW_CLASS (klass);

  object_class->get_property = pt_text_view_get_property;
  object_class->set_property = pt_text_view_set_property;
  object_class->dispose = pt_text_view_dispose;

  widget_class->size_allocate = pt_text_view_size_allocate;

  text_view_class->copy_clipboard = pt_text_view_copy_clipboard;
  text_view_class->cut_clipboard = pt_text_view_cut_clipboard;
  text_view_class->paste_clipboard = pt_text_view_paste_clipboard;

  gtk_widget_class_install_action (widget_class, "view.zoom-in", NULL, pt_text_view_action_zoom);
  gtk_widget_class_install_action (widget_class, "view.zoom-out", NULL, pt_text_view_action_zoom);
  gtk_widget_class_install_action (widget_class, "view.zoom-default", NULL, pt_text_view_action_zoom);

  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_plus, GDK_CONTROL_MASK, "view.zoom-in", NULL);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_KP_Add, GDK_CONTROL_MASK, "view.zoom-in", NULL);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_minus, GDK_CONTROL_MASK, "view.zoom-out", NULL);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_KP_Subtract, GDK_CONTROL_MASK, "view.zoom-out", NULL);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_0, GDK_CONTROL_MASK, "view.zoom-default", NULL);

  gtk_widget_class_set_css_name (widget_class, "pt_textview");

  /**
   * PtTextView:text:
   *
   * #GFile of the text document that was loaded and is saved to or %NULL if there is none.
   */
  properties[PROP_TEXT_FILE] =
      g_param_spec_object ("text", NULL, NULL,
                           G_TYPE_FILE,
                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

  /**
   * PtTextView:audio:
   *
   * #GFile of the audio file that is currently loaded.
   */
  properties[PROP_AUDIO_FILE] =
      g_param_spec_object ("audio", NULL, NULL,
                           G_TYPE_FILE,
                           G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

  /**
   * PtTextView:has-timestamps:
   *
   * If true, there is at least one timestamp in the view.
   */
  properties[PROP_HAS_TIMESTAMPS] =
      g_param_spec_boolean ("has-timestamps", NULL, NULL,
                            TRUE,
                            G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  /**
   * PtTextView:timestamps-visible:
   *
   * If true, timestamps are shown in the view, if false, they are hidden.
   */
  properties[PROP_TIMESTAMPS_VISIBLE] =
      g_param_spec_boolean ("timestamps-visible", NULL, NULL,
                            TRUE,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

  /**
   * PtTextView:is-modified:
   *
   * Whether the text was modified. If true, the saved document and the current text are not
   * identical.
   */
  properties[PROP_IS_MODIFIED] =
      g_param_spec_boolean ("is-modified", NULL, NULL,
                            FALSE,
                            G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPS, properties);
}

/**
 * pt_text_view_new:
 *
 * Creates a new `PtTextView`.
 *
 * Returns: a newly created `PtTextView`.
 */
PtTextView *
pt_text_view_new (void)
{
  return g_object_new (PT_TYPE_TEXT_VIEW, NULL);
}
