# ETS bus board

A small departure sign for one Edmonton Transit (ETS) stop, built on a
2.8" ESP32 touchscreen (the ELEGOO E32R28T, a "Cheap Yellow Display" type
board). It hangs on a wall and switches screens by time of day:

<p align="center">
  <img src="docs/images/now-playing-red-glow.webp" width="49%" alt="Now Playing screen on the board, with the back LED glowing red to match the album cover">
  <img src="docs/images/clock-weather.webp" width="49%" alt="Clock and weather screen: 5:39 PM, Sunday, December 20, -8 degrees and partly cloudy">
</p>
<p align="center">
  <img src="docs/images/now-playing-pink-glow.webp" width="49%" alt="Now Playing screen with a pink back glow">
  <img src="docs/images/now-playing-next-song.webp" width="49%" alt="Now Playing screen near the end of a song, showing the next song">
</p>
<p align="center"><em>Now Playing lights the wall in the album cover's colour; clock and weather when nothing is playing.</em></p>

| When | Screen |
|---|---|
| Weekday mornings (7:00–9:00) | Bus times for your stop |
| Night (10 pm–7 am; 11 pm–10 am on Friday and Saturday nights) | Dim clock, unless music is playing |
| Any other time | Now Playing from Spotify if music is on, otherwise clock and weather |

A tap on the right half goes to the next screen and a tap on the left half to the
previous one, for 2 minutes. The hours are set in `firmware/bus_board/config.h`
(the mock has its own settings on the page, and a tap anywhere goes to the next).

**Bus times:** the next bus as a big countdown plus the following three,
**LIVE** from ETS's real-time feed when available, otherwise **SCHEDULED**,
and a "when to leave" bar based on your walk time. If the board can't reach
the server, it shows **OFFLINE** instead, and its times are only estimates.

**Back glow:** the RGB LED on the back of the board lights the wall: amber
when it's nearly time to leave, pulsing red when it's time to go, and the
album cover's colour while music plays.

**Now Playing:** album art with a reflection, title, artist, progress and
what's up next. Korean, Japanese and Chinese titles are supported.

**Clock:** time, date and current weather, with a background that changes with
the weather.

**Timer** (on the board only, one tap past the clock): type a time up to 99:59 on a
keypad. The countdown keeps the screen until it's over or reset, then the screen
flashes yellow and the back glow red until you tap it.

The project has three parts:

- **`firmware/`**: the board itself (Arduino, ESP32). See
  [firmware/README.md](firmware/README.md).
- **`api/`**: a tiny server on Vercel's free plan. It merges the schedule with
  ETS's live feed and fetches the weather, so the board doesn't have to.
- **The mock** (`server.py` + `static/`): the same screens in a browser on
  your PC, at the board's 320×240 size, for trying ideas without the hardware.

## 1. Pick your stop and route

- **Stop ID:** the number on the sign at the stop, also shown in ETS's trip
  planner and transit apps (e.g. `2002`, University Transit Centre).
- **Route ID:** the route as ETS's GTFS data writes it: three digits for
  regular routes (`004`, `008`) and the full name for others (`110X`).
- **Direction:** `0` or `1` (GTFS `direction_id`). The mock shows both
  directions' destinations, so you can see which one you want.

Your stop never has to be committed: the schedule file is built from these
settings and git ignores it.

## 2. Try the mock on your PC

Needs Python 3.10+.

```powershell
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
.venv\Scripts\python build_schedule.py --stop 2002 --route 004
.venv\Scripts\python server.py
```

Open http://localhost:8000. Options: `--port 8080`, `--direction 0|1|all`.
`build_schedule.py` downloads ETS's schedule (about 20 MB) and keeps only your
stop and route, in `data/schedule.json`.

**Now Playing in the mock** uses whichever is available:

- **The Spotify app on this PC (Windows, no setup):** read from Windows' media
  controls.
- **Your Spotify account (any device):** needs Spotify Premium on the account
  that owns the developer app. Create an app at
  https://developer.spotify.com/dashboard (choose **Web API**, redirect URI
  `http://127.0.0.1:8000/callback`), paste its **Client ID** into the page and
  click **Connect Spotify**. The Client ID and sign-in are saved in
  `data/spotify.json`, which git ignores. No client secret is needed.

## 3. Put the server on Vercel

The board gets bus times and weather from here, so your PC can stay off.

1. Fork this repo, sign in at https://vercel.com with GitHub, and import it
   (**Add New → Project**). Leave the build settings as they are.
2. Under **Settings → Environment Variables**, add:
   - `BUS_STOP` and `BUS_ROUTE`: your stop and route from step 1.
   - `BOARD_KEY`: a random key, made with
     `python -c "import secrets; print(secrets.token_urlsafe(32))"`. Requests
     without `?key=<value>` get a 403. Keep a copy in `board_key.txt` (ignored
     by git) for the firmware.
3. Redeploy. Each build downloads ETS's schedule and builds your stop's file
   (`vercel.json` runs `build_schedule.py`).

Endpoints: `/api/departures?direction=0&key=...` and `/api/weather?key=...`.
Answers are cached for 10 s (weather: 10 min), so ETS's feed is fetched at
most a few times a minute. Keep that shorter than the board's 20 s between checks
(`BUS_REFRESH_ACTIVE`), or it gets old bus times.

**Keeping the schedule current:** ETS publishes a new schedule every few
months. A GitHub Action (`.github/workflows/refresh-schedule.yml`) rebuilds
the Vercel deployment on the 1st of each month. To turn it on, create a deploy
hook in Vercel (**Settings → Git → Deploy Hooks**, branch `main`) and save its
URL as the repository secret `VERCEL_DEPLOY_HOOK`.

If ETS's download fails, the build fails (after a few retries) and Vercel keeps
serving the last good deployment. To have the Action wait for the build and
fail when it fails, so GitHub emails you, also add these repository secrets:

- `VERCEL_TOKEN`: an access token from https://vercel.com/account/tokens.
- `VERCEL_PROJECT_ID`: from the Vercel project's **Settings → General**.
- `VERCEL_TEAM_ID`: only if the project belongs to a Vercel team.

Without them the Action still starts the rebuild but shows a warning that it
couldn't check the result.

## 4. Build the board

The only hardware is the ELEGOO E32R28T board itself (screen, touch and the
back LED are built in) and a USB cable and power adapter for it. See
[firmware/README.md](firmware/README.md): libraries, `secrets.h`, Spotify
sign-in, and uploading over USB or Wi-Fi.

## How it works

| File | What it does |
|---|---|
| `build_schedule.py` | Pulls one stop and route out of ETS's GTFS schedule into `data/schedule.json` (~30 KB instead of ~200 MB). |
| `board_data.py` | Bus times (schedule + live feed) and weather. Used by both `server.py` and `api/`. |
| `api/` + `vercel.json` | The Vercel functions for `/api/departures` and `/api/weather`. |
| `server.py` | Runs the mock: the page plus `/api/departures`, `/api/now-playing` and `/api/weather`. |
| `now_playing.py` | The mock's Spotify sign-in and "currently playing", with Windows' media controls as a fallback. |
| `static/` | The mock screens (`index.html`, `style.css`, `app.js`). |
| `firmware/` | The board's Arduino code, a screen test, and the board's Spotify sign-in script. |
| `tests/` | Tests for the server and part of the firmware: `python -m unittest discover tests`. |

Notes:
- ETS's live feed covers buses only; LRT has no live data.
- Weather is for the stop's rough area, rounded to about 1 km (`WEATHER_URL` in
  `board_data.py`).

## Data and credits

- Schedule and live times: City of Edmonton / ETS open data (GTFS and
  GTFS-Realtime), under the City of Edmonton's Open Data Terms of Use.
- Weather: [Open-Meteo](https://open-meteo.com/) (CC BY 4.0).
- Music: Spotify Web API. This project isn't affiliated with Spotify or ETS.
- Smooth letters in the new theme and the plain look: GNU FreeFont (FreeSans), GPLv3 with the font
  exception.
- Korean, Japanese and Chinese text: GNU Unifont, via U8g2_for_Adafruit_GFX.

## Licence

MIT, see [LICENSE](LICENSE).
