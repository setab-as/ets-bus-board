// Reads the body of a web reply a block at a time. Asking the HTTPS library for one byte
// at a time is slow, and a connection can only be used again once its reply is all read.
#pragma once
#include <ctype.h>
#include <stdint.h>

template <class Client>
class BodyReader {
 public:
  // `length`: bytes in the body, or -1 if the server didn't say. `chunked`: the body comes
  // in pieces, each with its size in front (HTTP/1.1).
  BodyReader(Client &c, int length, bool isChunked) : client(c), left(isChunked ? 0 : length), chunked(isChunked) {}

  // The next byte, or -1 at the end of the body (or if the download stops).
  int read() {
    if (ended || (left == 0 && !nextChunk())) return -1;
    int c = raw();
    if (c < 0) ended = true;
    else if (left > 0) left--;
    return c;
  }

  // Reads the last bit, after the JSON. True if the body arrived whole, so the connection
  // can take another request.
  bool finish() {
    for (int i = 0; i < 4096 && read() >= 0; i++) {}
    return whole;
  }

 private:
  Client &client;
  int left;  // bytes to come in this chunk (or the whole body), or -1 for "until it closes"
  bool chunked, started = false, ended = false, whole = false;
  uint8_t buf[512];
  int at = 0, have = 0;

  bool nextChunk() {
    ended = true;  // unless there is another chunk
    if (!chunked) {
      whole = true;
      return false;
    }
    if (started && lineLength() != 0) return false;  // the line break after the last chunk
    started = true;
    int size = 0, digits = 0, c;
    while ((c = raw()) >= 0 && isxdigit(c) && ++digits < 8) size = size * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    if (!digits) return false;
    while (c >= 0 && c != '\n') c = raw();
    if (c < 0) return false;
    if (size == 0) {  // the last one: skip to the empty line that ends the reply
      int n;
      while ((n = lineLength()) > 0) {}
      whole = n == 0;
      return false;
    }
    left = size;
    ended = false;
    return true;
  }

  // Skips a line. Returns its length, or -1 if the download stops.
  int lineLength() {
    int n = 0, c;
    while ((c = raw()) >= 0 && c != '\n') n += c != '\r';
    return c < 0 ? -1 : n;
  }

  int raw() { return at < have || fill() ? buf[at++] : -1; }

  // Waits through pauses in the download: large replies arrive in bursts.
  bool fill() {
    uint32_t start = millis();
    int ready;
    while ((ready = client.available()) <= 0) {
      if (!client.connected() || millis() - start > 8000) return false;
      delay(1);
    }
    at = 0;
    have = client.read(buf, min(ready, (int)sizeof buf));
    return have > 0;
  }
};
