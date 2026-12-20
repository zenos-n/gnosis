#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check native attachment downloads through the real GTK manager in an isolated profile."""
import argparse
import http.server
import html
import zipfile
import os
from pathlib import Path
import resource
import signal
import shutil
import subprocess
import tempfile
import threading

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--browser', required=True)
parser.add_argument('--probe', required=True)
parser.add_argument('--xvfb', default='Xvfb')
parser.add_argument('--xdotool', default='xdotool')
parser.add_argument('--private', action='store_true')
parser.add_argument('--public-url', help='Also download an optional real ZIP into the disposable HOME')
parser.add_argument('--log', default='/tmp/gnosis-download.log')
args = parser.parse_args()
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith('/file'):
            self.send_response(200)
            self.send_header('Content-Type', 'application/zip')
            self.send_header('Content-Length', '23')
            self.end_headers()
            self.wfile.write(b'gnosis-download-fixture')
        elif self.path == '/redirect':
            self.send_response(302)
            self.send_header('Location', f'http://localhost:{self.server.server_port}/file-redirect')
            self.end_headers()
        else:
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.end_headers()
            self.wfile.write(f'''<!doctype html><title>Download fixture</title>
                <a id="public" target="_blank" href="{html.escape(args.public_url or "", quote=True)}">public</a>
                <a id="same" href="/file-same">same</a>
                <a id="cross" href="http://localhost:{self.server.server_port}/file-cross">cross</a>
                <a id="redirect" href="/redirect">redirect</a>
                <a id="blank" target="_blank" href="/file-blank">blank</a>
                <a id="iframe" onclick="let f=document.createElement('iframe');f.src='/file-iframe';document.body.append(f)">iframe</a>
                <a id="blob" download="fixture.zip">blob</a>
                <script>document.getElementById('blob').href=URL.createObjectURL(new Blob(['gnosis-download-fixture'],{{type:'application/zip'}}));</script>
                '''.encode())
    def log_message(self, *_args):
        pass


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
with tempfile.TemporaryDirectory(prefix='gnosis-download-') as directory, open(args.log, 'w') as log:
    root = Path(directory)
    display = subprocess.Popen([args.xvfb, '-displayfd', '1', '-screen', '0', '1280x960x24',
                                '-nolisten', 'tcp'], stdout=subprocess.PIPE, stderr=log, text=True)
    process = None
    try:
        number = display.stdout.readline().strip()
        assert number.isdigit(), 'Xvfb failed to start'
        bus = root / 'bus.conf'
        bus.write_text('<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen>'
                       '<auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/>'
                       '<allow receive_sender="*"/><allow own="*"/></policy></busconfig>')
        env = dict(os.environ, DISPLAY=f':{number}', GDK_BACKEND='x11', GSK_RENDERER='cairo',
                   GSETTINGS_BACKEND='memory', GTK_A11Y='none', GNOSIS_XDOTOOL=shutil.which(args.xdotool) or args.xdotool)
        for key, name in [('HOME', 'home'), ('XDG_CONFIG_HOME', 'config'), ('XDG_DATA_HOME', 'data'),
                          ('XDG_STATE_HOME', 'state'), ('XDG_CACHE_HOME', 'cache'), ('XDG_RUNTIME_DIR', 'runtime')]:
            path = root / name
            path.mkdir(mode=0o700)
            env[key] = str(path)
        for key in ['WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'SESSION_MANAGER']:
            env.pop(key, None)
        if args.public_url:
            env['GNOSIS_PUBLIC_DOWNLOAD'] = '1'
        command = ['dbus-run-session', f'--config-file={bus}', '--', 'env',
                   f'LD_PRELOAD={Path(args.probe).resolve()}', args.browser, f'--profile={root / "profile"}']
        if args.private:
            command.append('--incognito-mode')
        command.append(f'http://127.0.0.1:{server.server_port}/')
        process = subprocess.Popen(command, env=env, stdout=log, stderr=log, start_new_session=True)
        status = process.wait(timeout=65)
        if args.public_url and status == 0:
            assert zipfile.is_zipfile(root / "home/download-public"), "Public response is not a complete ZIP"
    finally:
        if process is not None:
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        display.terminate()
        display.wait(timeout=5)
        server.shutdown()
output = Path(args.log).read_text()
print('\n'.join(line for line in output.splitlines() if 'DOWNLOAD_' in line))
assert status == 0 and 'DOWNLOAD_PASS' in output, f'Native probe failed; see {args.log}'
