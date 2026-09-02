#!/usr/bin/env python3
"""serve.py [-p PORT] [-n] DIR -- put build/web/ on http://localhost:4199/ and open it.

`make serve' at the top of the tree runs this over build/web/, which `make web'
assembles.  It is a static server and nothing more: the site holds no
SharedArrayBuffer, so it needs no COOP/COEP headers and any dumb file server
will do.

Two things `python3 -m http.server' does not do, and they are the reason this
file exists.  It answers 304 from Last-Modified, so a second `make web' can
leave the tab on the previous rootfs.zip -- an old Unix with no sign of why; and
it leaves you to open the browser yourself.
"""

import argparse
import functools
import sys
import webbrowser
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

PORT = 4199


class Handler(SimpleHTTPRequestHandler):
    def end_headers(self):
        # Never a 304: a rebuilt rootfs.zip must reach the tab on a reload.
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("dir", metavar="DIR", help="directory to serve")
    p.add_argument("-p", "--port", type=int, default=PORT,
                   help=f"port to listen on (default {PORT})")
    p.add_argument("-n", "--no-browser", action="store_true",
                   help="do not open a browser")
    args = p.parse_args()

    handler = functools.partial(Handler, directory=args.dir)
    try:
        # Threaded: the page fetches the modules, kernel.wasm and a 3 MB zip,
        # and its workers fetch beside the main thread.
        httpd = ThreadingHTTPServer(("", args.port), handler)
    except OSError as e:
        sys.exit(f"serve.py: port {args.port} is busy ({e.strerror})")

    url = f"http://localhost:{args.port}/"
    print(f"Serving {args.dir} at {url}")
    # The socket is bound and listening, so a request now queues until below.
    if not args.no_browser:
        webbrowser.open(url)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
