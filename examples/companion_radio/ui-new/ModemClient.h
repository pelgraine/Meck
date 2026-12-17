#pragma once

// =============================================================================
// ModemClient - a 4G connection that stands in for a WiFi one
//
// Use it wherever a WiFiClient (plain) or WiFiClientSecure (encrypted) pointer
// is expected: HTTPClient and the IRC code don't know the difference. The
// modem does the encryption. See ModemData.cpp.
//
// Guard: HAS_4G_MODEM
// =============================================================================

#ifdef HAS_4G_MODEM

#include <WiFiClient.h>
#include "ModemManager.h"

class ModemClient : public WiFiClient {
  int     _handle = -1;
  bool    _secure;
  bool    _yieldToCalls;
  uint8_t _buf[256];        // saves going to the shared buffer for every byte
  size_t  _pos = 0, _len = 0;

  // A phone call is on: a web page gives up straight away
  bool cutOff() const { return _yieldToCalls && modemManager.isCallActive(); }

  bool fill() {
    if (cutOff()) return false;
    if (_pos < _len) return true;
    _pos = 0;
    _len = modemManager.dataRead(_handle, _buf, sizeof(_buf));
    return _len > 0;
  }

public:
  // yieldToCalls: true for web pages, which stop for a phone call. IRC passes
  // false, so that its connection is still there afterwards.
  ModemClient(bool secure, bool yieldToCalls) : _secure(secure), _yieldToCalls(yieldToCalls) {}
  ~ModemClient() { stop(); }
  ModemClient(const ModemClient&) = delete;
  ModemClient& operator=(const ModemClient&) = delete;

  int connect(const char* host, uint16_t port, int32_t timeout_ms) override {
    stop();
    // HTTPClient allows 5 s by default, which is too short for 4G
    if (timeout_ms < 30000) timeout_ms = 30000;
    _handle = modemManager.dataOpen(host, port, _secure, timeout_ms);
    return _handle >= 0;
  }
  int connect(const char* host, uint16_t port) override { return connect(host, port, 30000); }
  int connect(IPAddress ip, uint16_t port, int32_t timeout_ms) override {
    return connect(ip.toString().c_str(), port, timeout_ms);
  }
  int connect(IPAddress ip, uint16_t port) override { return connect(ip, port, 30000); }

  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* data, size_t size) override {
    size_t done = 0;
    while (done < size) {
      size_t n = size - done < MODEM_DATA_CHUNK ? size - done : MODEM_DATA_CHUNK;
      if (!modemManager.dataSend(_handle, data + done, n)) break;
      done += n;
    }
    return done;
  }
  using Print::write;

  int available() override {
    return cutOff() ? 0 : (_len - _pos) + modemManager.dataAvailable(_handle);
  }
  int read() override { return fill() ? _buf[_pos++] : -1; }
  int peek() override { return fill() ? _buf[_pos] : -1; }
  int read(uint8_t* out, size_t size) override {
    size_t done = 0;
    while (done < size && fill()) {
      size_t n = _len - _pos < size - done ? _len - _pos : size - done;
      memcpy(out + done, _buf + _pos, n);
      _pos += n;
      done += n;
    }
    return done ? (int)done : -1;
  }

  // As WiFiClient: throws away what has arrived
  void flush() override {
    while (fill()) _pos = _len;
  }
  void stop() override {
    if (_handle >= 0) modemManager.dataClose(_handle);
    _handle = -1;
    _pos = _len = 0;
  }
  uint8_t connected() override {
    return _handle >= 0 && !cutOff() && (modemManager.dataConnected(_handle) || available() > 0);
  }
  int setTimeout(uint32_t seconds) override {
    Stream::setTimeout(seconds * 1000);
    return 0;
  }
  int fd() const override { return -1; }
};

#endif // HAS_4G_MODEM
