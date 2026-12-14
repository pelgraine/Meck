#include "SerialBLEInterface.h"
#include "esp_bt.h"
#include "esp_gap_ble_api.h"

// See the following for generating UUIDs:
// https://www.uuidgenerator.net/

#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E" // UART service UUID
#define CHARACTERISTIC_UUID_RX "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

#define ADVERT_RESTART_DELAY  1000   // millis

#ifdef MECK_BLE_SENSOR_ADVERT
// Experiment (2026-10-26): make the node look like a Bluetooth heart-rate
// sensor as well as a MeshCore node, so a Garmin watch's Sensors & Accessories
// search lists it and the watch firmware runs its own pairing, which can ask
// for a PIN (Connect IQ apps cannot). The Heart Rate characteristics carry the
// same MITM permissions as UART, so the watch has to pair before it can
// subscribe. No heart-rate data is ever sent.
//
// Advertising packet (31 bytes max): flags, 16-bit Heart Rate service UUID,
// appearance "Heart Rate Belt", and the device name (shortened to fit).
// Scan response: the 128-bit UART service UUID, so phone apps that filter on
// it still find the node.
#define SENSOR_SVC_UUID        0x180D   // Heart Rate
#define SENSOR_CHR_HRM_UUID    0x2A37   // Heart Rate Measurement (notify)
#define SENSOR_CHR_LOC_UUID    0x2A38   // Body Sensor Location (read)
#define SENSOR_APPEARANCE      0x0341   // Heart Rate Belt
#define ADV_NAME_MAX_BYTES     18       // 31 - flags(3) - 16-bit svc(4) - appearance(4) - name header(2)
#endif

// BLE transmit power for connections, advertising and scanning: +9 dBm unless
// a build sets another esp_power_level_t level with a flag, for example
//   -D MECK_BLE_TX_POWER=ESP_PWR_LVL_P15
// (the ESP32-S3 levels in esp_bt.h run from ESP_PWR_LVL_N24 to ESP_PWR_LVL_P21
// in 3 dB steps).
#ifndef MECK_BLE_TX_POWER
#define MECK_BLE_TX_POWER  ESP_PWR_LVL_P9
#endif

#ifdef MECK_BLE_SMALL_MTU_SPLIT
// Slice tags for small-MTU peers. No real frame can start with one of these:
// command codes are below 0x80 and push codes stop at 0x90. When slicing is in
// effect, every frame to or from the peer travels as [tag][len][payload]
// slices; the length byte lets stream-style transports
// recover slice boundaries as well.
#define SLICE_TAG_FIRST   0xF0   // first slice of a multi-slice frame
#define SLICE_TAG_MIDDLE  0xF1
#define SLICE_TAG_LAST    0xF2
#define SLICE_TAG_SINGLE  0xF3   // whole frame fits in one slice
#define SLICE_TAG_MASK    0xFC   // (b & MASK) == SLICE_TAG_FIRST matches any tag
#ifndef MECK_BLE_SPLIT_MAX_MTU
#define MECK_BLE_SPLIT_MAX_MTU 23   // slice outgoing frames when the peer MTU is at or below this
#endif
#endif

void SerialBLEInterface::begin(const char* prefix, char* name, uint32_t pin_code) {
  _pin_code = pin_code;

  if (strcmp(name, "@@MAC") == 0) {
    uint8_t addr[8];
    memset(addr, 0, sizeof(addr));
    esp_efuse_mac_get_default(addr);
    sprintf(name, "%02X%02X%02X%02X%02X%02X",    // modify (IN-OUT param)
          addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);
  }
  // Store the device name and defer the actual controller bring-up
  // (BLEDevice::init + GATT setup) until the first enable(). This keeps the BT
  // controller powered down while BLE is disabled -- the standalone-first
  // default -- which reclaims its idle current. The controller comes up on the
  // first enable and, as with the web-reader teardown path, stays up until the
  // next reboot thereafter.
  snprintf(_dev_name, sizeof(_dev_name), "%s%s", prefix, name);
  _begun = false;
}

// Deferred BLE controller + GATT bring-up. Called from the first enable() so
// the controller is not powered while BLE is disabled.
void SerialBLEInterface::_realBegin() {
  // Create the BLE Device
  BLEDevice::init(_dev_name);
  BLEDevice::setSecurityCallbacks(this);
  BLEDevice::setMTU(MAX_FRAME_SIZE);

  // Boost BLE TX power for improved range (MECK_BLE_TX_POWER above: +9 dBm
  // unless the build sets another level; up from default +3 dBm)
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, MECK_BLE_TX_POWER);
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, MECK_BLE_TX_POWER);
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_SCAN, MECK_BLE_TX_POWER);

  BLESecurity  sec;
  sec.setStaticPIN(_pin_code);
#ifdef MECK_BLE_JUST_WORKS
  // Garmin Connect IQ has no way to enter a PIN, so a watch can only reach an
  // encrypted-but-unverified ("just works") link. Drop the MITM requirement so
  // that link is accepted. The static PIN above is then never asked for.
  sec.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_BOND);
#else
  sec.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
#endif

  //BLEDevice::setPower(ESP_PWR_LVL_N8);

  // Create the BLE Server
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(this);

  // Create the BLE Service
  pService = pServer->createService(SERVICE_UUID);

  // Create a BLE Characteristic
  pTxCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_TX, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
#ifdef MECK_BLE_JUST_WORKS
  pTxCharacteristic->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
#else
  pTxCharacteristic->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM);
#endif
  pTxCharacteristic->addDescriptor(new BLE2902());

  BLECharacteristic * pRxCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_RX, BLECharacteristic::PROPERTY_WRITE);
#ifdef MECK_BLE_JUST_WORKS
  pRxCharacteristic->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
#else
  pRxCharacteristic->setAccessPermissions(ESP_GATT_PERM_WRITE_ENC_MITM);
#endif
  pRxCharacteristic->setCallbacks(this);

#ifdef MECK_BLE_SENSOR_ADVERT
  // Heart Rate service: notify-only measurement plus body sensor location,
  // with the same link requirement as the UART characteristics (encrypted
  // under MECK_BLE_JUST_WORKS, authenticated/MITM otherwise).
#ifdef MECK_BLE_JUST_WORKS
  const esp_gatt_perm_t sensorRead  = ESP_GATT_PERM_READ_ENCRYPTED;
  const esp_gatt_perm_t sensorWrite = ESP_GATT_PERM_WRITE_ENCRYPTED;
#else
  const esp_gatt_perm_t sensorRead  = ESP_GATT_PERM_READ_ENC_MITM;
  const esp_gatt_perm_t sensorWrite = ESP_GATT_PERM_WRITE_ENC_MITM;
#endif
  pSensorService = pServer->createService(BLEUUID((uint16_t)SENSOR_SVC_UUID));
  BLECharacteristic* pHrm = pSensorService->createCharacteristic(BLEUUID((uint16_t)SENSOR_CHR_HRM_UUID), BLECharacteristic::PROPERTY_NOTIFY);
  pHrm->setAccessPermissions(sensorRead);
  BLE2902* pHrmCccd = new BLE2902();
  pHrmCccd->setAccessPermissions(sensorRead | sensorWrite);
  pHrm->addDescriptor(pHrmCccd);
  uint8_t hrmInit[2] = { 0x00, 0x00 };   // flags byte + 8-bit value 0
  pHrm->setValue(hrmInit, 2);
  BLECharacteristic* pLoc = pSensorService->createCharacteristic(BLEUUID((uint16_t)SENSOR_CHR_LOC_UUID), BLECharacteristic::PROPERTY_READ);
  pLoc->setAccessPermissions(sensorRead);
  uint8_t locChest = 1;
  pLoc->setValue(&locChest, 1);

  // Advertising data: flags, Heart Rate UUID, appearance, name (shortened to
  // ADV_NAME_MAX_BYTES at a UTF-8 character boundary if needed).
  BLEAdvertisementData adv;
  adv.setFlags(ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT);
  adv.setCompleteServices(BLEUUID((uint16_t)SENSOR_SVC_UUID));
  adv.setAppearance(SENSOR_APPEARANCE);
  size_t nameLen = strlen(_dev_name);
  if (nameLen <= ADV_NAME_MAX_BYTES) {
    adv.setName(std::string(_dev_name, nameLen));
  } else {
    size_t cut = ADV_NAME_MAX_BYTES;
    while (cut > 0 && (((uint8_t)_dev_name[cut]) & 0xC0) == 0x80) cut--;   // do not split a UTF-8 sequence
    adv.setShortName(std::string(_dev_name, cut));
  }
  BLEAdvertisementData rsp;
  rsp.setCompleteServices(BLEUUID(SERVICE_UUID));
  pServer->getAdvertising()->setAdvertisementData(adv);
  pServer->getAdvertising()->setScanResponseData(rsp);
  BLE_DEBUG_PRINTLN("sensor advert: HR service + UART in scan response, name bytes=%u", (unsigned)nameLen);
#else
  pServer->getAdvertising()->addServiceUUID(SERVICE_UUID);
#endif
}

// -------- BLESecurityCallbacks methods

uint32_t SerialBLEInterface::onPassKeyRequest() {
  BLE_DEBUG_PRINTLN("onPassKeyRequest()");
  return _pin_code;
}

void SerialBLEInterface::onPassKeyNotify(uint32_t pass_key) {
  BLE_DEBUG_PRINTLN("onPassKeyNotify(%u)", pass_key);
}

bool SerialBLEInterface::onConfirmPIN(uint32_t pass_key) {
  BLE_DEBUG_PRINTLN("onConfirmPIN(%u)", pass_key);
  return true;
}

bool SerialBLEInterface::onSecurityRequest() {
  BLE_DEBUG_PRINTLN("onSecurityRequest()");
  return true;  // allow
}

void SerialBLEInterface::onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) {
  if (cmpl.success) {
    BLE_DEBUG_PRINTLN(" - SecurityCallback - Authentication Success");
    deviceConnected = true;
    _auth_ok = true;

    // Take the peer address from the event itself. A peer that pairs at
    // connect time (e.g. a bonded Garmin watch) reaches this callback before
    // onConnect() has stored _remote_bda, leaving it zeroed and making the
    // three requests below fail with "Invalid connection remote_bda".
    memcpy(_remote_bda, cmpl.bd_addr, 6);

    // Request fast connection interval (15ms) for faster contact sync.
    // Phone may negotiate higher, but most modern phones accept 15ms.
    // Units are 1.25ms, so 12 = 15ms, 16 = 20ms.
    esp_ble_conn_update_params_t conn_params;
    memcpy(conn_params.bda, _remote_bda, 6);
#ifdef MECK_BLE_SLOW_INTERVAL
    if (_peer_mtu > 23) {
      // A phone that raised its MTU before pairing finished (seen on the
      // T-Beam 1W2, 10 Dec 2026, MeshCore fork delete-me 5105e1ed:
      // onMtuChanged's fast request came first and the relaxed one below then
      // replaced it, so contact sync ran at the watch's pace). Keep it fast.
      conn_params.min_int = 12;   // 15ms   (12 x 1.25ms)
      conn_params.max_int = 16;   // 20ms   (16 x 1.25ms)
      conn_params.latency = 0;    // no skipped intervals
      conn_params.timeout = 400;  // 4 seconds supervision timeout
      esp_ble_gap_update_conn_params(&conn_params);
      BLE_DEBUG_PRINTLN(" - Large-MTU peer: requested fast connection interval (15-20ms)");
    } else {
    // Watch link: a message every few minutes does not need a 15 ms interval,
    // and a fast interval keeps the watch radio (and this stack) busy all day.
    conn_params.min_int = 80;   // 100ms  (80 x 1.25ms)
    conn_params.max_int = 160;  // 200ms  (160 x 1.25ms)
    conn_params.latency = 2;    // peer may skip 2 intervals when idle
    conn_params.timeout = 600;  // 6 seconds supervision timeout
    esp_ble_gap_update_conn_params(&conn_params);
    BLE_DEBUG_PRINTLN(" - Requested relaxed connection interval (100-200ms)");
    }
#else
    conn_params.min_int = 12;   // 15ms   (12 × 1.25ms)
    conn_params.max_int = 16;   // 20ms   (16 × 1.25ms)
    conn_params.latency = 0;    // no skipped intervals
    conn_params.timeout = 400;  // 4 seconds supervision timeout
    esp_ble_gap_update_conn_params(&conn_params);
    BLE_DEBUG_PRINTLN(" - Requested fast connection interval (15-20ms)");
#endif

#ifdef MECK_BLE_NO_PHY_UPDATE
    // A Garmin watch paired through its sensor menu answers the 2M PHY request
    // in a way the ESP32-S3 controller does not survive (assert in
    // lld_con.c during the PHY update procedure, 2026-10-26). The watch keeps
    // a 23-byte MTU anyway, so neither request gains anything: skip both.
    BLE_DEBUG_PRINTLN(" - PHY/DLE requests skipped (MECK_BLE_NO_PHY_UPDATE)");
#else
    // Request 2M PHY for doubled air data rate (BLE 5.0, supported on ESP32-S3)
    // Note: ESP-IDF misspells "preferred" as "prefered" in their API
    esp_ble_gap_set_prefered_phy(_remote_bda,
                                  0,   // all_phys: no preference flags, use tx/rx masks
                                  ESP_BLE_GAP_PHY_2M_PREF_MASK,
                                  ESP_BLE_GAP_PHY_2M_PREF_MASK,
                                  ESP_BLE_GAP_PHY_OPTIONS_NO_PREF);
    esp_ble_gap_set_pkt_data_len(_remote_bda, 251);   // Request DLE (max link-layer PDU)
    BLE_DEBUG_PRINTLN(" - Requested 2M PHY and DLE (251 bytes)");
#endif
  } else {
    BLE_DEBUG_PRINTLN(" - SecurityCallback - Authentication Failure*");
    _auth_ok = false;

    //pServer->removePeerDevice(pServer->getConnId(), true);
    pServer->disconnect(pServer->getConnId());
    adv_restart_time = millis() + ADVERT_RESTART_DELAY;
  }
}

// -------- BLEServerCallbacks methods

void SerialBLEInterface::onConnect(BLEServer* pServer) {
}

void SerialBLEInterface::onConnect(BLEServer* pServer, esp_ble_gatts_cb_param_t *param) {
  BLE_DEBUG_PRINTLN("onConnect(), conn_id=%d, mtu=%d", param->connect.conn_id, pServer->getPeerMTU(param->connect.conn_id));
  last_conn_id = param->connect.conn_id;
  memcpy(_remote_bda, param->connect.remote_bda, 6);
#ifdef MECK_BLE_SLOW_INTERVAL
  _peer_mtu = 23;   // new link: default MTU until the peer raises it
#endif
}

void SerialBLEInterface::onMtuChanged(BLEServer* pServer, esp_ble_gatts_cb_param_t* param) {
  uint16_t mtu = pServer->getPeerMTU(param->mtu.conn_id);
  BLE_DEBUG_PRINTLN("onMtuChanged(), mtu=%d", mtu);
#ifdef MECK_BLE_SLOW_INTERVAL
  _peer_mtu = mtu;   // read again when pairing finishes (onAuthenticationComplete)
  // The relaxed interval requested at authentication suits a watch, which
  // never raises its MTU above 23. A peer that negotiates a larger MTU is a
  // phone about to sync contacts; at 100-200 ms the notify buffer overflows
  // and contact frames are dropped (2026-10-26), so give phones the fast
  // interval they have always had.
  if (mtu > 23) {
    esp_ble_conn_update_params_t conn_params;
    memcpy(conn_params.bda, _remote_bda, 6);
    conn_params.min_int = 12;   // 15ms   (12 x 1.25ms)
    conn_params.max_int = 16;   // 20ms   (16 x 1.25ms)
    conn_params.latency = 0;    // no skipped intervals
    conn_params.timeout = 400;  // 4 seconds supervision timeout
    esp_ble_gap_update_conn_params(&conn_params);
    BLE_DEBUG_PRINTLN(" - Large-MTU peer: requested fast connection interval (15-20ms)");
  }
#endif
}

void SerialBLEInterface::onDisconnect(BLEServer* pServer) {
  BLE_DEBUG_PRINTLN("onDisconnect()");
  _auth_ok = false;
#ifdef MECK_BLE_SLOW_INTERVAL
  _peer_mtu = 23;
#endif
  if (_isEnabled) {
    adv_restart_time = millis() + ADVERT_RESTART_DELAY;

    // loop() will detect this on next loop, and set deviceConnected to false
  }
}

// -------- BLECharacteristicCallbacks methods

void SerialBLEInterface::onWrite(BLECharacteristic* pCharacteristic, esp_ble_gatts_cb_param_t* param) {
  uint8_t* rxValue = pCharacteristic->getData();
  int len = pCharacteristic->getLength();

#ifdef MECK_BLE_SMALL_MTU_SPLIT
  if (len >= 1 && (rxValue[0] & SLICE_TAG_MASK) == SLICE_TAG_FIRST) {   // any SLICE_TAG_*
    uint8_t tag = rxValue[0];
    if (tag == SLICE_TAG_FIRST || tag == SLICE_TAG_SINGLE) _rx_len = 0;
    if (_rx_len < 0) return;                                  // middle/last with no start: drop
    if (len < 2) return;                                      // no length byte
    int n = rxValue[1];
    if (n > len - 2) n = len - 2;                             // never read past the write
    if (_rx_len + n > MAX_FRAME_SIZE) { _rx_len = -1; return; }   // oversize: drop the frame
    memcpy(&_rx_buf[_rx_len], rxValue + 2, n);
    _rx_len += n;
    if (tag == SLICE_TAG_LAST || tag == SLICE_TAG_SINGLE) {
      Frame frame;
      frame.len = _rx_len;
      memcpy(frame.buf, _rx_buf, _rx_len);
      if (xQueueSend(recv_queue, &frame, 0) != pdTRUE) {
        BLE_DEBUG_PRINTLN("ERROR: onWrite(), recv_queue is full! (sliced)");
      }
      _rx_len = -1;
    }
    return;
  }
#endif
  if (len > MAX_FRAME_SIZE) {
    BLE_DEBUG_PRINTLN("ERROR: onWrite(), frame too big, len=%d", len);
  } else {
    Frame frame;
    frame.len = len;
    memcpy(frame.buf, rxValue, len);

    if (xQueueSend(recv_queue, &frame, 0) != pdTRUE) {
      BLE_DEBUG_PRINTLN("ERROR: onWrite(), recv_queue is full!");
    }
  }
}

// ---------- public methods

void SerialBLEInterface::enable() { 
  if (_isEnabled) return;

  if (!_begun) {        // deferred controller bring-up on first enable
    _realBegin();
    _begun = true;
  }

  _isEnabled = true;
  clearBuffers();

  // Start the service
  pService->start();
#ifdef MECK_BLE_SENSOR_ADVERT
  pSensorService->start();
#endif

  // Start advertising

  //pServer->getAdvertising()->setMinInterval(500);
  //pServer->getAdvertising()->setMaxInterval(1000);

  pServer->getAdvertising()->start();
  adv_restart_time = 0;
}

void SerialBLEInterface::disable() {
  bool wasEnabled = _isEnabled;
  _isEnabled = false;

  BLE_DEBUG_PRINTLN("SerialBLEInterface::disable");

  // Only try BLE operations if we were previously enabled
  // (avoids accessing dead BLE objects after btStop/mem_release)
  if (wasEnabled && pServer) {
    pServer->getAdvertising()->stop();
    pServer->disconnect(last_conn_id);
    pService->stop();
#ifdef MECK_BLE_SENSOR_ADVERT
    pSensorService->stop();
#endif
  }
  oldDeviceConnected = deviceConnected = false;
  adv_restart_time = 0;
  clearBuffers();
}

size_t SerialBLEInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) {
    BLE_DEBUG_PRINTLN("writeFrame(), frame too big, len=%d", len);
    return 0;
  }

  if (deviceConnected && len > 0) {
    if (send_queue_len >= FRAME_QUEUE_SIZE) {
      BLE_DEBUG_PRINTLN("writeFrame(), send_queue is full!");
      return 0;
    }

    send_queue[send_queue_len].len = len;  // add to send queue
    memcpy(send_queue[send_queue_len].buf, src, len);
    send_queue_len++;

    return len;
  }
  return 0;
}

#define  BLE_WRITE_MIN_INTERVAL   7

bool SerialBLEInterface::isWriteBusy() const {
  return millis() < _last_write + BLE_WRITE_MIN_INTERVAL;   // still too soon to start another write?
}

size_t SerialBLEInterface::checkRecvFrame(uint8_t dest[]) {
  if (!_isEnabled) return 0;  // BLE disabled — skip all BLE operations

  if (send_queue_len > 0   // first, check send queue
    && millis() >= _last_write + BLE_WRITE_MIN_INTERVAL    // space the writes apart
  ) {
    _last_write = millis();
#ifdef MECK_BLE_SMALL_MTU_SPLIT
    bool popFrame = true;
    uint16_t mtu = pServer->getPeerMTU(last_conn_id);
    if (mtu <= MECK_BLE_SPLIT_MAX_MTU) {
      // Small-MTU peer: send the next slice of the frame at the head of the
      // queue, one slice per pass (keeps BLE_WRITE_MIN_INTERVAL pacing). The
      // frame is only popped once its last slice has gone.
      int room = (int)mtu - 3 - 2;                 // ATT payload minus tag and length bytes
      if (room < 1) room = 1;
      int total = send_queue[0].len;
      int n = total - _tx_off;
      if (n > room) n = room;
      bool first = (_tx_off == 0);
      bool last  = (_tx_off + n >= total);
      uint8_t chunk[MAX_FRAME_SIZE + 1];
      chunk[0] = (first && last) ? SLICE_TAG_SINGLE
               : first ? SLICE_TAG_FIRST
               : last  ? SLICE_TAG_LAST : SLICE_TAG_MIDDLE;
      chunk[1] = (uint8_t)n;
      memcpy(&chunk[2], &send_queue[0].buf[_tx_off], n);
      pTxCharacteristic->setValue(chunk, n + 2);
      pTxCharacteristic->notify();
      BLE_DEBUG_PRINTLN("writeSlice: tag=%02X off=%d n=%d of %d", chunk[0], (int)_tx_off, n, total);
      _tx_off += n;
      if (last) {
        _tx_off = 0;
        BLE_DEBUG_PRINTLN("writeBytes: sz=%d, hdr=%d (sliced)", total, (uint32_t) send_queue[0].buf[0]);
      } else {
        popFrame = false;
      }
    } else {
#endif
    pTxCharacteristic->setValue(send_queue[0].buf, send_queue[0].len);
    pTxCharacteristic->notify();

    BLE_DEBUG_PRINTLN("writeBytes: sz=%d, hdr=%d", (uint32_t)send_queue[0].len, (uint32_t) send_queue[0].buf[0]);
#ifdef MECK_BLE_SMALL_MTU_SPLIT
    }
    if (popFrame) {
#endif
    send_queue_len--;
    if (send_queue_len > 0) {
      memmove(&send_queue[0], &send_queue[1], send_queue_len * sizeof(Frame));
    }
#ifdef MECK_BLE_SMALL_MTU_SPLIT
    }
#endif
  }

  Frame frame;
  if (xQueueReceive(recv_queue, &frame, 0) == pdTRUE) {   // check recv queue
    memcpy(dest, frame.buf, frame.len);
    BLE_DEBUG_PRINTLN("readBytes: sz=%d, hdr=%d", (uint32_t) frame.len, (uint32_t) dest[0]);
    return frame.len;
  }

  if (pServer->getConnectedCount() == 0) {
    deviceConnected = false;
  } else if (_auth_ok) {
    // Authentication can complete before the GATT connect event (a bonded
    // peer, e.g. a Garmin watch, encrypts immediately). The connected count
    // is still 0 then, so the line above resets deviceConnected; restore it
    // once the connect event has landed.
    deviceConnected = true;
  }

  if (deviceConnected != oldDeviceConnected) {
    if (!deviceConnected) {    // disconnecting
      clearBuffers();

      BLE_DEBUG_PRINTLN("SerialBLEInterface -> disconnecting...");

      //pServer->getAdvertising()->setMinInterval(500);
      //pServer->getAdvertising()->setMaxInterval(1000);

      adv_restart_time = millis() + ADVERT_RESTART_DELAY;
    } else {
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> stopping advertising");
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> connecting...");
      // connecting
      // do stuff here on connecting
      pServer->getAdvertising()->stop();
      adv_restart_time = 0;
    }
    oldDeviceConnected = deviceConnected;
  }

  if (adv_restart_time && millis() >= adv_restart_time) {
    if (pServer->getConnectedCount() == 0) {
      BLE_DEBUG_PRINTLN("SerialBLEInterface -> re-starting advertising");
      pServer->getAdvertising()->start();  // re-Start advertising
    }
    adv_restart_time = 0;
  }
  return 0;
}

bool SerialBLEInterface::isConnected() const {
  return deviceConnected;  //pServer != NULL && pServer->getConnectedCount() > 0;
}