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
    env.update(GDK_BACKEND='x11', GSK_RENDERER='cairo', GSETTINGS_BACKEND='memory',
               GTK_A11Y='atspi', AT_SPI_BUS_ADDRESS=f'unix:path={dead}')
    if a.fatal_criticals:
        env['G_DEBUG'] = 'fatal-criticals'
    bus = root / 'bus.conf'
    bus.write_text('<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen><auth>EXTERNAL</auth>'
                   '<policy context="default"><allow send_destination="*"/><allow receive_sender="*"/>'
                   '<allow own="*"/></policy></busconfig>')
    display = subprocess.Popen([a.xvfb, '-displayfd', '1', '-screen', '0', '1280x960x24', '-nolisten', 'tcp'],
                               stdout=subprocess.PIPE, stderr=log, text=True, env=env)
    process = None
    try:
        number = display.stdout.readline().strip()
        assert number.isdigit(), 'Xvfb did not start'
        env['DISPLAY'] = f':{number}'
        env['GNOSIS_STARTUP_A11Y_TEST'] = str(time.monotonic_ns() // 1000)
        process = subprocess.Popen(['dbus-run-session', f'--config-file={bus}', '--', 'env',
                                    f'LD_PRELOAD={Path(a.probe).resolve()}', a.browser,
                                    f'--profile={root / "profile"}', 'about:blank'],
                                   env=env, stdout=log, stderr=log, start_new_session=True)
        status = process.wait(timeout=30)
    finally:
        if process:
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        display.terminate()
        display.wait(timeout=5)
output = Path(a.log).read_text()
assert 'Unable to connect to the accessibility bus' in output, f'Failure not reproduced: {a.log}'
if a.expect_abort:
    assert status != 0 and 'STARTUP_A11Y_PASS' not in output, f'Expected abort: {a.log}'
    print('STARTUP_A11Y_NEGATIVE_PASS refused accessibility socket abort reproduced')
else:
    print('\n'.join(line for line in output.splitlines() if 'STARTUP_A11Y_' in line))
    assert status == 0 and 'STARTUP_A11Y_PASS' in output, f'Browser did not recover: {a.log}'
