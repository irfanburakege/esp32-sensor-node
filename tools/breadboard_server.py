"""Tiny local server for the breadboard page (docs/breadboard/).

Serves the page and lets it save layout.json back to disk, so the browser page
and git work on the same file.

Snapshots ("history") of layout.json are saved as separate files in docs/breadboard/history/.
They are never loaded back into layout.json; the page only shows them read-only.

Run:  python tools/breadboard_server.py      then open http://localhost:4310
Save a snapshot without the server:
      python tools/breadboard_server.py snapshot "name" ["note"] [by]
(PlatformIO's bundled Python works: %USERPROFILE%\\.platformio\\penv\\Scripts\\python.exe)
"""
import datetime
import functools
import http.server
import json
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "breadboard"))
LAYOUT = os.path.join(ROOT, "layout.json")
HISTORY = os.path.join(ROOT, "history")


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


def write_json(path, data):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(format_layout(data))
    os.replace(tmp, path)


def save_snapshot(name, note="", by="you"):
    """Copy the current layout.json into history/ with a 'snapshot' header. Returns the snapshot id."""
    with open(LAYOUT, encoding="utf-8") as f:
        layout = json.load(f)
    now = datetime.datetime.now()
    name = (name or "").strip() or "snapshot"
    slug = re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")[:40] or "snapshot"
    os.makedirs(HISTORY, exist_ok=True)
    sid = f"{now:%Y-%m-%d_%H%M%S}_{slug}"
    while os.path.exists(os.path.join(HISTORY, sid + ".json")):
        sid += "x"
    snap = {"snapshot": {"name": name, "note": (note or "").strip(), "by": by, "saved": now.isoformat(timespec="seconds")}}
    snap.update({k: v for k, v in layout.items() if k != "snapshot"})
    write_json(os.path.join(HISTORY, sid + ".json"), snap)
    return sid


def list_snapshots():
    out = []
    if not os.path.isdir(HISTORY):
        return out
    for fn in sorted(os.listdir(HISTORY), reverse=True):   # ids start with the date, so newest first
        if not fn.endswith(".json"):
            continue
        try:
            with open(os.path.join(HISTORY, fn), encoding="utf-8") as f:
                data = json.load(f)
        except (OSError, ValueError):
            continue
        meta = data.get("snapshot") or {}
        items = data.get("parts", []) + data.get("wires", [])
        out.append({"id": fn[:-5], "name": meta.get("name", fn[:-5]), "note": meta.get("note", ""),
                    "by": meta.get("by", ""), "saved": meta.get("saved", ""),
                    "parts": len(data.get("parts", [])), "wires": len(data.get("wires", [])),
                    "planned": sum(1 for x in items if isinstance(x, dict) and x.get("status") == "planned")})
    return out


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def local_origin(self):
        origin = self.headers.get("Origin", "")
        if origin and not origin.startswith(("http://localhost", "http://127.0.0.1")):
            self.send_error(403)
            return False
        return True

    def read_json(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        try:
            data = json.loads(body or b"{}")
        except ValueError:
            self.send_error(400, "invalid JSON")
            return None
        if not isinstance(data, dict):
            self.send_error(400, "expected an object")
            return None
        return data

    def send_json(self, code, data):
        body = json.dumps(data, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.split("?")[0] == "/api/history":
            return self.send_json(200, list_snapshots())
        return super().do_GET()

    def do_POST(self):
        if self.path.split("?")[0] != "/api/history":
            return self.send_error(404)
        if not self.local_origin():
            return
        data = self.read_json()
        if data is None:
            return
        sid = save_snapshot(str(data.get("name", "")), str(data.get("note", "")), str(data.get("by", "you"))[:20])
        self.send_json(201, {"id": sid})

    def do_PUT(self):
        if self.path.split("?")[0] != "/layout.json":
            return self.send_error(404)
        if not self.local_origin():
            return
        data = self.read_json()
        if data is None:
            return
        write_json(LAYOUT, data)
        self.send_response(204)
        self.end_headers()

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "snapshot":
        print("saved history/" + save_snapshot(sys.argv[2], *(sys.argv[3:5])) + ".json")
        sys.exit(0)
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 4310
    try:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", port), functools.partial(Handler, directory=ROOT))
    except OSError:
        print(f"Port {port} is busy: the breadboard server is probably already running. Open http://localhost:{port}")
        sys.exit(0)
    print(f"Breadboard page: http://localhost:{port}  (keep this window open; close it to stop the server)")
    server.serve_forever()
