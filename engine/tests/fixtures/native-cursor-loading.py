#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Local pending-resource fixture for GNOSIS_CURSOR_LOADING=1; no user data."""
import argparse
import http.server
import threading


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == '/pending-image':
            # Keep the source usable but loading throughout the native probe.
            threading.Event().wait(90)
            body, content_type = b'', 'image/png'
        else:
            body = b'<!doctype html><title>Middle-click fixture</title>'
            if self.path == '/':
                body += b'<img src="/pending-image">'
            content_type = 'text/html'
        self.send_response(200)
        self.send_header('Content-Type', content_type)
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *_args):
        pass


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=18473)
    args = parser.parse_args()
    http.server.ThreadingHTTPServer(('127.0.0.1', args.port), Handler).serve_forever()
