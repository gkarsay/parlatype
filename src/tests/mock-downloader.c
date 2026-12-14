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

#include "mock-downloader.h"

#include "parlatype.h"

#include <gio/gio.h>

struct _PtMockDownloader
{
  GObject  parent_instance;
  gboolean succeed;
  char    *url;
  guint64  size;
  char    *config_id;
};

enum
{
  PROP_0,
  PROP_SUCCEED,
  PROP_URL,
  PROP_SIZE,
  N_PROPERTIES,
  PROP_CONFIG_ID
};

static GParamSpec *obj_properties[N_PROPERTIES];
static void        pt_mock_downloader_iface_init (PtDownloaderInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PtMockDownloader, pt_mock_downloader, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (PT_TYPE_DOWNLOADER, pt_mock_downloader_iface_init))

static gboolean
pt_mock_downloader_download_finish (PtDownloader *self,
                                    GAsyncResult *result,
                                    GError      **error)
{
  return g_task_propagate_boolean (G_TASK (result), error);
}

static void
pt_mock_downloader_download (GTask        *task,
                             gpointer      source_object,
                             gpointer      task_data,
                             GCancellable *cancellable)
{
  PtMockDownloader *self = PT_MOCK_DOWNLOADER (source_object);

  if (self->succeed)
    {
      g_task_return_boolean (task, TRUE);
    }
  else
    {
      g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED,
                               "Mock error message");
    }
}

static void
pt_mock_downloader_download_async (PtDownloader       *self,
                                   GCancellable       *cancellable,
                                   GAsyncReadyCallback callback,
                                   gpointer            user_data)
{
  GTask *task;

  task = g_task_new (self, cancellable, callback, user_data);
  g_task_run_in_thread (task, pt_mock_downloader_download);
  g_object_unref (task);
}

static void
pt_mock_downloader_finalize (GObject *object)
{
  PtMockDownloader *self = PT_MOCK_DOWNLOADER (object);

  g_free (self->url);
  g_free (self->config_id);

  G_OBJECT_CLASS (pt_mock_downloader_parent_class)->finalize (object);
}

static void
pt_mock_downloader_set_property (GObject      *object,
                                 unsigned int  property_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
  PtMockDownloader *self = PT_MOCK_DOWNLOADER (object);

  switch (property_id)
    {
    case PROP_SUCCEED:
      self->succeed = g_value_get_boolean (value);
      break;
    case PROP_URL:
      self->url = g_value_dup_string (value);
      break;
    case PROP_SIZE:
      self->size = g_value_get_uint64 (value);
      break;
    case PROP_CONFIG_ID:
      self->config_id = g_value_dup_string (value);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
pt_mock_downloader_get_property (GObject     *object,
                                 unsigned int property_id,
                                 GValue      *value,
                                 GParamSpec  *pspec)
{
  PtMockDownloader *self = PT_MOCK_DOWNLOADER (object);

  switch (property_id)
    {
    case PROP_SUCCEED:
      g_value_set_boolean (value, self->succeed);
      break;
    case PROP_URL:
      g_value_set_string (value, self->url);
      break;
    case PROP_SIZE:
      g_value_set_uint64 (value, self->size);
      break;
    case PROP_CONFIG_ID:
      g_value_set_string (value, self->config_id);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
      break;
    }
}

static void
pt_mock_downloader_iface_init (PtDownloaderInterface *iface)
{
  iface->download_async = pt_mock_downloader_download_async;
  iface->download_finish = pt_mock_downloader_download_finish;
}

static void
pt_mock_downloader_init (PtMockDownloader *self)
{
}

static void
pt_mock_downloader_class_init (PtMockDownloaderClass *klass)
{
  GObjectClass *object_class = (GObjectClass *) klass;

  object_class->set_property = pt_mock_downloader_set_property;
  object_class->get_property = pt_mock_downloader_get_property;
  object_class->finalize = pt_mock_downloader_finalize;

  g_object_class_override_property (object_class, PROP_CONFIG_ID, "config-id");

  obj_properties[PROP_SUCCEED] =
      g_param_spec_boolean (
          "succeed", NULL, NULL,
          TRUE,
          G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

  obj_properties[PROP_URL] =
      g_param_spec_string (
          "url", NULL, NULL,
          NULL,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

  obj_properties[PROP_SIZE] =
      g_param_spec_uint64 (
          "size", NULL, NULL,
          0, G_MAXUINT64, 0,
          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (
      G_OBJECT_CLASS (klass),
      N_PROPERTIES,
      obj_properties);
}

PtMockDownloader *
pt_mock_downloader_new (void)
{
  return g_object_new (PT_TYPE_MOCK_DOWNLOADER, NULL);
}

G_MODULE_EXPORT void
pt_mock_downloader_register_types (PeasObjectModule *module)
{
  peas_object_module_register_extension_type (module,
                                              PT_TYPE_DOWNLOADER,
                                              PT_TYPE_MOCK_DOWNLOADER);
}
