"""Vercel function: GET /api/weather (current Edmonton weather).

If the BOARD_KEY environment variable is set in Vercel, requests must include
?key=<that value>.
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from board_data import key_ok, weather  # noqa: E402


class handler(BaseHTTPRequestHandler):
    def do_GET(self):
        q = parse_qs(urlparse(self.path).query)
        if not key_ok(q.get("key", [""])[0]):
            code, obj, cache = 403, {"error": "missing or wrong key"}, "no-store"
        else:
            code, obj = 200, weather()
            cache = "no-store" if obj["error"] else "public, s-maxage=600"
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", cache)
        self.end_headers()
        self.wfile.write(body)
