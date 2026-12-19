"""What's playing right now, for the Now Playing screen.

Two sources, tried in this order:

1. Spotify Web API (works for any device: phone, PC, speaker). Needs a free
   developer app on a Spotify Premium account, connected once from the page.
2. Windows media controls: whatever the Spotify desktop app on this PC is
   playing. No setup, but only sees music played on this PC.

Spotify login uses the PKCE flow, so there is no client secret to keep. The
client ID and tokens are saved in data/spotify.json, which git ignores.
"""
import asyncio
import base64
import hashlib
import json
import secrets
import threading
import time
from pathlib import Path
from urllib.error import HTTPError
from urllib.parse import urlencode
from urllib.request import Request, urlopen

try:
    from winrt.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager as MediaManager,
    )
    from winrt.windows.storage.streams import Buffer, InputStreamOptions
except Exception:  # not Windows, or the winrt packages aren't installed
    MediaManager = None

ROOT = Path(__file__).parent
CONFIG_FILE = ROOT / "data" / "spotify.json"
SCOPES = ("user-read-currently-playing user-read-playback-state "
          "user-modify-playback-state user-library-read user-library-modify")
EXTRAS_SECONDS = 30  # how often to re-check "liked" and "up next" for the same song
CACHE_SECONDS = 5
# Windows apps whose music we show (matched against the app id, lower case).
WINDOWS_APPS = ("spotify",)

port = 8000  # set by server.py; the redirect URI has to match the Spotify app


def redirect_uri():
    # Spotify only accepts a loopback IP here, not "localhost".
    return f"http://127.0.0.1:{port}/callback"


# ------------------------------------------------------------------ config --
_lock = threading.Lock()
_pending_logins = {}  # state -> code_verifier
_cache = {"at": 0.0, "result": None}
_pause_until = 0.0  # set when Spotify says we're over quota
_extras = {"uri": None, "at": 0.0, "liked": None, "next": None}


def _load():
    try:
        return json.loads(CONFIG_FILE.read_text())
    except (FileNotFoundError, ValueError):
        return {}


def _save(cfg):
    CONFIG_FILE.write_text(json.dumps(cfg, indent=2))


def set_client_id(client_id):
    client_id = client_id.strip()
    if client_id and not client_id.isalnum():
        raise ValueError("That doesn't look like a Spotify Client ID")
    cfg = _load()
    if cfg.get("client_id") != client_id:
        cfg = {"client_id": client_id}  # new app: old tokens are useless
    _save(cfg)
    _cache["at"] = 0


def disconnect():
    cfg = _load()
    _save({"client_id": cfg.get("client_id", "")})
    _cache["at"] = 0


def status():
    cfg = _load()
    return {
        "client_id_set": bool(cfg.get("client_id")),
        "connected": bool(cfg.get("refresh_token")),
        "redirect_uri": redirect_uri(),
        "windows_available": MediaManager is not None,
        # Tokens from before the controls were added lack the new permissions.
        "controls_ready": bool(cfg.get("refresh_token"))
        and set(SCOPES.split()) <= set(cfg.get("scope", "").split()),
    }


# ------------------------------------------------------------ Spotify login --
def login_url():
    cfg = _load()
    if not cfg.get("client_id"):
        raise ValueError("Save your Spotify Client ID first")
    verifier = secrets.token_urlsafe(64)
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
    state = secrets.token_urlsafe(16)
    _pending_logins[state] = verifier
    return "https://accounts.spotify.com/authorize?" + urlencode({
        "client_id": cfg["client_id"],
        "response_type": "code",
        "redirect_uri": redirect_uri(),
        "code_challenge_method": "S256",
        "code_challenge": challenge,
        "scope": SCOPES,
        "state": state,
    })


def _token_request(fields):
    req = Request("https://accounts.spotify.com/api/token",
                  data=urlencode(fields).encode(),
                  headers={"Content-Type": "application/x-www-form-urlencoded"})
    with urlopen(req, timeout=15) as resp:
        return json.loads(resp.read())


def _store_tokens(cfg, tok):
    cfg["access_token"] = tok["access_token"]
    cfg["expires_at"] = time.time() + tok.get("expires_in", 3600) - 60
    if tok.get("refresh_token"):
        cfg["refresh_token"] = tok["refresh_token"]
    if "scope" in tok:
        cfg["scope"] = tok["scope"]
    _save(cfg)


def finish_login(code, state):
    verifier = _pending_logins.pop(state, None)
    if not verifier:
        raise ValueError("Login expired or didn't start here. Try Connect again.")
    cfg = _load()
    tok = _token_request({
        "grant_type": "authorization_code",
        "code": code,
        "redirect_uri": redirect_uri(),
        "client_id": cfg["client_id"],
        "code_verifier": verifier,
    })
    _store_tokens(cfg, tok)
    _cache["at"] = 0


def _access_token(force_refresh=False):
    cfg = _load()
    if not cfg.get("refresh_token"):
        return None
    if force_refresh or time.time() >= cfg.get("expires_at", 0):
        tok = _token_request({
            "grant_type": "refresh_token",
            "refresh_token": cfg["refresh_token"],
            "client_id": cfg["client_id"],
        })
        _store_tokens(cfg, tok)
    return cfg["access_token"]


# ----------------------------------------------------------- Spotify player --
class SpotifyError(RuntimeError):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def _api(method, path, query=None):
    """Call the Spotify Web API. Returns the parsed body, or None if empty."""
    global _pause_until
    if time.time() < _pause_until:
        raise SpotifyError(429, "Spotify quota reached, pausing for a while")
    url = "https://api.spotify.com/v1" + path + ("?" + urlencode(query) if query else "")
    for attempt in (0, 1):
        token = _access_token(force_refresh=attempt == 1)
        req = Request(url, method=method, headers={"Authorization": f"Bearer {token}"},
                      data=b"" if method != "GET" else None)
        try:
            with urlopen(req, timeout=10) as resp:
                raw = resp.read()
                try:
                    return json.loads(raw) if raw.strip() else None
                except ValueError:
                    return None  # player commands answer with plain text
        except HTTPError as e:
            if e.code == 401 and attempt == 0:
                continue  # token expired early: refresh and try once more
            try:
                err = json.loads(e.read()).get("error", {})
            except Exception:
                err = {}
            if e.code == 429:
                wait = 3600 if err.get("reason") == "QUOTA_EXCEEDED" else int(e.headers.get("Retry-After", "30"))
                _pause_until = time.time() + wait
                raise SpotifyError(429, f"Spotify asked us to slow down ({wait}s)")
            raise SpotifyError(e.code, err.get("message") or f"HTTP {e.code}")


def _short(item):
    """Title and artist of a track or episode, for the "up next" line."""
    if not item:
        return None
    if item.get("type") == "episode":
        artist = item.get("show", {}).get("name", "")
    else:
        artist = ", ".join(a["name"] for a in item.get("artists", []))
    return {"title": item.get("name", ""), "artist": artist}


def _spotify_extras(uri, can_read_library):
    """Liked? and what's up next, checked once per song and every 30 s."""
    if _extras["uri"] == uri and time.time() - _extras["at"] < EXTRAS_SECONDS:
        return
    liked, nxt = None, None
    try:
        queue = _api("GET", "/me/player/queue") or {}
        nxt = _short((queue.get("queue") or [None])[0])
    except SpotifyError:
        pass
    if can_read_library and uri.startswith(("spotify:track:", "spotify:episode:")):
        try:
            liked = bool((_api("GET", "/me/library/contains", {"uris": uri}) or [False])[0])
        except SpotifyError:
            pass
    _extras.update(uri=uri, at=time.time(), liked=liked, next=nxt)


def _spotify_now():
    """Return a track dict, None when nothing is playing, or raise."""
    body = _api("GET", "/me/player/currently-playing", {"additional_types": "episode"})
    if not body or not body.get("item"):
        return None
    item = body["item"]
    if item.get("type") == "episode":
        artist, album = item.get("show", {}).get("name", ""), ""
        images = item.get("images") or item.get("show", {}).get("images", [])
    else:
        artist = ", ".join(a["name"] for a in item.get("artists", []))
        album = item.get("album", {}).get("name", "")
        images = item.get("album", {}).get("images", [])
    # Smallest image that is still at least 120 px (the screen shows ~110 px).
    images = sorted(images, key=lambda i: i.get("width") or 0)
    art = next((i["url"] for i in images if (i.get("width") or 0) >= 120), images[-1]["url"] if images else None)
    return {
        "source": "spotify",
        "app": "Spotify",
        "playing": bool(body.get("is_playing")),
        "title": item.get("name", ""),
        "artist": artist,
        "album": album,
        "art": art,
        "progress_ms": body.get("progress_ms") or 0,
        "duration_ms": item.get("duration_ms") or 0,
        "uri": item.get("uri"),
        "can_control": True,
        "can_like": False,  # filled in by now_playing() below
    }


# --------------------------------------------------------- Windows sessions --
_art = {"key": None, "bytes": b"", "type": "image/png"}


async def _windows_session():
    manager = await MediaManager.request_async()
    sessions = [s for s in manager.get_sessions()
                if any(a in s.source_app_user_model_id.lower() for a in WINDOWS_APPS)]
    # Prefer one that's playing (PlaybackStatus 4 = playing, 5 = paused).
    sessions.sort(key=lambda s: s.get_playback_info().playback_status != 4)
    return sessions[0] if sessions else None


async def _windows_now_async():
    s = await _windows_session()
    if s is None:
        return None
    playing = s.get_playback_info().playback_status == 4
    props = await s.try_get_media_properties_async()
    if not props.title:
        return None
    tl = s.get_timeline_properties()
    progress = tl.position.total_seconds()
    if playing:  # position is as of last_updated_time; move it forward to now
        progress += max(0.0, time.time() - tl.last_updated_time.timestamp())
    duration = tl.end_time.total_seconds()

    art = None
    key = f"{props.title}|{props.artist}|{props.album_title}"
    if props.thumbnail:
        if _art["key"] != key:
            stream = await props.thumbnail.open_read_async()
            buf = Buffer(stream.size)
            await stream.read_async(buf, buf.capacity, InputStreamOptions.READ_AHEAD)
            _art.update(key=key, bytes=bytes(buf), type=stream.content_type or "image/png")
        art = "/api/now-playing/art?v=" + hashlib.md5(key.encode()).hexdigest()[:10]
    app = s.source_app_user_model_id.split("!")[-1].split(".")[-1]
    return {
        "source": "windows",
        "app": app[:1].upper() + app[1:],
        "playing": playing,
        "title": props.title,
        "artist": props.artist,
        "album": props.album_title,
        "art": art,
        "progress_ms": int(min(progress, duration or progress) * 1000),
        "duration_ms": int(duration * 1000),
        "uri": None,
        "can_control": True,
        "can_like": False,  # Windows can't like songs
        "liked": None,
        "next": None,
    }


async def _windows_control_async(action):
    s = await _windows_session()
    if s is None:
        raise ValueError("Nothing to control")
    if action == "previous":
        ok = await s.try_skip_previous_async()
    elif action == "next":
        ok = await s.try_skip_next_async()
    else:  # play / pause / toggle
        ok = await s.try_toggle_play_pause_async()
    if not ok:
        raise ValueError("Spotify on this PC didn't accept that")


def windows_art():
    return _art["bytes"], _art["type"]


# -------------------------------------------------------------------- main --
def now_playing():
    """{"track": {...} or None, "error": str or None, **status()}"""
    with _lock:
        if time.time() - _cache["at"] < CACHE_SECONDS and _cache["result"]:
            return _cache["result"]
        st = status()
        track, errors = None, []
        if st["connected"]:
            try:
                track = _spotify_now()
                if track and track["uri"]:
                    _spotify_extras(track["uri"], st["controls_ready"])
                    track.update(liked=_extras["liked"], next=_extras["next"],
                                 can_like=st["controls_ready"] and _extras["liked"] is not None)
            except Exception as exc:
                errors.append(f"Spotify: {exc}")
        if track is None and MediaManager is not None:
            try:
                track = asyncio.run(_windows_now_async())
            except Exception as exc:
                errors.append(f"Windows media: {exc.__class__.__name__}")
        result = {**st, "track": track, "error": "; ".join(errors) or None}
        _cache.update(at=time.time(), result=result)
        return result


# ---------------------------------------------------------------- controls --
def _friendly(exc):
    text = str(exc)
    if exc.code in (401, 403) and ("scope" in text.lower() or "permission" in text.lower()):
        return "Reconnect Spotify on the settings page to allow controls"
    if exc.code == 404:
        return "Open Spotify on a device first"
    return f"Spotify: {text}"


def control(action):
    """Play, pause, skip or like the current song."""
    if action not in ("toggle", "play", "pause", "next", "previous", "like"):
        raise ValueError("Unknown action")
    track = (now_playing() or {}).get("track")
    if not track:
        raise ValueError("Nothing is playing")
    if track["source"] == "windows":
        if action == "like":
            raise ValueError("Connect Spotify to like songs")
        asyncio.run(_windows_control_async(action))
    else:
        try:
            if action == "like":
                if not track.get("can_like"):
                    raise ValueError("Reconnect Spotify on the settings page to like songs")
                _api("DELETE" if track.get("liked") else "PUT", "/me/library", {"uris": track["uri"]})
                _extras["liked"] = not track.get("liked")
            elif action == "next":
                _api("POST", "/me/player/next")
            elif action == "previous":
                # Like the Spotify app: restart the song unless it just started.
                if track["progress_ms"] > 3000:
                    _api("PUT", "/me/player/seek", {"position_ms": 0})
                else:
                    _api("POST", "/me/player/previous")
            else:
                play = action == "play" or (action == "toggle" and not track["playing"])
                _api("PUT", "/me/player/play" if play else "/me/player/pause")
        except SpotifyError as exc:
            raise ValueError(_friendly(exc)) from None
    if action != "like":
        _extras["at"] = 0  # the queue moved on
    # Don't read the new state back yet: Spotify takes a moment to catch up,
    # and an early read would be cached and briefly undo the change on screen.
    _cache["at"] = 0
    return {"ok": True, "liked": _extras["liked"] if action == "like" else None}
