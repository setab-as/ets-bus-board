"""Tests for the data server (board_data.py and api/).

Run from the project folder:  python -m unittest discover tests

They use a made-up schedule and never touch the network, so they work on a
fresh copy of the project, before build_schedule.py has been run.
"""
import http.client
import importlib.util
import json
import re
import sys
import threading
import unittest
from http.server import HTTPServer
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).parent.parent
sys.path.insert(0, str(ROOT))

SCHEDULE = {
    "feed_end_date": "20991231",
    "stop": {"id": "2002", "name": "University Transit Centre"},
    "route": {"id": "004", "short_name": "4", "long_name": "Example", "color": "#F37727", "text_color": "#000000"},
    "services": {},
    "departures": [],
}
with mock.patch.object(Path, "read_text", return_value=json.dumps(SCHEDULE)):
    import board_data


def load_api(name):
    spec = importlib.util.spec_from_file_location(f"api_{name}", ROOT / "api" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def board_setting(name):
    """A number from the board's config.h."""
    text = (ROOT / "firmware" / "bus_board" / "config.h").read_text(encoding="utf-8")
    return int(re.search(rf"#define {name} (\d+)", text).group(1))


def cache_seconds(header, directive):
    found = re.search(rf"\b{directive}=(\d+)", header)
    return int(found.group(1)) if found else 0


class FakeReply:
    def __init__(self, body):
        self.body = body

    def read(self):
        return self.body

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False


WEATHER_OK = json.dumps({
    "current": {"temperature_2m": -7.6, "apparent_temperature": -12.2, "weather_code": 2, "is_day": 1},
    "daily": {"temperature_2m_max": [-3.1], "temperature_2m_min": [-14.8]},
}).encode()


class ServerTest(unittest.TestCase):
    def setUp(self):
        self.clock = 1_000_000.0
        board_data._live.update(fetched=0.0, by_trip={}, error=None)
        board_data._weather.update(at=0.0, result=None)
        patcher = mock.patch.object(board_data.time, "time", lambda: self.clock)
        patcher.start()
        self.addCleanup(patcher.stop)

    def answer(self, *replies):
        """Make the next downloads give these replies (bytes, or an error to raise)."""
        effects = [r if isinstance(r, Exception) else FakeReply(r) for r in replies]
        patcher = mock.patch.object(board_data, "urlopen", side_effect=effects)
        fetch = patcher.start()
        self.addCleanup(patcher.stop)
        return fetch

    def get(self, module, path):
        """GET a path from one of the api/ functions. Returns (status, Cache-Control, JSON)."""
        server = HTTPServer(("127.0.0.1", 0), module.handler)
        module.handler.log_message = lambda *a: None
        thread = threading.Thread(target=server.handle_request)
        thread.start()
        conn = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=10)
        conn.request("GET", path)
        reply = conn.getresponse()
        body = json.loads(reply.read())
        conn.close()
        thread.join()
        server.server_close()
        return reply.status, reply.headers["Cache-Control"], body


class BusTimesAreFresh(ServerTest):
    """The board asks every BUS_REFRESH_ACTIVE ms. No cache may last that long, or
    the board gets the answer to an earlier request."""

    def setUp(self):
        super().setUp()
        self.poll = board_setting("BUS_REFRESH_ACTIVE") / 1000

    @unittest.skipIf(board_data.gtfs_realtime_pb2 is None, "needs gtfs-realtime-bindings")
    def test_each_check_reads_the_live_feed_again(self):
        fetch = self.answer(b"", b"")
        board_data.live_predictions()
        self.clock += self.poll
        board_data.live_predictions()
        self.assertEqual(fetch.call_count, 2)

    def test_the_cdn_never_keeps_an_answer_until_the_next_check(self):
        with mock.patch.object(board_data, "gtfs_realtime_pb2", None):
            status, cache, _ = self.get(load_api("departures"), "/api/departures?direction=0")
        self.assertEqual(status, 200)
        kept = cache_seconds(cache, "s-maxage") + cache_seconds(cache, "stale-while-revalidate")
        self.assertLess(kept, self.poll)


class FailedWeatherIsRetried(ServerTest):
    def test_a_failure_is_forgotten_after_a_minute(self):
        self.answer(OSError("down"), WEATHER_OK)
        self.assertIn("unavailable", board_data.weather()["error"])
        self.clock += 60
        self.assertIsNone(board_data.weather()["error"])

    def test_a_failure_is_not_retried_at_once(self):
        fetch = self.answer(OSError("down"), WEATHER_OK)
        board_data.weather()
        self.clock += 5
        board_data.weather()
        self.assertEqual(fetch.call_count, 1)

    def test_good_weather_is_kept_for_ten_minutes(self):
        fetch = self.answer(WEATHER_OK, WEATHER_OK)
        board_data.weather()
        self.clock += 599
        self.assertEqual(board_data.weather()["temp"], -8)
        self.assertEqual(fetch.call_count, 1)

    def test_the_cdn_does_not_keep_a_failure(self):
        self.answer(OSError("down"))
        _, cache, body = self.get(load_api("weather"), "/api/weather")
        self.assertIn("unavailable", body["error"])
        self.assertEqual(cache, "no-store")

    def test_the_cdn_keeps_good_weather(self):
        self.answer(WEATHER_OK)
        _, cache, body = self.get(load_api("weather"), "/api/weather")
        self.assertEqual(body["temp"], -8)
        self.assertEqual(cache_seconds(cache, "s-maxage"), 600)


if __name__ == "__main__":
    unittest.main()
