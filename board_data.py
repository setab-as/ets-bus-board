"""Bus and weather data for the board: shared by the local server (server.py)
and the cloud functions in api/ (Vercel).

departures()  the pre-built schedule (data/schedule.json) merged with ETS's
              live TripUpdates feed
weather()     current Edmonton weather from Open-Meteo (no key needed)
"""
import hmac
import json
import os
import threading
import time
from datetime import date, datetime, timedelta
from pathlib import Path
from urllib.request import Request, urlopen

try:
    from zoneinfo import ZoneInfo
    TZ = ZoneInfo("America/Edmonton")
except Exception:  # Windows without the tzdata package: fall back to PC local time
    TZ = None

try:
    from google.transit import gtfs_realtime_pb2
except ImportError:
    gtfs_realtime_pb2 = None

ROOT = Path(__file__).parent
TRIP_UPDATES_URL = "https://gtfs.edmonton.ca/TMGTFSRealTimeWebService/TripUpdate/TripUpdates.pb"
LIVE_CACHE_SECONDS = 15  # less than the 20 s between checks, so each one gets new times
SCHEDULE = json.loads((ROOT / "data" / "schedule.json").read_text())


def key_ok(given):
    """True if no BOARD_KEY is set (local use), or if `given` matches it."""
    key = os.environ.get("BOARD_KEY", "")
    return not key or hmac.compare_digest(str(given or "").encode(), key.encode())


def now_local():
    return datetime.now(TZ) if TZ else datetime.now().astimezone()


def parse_at(value):
    """?at=2026-12-17T07:30 lets you preview the board at another time."""
    dt = datetime.fromisoformat(value)
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=TZ) if TZ else dt.astimezone()
    return dt


# ---------------------------------------------------------------- live feed --
_live = {"fetched": 0.0, "by_trip": {}, "error": None}
_live_lock = threading.Lock()


def live_predictions():
    """Return ({(trip_id, start_date): {"time", "delay", "cancelled"}}, error)."""
    if gtfs_realtime_pb2 is None:
        return {}, "live data off: run  pip install -r requirements.txt"
    with _live_lock:
        if time.time() - _live["fetched"] < LIVE_CACHE_SECONDS:
            return _live["by_trip"], _live["error"]
        stop, route = SCHEDULE["stop"]["id"], SCHEDULE["route"]["id"]
        by_trip, error = {}, None
        try:
            req = Request(TRIP_UPDATES_URL, headers={"User-Agent": "ets-bus-board/1.0"})
            with urlopen(req, timeout=15) as resp:
                feed = gtfs_realtime_pb2.FeedMessage()
                feed.ParseFromString(resp.read())
            for ent in feed.entity:
                if not ent.HasField("trip_update"):
                    continue
                tu = ent.trip_update
                if tu.trip.route_id != route:
                    continue
                cancelled = tu.trip.schedule_relationship == gtfs_realtime_pb2.TripDescriptor.CANCELED
                info = {"time": None, "delay": None, "cancelled": cancelled}
                for stu in tu.stop_time_update:
                    if stu.stop_id != stop:
                        continue
                    if stu.schedule_relationship == stu.SKIPPED:
                        info["cancelled"] = True
                    ev = stu.departure if stu.HasField("departure") else stu.arrival
                    if ev.time:
                        info["time"] = ev.time
                    if ev.HasField("delay"):
                        info["delay"] = ev.delay
                if cancelled or info["time"] or info["delay"] is not None:
                    # start_date (YYYYMMDD) says which day's copy of the trip this is
                    by_trip[(tu.trip.trip_id, tu.trip.start_date)] = info
        except Exception as exc:  # network down, feed hiccup, ...
            error = f"live data unavailable ({exc.__class__.__name__})"
        _live.update(fetched=time.time(), by_trip=by_trip, error=error)
        return by_trip, error


# ------------------------------------------------------------------ schedule --
def scheduled_for(service_day: date):
    """Yield (departure dict, scheduled datetime) for one service day.

    GTFS times can go past 24:00 (a 25:10 bus belongs to yesterday's service),
    so callers look at yesterday and today together."""
    key = service_day.strftime("%Y%m%d")
    active = {sid for sid, days in SCHEDULE["services"].items() if key in days}
    midnight = datetime(service_day.year, service_day.month, service_day.day,
                        tzinfo=TZ or now_local().tzinfo)
    seen = set()
    for d in SCHEDULE["departures"]:
        if d["service_id"] not in active or d["trip_id"] in seen:
            continue
        seen.add(d["trip_id"])
        h, m, s = (int(x) for x in d["time"].split(":"))
        yield d, midnight + timedelta(hours=h, minutes=m, seconds=s)


def departures(at=None, direction="0", limit=4):
    now = at or now_local()
    live, live_error = live_predictions() if at is None else ({}, "preview time: schedule only")
    out = []
    for offset in (-1, 0, 1):  # yesterday's late trips, today, tomorrow's first buses
        service_day = now.date() + timedelta(days=offset)
        day_key = service_day.strftime("%Y%m%d")
        for d, sched in scheduled_for(service_day):
            if direction != "all" and d["direction_id"] != direction:
                continue
            # The same trip_id runs every day its service does, so match the
            # prediction to the right day's copy.
            p = live.get((d["trip_id"], day_key)) or live.get((d["trip_id"], ""), {})
            expected = sched.timestamp()
            if p.get("time") and abs(p["time"] - expected) > 3 * 3600:
                p = {}  # undated prediction that belongs to another day
            if p.get("time"):
                expected = p["time"]
            elif p.get("delay") is not None:
                expected += p["delay"]
            if expected < now.timestamp() - 30:
                continue
            out.append({
                "trip_id": d["trip_id"],
                "headsign": d["headsign"],
                "scheduled": int(sched.timestamp()),
                "expected": int(expected),
                "realtime": bool(p.get("time") or p.get("delay") is not None),
                "cancelled": bool(p.get("cancelled")),
            })
    out.sort(key=lambda x: x["expected"])
    return {
        "now": int(now.timestamp()),
        "preview": at is not None,
        "stop": SCHEDULE["stop"],
        "route": SCHEDULE["route"],
        "direction": direction,
        "live": gtfs_realtime_pb2 is not None and live_error is None,
        "live_error": live_error,
        "schedule_valid_until": SCHEDULE.get("feed_end_date"),
        "departures": out[:limit],
    }


# ------------------------------------------------------------------- weather --
# Weather for the stop's rough area (rounded to about 1 km at build time), or downtown
# Edmonton for schedules built before the area was saved.
_area = SCHEDULE.get("area") or {"lat": 53.55, "lon": -113.49}
WEATHER_URL = (f"https://api.open-meteo.com/v1/forecast?latitude={_area['lat']}&longitude={_area['lon']}"
               "&current=temperature_2m,apparent_temperature,weather_code,is_day"
               "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1"
               "&timezone=America%2FEdmonton")
WEATHER_CACHE_SECONDS = 600
WEATHER_RETRY_SECONDS = 60  # after a failure
WMO = {0: "Clear", 1: "Mostly clear", 2: "Partly cloudy", 3: "Cloudy", 45: "Fog", 48: "Freezing fog",
       51: "Light drizzle", 53: "Drizzle", 55: "Heavy drizzle", 56: "Freezing drizzle", 57: "Freezing drizzle",
       61: "Light rain", 63: "Rain", 65: "Heavy rain", 66: "Freezing rain", 67: "Freezing rain",
       71: "Light snow", 73: "Snow", 75: "Heavy snow", 77: "Snow grains",
       80: "Showers", 81: "Showers", 82: "Heavy showers", 85: "Snow showers", 86: "Heavy snow showers",
       95: "Thunderstorm", 96: "Thunderstorm", 99: "Thunderstorm"}
_weather = {"at": 0.0, "result": None}
_weather_lock = threading.Lock()


def weather():
    with _weather_lock:
        last = _weather["result"]
        keep = WEATHER_RETRY_SECONDS if last and last["error"] else WEATHER_CACHE_SECONDS
        if last and time.time() - _weather["at"] < keep:
            return last
        try:
            req = Request(WEATHER_URL, headers={"User-Agent": "ets-bus-board/1.0"})
            with urlopen(req, timeout=15) as resp:
                w = json.loads(resp.read())
            cur, day = w["current"], w["daily"]
            result = {
                "temp": round(cur["temperature_2m"]),
                "feels": round(cur["apparent_temperature"]),
                "code": cur["weather_code"],
                "text": WMO.get(cur["weather_code"], ""),
                "is_day": bool(cur["is_day"]),
                "high": round(day["temperature_2m_max"][0]),
                "low": round(day["temperature_2m_min"][0]),
                "error": None,
            }
        except Exception as exc:
            result = {"error": f"weather unavailable ({exc.__class__.__name__})"}
        _weather.update(at=time.time(), result=result)
        return result


