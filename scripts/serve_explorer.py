#!/usr/bin/env python3
#          Copyright Rein Halbersma 2026.
# Distributed under the Boost Software License, Version 1.0.
#    (See accompanying file LICENSE_1_0.txt or copy at
#          http://www.boost.org/LICENSE_1_0.txt)

"""The position explorer (explorer/) on this machine: serves the page at http://localhost:PORT/ and a store's probe files
under /store/ (only its dtm/ folder), with HTTP range requests, so that the page reads 4 KiB pages of the .dtm files and
never a whole file.

    python3 scripts/serve_explorer.py ~/projects/solving_6x6/build/international-6x6 [--port 8036]

Only localhost listens. Python's own http.server has no range requests, hence this small handler.
"""

import argparse
import http.server
import mimetypes
import os
import re
import socketserver
from pathlib import Path

EXPLORER = Path(__file__).resolve().parent.parent / 'explorer'


class Handler(http.server.BaseHTTPRequestHandler):
    store = None

    def resolve(self):
        path = self.path.split('?', 1)[0]
        if path.startswith('/store/'):
            rel = path[len('/store/'):]
            if not re.fullmatch(r'dtm/[0-9-]+\.dtm', rel):
                return None
            return self.store / rel
        rel = path.lstrip('/') or 'index.html'
        if not re.fullmatch(r'[A-Za-z0-9_.-]+', rel):
            return None
        return EXPLORER / rel

    def do_HEAD(self):
        self.serve(head=True)

    def do_GET(self):
        self.serve(head=False)

    def serve(self, head):
        f = self.resolve()
        if f is None or not f.is_file():
            self.send_error(404)
            return
        size = f.stat().st_size
        start, end, status = 0, size - 1, 200
        rng = self.headers.get('Range')
        if rng:
            m = re.fullmatch(r'bytes=(\d+)-(\d*)', rng.strip())
            if not m:
                self.send_error(416)
                return
            start = int(m.group(1))
            end = min(int(m.group(2)) if m.group(2) else size - 1, size - 1)
            if start > end:
                self.send_response(416)
                self.send_header('Content-Range', f'bytes */{size}')
                self.end_headers()
                return
            status = 206
        self.send_response(status)
        self.send_header('Content-Type', mimetypes.guess_type(f.name)[0] or 'application/octet-stream')
        self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Length', str(end - start + 1))
        self.send_header('Cache-Control', 'no-cache' if f.suffix in ('.html', '.js', '.css') else 'max-age=86400')
        if status == 206:
            self.send_header('Content-Range', f'bytes {start}-{end}/{size}')
        self.end_headers()
        if head:
            return
        with open(f, 'rb') as fh:
            fh.seek(start)
            self.wfile.write(fh.read(end - start + 1))

    def log_message(self, *args):
        pass


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('store', help='a store, e.g. ~/projects/solving_6x6/build/international-6x6 (its dtm/ folder is served)')
    ap.add_argument('--port', type=int, default=8036)
    a = ap.parse_args()
    Handler.store = Path(os.path.expanduser(a.store)).resolve()
    if not (Handler.store / 'dtm').is_dir():
        raise SystemExit(f'no dtm/ folder in {Handler.store}')
    with Server(('127.0.0.1', a.port), Handler) as httpd:
        print(f'explorer: http://localhost:{a.port}/  (store {Handler.store})', flush=True)
        httpd.serve_forever()


if __name__ == '__main__':
    main()
