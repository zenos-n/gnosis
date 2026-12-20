#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check false form warnings and real beforeunload protection in a private GTK browser."""
import argparse
import http.server
import os
from pathlib import Path
import resource
import signal
import subprocess
import tempfile
import threading

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--browser', required=True)
parser.add_argument('--probe', required=True)
parser.add_argument('--xvfb', default='Xvfb')
parser.add_argument('--log', default='/tmp/gnosis-form-confirmation.log')
args = parser.parse_args()
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.end_headers()
        self.wfile.write(b"""<!doctype html><title>Form confirmation fixture</title>
<button style="width:200px;height:80px">Edit</button>
<textarea></textarea><input type="email"><input type="password"><input type="checkbox">
<input style="display:none"><textarea style="display:none"></textarea>
<script>
// Autofill/script population and an autosaved editor must not imply unsaved work.
for (const field of document.querySelectorAll('input,textarea')) {
  if (field.type==='checkbox') field.checked=true;
  else field.value='populated and already saved '.repeat(5);
}
window.fixtureToken=crypto.randomUUID(); window.fixtureReady=true;
</script>""")

    def log_message(self, *_args):
        pass


server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
with tempfile.TemporaryDirectory(prefix='gnosis-form-confirmation-') as directory, open(args.log, 'w') as log:
    root = Path(directory)
    env = dict(os.environ, GDK_BACKEND='x11', GSK_RENDERER='cairo',
               GSETTINGS_BACKEND='memory', GTK_A11Y='none',
               GNOSIS_FORM_FIXTURE_BASE=f'http://127.0.0.1:{server.server_port}')
    for key, name in [('HOME', 'home'), ('XDG_CONFIG_HOME', 'config'), ('XDG_DATA_HOME', 'data'),
                      ('XDG_STATE_HOME', 'state'), ('XDG_CACHE_HOME', 'cache'), ('XDG_RUNTIME_DIR', 'runtime')]:
        path = root / name
        path.mkdir(mode=0o700)
        env[key] = str(path)
    for key in ['WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'SESSION_MANAGER', 'LD_LIBRARY_PATH',
                'LD_PRELOAD', 'GI_TYPELIB_PATH', 'GSETTINGS_SCHEMA_DIR', 'G_DEBUG']:
        env.pop(key, None)
    bus = root / 'bus.conf'
    bus.write_text('<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen>'
                   '<auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/>'
                   '<allow receive_sender="*"/><allow own="*"/></policy></busconfig>')
    display = subprocess.Popen([args.xvfb, '-displayfd', '1', '-screen', '0', '1280x960x24',
                                '-nolisten', 'tcp'], stdout=subprocess.PIPE, stderr=log, text=True, env=env)
    process = None
    try:
        number = display.stdout.readline().strip()
        assert number.isdigit(), 'Xvfb failed to start'
        env['DISPLAY'] = f':{number}'
        command = ['dbus-run-session', f'--config-file={bus}', '--', 'env',
                   f'LD_PRELOAD={Path(args.probe).resolve()}', args.browser, f'--profile={root / "profile"}']
        command.append(f'http://127.0.0.1:{server.server_port}/fixture')
        process = subprocess.Popen(command, env=env, stdout=log, stderr=log, start_new_session=True)
        status = process.wait(timeout=65)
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
print('\n'.join(line for line in output.splitlines() if 'FORM_CONFIRMATION_' in line))
assert status == 0 and 'FORM_CONFIRMATION_PASS' in output, f'Native probe failed; see {args.log}'
