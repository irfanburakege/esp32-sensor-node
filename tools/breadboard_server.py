"""Tiny local server for the breadboard page (docs/breadboard/).

Serves the page and lets it save layout.json back to disk, so the browser page
and git work on the same file.

Run:  python tools/breadboard_server.py      then open http://localhost:4310
(PlatformIO's bundled Python works: %USERPROFILE%\\.platformio\\penv\\Scripts\\python.exe)
"""
import functools
import http.server
import json
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "breadboard"))
LAYOUT = os.path.join(ROOT, "layout.json")


def format_layout(data):
    """Pretty JSON with one part/wire/log entry per line, so git diffs stay readable."""
    out = []
    for key, value in data.items():
        if isinstance(value, list) and value and all(isinstance(v, dict) for v in value):
            items = ",\n    ".join(json.dumps(v, ensure_ascii=False) for v in value)
            out.append(f'  {json.dumps(key)}: [\n    {items}\n  ]')
        else:
            out.append(f"  {json.dumps(key)}: {json.dumps(value, ensure_ascii=False)}")
    return "{\n" + ",\n".join(out) + "\n}\n"


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def do_PUT(self):
        if self.path.split("?")[0] != "/layout.json":
            return self.send_error(404)
        origin = self.headers.get("Origin", "")
        if origin and not origin.startswith(("http://localhost", "http://127.0.0.1")):
            return self.send_error(403)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        try:
            data = json.loads(body)
        except ValueError:
            return self.send_error(400, "invalid JSON")
        if not isinstance(data, dict):
            return self.send_error(400, "expected an object")
        tmp = LAYOUT + ".tmp"
        with open(tmp, "w", encoding="utf-8", newline="\n") as f:
            f.write(format_layout(data))
        os.replace(tmp, LAYOUT)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 4310
    try:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, directory=ROOT))
    except OSError:
        print(f"Port {port} is busy: the breadboard server is probably already running. Open http://localhost:{port}")
        sys.exit(0)
    print(f"Breadboard page: http://localhost:{port}  (keep this window open; close it to stop the server)")
    server.serve_forever()
