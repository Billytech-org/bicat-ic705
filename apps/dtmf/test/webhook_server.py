#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
"""A stand-in webhook (Home Assistant / Node-RED style) for DTMF.APP tests: http.server on 127.0.0.1:PORT (or
--bind ADDR), every request appended as one JSON line to LOG (method, path, headers, body); /api/webhook/* and /ping
answer 200, /missing 404, anything else 200.   webhook_server.py PORT LOG [--bind ADDR]"""
import http.server, json, sys
PORT, LOG = int(sys.argv[1]), sys.argv[2]
BIND = sys.argv[sys.argv.index('--bind') + 1] if '--bind' in sys.argv else '127.0.0.1'


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def _do(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n).decode('latin1') if n else ''
        with open(LOG, 'a') as f:
            f.write(json.dumps({'method': self.command, 'path': self.path, 'version': self.request_version,
                                'headers': dict(self.headers), 'body': body}) + '\n')
        code = 404 if self.path.startswith('/missing') else 200
        out = b'{"ok":true}' if code == 200 else b'{}'
        self.send_response(code); self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(out))); self.send_header('Connection', 'close'); self.end_headers()
        self.wfile.write(out)
    do_GET = do_POST = _do

    def log_message(self, *a): pass


http.server.ThreadingHTTPServer((BIND, PORT), H).serve_forever()
