#ifdef HAS_4G_MODEM

// =============================================================================
// ModemData - internet connections through the A7682E (part of ModemManager)
//
// The modem does the internet and encryption work itself (AT+CCHOPEN and
// related commands, AT manual V1.09 chapter 19). Up to two connections can be
// open at once. ModemClient.h wraps one of them so that HTTPClient and the IRC
// code can use it in place of a WiFi connection.
//
// Who does what:
//   main loop   dataOpen / dataSend hand one request at a time to the modem
//               task and wait. dataRead takes received data from a buffer.
//   modem task  serviceData() does all the talking to the modem, and keeps
//               each connection's buffer topped up.
//
// Rules that matter:
//   - Page data is read by length, never searched for modem replies.
//   - AT+CCHRECV=n is only sent when AT+CCHRECV? says data is waiting. The
//     manual does not allow it otherwise.
//   - AT+IPR changes the serial speed until the modem restarts. AT+IPREX,
//     which saves it, must never be used.
//   - A phone call always comes first: waits end early when one arrives.
// =============================================================================

#include "ModemManager.h"
#include <string.h>
#include <stdlib.h>

#define MODEM_SERIAL Serial1   // as in ModemManager.cpp
#define BASE_BAUD    115200

#define DATA_FAST_POLL_MS   30       // while a reply is expected
#define DATA_FAST_FOR_MS    20000    // how long after a send or new data
#define DATA_SLOW_POLL_MS   5000     // quiet connection; new data is also announced
#define DATA_STOP_AFTER_MS  60000    // service off this long after the last connection

// Settles "finished" against "gave up waiting" when both happen at once
static portMUX_TYPE s_reqMux = portMUX_INITIALIZER_UNLOCKED;

static bool startsWith(const char* s, const char* prefix) {
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

static int lastNumber(const char* line) {
  const char* p = strrchr(line, ',');
  if (!p) p = strchr(line, ':');
  return p ? atoi(p + 1) : -1;
}

// ---------------------------------------------------------------------------
// Main loop side
// ---------------------------------------------------------------------------

bool ModemManager::dataPrepare() {
  if (!_dataReqDone) _dataReqDone = xSemaphoreCreateBinary();
  if (!_dataReqBuf)  _dataReqBuf = (uint8_t*)ps_malloc(MODEM_DATA_CHUNK);
  if (!_dataReqDone || !_dataReqBuf) return false;
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    if (_data[i].rx) continue;
    uint8_t* mem = (uint8_t*)ps_malloc(MODEM_DATA_RX_SIZE + 1);
    if (!mem) return false;
    _data[i].rx = xStreamBufferCreateStatic(MODEM_DATA_RX_SIZE, 1, mem, &_data[i].rxStruct);
  }
  return true;
}

// Hands the filled-in request to the modem task. False if it failed, was
// never picked up, or took too long.
bool ModemManager::dataRequest(uint32_t wait_ms) {
  xSemaphoreTake(_dataReqDone, 0);   // clear a leftover signal
  _dataReqAbandoned = false;
  _dataReqOK = false;
  _dataReqState = DataReqState::PENDING;
  xTaskNotifyGive(_taskHandle);
  if (xSemaphoreTake(_dataReqDone, pdMS_TO_TICKS(wait_ms)) == pdTRUE) return _dataReqOK;

  portENTER_CRITICAL(&s_reqMux);
  bool finished = _dataReqState == DataReqState::IDLE;
  if (!finished) _dataReqAbandoned = true;   // the modem task then tidies up by itself
  portEXIT_CRITICAL(&s_reqMux);
  if (finished) return _dataReqOK;
  _dataErr = MODEM_DATA_ERR_NOREPLY;
  return false;
}

ModemDataSession* ModemManager::dataSession(int handle) {
  if (handle < 0) return nullptr;
  ModemDataSession& s = _data[handle % MODEM_DATA_SESSIONS];
  return (s.inUse && s.gen == handle / MODEM_DATA_SESSIONS) ? &s : nullptr;
}

int ModemManager::dataOpen(const char* host, uint16_t port, bool secure, uint32_t timeout_ms) {
  if (!_taskHandle) { _dataErr = MODEM_DATA_ERR_OFF; return -1; }
  if (isCallActive()) { _dataErr = MODEM_DATA_ERR_CALL; return -1; }
  if (_state != ModemState::READY && _state != ModemState::SENDING_SMS) {
    _dataErr = MODEM_DATA_ERR_WAIT;
    return -1;
  }
  if (!host || !host[0] || strlen(host) >= sizeof(_dataReqHost) || strpbrk(host, "\"\r\n")) {
    _dataErr = 8;   // invalid parameter
    return -1;
  }
  if (!dataPrepare()) { _dataErr = 7; return -1; }   // memory

  // A request given up on earlier may still be finishing
  unsigned long start = millis();
  while (_dataReqState != DataReqState::IDLE) {
    if (millis() - start > 5000) { _dataErr = MODEM_DATA_ERR_NOREPLY; return -1; }
    vTaskDelay(pdMS_TO_TICKS(10));
  }

  int slot = -1;
  for (int i = 0; i < MODEM_DATA_SESSIONS && slot < 0; i++) if (!_data[i].inUse) slot = i;
  if (slot < 0) { _dataErr = MODEM_DATA_ERR_BUSY; return -1; }

  _dataReq = DataReq::OPEN;
  _dataReqSlot = slot;
  strcpy(_dataReqHost, host);
  _dataReqPort = port;
  _dataReqSecure = secure;
  _dataReqTimeout = timeout_ms;
  // Allow for starting the service, and for one second attempt
  if (!dataRequest(timeout_ms * 2 + 30000)) return -1;
  return (int)_data[slot].gen * MODEM_DATA_SESSIONS + slot;
}

bool ModemManager::dataSend(int handle, const uint8_t* data, size_t len) {
  ModemDataSession* s = dataSession(handle);
  if (!s || !s->open || !_taskHandle || _dataReqState != DataReqState::IDLE) return false;
  if (len == 0) return true;
  if (len > MODEM_DATA_CHUNK) return false;
  _dataReq = DataReq::SEND;
  _dataReqSlot = handle % MODEM_DATA_SESSIONS;
  memcpy(_dataReqBuf, data, len);
  _dataReqLen = len;
  return dataRequest(90000);
}

size_t ModemManager::dataAvailable(int handle) {
  ModemDataSession* s = dataSession(handle);
  return s ? xStreamBufferBytesAvailable(s->rx) : 0;
}

size_t ModemManager::dataRead(int handle, uint8_t* out, size_t len) {
  ModemDataSession* s = dataSession(handle);
  return s ? xStreamBufferReceive(s->rx, out, len, 0) : 0;
}

bool ModemManager::dataConnected(int handle) {
  ModemDataSession* s = dataSession(handle);
  return s && s->open;
}

void ModemManager::dataClose(int handle) {
  ModemDataSession* s = dataSession(handle);
  if (!s) return;
  s->open = false;
  s->needClose = true;   // before inUse, so the modem task never sees it free and unclosed
  s->inUse = false;
  if (_taskHandle) xTaskNotifyGive(_taskHandle);
}

// ---------------------------------------------------------------------------
// Modem task side
// ---------------------------------------------------------------------------

// The modem is starting, or has been switched off: nothing is connected
void ModemManager::dataReset() {
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    ModemDataSession& s = _data[i];
    s.open = s.opening = s.modemOpen = s.peerClosed = s.needClose = s.sentAny = false;
    s.rxEvent = false;
    s.waiting = 0;
  }
  _dataUp = false;
  _dataBaud = BASE_BAUD;
  if (_dataReqState != DataReqState::IDLE) {
    _dataReqState = DataReqState::IDLE;
    _dataReqOK = false;
    _dataErr = MODEM_DATA_ERR_OFF;
    if (_dataReqDone) xSemaphoreGive(_dataReqDone);
  }
}

bool ModemManager::dataInUse() const {
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) if (_data[i].open || _data[i].needClose) return true;
  return false;
}

bool ModemManager::dataBusy() const {
  if (_dataReqState != DataReqState::IDLE) return true;
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    if (_data[i].open && millis() - _data[i].lastActive < DATA_FAST_FOR_MS) return true;
  }
  return false;
}

// Connection messages the modem sends by itself. True if the line was one.
bool ModemManager::dataHandleURC(const char* line) {
  if (!startsWith(line, "+CCH")) return false;
  const char* colon = strchr(line, ':');
  int slot = colon ? atoi(colon + 1) : -1;
  bool valid = slot >= 0 && slot < MODEM_DATA_SESSIONS;

  if (startsWith(line, "+CCHEVENT:")) {
    if (valid) _data[slot].rxEvent = true;
  } else if (startsWith(line, "+CCH_PEER_CLOSED:") || startsWith(line, "+CCH_RECV_CLOSED:")) {
    if (valid) { _data[slot].peerClosed = true; _data[slot].rxEvent = true; }
  } else if (startsWith(line, "+CCH: CCH STOP")) {
    // Network dropped: the service and every connection are gone
    _dataUp = false;
    for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
      _data[i].open = _data[i].opening = _data[i].modemOpen = false;
    }
  } else if (startsWith(line, "+CCHOPEN:")) {
    // Result of an open that was given up on
    if (valid && _data[slot].opening) {
      _data[slot].opening = false;
      _data[slot].modemOpen = lastNumber(line) == 0;
    }
  } else {
    return false;
  }
  return true;
}

// sendAT() reads replies as one block, so a connection message that arrives in
// the middle of, say, a text message check is picked out here.
void ModemManager::dataScanReply(const char* buf) {
  const char* p = buf;
  while ((p = strstr(p, "+CCH")) != nullptr) {
    char line[48];
    int n = 0;
    while (p[n] && p[n] != '\r' && p[n] != '\n' && n < (int)sizeof(line) - 1) { line[n] = p[n]; n++; }
    line[n] = 0;
    dataHandleURC(line);
    p += n;
  }
}

// Next reply line. Anything the modem says by itself (ringing, connection
// messages) is dealt with on the way. 1 = line, 0 = timed out, -1 = call.
int ModemManager::atLine(char* out, int outLen, uint32_t timeout_ms, bool stopForCall) {
  unsigned long start = millis();
  for (;;) {
    while (MODEM_SERIAL.available()) {
      char c = MODEM_SERIAL.read();
      if (c == '\r') continue;
      if (c != '\n') {
        if (_urcPos < URC_BUF_SIZE - 1) _urcBuf[_urcPos++] = c;
        continue;
      }
      if (_urcPos == 0) continue;
      _urcBuf[_urcPos] = 0;
      _urcPos = 0;
      bool waitedFor = _dataOpenWait >= 0 && startsWith(_urcBuf, "+CCHOPEN:")
                       && atoi(_urcBuf + 9) == _dataOpenWait;
      if (!waitedFor && dataHandleURC(_urcBuf)) continue;
      if (strcmp(_urcBuf, "RING") == 0 || startsWith(_urcBuf, "+CLIP:") ||
          strcmp(_urcBuf, "NO CARRIER") == 0 || startsWith(_urcBuf, "VOICE CALL:") ||
          startsWith(_urcBuf, "+CMTI:") || startsWith(_urcBuf, "+AUDIOSTATE:")) {
        processURCLine(_urcBuf);
        continue;
      }
      strncpy(out, _urcBuf, outLen - 1);
      out[outLen - 1] = 0;
      return 1;
    }
    if (stopForCall && isCallActive()) return -1;
    if (millis() - start >= timeout_ms) return 0;
    vTaskDelay(1);
  }
}

// Sends a command and waits for OK. Reply lines go into info, joined by spaces.
bool ModemManager::atCmd(const char* cmd, uint32_t timeout_ms, char* info, int infoLen) {
  char line[160];
  if (info && infoLen) info[0] = 0;
  drainURCs();
  MODEM_SERIAL.println(cmd);
  unsigned long start = millis();
  while (millis() - start < timeout_ms) {
    if (atLine(line, sizeof(line), timeout_ms - (millis() - start), false) <= 0) break;
    if (strcmp(line, "OK") == 0) return true;
    if (strcmp(line, "ERROR") == 0 || startsWith(line, "+CME ERROR")) return false;
    if (info && infoLen) {
      int used = strlen(info);
      snprintf(info + used, infoLen - used, "%s%s", used ? " " : "", line);
    }
  }
  return false;
}

// Sends a command whose result comes on its own line, e.g. "+CCHOPEN: 0,15".
// Returns that line's last number, or a MODEM_DATA_ERR_ value.
int ModemManager::atCmdResult(const char* cmd, const char* prefix, uint32_t timeout_ms, bool stopForCall) {
  char line[160];
  drainURCs();
  MODEM_SERIAL.println(cmd);
  unsigned long start = millis();
  bool gotOK = false;
  while (millis() - start < timeout_ms) {
    int r = atLine(line, sizeof(line), timeout_ms - (millis() - start), stopForCall);
    if (r < 0) return MODEM_DATA_ERR_CALL;
    if (r == 0) break;
    if (strcmp(line, "OK") == 0) { gotOK = true; continue; }
    if (strcmp(line, "ERROR") == 0 || startsWith(line, "+CME ERROR")) {
      // The reason may follow on its own line
      if (atLine(line, sizeof(line), 1000, false) != 1 || !startsWith(line, prefix)) return 2;
      int code = lastNumber(line);
      return code > 0 ? code : 2;
    }
    if (startsWith(line, prefix)) {
      int code = lastNumber(line);
      if (!gotOK) atLine(line, sizeof(line), 500, false);   // the OK that follows
      return code;
    }
  }
  return MODEM_DATA_ERR_NOREPLY;
}

bool ModemManager::atProbe(int tries) {
  for (int i = 0; i < tries; i++) {
    if (atCmd("AT", 500)) return true;
    _urcPos = 0;   // drop anything garbled by the speed change
  }
  return false;
}

// Changes both ends' serial speed. If the modem can't be reached at the new
// speed, goes back to 115200.
bool ModemManager::dataSetBaud(uint32_t baud) {
  if (_dataBaud == baud) return true;
  char cmd[32];
  uint32_t before = _dataBaud;
  snprintf(cmd, sizeof(cmd), "AT+IPR=%lu", (unsigned long)baud);
  if (!atCmd(cmd, 2000)) return false;
  MODEM_SERIAL.flush();
  vTaskDelay(pdMS_TO_TICKS(100));
  MODEM_SERIAL.updateBaudRate(baud);
  vTaskDelay(pdMS_TO_TICKS(50));
  if (atProbe(5)) { _dataBaud = baud; return true; }

  MODEM_SERIAL.updateBaudRate(before);
  vTaskDelay(pdMS_TO_TICKS(50));
  if (!atProbe(5)) {
    Serial.println("[Modem] No answer after changing serial speed");
    MODEM_SERIAL.updateBaudRate(BASE_BAUD);
    _dataBaud = BASE_BAUD;
  }
  return false;
}

// Starts the modem's connection service. Same certificate rule as the WiFi
// browser: any certificate is accepted.
int ModemManager::dataStart() {
  if (_dataUp) return 0;
  dataSetBaud(MODEM_DATA_BAUD);   // carries on at 115200 if this fails
  atCmdResult("AT+CCHSTOP", "+CCHSTOP:", 3000, false);   // in case it was left running
  char cmd[64];
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    snprintf(cmd, sizeof(cmd), "AT+CSSLCFG=\"sslversion\",%d,4", i);       atCmd(cmd, 5000);
    snprintf(cmd, sizeof(cmd), "AT+CSSLCFG=\"authmode\",%d,0", i);         atCmd(cmd, 5000);
    snprintf(cmd, sizeof(cmd), "AT+CSSLCFG=\"ignorelocaltime\",%d,1", i);  atCmd(cmd, 5000);
    snprintf(cmd, sizeof(cmd), "AT+CSSLCFG=\"negotiatetime\",%d,30", i);   atCmd(cmd, 5000);
    snprintf(cmd, sizeof(cmd), "AT+CSSLCFG=\"enableSNI\",%d,1", i);        atCmd(cmd, 5000);
  }
  // Report each send's result, and hold received data until it is asked for
  if (!atCmd("AT+CCHSET=1,1", 5000)) return 2;
  int r = atCmdResult("AT+CCHSTART", "+CCHSTART:", 60000, true);
  if (r == 0) _dataUp = true;
  return r;
}

void ModemManager::dataStop() {
  if (_dataUp) atCmdResult("AT+CCHSTOP", "+CCHSTOP:", 10000, true);
  _dataUp = false;
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    _data[i].open = _data[i].opening = _data[i].modemOpen = false;
  }
}

int ModemManager::dataDoOpen(int slot, uint32_t timeout_ms) {
  ModemDataSession& s = _data[slot];
  char cmd[176];
  int r = 0;
  for (int attempt = 0; attempt < 2; attempt++) {
    r = dataStart();
    if (r == 0) {
      s.peerClosed = s.sentAny = s.rxEvent = false;
      s.waiting = 0;
      snprintf(cmd, sizeof(cmd), "AT+CCHSSLCFG=%d,%d", slot, slot);
      if (s.secure) atCmd(cmd, 5000);
      snprintf(cmd, sizeof(cmd), "AT+CCHOPEN=%d,\"%s\",%u,%d", slot, s.host, s.port, s.secure ? 2 : 1);
      s.opening = true;
      _dataOpenWait = slot;
      r = atCmdResult(cmd, "+CCHOPEN:", timeout_ms, true);
      _dataOpenWait = -1;
      // After a call or no reply the result can still turn up later, so
      // opening stays set and dataHandleURC() takes it from there
      if (r != MODEM_DATA_ERR_CALL && r != MODEM_DATA_ERR_NOREPLY) s.opening = false;
      if (r == 0) {
        s.modemOpen = true;
        s.lastActive = millis();
        s.lastPoll = 0;
        return 0;
      }
    }
    // Service or network trouble: start the service afresh and try once more,
    // unless the other connection is using it
    bool restart = (r == 2 || r == 9 || r == 10 || r == 11 || r == 17) && !_data[1 - slot].modemOpen;
    if (!restart) break;
    dataStop();
  }
  return r;
}

int ModemManager::dataDoSend(int slot) {
  char line[160];
  snprintf(line, sizeof(line), "AT+CCHSEND=%d,%u", slot, (unsigned)_dataReqLen);
  drainURCs();
  MODEM_SERIAL.println(line);

  // Wait for '>', which is not followed by a new line
  unsigned long start = millis();
  bool prompt = false;
  while (!prompt) {
    if (isCallActive()) return MODEM_DATA_ERR_CALL;
    if (millis() - start > 5000) return MODEM_DATA_ERR_NOREPLY;
    if (!MODEM_SERIAL.available()) { vTaskDelay(1); continue; }
    char c = MODEM_SERIAL.read();
    if (c == '>' && _urcPos == 0) { prompt = true; break; }
    if (c == '\r') continue;
    if (c != '\n') { if (_urcPos < URC_BUF_SIZE - 1) _urcBuf[_urcPos++] = c; continue; }
    _urcBuf[_urcPos] = 0;
    bool err = strcmp(_urcBuf, "ERROR") == 0 || startsWith(_urcBuf, "+CME ERROR");
    if (_urcPos > 0 && !err) processURCLine(_urcBuf);
    _urcPos = 0;
    if (err) return _data[slot].peerClosed ? 4 : 2;
  }

  // Once the prompt is up, the modem needs every byte before it does anything else
  MODEM_SERIAL.write(_dataReqBuf, _dataReqLen);
  start = millis();
  while (millis() - start < 60000) {
    int r = atLine(line, sizeof(line), 60000 - (millis() - start), true);
    if (r < 0) return MODEM_DATA_ERR_CALL;
    if (r == 0) break;
    if (strcmp(line, "ERROR") == 0) return _data[slot].peerClosed ? 4 : 2;
    if (startsWith(line, "+CCHSEND:")) return lastNumber(line);
  }
  return MODEM_DATA_ERR_NOREPLY;
}

void ModemManager::dataDoClose(int slot) {
  ModemDataSession& s = _data[slot];
  if (s.modemOpen) {
    // After closing a page that was not read to the end, the modem shuts the
    // next connection too unless it is given a moment. Measured 17 Dec 2026:
    // no pause, 3 of 3 shut; half a second, 0 of 3.
    bool early = s.waiting > 0 || xStreamBufferBytesAvailable(s.rx) > 0;
    char cmd[24];
    snprintf(cmd, sizeof(cmd), "AT+CCHCLOSE=%d", slot);
    atCmdResult(cmd, "+CCHCLOSE:", 10000, true);
    s.modemOpen = false;
    if (early) vTaskDelay(pdMS_TO_TICKS(500));
  }
  s.open = s.opening = s.peerClosed = s.needClose = false;
  s.waiting = 0;
}

// Moves waiting data from the modem into the buffers. True if any was moved.
bool ModemManager::dataPull() {
  bool due = false;
  unsigned long now = millis();
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    ModemDataSession& s = _data[i];
    if (!s.open) continue;
    uint32_t every = now - s.lastActive < DATA_FAST_FOR_MS ? DATA_FAST_POLL_MS : DATA_SLOW_POLL_MS;
    if (s.rxEvent || s.peerClosed || now - s.lastPoll >= every) due = true;
  }
  if (!due) return false;

  char line[160];
  if (!atCmd("AT+CCHRECV?", 5000, line, sizeof(line))) {
    for (int i = 0; i < MODEM_DATA_SESSIONS; i++) _data[i].lastPoll = millis();
    return false;
  }
  const char* p = strstr(line, "+CCHRECV: LEN,");
  int len[MODEM_DATA_SESSIONS] = { 0, 0 };
  if (!p || sscanf(p + 14, "%d,%d", &len[0], &len[1]) < 1) return false;

  bool moved = false;
  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    ModemDataSession& s = _data[i];
    if (!s.open) continue;
    s.lastPoll = millis();
    s.waiting = len[i];
    s.rxEvent = false;
    if (len[i] <= 0) {
      // The site closed it and all of it is read. If nothing has been sent yet,
      // leave it a moment so that dataSend() can open it again.
      if (s.peerClosed && (s.sentAny || millis() - s.lastActive > 5000)) s.open = false;
      continue;
    }
    int want = len[i] < MODEM_DATA_CHUNK ? len[i] : MODEM_DATA_CHUNK;
    if ((int)xStreamBufferSpacesAvailable(s.rx) < want) continue;   // reader is behind

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "AT+CCHRECV=%d,%d", i, want);
    MODEM_SERIAL.println(cmd);
    bool good = false;
    int got = 0;
    while (atLine(line, sizeof(line), 10000, false) == 1) {
      if (strcmp(line, "OK") == 0) continue;
      if (startsWith(line, "+CCHRECV: DATA,")) {
        int n = lastNumber(line);
        if (n <= 0 || got + n > want) break;
        uint8_t buf[256];
        while (n > 0) {
          int have = 0;
          int chunk = n < (int)sizeof(buf) ? n : (int)sizeof(buf);
          unsigned long start = millis();
          while (have < chunk && millis() - start < 3000) {
            if (MODEM_SERIAL.available()) buf[have++] = MODEM_SERIAL.read();
            else vTaskDelay(1);
          }
          if (have < chunk) break;
          xStreamBufferSend(s.rx, buf, have, 0);   // space was checked above
          got += have;
          n -= have;
        }
        if (n > 0) break;
        continue;
      }
      if (startsWith(line, "+CCHRECV:")) { good = lastNumber(line) == 0; break; }
      if (strcmp(line, "ERROR") == 0 || startsWith(line, "+CME ERROR")) break;
      if (got > 0) break;   // page text where a reply should be: bytes went missing
    }
    if (!good) {
      // The rest of this page can't be trusted. Throw away what is still
      // coming in, so that page text can't be taken for a modem message.
      unsigned long start = millis(), last = start;
      while (millis() - last < 300 && millis() - start < 5000) {
        if (MODEM_SERIAL.available()) { MODEM_SERIAL.read(); last = millis(); }
        else vTaskDelay(1);
      }
      _urcPos = 0;
      Serial.println("[Modem] Data lost on an internet connection, closing it");
      s.open = false;
      _dataErr = 6;
      continue;
    }
    s.waiting = len[i] - got;
    s.lastActive = millis();
    if (s.waiting > 0) s.rxEvent = true;
    moved = true;
  }
  return moved;
}

// Called from the modem task's loop
void ModemManager::serviceData() {
  if (isCallActive()) {
    // Calls come first. A waiting request is refused; closing waits.
    if (_dataReqState == DataReqState::PENDING) {
      _dataErr = MODEM_DATA_ERR_CALL;
      _dataReqOK = false;
      _dataReqState = DataReqState::IDLE;
      if (!_dataReqAbandoned) xSemaphoreGive(_dataReqDone);
    }
    return;
  }

  for (int i = 0; i < MODEM_DATA_SESSIONS; i++) {
    if (_data[i].needClose && !_data[i].opening) dataDoClose(i);
    // An open that was given up on and never reported back
    else if (_data[i].needClose && millis() - _data[i].lastActive > 120000) dataStop();
  }

  if (_dataReqState == DataReqState::PENDING) {
    _dataReqState = DataReqState::RUNNING;
    int r;
    bool opened = false;
    ModemDataSession& s = _data[_dataReqSlot];
    if (_dataReqAbandoned) {
      r = MODEM_DATA_ERR_NOREPLY;
    } else if (_dataReq == DataReq::OPEN) {
      strcpy(s.host, _dataReqHost);
      s.port = _dataReqPort;
      s.secure = _dataReqSecure;
      s.lastActive = millis();
      if (s.opening) dataStop();          // left over from an earlier attempt
      xStreamBufferReset(s.rx);
      r = dataDoOpen(_dataReqSlot, _dataReqTimeout);
      if (r == 0) {
        s.gen = (s.gen + 1) & 0x3FFF;
        opened = true;
      } else if (s.opening) {
        s.needClose = true;
      }
    } else {
      r = dataDoSend(_dataReqSlot);
      // A connection that was shut before anything was sent on it can safely
      // be opened again
      if (!s.sentAny && (r == 2 || r == 4)) {
        Serial.println("[Modem] Connection closed before use, opening it again");
        char cmd[24];
        snprintf(cmd, sizeof(cmd), "AT+CCHCLOSE=%d", _dataReqSlot);
        atCmdResult(cmd, "+CCHCLOSE:", 3000, true);
        s.modemOpen = false;
        if (!_data[1 - _dataReqSlot].modemOpen) dataStop();
        xStreamBufferReset(s.rx);
        r = dataDoOpen(_dataReqSlot, 30000);
        if (r == 0) { s.open = true; r = dataDoSend(_dataReqSlot); }
      }
      if (r == 0) {
        s.sentAny = true;
        s.lastActive = millis();
        s.lastPoll = 0;
      } else {
        s.open = false;
      }
    }
    portENTER_CRITICAL(&s_reqMux);
    bool wanted = !_dataReqAbandoned;
    if (wanted) {
      _dataErr = r;
      _dataReqOK = (r == 0);
    }
    if (opened) {
      s.needClose = !wanted;
      s.inUse = wanted;
      s.open = wanted;
    }
    _dataReqState = DataReqState::IDLE;
    portEXIT_CRITICAL(&s_reqMux);
    if (wanted) xSemaphoreGive(_dataReqDone);
  }

  // Several reads in a row while a page is arriving, then back to the loop so
  // calls and key presses are looked after
  for (int i = 0; i < 4 && !isCallActive() && _dataReqState == DataReqState::IDLE; i++) {
    if (!dataPull()) break;
  }

  // Nobody connected for a while: stop the service, back to the normal speed
  if (dataInUse()) {
    _dataIdleSince = millis();
  } else if ((_dataUp || _dataBaud != BASE_BAUD) && millis() - _dataIdleSince > DATA_STOP_AFTER_MS) {
    dataStop();
    dataSetBaud(BASE_BAUD);
  }
}

#endif // HAS_4G_MODEM
