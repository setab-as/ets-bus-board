"""Connect the board to Spotify (run once on the PC).

Gives the board its own Spotify sign-in, separate from the mock site's, and
saves it in firmware/bus_board/secrets.h (which git ignores). Then upload the
firmware again.

    python firmware/spotify_login.py

It uses the same Spotify app as the mock (client ID from data/spotify.json),
whose redirect URI is http://127.0.0.1:8000/callback, so the mock server must
not be running while you do this.
"""

import base64
import hashlib
import json
import re
import secrets
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlencode, urlparse
from urllib.request import Request, urlopen

ROOT = Path(__file__).resolve().parent.parent
SECRETS = ROOT / "firmware" / "bus_board" / "secrets.h"
PORT = 8000
REDIRECT = f"http://127.0.0.1:{PORT}/callback"
SCOPES = "user-read-currently-playing user-read-playback-state"


def client_id():
    try:
        cid = json.loads((ROOT / "data" / "spotify.json").read_text()).get("client_id", "")
    except (OSError, ValueError):
        cid = ""
    if not cid:
        sys.exit("No Spotify client ID: connect Spotify on the mock's settings page first.")
    return cid


def save(cid, refresh_token):
    text = SECRETS.read_text(encoding="utf-8")
    for name, value in (("SPOTIFY_CLIENT_ID", cid), ("SPOTIFY_REFRESH_TOKEN", refresh_token)):
        line = f'#define {name} "{value}"'
        if re.search(rf"^#define {name} .*$", text, flags=re.M):
            text = re.sub(rf"^#define {name} .*$", lambda _: line, text, flags=re.M)
        else:
            if "Spotify" not in text:
                text += "\n// Spotify, for Now Playing (from firmware/spotify_login.py).\n"
            text += line + "\n"
    SECRETS.write_text(text, encoding="utf-8")


def main():
    if not SECRETS.exists():
        sys.exit(f"Make {SECRETS.relative_to(ROOT)} first (copy secrets.example.h).")
    cid = client_id()
    verifier = secrets.token_urlsafe(64)
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
    state = secrets.token_urlsafe(16)
    result = {}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, text):
            body = f"<!doctype html><meta charset=utf-8><title>Bus board</title><p style='font:16px sans-serif;margin:40px'>{text}</p>"
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(body.encode())

        def do_GET(self):
            url = urlparse(self.path)
            if url.path != "/callback":
                self.send_response(404)
                self.end_headers()
                return
            q = parse_qs(url.query)
            if q.get("state", [""])[0] != state:
                return self.reply("This sign-in didn't start here. Run the script again.")
            if "error" in q:
                result["error"] = q["error"][0]
                self.reply("Spotify sign-in was cancelled. You can close this tab.")
            else:
                try:
                    req = Request("https://accounts.spotify.com/api/token",
                                  data=urlencode({
                                      "grant_type": "authorization_code",
                                      "code": q.get("code", [""])[0],
                                      "redirect_uri": REDIRECT,
                                      "client_id": cid,
                                      "code_verifier": verifier,
                                  }).encode(),
                                  headers={"Content-Type": "application/x-www-form-urlencoded"})
                    with urlopen(req, timeout=15) as resp:
                        tok = json.loads(resp.read())
                    save(cid, tok["refresh_token"])
                    result["ok"] = True
                    self.reply("The bus board is connected to Spotify. You can close this tab.")
                except Exception as e:  # noqa: BLE001 - show any failure in the tab
                    result["error"] = str(e)
                    self.reply("Couldn't finish connecting. Check the terminal and try again.")
            threading.Thread(target=server.shutdown, daemon=True).start()

    try:
        server = HTTPServer(("127.0.0.1", PORT), Handler)
    except OSError:
        sys.exit(f"Port {PORT} is busy: stop the mock server, then run this again.")
    url = "https://accounts.spotify.com/authorize?" + urlencode({
        "client_id": cid,
        "response_type": "code",
        "redirect_uri": REDIRECT,
        "code_challenge_method": "S256",
        "code_challenge": challenge,
        "scope": SCOPES,
        "state": state,
    })
    print("Opening Spotify in your browser. Approve the bus board there.", flush=True)
    webbrowser.open(url)
    timer = threading.Timer(600, server.shutdown)  # give up after 10 minutes
    timer.start()
    server.serve_forever()
    timer.cancel()
    if result.get("ok"):
        print(f"Saved to {SECRETS.relative_to(ROOT)}. Upload the firmware again.")
    else:
        sys.exit("Not connected: " + result.get("error", "timed out"))


if __name__ == "__main__":
    main()
