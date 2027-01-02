# ETS bus board

A wall-mounted departure sign for one Edmonton Transit Service (ETS) stop. It
runs on a 2.8" ESP32 touchscreen and shows live bus times in the morning, then
Spotify, the clock and the weather for the rest of the day.

<p align="center">
  <img src="docs/images/bus-times.webp" width="49%" alt="Bus times screen: route 99 to Example Centre in 12 minutes, at 7:54, 2 minutes late, then buses in 27 and 42 minutes, and a green bar that says to leave in 7 minutes">
  <img src="docs/images/now-playing.webp" width="49%" alt="Now Playing screen, with album art, the song and artist, a progress bar and the next song">
</p>
<p align="center">
  <img src="docs/images/clock.webp" width="49%" alt="Clock and weather screen: 2:53, Sunday, December 27, -8 degrees and partly cloudy, over a blue sky with clouds">
  <img src="docs/images/timer.webp" width="49%" alt="Timer screen: 12:30 typed in, a green Start button and a number keypad">
</p>
<p align="center">
  <img src="docs/images/home.webp" width="49%" alt="Home screen: the date and time above four icons, for Bus, Music, Clock and Timer">
</p>
<p align="center"><em>Drawn by the board's own code on a PC. The route, bus times and weather are made up.</em></p>

## Contents

- [What it shows](#what-it-shows)
- [How it works](#how-it-works)
- [Getting started](#getting-started)
- [Settings](#settings)
- [Keeping the schedule current](#keeping-the-schedule-current)
- [Project files](#project-files)
- [Data and credits](#data-and-credits)
- [License](#license)

## What it shows

| Screen | What's on it |
|---|---|
| **Bus times** | Minutes until the next bus, whether it's on time, the two buses after it, and a bar that says when to leave |
| **Now Playing** | Album art, title, artist, progress and the next song from Spotify, including Korean, Japanese and Chinese titles |
| **Clock** | Time, date and current weather, over a moving background that matches the weather |
| **Timer** | A keypad for any time up to 99:59, then a large countdown |
| **Home** | An icon for each of the screens above |

Bus times come from ETS's live feed when it has them, and from the schedule
otherwise. If the board can't reach the server, it marks the times as offline.

**When you haven't opened anything, the screen changes by time of day:**

| When | Screen |
|---|---|
| Weekdays, 7 am to 9 am | Bus times |
| Night: 10 pm to 7 am, or 11 pm to 10 am on Friday and Saturday nights | Dimmed clock, or Now Playing if music is on |
| Any other time | Now Playing if music is on, otherwise the clock |

**To open a screen yourself,** tap anywhere to go to the home screen, then tap an icon.

- Bus times, Now Playing and the timer stay open until you go home again. The timer's
  buttons come first: to go home from its keypad, tap to the left of the keys. Once a
  timer is started, it keeps the screen until you stop or reset it.
- The home screen gives way to the usual screen after 2 minutes, or as soon as music
  starts or the morning's bus times are due. If music was already playing, it goes back to
  Now Playing after 15 seconds.
- The clock stays until the usual screen changes, such as when music starts. At night it
  dims after 2 minutes.

**The light on the back** glows onto the wall: amber when it's nearly time to leave,
red when it's time to go or a timer ends, and the album cover's colour during music.

## How it works

The project has three parts:

1. **The board** (`firmware/`) draws the screens. It gets bus times and weather from
   the server, and talks to Spotify directly.
2. **The server** (`api/`) runs on Vercel's free plan. It combines ETS's schedule with
   the live feed and looks up the weather, so the board has less to do.
3. **The mock** (`server.py` and `static/`) shows the bus, music and clock screens in a
   browser, so you can try them without the hardware. It has the original look, and no
   timer or home screen.

## Getting started

You can stop after step 2 if you only want to try the mock.

**You need:**

- Python 3.10 or newer
- For the board: an ELEGOO E32R28T (a "Cheap Yellow Display" type board, with the
  screen, touch and back light built in), a USB cable and a power adapter
- For the server: free GitHub and Vercel accounts
- For Now Playing on the board: Spotify Premium

### 1. Choose your stop and route

| Setting | Where to find it | Example |
|---|---|---|
| **Stop ID** | On the sign at the stop, or in ETS's trip planner | `2002` (University Transit Centre) |
| **Route ID** | The route as ETS's data writes it: three digits for regular routes, the full name for others | `004`, `110X` |
| **Direction** | `0` or `1`. The mock shows where each one goes. | `0` |

Your stop and route stay out of the repository: the schedule file made from them is
ignored by git.

### 2. Try the mock

In PowerShell:

```powershell
git clone https://github.com/setab-as/ets-bus-board.git
cd ets-bus-board
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
.venv\Scripts\python build_schedule.py --stop 2002 --route 004
.venv\Scripts\python server.py
```

Then open http://localhost:8000.

`build_schedule.py` downloads ETS's schedule (about 20 MB) and keeps only your stop and
route. `server.py` also takes `--port 8080` and `--direction 0`, `1` or `all`.

<details>
<summary><strong>Connecting Spotify (optional)</strong></summary>

The mock shows your music from whichever of these is available:

- **The Spotify app on this PC** (Windows only). This needs no setup.
- **Your Spotify account**, playing on any device. This needs Spotify Premium. Do this
  one if you want Now Playing on the board, which uses the same Spotify app:
  1. Create an app at https://developer.spotify.com/dashboard. Choose **Web API** and
     set the redirect URI to `http://127.0.0.1:8000/callback`.
  2. Paste the app's **Client ID** into the mock's page and click **Connect Spotify**.

  The sign-in is saved in `data/spotify.json`, which git ignores. No client secret is
  needed.

</details>

### 3. Set up the server

1. Fork this repository. Sign in to https://vercel.com with GitHub and import your fork
   with **Add New → Project**. Leave the build settings as they are.
2. Make a private key, and keep a copy in `board_key.txt` (ignored by git):

   ```powershell
   python -c "import secrets; print(secrets.token_urlsafe(32))"
   ```

3. In Vercel, under **Settings → Environment Variables**, add:

   | Name | Value |
   |---|---|
   | `BUS_STOP` | Your stop ID |
   | `BUS_ROUTE` | Your route ID |
   | `BOARD_KEY` | The key from the previous step |

4. Redeploy, so the server is built with your settings.

To check it, open `https://<your project>.vercel.app/api/departures?direction=0&key=<your key>`.
You should see your bus times as JSON. Requests without the key get a 403 error.

### 4. Build the board

Follow [firmware/README.md](firmware/README.md). It covers the Arduino libraries, your
Wi-Fi and keys, the Spotify sign-in, and uploading over USB or Wi-Fi.

For Now Playing on the board, connect your Spotify account in the mock first (step 2).

## Settings

The board's settings are in `firmware/bus_board/config.h`. Upload the firmware again
after changing them.

| Setting | What it does |
|---|---|
| `DIRECTION` | Which way your bus goes |
| `WALK_MIN` | Minutes it takes to walk to the stop, for the "when to leave" bar |
| `BUS_FROM`, `BUS_TO` | When bus times show |
| `NIGHT_FROM`, `NIGHT_TO` | When the clock is dimmed (`NIGHT_FROM_WEEKEND` and `NIGHT_TO_WEEKEND` for weekends) |
| `LOOK` | The style of the screens |
| `GLOW_ON` | Turns the light on the back on or off |

The mock has its own settings, on its page.

## Keeping the schedule current

ETS publishes a new schedule every few months. A GitHub Action can rebuild the server on
the 1st of each month to pick it up:

1. In Vercel, go to **Settings → Git → Deploy Hooks** and create a hook for the `main`
   branch.
2. In your GitHub fork, save the hook's URL as a repository secret named
   `VERCEL_DEPLOY_HOOK`.

If ETS's download fails, Vercel keeps serving the last version that worked.

**Optional:** to get an email from GitHub when a rebuild fails, add these secrets too:

| Secret | Value |
|---|---|
| `VERCEL_TOKEN` | An access token from https://vercel.com/account/tokens |
| `VERCEL_PROJECT_ID` | From the Vercel project's **Settings → General** |
| `VERCEL_TEAM_ID` | Only if the project belongs to a Vercel team |

## Project files

| Path | What it does |
|---|---|
| `firmware/` | The board's Arduino code, its Spotify sign-in script and a screen test |
| `api/`, `vercel.json` | The server: `/api/departures` and `/api/weather` |
| `board_data.py` | Bus times and weather, shared by the server and the mock |
| `build_schedule.py` | Cuts ETS's full schedule (about 200 MB) down to one stop and route (about 30 KB) |
| `server.py`, `static/` | The mock and its page |
| `now_playing.py` | Spotify for the mock |
| `tests/` | Tests for the server and part of the firmware |

Run the tests with:

```powershell
.venv\Scripts\python -m unittest discover tests
```

The firmware tests need `g++` and are skipped without it.

**Good to know:**

- ETS's live feed covers buses only, not LRT.
- The weather is for the stop's rough area, to about 1 km (`WEATHER_URL` in
  `board_data.py`).
- The server reuses each answer for 10 seconds (10 minutes for weather). Keep that
  shorter than the board's 20 seconds between checks (`BUS_REFRESH_ACTIVE`), or the
  board shows old bus times.

## Data and credits

- **Bus schedule and live times:** City of Edmonton / ETS open data (GTFS and
  GTFS-Realtime), under the City of Edmonton's Open Data Terms of Use.
- **Weather:** [Open-Meteo](https://open-meteo.com/) (CC BY 4.0).
- **Music:** Spotify Web API.
- **Smooth letters:** GNU FreeFont (FreeSans), GPLv3 with the font exception.
- **Korean, Japanese and Chinese text:** GNU Unifont, via U8g2_for_Adafruit_GFX.

This project isn't affiliated with ETS or Spotify.

## License

MIT. See [LICENSE](LICENSE).
