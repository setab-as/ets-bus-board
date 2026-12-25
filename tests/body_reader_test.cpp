// Tests for firmware/bus_board/body_reader.h, run on a PC by test_firmware.py.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
using std::max;
using std::min;

static uint32_t clockMs = 0;
static uint32_t millis() { return clockMs; }
static void delay(uint32_t ms) { clockMs += ms; }

#include "../firmware/bus_board/body_reader.h"

// A connection whose data arrives in bursts, with a gap before each one.
struct FakeClient {
  std::string data;
  bool open;  // stays connected after the data runs out
  int burst = 700, ready = 0, reads = 0;
  int available() {
    if (!ready && !data.empty()) {
      ready = min(burst, (int)data.size());
      return 0;  // the gap
    }
    return ready;
  }
  bool connected() { return open || !data.empty(); }
  int read(uint8_t *buf, size_t n) {
    n = min(n, (size_t)ready);
    memcpy(buf, data.data(), n);
    data.erase(0, n);
    ready -= n;
    reads++;
    return n;
  }
};

static int failures = 0;
static void check(bool ok, const char *what) {
  if (!ok) printf("FAILED: %s\n", what), failures++;
}
template <class R>
static std::string readAll(R &r) {
  std::string out;
  for (int c; (c = r.read()) >= 0;) out += (char)c;
  return out;
}

int main() {
  std::string body;
  for (int i = 0; i < 5000; i++) body += (char)('a' + i % 26);

  {
    FakeClient c{body, true};
    BodyReader<FakeClient> r(c, 5000, false);
    check(readAll(r) == body, "a body with a known length is read whole");
    check(r.finish(), "a body with a known length leaves the connection usable");
    check(c.reads < 30, "the body is read in blocks, not byte by byte");
  }
  {
    std::string sent = "7D0\r\n" + body.substr(0, 2000) + "\r\nbb8;note=x\r\n" + body.substr(2000) + "\r\n0\r\nTrailer: x\r\n\r\n";
    FakeClient c{sent, true};
    BodyReader<FakeClient> r(c, -1, true);
    check(readAll(r) == body, "a chunked body is put back together");
    check(r.finish(), "a chunked body leaves the connection usable");
    check(c.data.empty(), "nothing of a chunked body is left on the connection");
  }
  {
    FakeClient c{"6\r\n{\"a\":1\r\n3\r\n}\n \r\n0\r\n\r\n", true};
    BodyReader<FakeClient> r(c, -1, true);
    for (int i = 0; i < 7; i++) r.read();  // a JSON reader stops at the closing bracket
    check(r.finish() && c.data.empty(), "finish() reads what the JSON reader left behind");
  }
  {
    FakeClient c{"1388\r\n" + body.substr(0, 1000), false};
    BodyReader<FakeClient> r(c, -1, true);
    check(readAll(r).size() == 1000 && !r.finish(), "a chunked body that is cut off is not whole");
  }
  {
    FakeClient c{body.substr(0, 1000), true};
    clockMs = 0;
    BodyReader<FakeClient> r(c, 5000, false);
    check(readAll(r).size() == 1000 && !r.finish(), "a body that stalls is not whole");
    check(clockMs > 5000 && clockMs < 20000, "a stalled download is given up after a few seconds");
  }
  {
    FakeClient c{body, false};
    BodyReader<FakeClient> r(c, -1, false);
    check(readAll(r) == body, "a body of unknown length is read until the connection closes");
    check(!r.finish(), "a connection that ended the body by closing can't be used again");
  }
  {
    FakeClient c{"<html>oops</html>", true};
    BodyReader<FakeClient> r(c, -1, true);
    check(readAll(r).empty() && !r.finish(), "something that isn't chunked is refused");
  }
  if (!failures) puts("ok");
  return failures ? 1 : 0;
}
