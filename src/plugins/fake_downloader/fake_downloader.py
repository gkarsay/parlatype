# Copyright 2026 Gabor Karsay <gabor.karsay@gmx.at>
#
# This program is free software: you can redistribute it and/or
# modify it under the terms of the GNU General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
# See the GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License along
# with this program.  If not, see <http://www.gnu.org/licenses/>.

import gi
import os
import time
from urllib.parse import urlparse

gi.require_version('Pt', '4')

from gi.repository import GObject
from gi.repository import GLib
from gi.repository import Gio
from gi.repository import Pt

class FakeDownloader(GObject.Object, Pt.Downloader):

    config_id: str = GObject.Property(type=str)
    url: str = GObject.Property(type=str)
    sha256: str = GObject.Property(type=str)
    size: int = GObject.Property(type=GObject.TYPE_UINT64)
    current: int = GObject.Property(type=GObject.TYPE_UINT64)
    delay_per_percent: float = GObject.Property(type=float)
    fail_at_percent: int = GObject.Property(type=int)

    dest_folder: str
    dest: str
    cancellable: Gio.Cancellable
    last_progress: float = 0.0

    def progress(self, *args):
        pass

    def set_current_idle(self, value):
        self.current = value
        return GLib.SOURCE_REMOVE

    def set_current(self, value):
        GLib.idle_add(self.set_current_idle, value,
                      priority=GLib.PRIORITY_DEFAULT)

    def progress_cb(self):
        time.sleep(self.delay_per_percent)
        new_current = self.current + self.size / 100
        if new_current > self.size:
            self.set_current(self.size)
        else:
            self.set_current(new_current)

        return 0

    def download(self, task, other_self, user_data, cancellable):
        while (self.current < self.size):
            if 100 * self.current / self.size >= self.fail_at_percent:
                error = GLib.Error("A fake error occurred", "g-io-error-quark", Gio.IOErrorEnum.FAILED)
                task.return_error(error)
                return
            self.progress_cb()
            if Gio.Cancellable.is_cancelled(self.cancellable):
                task.return_boolean(False)
                return

        task.return_boolean(True)

    def do_download_finish(self, result):
        return result.propagate_boolean()

    def do_download_async(self, cancellable, callback, userdata):
        self.cancellable = cancellable
        task = Gio.Task.new(self, cancellable, callback)

        try:
            datadir = GLib.get_user_data_dir()
            file_name = os.path.basename(urlparse(self.url).path)
            self.dest_folder = os.path.join(datadir, 'parlatype', self.config_id)
            os.makedirs(self.dest_folder, exist_ok=True)
            self.dest = os.path.join(self.dest_folder, file_name)
            open(self.dest,'a')
        except Exception as e:
            error = GLib.Error(str(e), "g-io-error-quark", Gio.IOErrorEnum.FAILED)
            task.return_error(error)
            return

        task.run_in_thread(self.download)
