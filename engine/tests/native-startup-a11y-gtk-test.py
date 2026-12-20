#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A refused accessibility socket must not abort a production browser startup."""
import argparse
import os
from pathlib import Path
import resource
import signal
import socket
import subprocess
import tempfile
import time

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--browser', required=True)
p.add_argument('--probe', required=True)
p.add_argument('--xvfb', default='Xvfb')
p.add_argument('--mutter', help='Run on a private headless Wayland display instead of Xvfb')
p.add_argument('--renderer', help='Override the default GTK renderer (Xvfb defaults to cairo)')
p.add_argument('--new-tab', action='store_true', help='Launch with no URL, as from the desktop')
p.add_argument('--expect-abort', action='store_true')
p.add_argument('--fatal-criticals', action='store_true')
p.add_argument('--log', required=True)
a = p.parse_args()
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
with tempfile.TemporaryDirectory(prefix='gnosis-startup-a11y-') as directory, open(a.log, 'w') as log:
    root = Path(directory)
    env = dict(os.environ)
    for key, name in [('HOME', 'home'), ('XDG_CONFIG_HOME', 'config'), ('XDG_DATA_HOME', 'data'),
                      ('XDG_STATE_HOME', 'state'), ('XDG_CACHE_HOME', 'cache'), ('XDG_RUNTIME_DIR', 'runtime')]:
        path = root / name
        path.mkdir(mode=0o700)
        env[key] = str(path)
    for key in ['WAYLAND_DISPLAY', 'DBUS_SESSION_BUS_ADDRESS', 'SESSION_MANAGER', 'GTK_A11Y', 'NO_AT_BRIDGE', 'G_DEBUG', 'AT_SPI_BUS_ADDRESS', 'LD_LIBRARY_PATH', 'LD_PRELOAD', 'GI_TYPELIB_PATH', 'GSETTINGS_SCHEMA_DIR']:
        env.pop(key, None)
    dead = root / 'dead-accessibility.sock'
    listener = socket.socket(socket.AF_UNIX)
    listener.bind(str(dead))
    listener.close()
    env.pop('GSK_RENDERER', None)
    if a.renderer or not a.mutter:
        env['GSK_RENDERER'] = a.renderer or 'cairo'
    env.update(GDK_BACKEND='wayland' if a.mutter else 'x11', GSETTINGS_BACKEND='memory',
               GTK_A11Y='atspi', AT_SPI_BUS_ADDRESS=f'unix:path={dead}')
    if a.fatal_criticals:
        env['G_DEBUG'] = 'fatal-criticals'
    bus = root / 'bus.conf'
    bus.write_text('<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>'
                   '<policy context="default"><allow send_destination="*"/><allow receive_sender="*"/>'
                   '<allow own="*"/></policy></busconfig>')
    display_env = env
    display_bus = None
    if a.mutter:
        env.pop('DISPLAY', None)
        env.pop('WAYLAND_SOCKET', None)
        display_env = dict(env, GTK_A11Y='none')
        display_env.pop('G_DEBUG', None)
        display_command = [a.mutter, '--headless', '--wayland', '--no-x11',
                           '--virtual-monitor', '1280x960', '--wayland-display', 'gnosis-test']
    else:
        display_command = [a.xvfb, '-displayfd', '1', '-screen', '0', '1280x960x24', '-nolisten', 'tcp']
    display = None
    process = None
    try:
        if a.mutter:
            # Own Mutter directly so its session save finishes before HOME disappears.
            display_bus = subprocess.Popen(['dbus-daemon', f'--config-file={bus}', '--nofork',
                                            '--print-address=1'], stdout=subprocess.PIPE,
                                           stderr=log, env=display_env, text=True)
            display_env['DBUS_SESSION_BUS_ADDRESS'] = display_bus.stdout.readline().strip()
        display = subprocess.Popen(display_command, stdout=log if a.mutter else subprocess.PIPE,
                                   stderr=log, text=True, env=display_env)
        if a.mutter:
            deadline = time.monotonic() + 10
            while not (root / 'runtime' / 'gnosis-test').is_socket():
                if display.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError(f'Mutter did not start: {a.log}')
                time.sleep(0.01)
            env['WAYLAND_DISPLAY'] = 'gnosis-test'
        else:
            number = display.stdout.readline().strip()
            assert number.isdigit(), 'Xvfb did not start'
            env['DISPLAY'] = f':{number}'
        env['GNOSIS_STARTUP_A11Y_TEST'] = str(time.monotonic_ns() // 1000)
        urls = [] if a.new_tab else ['about:blank']
        process = subprocess.Popen(['dbus-run-session', f'--config-file={bus}', '--', 'env',
                                    f'LD_PRELOAD={Path(a.probe).resolve()}', a.browser,
                                    f'--profile={root / "profile"}', *urls],
                                   env=env, stdout=log, stderr=log, start_new_session=True)
        status = process.wait(timeout=30)
    finally:
        if process:
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        for child in (display, display_bus):
            if child:
                child.terminate()
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
output = Path(a.log).read_text()
assert 'Unable to connect to the accessibility bus' in output, f'Failure not reproduced: {a.log}'
if a.expect_abort:
    assert status != 0 and 'STARTUP_A11Y_PASS' not in output, f'Expected abort: {a.log}'
    print('STARTUP_A11Y_NEGATIVE_PASS refused accessibility socket abort reproduced')
else:
    print('\n'.join(line for line in output.splitlines() if 'STARTUP_A11Y_' in line))
    assert status == 0 and 'STARTUP_A11Y_PASS' in output, f'Browser did not recover: {a.log}'
