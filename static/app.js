// Bus board mock: renders the 320x240 screen and switches between three views:
// bus times, now playing and clock/weather, based on the time of day.
// The logic here (countdown, "when to leave" colours, screen schedule) is what
// the ESP32 will run.

const $ = (id) => document.getElementById(id);
const REFRESH_MS = 20_000;
const SOON_WINDOW_MIN = 180; // beyond this, show the clock time instead of minutes

const MUSIC_REFRESH_MS = 5_000;
const WEATHER_REFRESH_MS = 10 * 60_000;
const TAP_OVERRIDE_MS = 2 * 60_000;

const settings = {
  walk: Number(localStorage.walk ?? 5),
  direction: localStorage.direction ?? "0",
  screen: localStorage.screen ?? "auto",
  // Defaults match the board's config.h (the board also has later weekend nights).
  busFrom: localStorage.busFrom ?? "07:00",
  busTo: localStorage.busTo ?? "09:00",
  busWeekdays: (localStorage.busWeekdays ?? "1") === "1",
  musicButtons: (localStorage.musicButtons ?? "1") === "1",
  nightFrom: localStorage.nightFrom ?? "22:00",
  nightTo: localStorage.nightTo ?? "07:00",
  at: "",
};

let music = null;      // last /api/now-playing answer
let musicAt = 0;       // when it arrived (to move the progress bar between polls)
let weather = null;
let override = null;   // {screen, until} after a tap on the screen

let data = null;
let clockOffset = 0; // server "now" minus browser clock, so preview times tick too

function nowMs() { return Date.now() + clockOffset; }

function fmtTime(epochSec) {
  return new Date(epochSec * 1000)
    .toLocaleTimeString("en-CA", { hour: "numeric", minute: "2-digit", timeZone: "America/Edmonton" })
    .replace(/\s?a\.m\./i, " AM").replace(/\s?p\.m\./i, " PM");
}

function dayLabel(epochSec) {
  const opts = { timeZone: "America/Edmonton", year: "numeric", month: "2-digit", day: "2-digit" };
  const d = new Date(epochSec * 1000).toLocaleDateString("en-CA", opts);
  const today = new Date(nowMs()).toLocaleDateString("en-CA", opts);
  return d === today ? "" : " tmrw";
}

async function load() {
  const q = new URLSearchParams({ direction: settings.direction });
  if (settings.at) q.set("at", settings.at);
  try {
    const res = await fetch(`/api/departures?${q}`);
    const json = await res.json();
    if (!res.ok) throw new Error(json.error || res.status);
    data = json;
    clockOffset = data.now * 1000 - Date.now();
    applyRoute();
  } catch (e) {
    data = null;
    $("statusText").textContent = "No connection";
    $("status").className = "status";
    $("statusFill").style.width = "0";
    console.error(e);
  }
  render();
}

function applyRoute() {
  const r = data.route;
  document.documentElement.style.setProperty("--route", r.color);
  document.documentElement.style.setProperty("--route-text", r.text_color);
  $("badge").textContent = r.short_name;
  $("stop").textContent = `${shorten(data.stop.name)} · #${data.stop.id}`;
  const heads = [...new Set(data.departures.map((d) => d.headsign))];
  $("dest").textContent = heads.length === 1
    ? heads[0].replace(r.short_name, "").replace("Express", "").trim()
    : r.long_name;
  $("note").innerHTML =
    (data.preview ? "Preview mode: schedule only.<br>" : data.live ? "Live ETS predictions on.<br>" : `${data.live_error}.<br>`) +
    `Schedule valid until ${fmtDate(data.schedule_valid_until)}.`;
}

function shorten(name) {
  return name.replace(/\bStreet\b/g, "St").replace(/\bRoad\b/g, "Rd").replace(/\bAvenue\b/g, "Ave");
}
function fmtDate(yyyymmdd) {
  return yyyymmdd ? `${yyyymmdd.slice(0, 4)}-${yyyymmdd.slice(4, 6)}-${yyyymmdd.slice(6)}` : "?";
}

function renderBus() {
  $("clock").textContent = fmtTime(nowMs() / 1000);
  if (!data) return;

  const now = nowMs() / 1000;
  const buses = data.departures
    .map((d) => ({ ...d, mins: (d.expected - now) / 60 }))
    .filter((d) => d.mins > -0.5);
  const running = buses.filter((d) => !d.cancelled);
  const next = running[0];

  // Hero: the next bus
  const big = document.querySelector(".big");
  if (!next) {
    big.classList.add("word");
    $("mins").textContent = "—";
    $("unit").textContent = "";
    $("due").textContent = "No buses soon";
    $("tag").textContent = "";
  } else if (next.mins > SOON_WINDOW_MIN) {
    big.classList.add("word");
    $("mins").textContent = fmtTime(next.expected).replace(/ (AM|PM)/, "");
    $("unit").textContent = fmtTime(next.expected).slice(-2);
    $("due").textContent = `First bus${dayLabel(next.expected) || " today"}`;
    setTag(next);
  } else {
    big.classList.remove("word");
    const m = Math.floor(next.mins);
    $("mins").textContent = m < 1 ? "Due" : m;
    $("unit").textContent = m < 1 ? "" : "min";
    big.classList.toggle("word", m < 1);
    $("due").textContent = `at ${fmtTime(next.expected)}${lateNote(next)}`;
    setTag(next);
  }

  // The rest of the list
  $("later").innerHTML = buses
    .filter((d) => d !== next)
    .slice(0, 3)
    .map((d) => `<li class="${d.cancelled ? "cancelled" : ""}">
        <span>${fmtTime(d.expected)}${dayLabel(d.expected)}${d.cancelled ? " · cancelled" : ""}</span>
        <span class="m">${d.cancelled ? "" : d.mins > SOON_WINDOW_MIN ? "" : `${Math.floor(d.mins)} min`}</span>
      </li>`)
    .join("");

  renderStatus(running);
}

function lateNote(d) {
  if (!d.realtime) return "";
  const diff = Math.round((d.expected - d.scheduled) / 60);
  if (diff >= 2) return ` · ${diff} late`;
  if (diff <= -2) return ` · ${-diff} early`;
  return "";
}

function setTag(d) {
  $("tag").textContent = d.realtime ? "LIVE" : "SCHEDULED";
  $("tag").className = d.realtime ? "tag live" : "tag";
}

// The "when do I leave?" bar: based on the first bus you can still make.
function renderStatus(running) {
  const el = $("status");
  const walk = settings.walk;
  const target = running.find((d) => d.mins - walk >= -0.25);
  if (!target || target.mins > SOON_WINDOW_MIN) {
    el.className = "status";
    $("statusFill").style.width = "0";
    $("statusText").textContent = "No rush";
    return;
  }
  const leaveIn = Math.floor(target.mins - walk);
  // The bar fills up over the last 20 minutes before you need to leave.
  $("statusFill").style.width = `${Math.min(100, Math.max(4, ((20 - leaveIn) / 20) * 100))}%`;
  const missed = running[0] !== target ? `Missed ${fmtTime(running[0].expected)} · ` : "";
  if (leaveIn <= 1) {
    el.className = "status now";
    $("statusText").textContent = `${missed}LEAVE NOW`;
  } else if (leaveIn <= 5) {
    el.className = "status ready";
    $("statusText").textContent = `${missed}Get ready · leave in ${leaveIn} min`;
  } else {
    el.className = "status go";
    $("statusText").textContent = `${missed}Leave in ${leaveIn} min`;
  }
}

// ---------- which screen? ----------
const SCREEN_NAMES = { bus: "Bus times", music: "Now playing", clock: "Clock and weather", night: "Clock (dimmed)" };

function edmonton(ms) {
  const parts = Object.fromEntries(new Intl.DateTimeFormat("en-CA", {
    timeZone: "America/Edmonton", hour: "2-digit", minute: "2-digit", hourCycle: "h23", weekday: "short",
  }).formatToParts(new Date(ms)).map((p) => [p.type, p.value]));
  return { minute: Number(parts.hour) * 60 + Number(parts.minute), weekend: ["Sat", "Sun"].includes(parts.weekday) };
}
const toMin = (hhmm) => { const [h, m] = hhmm.split(":").map(Number); return h * 60 + m; };
function inWindow(min, from, to) {
  const f = toMin(from), t = toMin(to);
  if (f === t) return false;
  return f < t ? min >= f && min < t : min >= f || min < t; // windows can wrap past midnight
}

function autoScreen() {
  const { minute, weekend } = edmonton(nowMs());
  if (inWindow(minute, settings.busFrom, settings.busTo) && !(settings.busWeekdays && weekend)) return "bus";
  if (inWindow(minute, settings.nightFrom, settings.nightTo)) return "night";
  if (music?.track?.playing) return "music";
  return "clock";
}

function currentScreen() {
  if (override && Date.now() < override.until) return override.screen;
  override = null;
  return settings.screen === "auto" ? autoScreen() : settings.screen;
}

function render() {
  const screen = currentScreen();
  $("viewBus").hidden = screen !== "bus";
  $("viewMusic").hidden = screen !== "music";
  $("viewClock").hidden = screen !== "clock" && screen !== "night";
  $("screen").classList.toggle("night", screen === "night");
  if (screen === "bus") renderBus();
  else if (screen === "music") renderMusic();
  else renderClock();
  $("screenNow").textContent = `Showing: ${SCREEN_NAMES[screen]}` +
    (override ? " (tapped)" : settings.screen === "auto" ? " (auto)" : "");
}

// ---------- now playing ----------
const fmtDur = (ms) => { const s = Math.max(0, Math.floor(ms / 1000)); return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, "0")}`; };

async function loadMusic() {
  try {
    music = await (await fetch("/api/now-playing")).json();
    musicAt = Date.now();
  } catch (e) {
    music = null;
  }
  renderSpotifyPanel();
  render();
}

function renderMusic() {
  $("mClock").textContent = fmtTime(nowMs() / 1000);
  const t = music?.track;
  const view = $("viewMusic");
  view.classList.toggle("paused", !!t && !t.playing);
  view.classList.toggle("idle", !t);
  if (!t) {
    $("mLabel").textContent = "Now playing";
    $("mTitle").textContent = "Nothing playing";
    $("mArtist").textContent = $("mAlbum").textContent = "";
    setArt(null);
    $("mFill").style.width = "0";
    $("mPos").textContent = $("mDur").textContent = "0:00";
    $("mNext").style.visibility = "hidden";
    return;
  }
  $("mNext").style.visibility = t.next ? "visible" : "hidden";
  $("mNextText").textContent = t.next ? `${t.next.title} · ${t.next.artist}` : "";
  $("mLike").classList.toggle("off", !t.can_like);
  $("mLike").classList.toggle("on", !!t.liked);
  $("mLike").setAttribute("aria-pressed", t.liked ? "true" : "false");
  view.querySelectorAll(".mbtn[data-act]").forEach((b) => { b.disabled = !t.can_control; });
  $("mLabel").textContent = t.playing ? "Now playing" : "Paused";
  $("mTitle").textContent = t.title;
  $("mArtist").textContent = t.artist;
  $("mAlbum").textContent = t.album;
  setArt(t.art);
  const pos = musicPosition(t);
  $("mFill").style.width = t.duration_ms ? `${(pos / t.duration_ms) * 100}%` : "0";
  $("mPos").textContent = fmtDur(pos);
  $("mDur").textContent = fmtDur(t.duration_ms);
}

function setArt(url) {
  const box = $("mArt");
  if ((box.dataset.url || null) === (url || null)) return; // unchanged: don't flicker
  box.dataset.url = url || "";
  box.innerHTML = "<span>♪</span>";
  if (!url) return;
  const img = new Image();
  img.alt = "";
  img.onload = () => { if (box.dataset.url === url) box.replaceChildren(img); };
  img.src = url;
}

// ---------- clock and weather ----------
async function loadWeather() {
  try {
    weather = await (await fetch("/api/weather")).json();
  } catch (e) {
    weather = null;
  }
}

const minus = (n) => String(n).replace("-", "−");
function weatherIcon(code, day) {
  if (code <= 1) return day ? "☀️" : "🌙";
  if (code === 2) return day ? "⛅" : "☁️";
  if (code === 3) return "☁️";
  if (code === 45 || code === 48) return "🌫️";
  if ((code >= 71 && code <= 77) || code === 85 || code === 86) return "❄️";
  if (code >= 95) return "⛈️";
  return "🌧️";
}

// Which background the clock screen gets (Open-Meteo / WMO weather codes).
function weatherKind(code) {
  if (code <= 1) return "clear";
  if (code === 2) return "partly";
  if (code === 3) return "cloudy";
  if (code === 45 || code === 48) return "fog";
  if ((code >= 71 && code <= 77) || code === 85 || code === 86) return "snow";
  if (code >= 95) return "storm";
  return "rain";
}

function renderClock() {
  const t = fmtTime(nowMs() / 1000);
  $("cTime").textContent = t.replace(/ (AM|PM)$/, "");
  $("cAmPm").textContent = t.slice(-2);
  $("cDate").textContent = new Date(nowMs()).toLocaleDateString("en-US", {
    timeZone: "America/Edmonton", weekday: "long", month: "long", day: "numeric",
  });
  const w = weather;
  $("cWeather").hidden = !w || !!w.error;
  const view = $("viewClock");
  if (!w || w.error) { delete view.dataset.wx; return; }
  view.dataset.wx = weatherKind(w.code);
  view.dataset.day = w.is_day ? "1" : "0";
  $("wIcon").textContent = weatherIcon(w.code, w.is_day);
  $("wTemp").textContent = `${minus(w.temp)}°`;
  $("wText").textContent = w.text;
  $("wMore").textContent = `Feels ${minus(w.feels)}° · H ${minus(w.high)}° L ${minus(w.low)}°`;
}

// ---------- Spotify panel ----------
function renderSpotifyPanel() {
  if (!music) { $("spStatus").textContent = "Server not reachable."; return; }
  const connected = music.connected;
  let msg = connected
    ? "Connected. Shows what's playing on any of your devices."
    : music.windows_available
      ? "Not connected. Showing the Spotify app on this PC instead."
      : "Not connected.";
  if (music.error) msg += ` (${music.error})`;
  $("spStatus").textContent = msg;
  $("spSetup").hidden = connected;
  $("spDisconnect").hidden = !connected;
  $("spReconnect").hidden = !connected || music.controls_ready;
  if (connected && !music.controls_ready) $("spStatus").textContent += " Reconnect once to turn on the like button.";
  $("spRedirect").textContent = music.redirect_uri;
  $("spConnect").hidden = !music.client_id_set;
  $("spClientId").placeholder = music.client_id_set ? "Saved (paste to replace)" : "Paste your Client ID";
}

async function spotifyPost(path, body) {
  const res = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body || {}) });
  const json = await res.json();
  if (!res.ok) alert(json.error || "Something went wrong");
  await loadMusic();
}

// ---------- controls ----------
$("walk").value = settings.walk;
$("direction").value = settings.direction;
$("walk").addEventListener("input", (e) => {
  settings.walk = Math.max(0, Number(e.target.value) || 0);
  localStorage.walk = settings.walk;
  render();
});
$("direction").addEventListener("change", (e) => {
  settings.direction = localStorage.direction = e.target.value;
  load();
});
$("at").addEventListener("change", (e) => { settings.at = e.target.value; load(); });
$("atClear").addEventListener("click", () => { $("at").value = ""; settings.at = ""; load(); });
$("actual").addEventListener("change", (e) => {
  document.documentElement.style.setProperty("--scale", e.target.checked ? 1 : "");
});

$("screenMode").value = settings.screen;
$("screenMode").addEventListener("change", (e) => {
  settings.screen = localStorage.screen = e.target.value;
  override = null;
  render();
});
for (const id of ["busFrom", "busTo", "nightFrom", "nightTo"]) {
  $(id).value = settings[id];
  $(id).addEventListener("change", (e) => {
    if (!e.target.value) return;
    settings[id] = localStorage[id] = e.target.value;
    render();
  });
}
$("musicButtons").checked = settings.musicButtons;
$("viewMusic").classList.toggle("nobtns", !settings.musicButtons);
$("musicButtons").addEventListener("change", (e) => {
  settings.musicButtons = e.target.checked;
  localStorage.musicButtons = e.target.checked ? "1" : "0";
  $("viewMusic").classList.toggle("nobtns", !settings.musicButtons);
});

$("busWeekdays").checked = settings.busWeekdays;
$("busWeekdays").addEventListener("change", (e) => {
  settings.busWeekdays = e.target.checked;
  localStorage.busWeekdays = e.target.checked ? "1" : "0";
  render();
});

// Tap the screen: go to the next view for a couple of minutes.
$("screen").addEventListener("click", () => {
  const order = ["bus", "music", "clock"];
  const cur = currentScreen();
  const next = order[(order.indexOf(cur === "night" ? "clock" : cur) + 1) % order.length];
  override = { screen: next, until: Date.now() + TAP_OVERRIDE_MS };
  render();
});

// Play/pause, skip and like buttons on the Now Playing screen.
function musicPosition(t) {
  return Math.min(t.progress_ms + (t.playing ? Date.now() - musicAt : 0), t.duration_ms || Infinity);
}
let toastTimer = 0;
function showToast(text) {
  $("mToast").textContent = text;
  $("mToast").hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { $("mToast").hidden = true; }, 3000);
}
document.querySelectorAll("#viewMusic .mbtn[data-act]").forEach((btn) => {
  btn.addEventListener("click", async (e) => {
    e.stopPropagation(); // a button press shouldn't also switch screens
    const t = music?.track;
    if (!t) return;
    const act = btn.dataset.act;
    // Show the change right away; Spotify takes a moment to catch up.
    if (act === "toggle") {
      t.progress_ms = musicPosition(t);
      musicAt = Date.now();
      t.playing = !t.playing;
    } else if (act === "like") {
      t.liked = !t.liked;
    }
    renderMusic();
    try {
      const res = await fetch("/api/now-playing/control", {
        method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ action: act }),
      });
      if (!res.ok) showToast((await res.json()).error || "That didn't work");
    } catch (err) {
      showToast("Server not reachable");
    }
    setTimeout(loadMusic, act === "like" ? 0 : 1000);
  });
});

$("spSave").addEventListener("click", () => {
  const id = $("spClientId").value.trim();
  if (!id) return;
  $("spClientId").value = "";
  spotifyPost("/api/spotify/client-id", { client_id: id });
});
$("spDisconnect").addEventListener("click", () => spotifyPost("/api/spotify/disconnect"));

// Coming back from Spotify's login page
const spotifyResult = new URLSearchParams(location.search).get("spotify");
if (spotifyResult) {
  history.replaceState(null, "", location.pathname);
  if (spotifyResult !== "connected") {
    alert(spotifyResult === "denied" ? "Spotify login was cancelled." : "Spotify login didn't work. Check the Client ID and redirect URI, then try again.");
  }
}

load();
loadMusic();
loadWeather();
setInterval(load, REFRESH_MS);
setInterval(loadMusic, MUSIC_REFRESH_MS);
setInterval(loadWeather, WEATHER_REFRESH_MS);
setInterval(render, 1000);
