"""Tiny local server for the bus board mock.

Serves the page in ./static plus a few JSON endpoints:
  /api/departures   the pre-built schedule merged with ETS's live feed
  /api/now-playing  what Spotify is playing (see now_playing.py)
  /api/weather      current Edmonton weather
The bus and weather data come from board_data.py, which the cloud version
(api/ folder, deployed to Vercel) uses too.

Run:  python server.py            then open http://localhost:8000
      python server.py --port 8080 --direction all
"""
import argparse
import json
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

import now_playing
from board_data import SCHEDULE, departures, gtfs_realtime_pb2, parse_at, weather

ROOT = Path(__file__).parent


# -------------------------------------------------------------------- server --
class Handler(SimpleHTTPRequestHandler):
    default_direction = "0"

    def __init__(self, *a, **kw):
        super().__init__(*a, directory=str(ROOT / "static"), **kw)

    def send_json(self, obj, code=200):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def redirect(self, url):
        self.send_response(302)
        self.send_header("Location", url)
        self.end_headers()

    def page_url(self):
        # Always land back on localhost, so the page keeps its saved settings.
        return f"http://localhost:{now_playing.port}/"

    def do_GET(self):
        url = urlparse(self.path)
        q = parse_qs(url.query)
        if url.path == "/api/departures":
            try:
                at = parse_at(q["at"][0]) if q.get("at") else None
                return self.send_json(departures(at, q.get("direction", [self.default_direction])[0]))
            except ValueError as exc:
                return self.send_json({"error": str(exc)}, 400)
        if url.path == "/api/now-playing":
            return self.send_json(now_playing.now_playing())
        if url.path == "/api/now-playing/art":
            data, ctype = now_playing.windows_art()
            self.send_response(200 if data else 404)
            self.send_header("Content-Type", ctype)
            self.send_header("Cache-Control", "max-age=3600")
            self.end_headers()
            return self.wfile.write(data)
        if url.path == "/api/weather":
            return self.send_json(weather())
        if url.path == "/spotify/login":
            try:
                return self.redirect(now_playing.login_url())
            except ValueError as exc:
                return self.send_json({"error": str(exc)}, 400)
        if url.path == "/callback":
            if q.get("error"):
                return self.redirect(self.page_url() + "?spotify=denied")
            try:
                now_playing.finish_login(q.get("code", [""])[0], q.get("state", [""])[0])
                return self.redirect(self.page_url() + "?spotify=connected")
            except Exception:
                return self.redirect(self.page_url() + "?spotify=failed")
        return super().do_GET()

    def do_POST(self):
        url = urlparse(self.path)
        length = int(self.headers.get("Content-Length") or 0)
        try:
            body = json.loads(self.rfile.read(length) or b"{}")
            if url.path == "/api/spotify/client-id":
                now_playing.set_client_id(str(body.get("client_id", "")))
            elif url.path == "/api/spotify/disconnect":
                now_playing.disconnect()
            elif url.path == "/api/now-playing/control":
                return self.send_json(now_playing.control(str(body.get("action", ""))))
            else:
                return self.send_json({"error": "not found"}, 404)
        except ValueError as exc:
            return self.send_json({"error": str(exc)}, 400)
        return self.send_json(now_playing.status())

    def log_message(self, fmt, *args):  # keep the console quiet except errors
        if args and str(args[1]).startswith(("4", "5")):
            super().log_message(fmt, *args)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--direction", default="0",
                    help="GTFS direction_id: 0, 1, or all for both")
    args = ap.parse_args()
    Handler.default_direction = args.direction
    now_playing.port = args.port
    s = SCHEDULE
    print(f"{s['route']['short_name']} at {s['stop']['name']} (stop {s['stop']['id']})")
    if gtfs_realtime_pb2 is None:
        print("Live data is OFF (schedule only). Enable it with:  pip install -r requirements.txt")
    if now_playing.MediaManager is None and not now_playing.status()["connected"]:
        print("Now Playing is OFF: connect Spotify on the page, or  pip install -r requirements.txt")
    print(f"Open http://localhost:{args.port}   (Ctrl+C to stop)")
    ThreadingHTTPServer(("127.0.0.1", args.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
