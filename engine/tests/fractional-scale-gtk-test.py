#!/usr/bin/env python3
"""Check actual Brave raster buffers on a private fractional-scale Mutter display."""
import argparse
import http.server
import os
from pathlib import Path
import re
import resource
import signal
import subprocess
import sys
import tempfile
import threading
import time

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--gnosis', required=True, type=Path)
mode = p.add_mutually_exclusive_group(required=True)
mode.add_argument('--probe', type=Path)
mode.add_argument('--check-crop', action='store_true', help='Check native page sampling at 150% using gdctl beside Mutter')
p.add_argument('--mutter', required=True, type=Path)
p.add_argument('--log', type=Path, default=Path('/tmp/gnosis-fractional-scale.log'))
p.add_argument('--inside', action='store_true', help=argparse.SUPPRESS)
a = p.parse_args()
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
if not a.inside:
    with tempfile.TemporaryDirectory(prefix='gnosis-fractional-') as directory, a.log.open('w') as log:
        root = Path(directory)
        (root / 'runtime').mkdir(mode=0o700)
        (root / 'home').mkdir(mode=0o700)
        config = root / 'bus.conf'
        config.write_text('<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>'
                          '<policy context="default"><allow send_destination="*"/><allow receive_sender="*"/>'
                          '<allow own="*"/></policy></busconfig>')
        env = dict(os.environ, HOME=str(root / 'home'), XDG_RUNTIME_DIR=str(root / 'runtime'),
                   XDG_CONFIG_HOME=str(root / 'config'), XDG_DATA_HOME=str(root / 'data'),
                   XDG_CACHE_HOME=str(root / 'cache'), GSETTINGS_BACKEND='keyfile',
                   GDK_BACKEND='wayland', GTK_A11Y='none', WAYLAND_DISPLAY='fractional-test')
        for key in ('DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'LD_PRELOAD'):
            env.pop(key, None)
        proc = subprocess.Popen(['dbus-run-session', '--config-file=' + str(config), '--', sys.executable,
                                 str(Path(__file__).resolve()), *sys.argv[1:], '--inside'],
                                env=env, stdout=log, stderr=log, start_new_session=True)
        try:
            result = proc.wait(timeout=120)
        finally:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            proc.wait(timeout=5)
    if result or 'FRACTIONAL_SCALE_PASS' not in a.log.read_text():
        raise SystemExit(f'Fractional-scale regression failed; see {a.log}')
    if a.check_crop:
        print('FRACTIONAL_SCALE_PASS: whole-pixel native page crop at 150%')
        raise SystemExit(0)
    print('FRACTIONAL_SCALE_PASS: actual buffers at100/150/166.67/200/125/100%, live transitions')
    raise SystemExit(0)

def check_crop(command):
    # The private virtual display is the only output on this session bus.
    subprocess.run([str(a.mutter.with_name('gdctl')), 'set', '-L', '-M', 'Meta-0',
                    '--scale', '1.5', '--primary'], check=True)
    destinations = {}
    with subprocess.Popen(command, env=dict(os.environ, WAYLAND_DEBUG='client')) as browser:
        try:
            with a.log.open(errors='replace') as trace:
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline and browser.poll() is None:
                    line = trace.readline()
                    if not line:
                        time.sleep(.02)
                        continue
                    match = re.search(r'wp_viewport#(\d+)\.set_(destination|source)\(([^)]+)\)', line)
                    if not match:
                        continue
                    viewport, kind, args = match.groups()
                    values = tuple(map(float, args.split(',')))
                    if kind == 'destination':
                        destinations[viewport] = values
                        continue
                    x, y, width, height = values
                    if width < 600 or height < 400 or viewport not in destinations:
                        continue  # Ignore the solid background and small popups.
                    w, h = destinations[viewport]
                    if (width, height) != (w * 1.5, h * 1.5):
                        continue  # Wait for the native-density page.
                    if not x.is_integer() or not y.is_integer():
                        raise AssertionError(f'Fractional page source at 150%: {values}')
                    print('FRACTIONAL_SCALE_PASS native page crop', values, flush=True)
                    return
            raise AssertionError('No native 150% page subsurface seen')
        finally:
            if browser.poll() is None:
                browser.terminate()
                try:
                    browser.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    browser.kill()

compositor = subprocess.Popen([str(a.mutter), '--headless', '--wayland', '--no-x11',
                               '--virtual-monitor', '3840x2160', '--wayland-display', 'fractional-test'])
class Fixture(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b'<!doctype html><meta charset=utf-8><title>Fractional scaling fixture</title><style>body{font:16px sans-serif;background:white;color:black}button,input,select{font:inherit}</style><h1>Native resolution</h1><p>Sharp text at fractional scale: ABC abc 0123456789.</p><input value="Text input"><button>Button</button><select><option>Native menu</option><option>Second option</option></select>'
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *_): pass
server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Fixture)
threading.Thread(target=server.serve_forever, daemon=True).start()
try:
    for _ in range(100):
        assert compositor.poll() is None, 'Private Mutter exited'
        if (Path(os.environ['XDG_RUNTIME_DIR']) / 'fractional-test').is_socket():
            break
        time.sleep(.1)
    else:
        raise AssertionError('Private Wayland display unavailable')
    command = [str(a.gnosis.resolve()), '--incognito-mode',
               '--profile=' + str(Path(os.environ['XDG_DATA_HOME']) / 'profile'),
               f'http://127.0.0.1:{server.server_port}/fractional.html']
    if a.check_crop:
        check_crop(command)
    else:
        env = dict(os.environ, LD_PRELOAD=str(a.probe.resolve()), GNOSIS_FRACTIONAL_TEST='1')
        subprocess.run(command, env=env, check=True, timeout=100)
finally:
    server.shutdown()
    compositor.terminate()
    compositor.wait(timeout=5)
