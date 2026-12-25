"""Vercel function: GET /api/departures?direction=0|1|all&at=ISO-time

Same answer as the local server's /api/departures, for the board to use when
the PC is off. If the BOARD_KEY environment variable is set in Vercel, requests
must include ?key=<that value>.
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from board_data import departures, key_ok, parse_at  # noqa: E402

# Vercel's CDN reuses answers for 10 s. Keep this well under the board's 20 s between checks
# (BUS_REFRESH_ACTIVE), and without stale-while-revalidate: either way the board would get
# the answer to its previous check.
CACHE = "public, s-maxage=10"


class handler(BaseHTTPRequestHandler):
    def do_GET(self):
        q = parse_qs(urlparse(self.path).query)
        if not key_ok(q.get("key", [""])[0]):
            return self.reply({"error": "missing or wrong key"}, 403, "no-store")
        try:
            at = parse_at(q["at"][0]) if q.get("at") else None
            self.reply(departures(at, q.get("direction", ["0"])[0]), 200, CACHE)
        except ValueError as exc:
            self.reply({"error": str(exc)}, 400, "no-store")

    def reply(self, obj, code, cache):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", cache)
        self.end_headers()
        self.wfile.write(body)
