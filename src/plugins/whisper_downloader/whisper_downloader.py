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
import pycurl
import hashlib
import os
from urllib.parse import urlparse

gi.require_version('Pt', '4')

from gi.repository import GObject
from gi.repository import GLib
from gi.repository import Gio
from gi.repository import Pt

def _(message):
    return GLib.dgettext('parlatype', message)

class WhisperDownloader(GObject.Object, Pt.Downloader):

    config_id: str = GObject.Property(type=str)
    url: str = GObject.Property(type=str)
    sha256: str = GObject.Property(type=str)
    size: int = GObject.Property(type=GObject.TYPE_UINT64)
    current: int = GObject.Property(type=GObject.TYPE_UINT64)

    dest_folder: str
    dest: str
    cancellable: Gio.Cancellable
    offset: int

    def progress(self, *args):
        pass

    def set_current_idle(self, value):
        self.current = value
        return GLib.SOURCE_REMOVE

    def set_current(self, value):
        GLib.idle_add(self.set_current_idle, value,
                      priority=GLib.PRIORITY_DEFAULT)

    def progress_cb(self, download_total, download_done, upload_t, upload_d):
        if Gio.Cancellable.is_cancelled(self.cancellable):
            return 1

        combined_download = self.offset + download_done
        if combined_download - self.current > 64000:
            self.set_current(combined_download)

        return 0

    def download(self, task, other_self, user_data, cancellable):

        # https://pycurl.github.io/docs/latest/quickstart.html
        # https://curl.se/libcurl/c/easy_setopt_options.html

        tempfile = self.dest + '.part'
        try:
            self.offset = os.path.getsize(tempfile) if os.path.exists(tempfile) else 0
            if self.offset > self.size:
                os.remove(tempfile)
                self.offset = 0;
            self.set_current(self.offset)

            with open(tempfile, 'ab') as file:
                c = pycurl.Curl()
                try:
                    c.setopt(c.URL, self.url)
                    c.setopt(c.FOLLOWLOCATION, True)
                    c.setopt(c.FAILONERROR, True)
                    c.setopt(c.NOPROGRESS, False)
                    c.setopt(c.XFERINFOFUNCTION, self.progress_cb)
                    c.setopt(c.MAXFILESIZE_LARGE, self.size)
                    c.setopt(c.WRITEDATA, file)
                    if self.offset:
                        c.setopt(c.RESUME_FROM_LARGE, self.offset)
                    c.perform()
                finally:
                    c.close()

            self.set_current(self.size)

            if not self.checksum(tempfile):
                raise ValueError(_("Checksum doesn’t match"))

            os.replace(tempfile, self.dest)
        except Exception as e:
            if isinstance(e, pycurl.error):
                message = e.args[1]
            else:
                message = str(e)
            error = GLib.Error(message, "g-io-error-quark", Gio.IOErrorEnum.FAILED)
            task.return_error(error)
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
            if not file_name:
                # Translators: {} is replaced with a download URL
                raise ValueError(_("No file name in URL {}.").format(self.url))
            self.dest_folder = os.path.join(datadir, 'parlatype', self.config_id)
            os.makedirs(self.dest_folder, exist_ok=True)
            self.dest = os.path.join(self.dest_folder, file_name)
        except Exception as e:
            error = GLib.Error(str(e), "g-io-error-quark", Gio.IOErrorEnum.FAILED)
            task.return_error(error)
            return

        task.run_in_thread(self.download)

    def checksum(self, path):
        h = hashlib.sha256()
        with open(path, 'rb') as file:
            while True:
                data = file.read(4096)
                if len(data) == 0:
                    break
                else:
                    h.update(data)
        return self.sha256 == h.hexdigest()
