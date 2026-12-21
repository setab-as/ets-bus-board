"""Pull one stop + one route out of the ETS GTFS schedule into a small JSON file.

The full ETS feed is ~200 MB unzipped; the board (and this mock) only needs a
few hundred rows, so we pre-filter once and re-run this when ETS updates the
schedule (the feed's end date is printed at the end).

The stop and route come from --stop/--route or the BUS_STOP/BUS_ROUTE
environment variables (on Vercel, set them in the project settings).

Usage:
    python build_schedule.py --stop 2002 --route 004      # downloads the latest GTFS zip
    python build_schedule.py --stop 2002 --route 004 --zip path/to/GTFS.zip
"""
import argparse
import os
import csv
import io
import json
import sys
import time
import urllib.request
import zipfile
from datetime import date, datetime, timedelta
from pathlib import Path

GTFS_URL = "https://gtfs.edmonton.ca/TMGTFSRealTimeWebService/GTFS/GTFS.zip"
OUT = Path(__file__).parent / "data" / "schedule.json"


def download(url=GTFS_URL, waits=(15, 60)):
    """Fetch the GTFS zip, retrying after each wait in `waits` (seconds).

    A failed download fails the build, and Vercel keeps serving the last good
    deployment, so the error should say plainly what went wrong."""
    req = urllib.request.Request(url, headers={"User-Agent": "ets-bus-board/1.0"})
    for attempt in range(len(waits) + 1):
        print(f"Downloading {url} (try {attempt + 1} of {len(waits) + 1}) ...")
        try:
            with urllib.request.urlopen(req, timeout=120) as resp:
                data = resp.read()
            if zipfile.is_zipfile(io.BytesIO(data)):
                return data
            problem = f"got {len(data)} bytes that aren't a zip file"  # e.g. an error page
        except Exception as exc:  # HTTP error, timeout, DNS, connection reset, ...
            problem = f"{exc.__class__.__name__}: {exc}"
        print(f"  failed: {problem}")
        if attempt < len(waits):
            time.sleep(waits[attempt])
    sys.exit(f"ERROR: couldn't download ETS's GTFS feed from {url} ({problem}). "
             "If ETS moved it, update GTFS_URL in build_schedule.py. "
             "On Vercel the last good deployment stays live.")


def rows(zf, name):
    """Stream a CSV inside the zip as dicts (handles the BOM ETS sometimes adds)."""
    with zf.open(name) as raw:
        yield from csv.DictReader(io.TextIOWrapper(raw, encoding="utf-8-sig"))


def service_dates(zf, service_ids):
    """Return {service_id: sorted list of YYYYMMDD dates it runs}."""
    dates = {sid: set() for sid in service_ids}
    names = set(zf.namelist())
    if "calendar.txt" in names:
        days = ["monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"]
        for r in rows(zf, "calendar.txt"):
            sid = r["service_id"]
            if sid not in dates:
                continue
            d = datetime.strptime(r["start_date"], "%Y%m%d").date()
            end = datetime.strptime(r["end_date"], "%Y%m%d").date()
            while d <= end:
                if r[days[d.weekday()]] == "1":
                    dates[sid].add(d.strftime("%Y%m%d"))
                d += timedelta(days=1)
    if "calendar_dates.txt" in names:
        for r in rows(zf, "calendar_dates.txt"):
            sid = r["service_id"]
            if sid not in dates:
                continue
            if r["exception_type"] == "1":
                dates[sid].add(r["date"])
            elif r["exception_type"] == "2":
                dates[sid].discard(r["date"])
    return {sid: sorted(ds) for sid, ds in dates.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stop", default=os.environ.get("BUS_STOP"), help="ETS stop ID (or set BUS_STOP)")
    ap.add_argument("--route", default=os.environ.get("BUS_ROUTE"), help="GTFS route ID, e.g. 004 or 110X (or set BUS_ROUTE)")
    ap.add_argument("--zip", help="use a GTFS zip you already downloaded")
    args = ap.parse_args()
    if not args.stop or not args.route:
        sys.exit("Give a stop and route: --stop 2002 --route 004, or set BUS_STOP and BUS_ROUTE.")

    zf = zipfile.ZipFile(io.BytesIO(Path(args.zip).read_bytes() if args.zip else download()))

    stop = next((r for r in rows(zf, "stops.txt") if r["stop_id"] == args.stop), None)
    route = next((r for r in rows(zf, "routes.txt") if r["route_id"] == args.route), None)
    if not stop or not route:
        sys.exit(f"Stop {args.stop} or route {args.route} not found in the feed.")

    trips = {r["trip_id"]: r for r in rows(zf, "trips.txt") if r["route_id"] == args.route}

    print("Scanning stop_times.txt (the big one) ...")
    departures = []
    needle = f",{args.stop},"
    with zf.open("stop_times.txt") as raw:
        text = io.TextIOWrapper(raw, encoding="utf-8-sig")
        header = next(csv.reader([text.readline()]))
        for line in text:
            if needle not in line:  # cheap pre-filter before parsing
                continue
            r = dict(zip(header, next(csv.reader([line]))))
            if r["stop_id"] != args.stop or r["trip_id"] not in trips:
                continue
            t = trips[r["trip_id"]]
            departures.append({
                "time": r["departure_time"] or r["arrival_time"],
                "trip_id": r["trip_id"],
                "service_id": t["service_id"],
                "headsign": r.get("stop_headsign") or t["trip_headsign"],
                "direction_id": t["direction_id"],
            })
    departures.sort(key=lambda d: d["time"])

    services = service_dates(zf, {d["service_id"] for d in departures})
    feed = next(rows(zf, "feed_info.txt"), {})

    out = {
        "generated": datetime.now().isoformat(timespec="seconds"),
        "feed_version": feed.get("feed_version"),
        "feed_end_date": feed.get("feed_end_date"),
        "stop": {"id": stop["stop_id"], "name": stop["stop_name"]},
        # Rough area of the stop (about 1 km) for local weather. The server keeps this
        # to itself: it is not in any API response.
        "area": {"lat": round(float(stop["stop_lat"]), 2), "lon": round(float(stop["stop_lon"]), 2)},
        "route": {"id": route["route_id"], "short_name": route["route_short_name"],
                  "long_name": route["route_long_name"],
                  "color": "#" + (route["route_color"] or "F37727"),
                  "text_color": "#" + (route["route_text_color"] or "000000")},
        "services": services,
        "departures": departures,
    }
    # Only rewrite the file if the schedule itself changed (ignore the timestamp),
    # so re-running it locally doesn't touch the file when ETS hasn't published anything new.
    try:
        old = json.loads(OUT.read_text())
    except (FileNotFoundError, ValueError):
        old = {}
    if {k: v for k, v in old.items() if k != "generated"} == {k: v for k, v in out.items() if k != "generated"}:
        print(f"Schedule unchanged (feed {feed.get('feed_version')}), valid until {feed.get('feed_end_date')}.")
        return
    OUT.parent.mkdir(exist_ok=True)
    OUT.write_text(json.dumps(out, indent=1))

    heads = sorted({d["headsign"] for d in departures})
    print(f"Wrote {OUT} - {len(departures)} departures, headsigns: {heads}")
    print(f"Schedule valid until {feed.get('feed_end_date')}; re-run after that.")


if __name__ == "__main__":
    main()
