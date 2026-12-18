#include "MyMesh.h"

#include <Arduino.h> // needed for PlatformIO
#include <Mesh.h>
#include "RadioPresets.h"        // Shared radio presets (serial CLI + settings screen)

#ifdef MECK_LORAFISH
// ---- LoRaGotchi DX fish: DX visit state and radio samples (from LoRaGotchi DX's MyMesh.cpp) ----
#include "ui-new/loragotchi/LoRaFish.h"
#include "loragotchi/LoRagotchiChannel.h"
LoRagotchiChannel::Result LoRagotchiChannel::startupResult = LoRagotchiChannel::Result::AlreadyJoined;
#ifdef ESP32
#include <Preferences.h>
#endif

#ifndef LORAFISH_MONO_PIXEL_TINT_RGB565
#if defined(HELTEC_LORA_V4_OLED)
#define LORAFISH_MONO_PIXEL_TINT_RGB565 0x03B0
#else
#define LORAFISH_MONO_PIXEL_TINT_RGB565 0xFFFF
#endif
#endif

#include "loragotchi/LoRaFishCommit.h"
#include "loragotchi/LoRaFishArrival.h"
static LoRaFishCommitFrame loRaFishCommitFrame;
LoRaGotchiDXHomeState loragotchiDXHome;
LoRaGotchiDXGuestState loragotchiDXGuest;
LoRaFishGuestReturn loragotchiDXGuestReturn;
LoRaFishVisit loragotchiDXVisit;
LoRaFishReservation loragotchiDXReservation;
static LoRaFishArrival loRaFishArrival;
bool loragotchiDXLocalColorCapable = false;
bool loragotchiDXLocalHasColorGenes = false;
uint8_t loragotchiDXLocalColorIndex = 0;
uint8_t loragotchiDXLocalScalesColorIndex = 0;
uint8_t loragotchiDXLocalEyesColorIndex = 0;
uint8_t loragotchiDXLocalMonoPanel = 0;
uint16_t loragotchiDXLocalSpecies = LoRaFishSpecies::TropicalFish;
uint16_t loragotchiDXLocalMonoPixelTint = LORAFISH_MONO_PIXEL_TINT_RGB565;
bool loragotchiDXReturnedFromMonochrome = false;

static constexpr uint32_t LORAFISH_DX_STATE_MAGIC = 0x4C464732UL; // "LFG2"
static constexpr uint16_t LORAFISH_DX_STATE_VERSION = 4;

static void loragotchiDXResetTravelStateForMigration() {
  // Keep the local fish identity, but never inherit travel/session state from
  // an older firmware layout. This brings the local fish safely HOME.
  loragotchiDXHome.pending = false;
  loragotchiDXHome.committing = false;
  loragotchiDXHome.away = false;
  loragotchiDXHome.returned = false;
  loragotchiDXHome.completedVisit = false;
  loragotchiDXHome.communityVisit = false;
  loragotchiDXHome.txid = 0;
  loragotchiDXHome.destinationIndex = 0;
  loragotchiDXHome.destinationName[0] = '\0';
  loragotchiDXHome.destinationKnown = false;
  memset(loragotchiDXHome.destinationKey, 0, sizeof(loragotchiDXHome.destinationKey));

  // Old reservations/visitors cannot be trusted across a schema migration.
  loragotchiDXGuest = LoRaGotchiDXGuestState{};
  loragotchiDXGuestReturn = LoRaFishGuestReturn{};
  loRaFishArrival = LoRaFishArrival{};
  loragotchiDXVisit = LoRaFishVisit{};
  loragotchiDXReservation = LoRaFishReservation{};
}

void loragotchiDXSave() {
#ifdef ESP32
  Preferences p;
  if(p.begin("lfgdx",false)) {
    p.putUInt("magic", LORAFISH_DX_STATE_MAGIC);
    p.putUShort("ver", LORAFISH_DX_STATE_VERSION);
    p.putBytes("home",&loragotchiDXHome,sizeof(loragotchiDXHome));
    p.putBytes("guest",&loragotchiDXGuest,sizeof(loragotchiDXGuest));
    p.end();
  }
#endif
}

void loragotchiDXLoad() {
  // DX travel is deliberately SESSION-ONLY state.
  // We load the previous home record only to retain the stable fishid, then
  // every boot repatriates the local fish and empties the guest slot.
  uint32_t savedFishId = 0;
#ifdef ESP32
  Preferences p;
  if(p.begin("lfgdx",true)) {
    LoRaGotchiDXHomeState savedHome{};
    const size_t storedSize=p.getBytesLength("home");
    // Identity fields retain their original prefix offsets; new routing keys
    // are appended. Preserve fishid when upgrading the prior 48-byte record.
    if(storedSize == offsetof(LoRaGotchiDXHomeState,destinationKey) ||
        storedSize == sizeof(savedHome)) {
      p.getBytes("home",&savedHome,storedSize);
      savedFishId = savedHome.fishid;
    }
    p.end();
  }
#endif

  loragotchiDXHome = LoRaGotchiDXHomeState{};
  loragotchiDXHome.fishid = savedFishId;
  loragotchiDXGuest = LoRaGotchiDXGuestState{};
  loragotchiDXGuestReturn = LoRaFishGuestReturn{};
  loRaFishArrival = LoRaFishArrival{};
  loragotchiDXVisit = LoRaFishVisit{};
  loragotchiDXReservation = LoRaFishReservation{};
  loragotchiDXReturnedFromMonochrome = false;

  Serial.println("[LFG1 PEER] BOOT: DX session cleared; local fish HOME; guest slot EMPTY");

  // Persist the clean baseline. This also upgrades older NVS layouts to the
  // current magic/version without ever restoring stale travel state.
  loragotchiDXSave();
}

float lorafish_last_rssi = -127.0f;
float lorafish_last_snr = 0.0f;
unsigned long lorafish_last_rf_ms = 0;
uint32_t lorafish_rf_sample_seq = 0;
#endif  // MECK_LORAFISH

#ifdef HAS_4G_MODEM
  #include "ModemManager.h"      // Serial CLI modem commands
#endif
#if defined(MECK_AUDIO_VARIANT) || defined(HAS_4G_MODEM)
  #include "NotifSounds.h"       // per-channel tones move when a channel is deleted
#endif

#if defined(LilyGo_TDeck_Pro_Max)
  #include "DRV2605Haptic.h"     // inline haptic driver for the 'buzz' CLI test command
#endif

#define CMD_APP_START                 1
#define CMD_SEND_TXT_MSG              2
#define CMD_SEND_CHANNEL_TXT_MSG      3
#define CMD_GET_CONTACTS              4 // with optional 'since' (for efficient sync)
#define CMD_GET_DEVICE_TIME           5
#define CMD_SET_DEVICE_TIME           6
#define CMD_SEND_SELF_ADVERT          7
#define CMD_SET_ADVERT_NAME           8
#define CMD_ADD_UPDATE_CONTACT        9
#define CMD_SYNC_NEXT_MESSAGE         10
#define CMD_SET_RADIO_PARAMS          11
#define CMD_SET_RADIO_TX_POWER        12
#define CMD_RESET_PATH                13
#define CMD_SET_ADVERT_LATLON         14
#define CMD_REMOVE_CONTACT            15
#define CMD_SHARE_CONTACT             16
#define CMD_EXPORT_CONTACT            17
#define CMD_IMPORT_CONTACT            18
#define CMD_REBOOT                    19
#define CMD_GET_BATT_AND_STORAGE      20   // was CMD_GET_BATTERY_VOLTAGE
#define CMD_SET_TUNING_PARAMS         21
#define CMD_DEVICE_QEURY              22
#define CMD_EXPORT_PRIVATE_KEY        23
#define CMD_IMPORT_PRIVATE_KEY        24
#define CMD_SEND_RAW_DATA             25
#define CMD_SEND_LOGIN                26
#define CMD_SEND_STATUS_REQ           27
#define CMD_HAS_CONNECTION            28
#define CMD_LOGOUT                    29 // 'Disconnect'
#define CMD_GET_CONTACT_BY_KEY        30
#define CMD_GET_CHANNEL               31
#define CMD_SET_CHANNEL               32
#define CMD_SIGN_START                33
#define CMD_SIGN_DATA                 34
#define CMD_SIGN_FINISH               35
#define CMD_SEND_TRACE_PATH           36
#define CMD_SET_DEVICE_PIN            37
#define CMD_SET_OTHER_PARAMS          38
#define CMD_SEND_TELEMETRY_REQ        39  // can deprecate this
#define CMD_GET_CUSTOM_VARS           40
#define CMD_SET_CUSTOM_VAR            41
#define CMD_GET_ADVERT_PATH           42
#define CMD_GET_TUNING_PARAMS         43
// NOTE: CMD range 44..49 parked, potentially for WiFi operations
#define CMD_SEND_BINARY_REQ           50
#define CMD_FACTORY_RESET             51
#define CMD_SEND_PATH_DISCOVERY_REQ   52
#define CMD_SET_FLOOD_SCOPE_KEY       54   // v8+ (per-channel scope key from BLE app)
#define CMD_SEND_CONTROL_DATA         55   // v8+
#define CMD_GET_STATS                 56   // v8+, second byte is stats type

// Control data sub-types for active node discovery
#define CTL_TYPE_NODE_DISCOVER_REQ    0x80
#define CTL_TYPE_NODE_DISCOVER_RESP   0x90
#define CMD_SEND_ANON_REQ             57
#define CMD_SET_AUTOADD_CONFIG        58
#define CMD_GET_AUTOADD_CONFIG        59
#define CMD_GET_ALLOWED_REPEAT_FREQ   60
#define CMD_SET_PATH_HASH_MODE        61
#define CMD_SEND_CHANNEL_DATA         62
#define CMD_SET_DEFAULT_FLOOD_SCOPE   63   // v1.15+ (device-wide default scope name+key)
#define CMD_GET_DEFAULT_FLOOD_SCOPE   64   // v1.15+ (query current default scope)
#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
#define CMD_RUN_CLI_COMMAND           66   // v14+ (upstream app command line)
#endif
#if defined(BLE_PIN_CODE) && defined(MECK_WIFI_COMPANION)
// Combined BLE + WiFi companion (meck_max_ble_wifi): defined in main.cpp
extern bool meckCompanionCommand(const char* command, char* reply);
extern void meckCompanionPoll();
#endif

// Stats sub-types for CMD_GET_STATS
#define STATS_TYPE_CORE               0
#define STATS_TYPE_RADIO              1
#define STATS_TYPE_PACKETS             2

#define RESP_CODE_OK                  0
#define RESP_CODE_ERR                 1
#define RESP_CODE_CONTACTS_START      2  // first reply to CMD_GET_CONTACTS
#define RESP_CODE_CONTACT             3  // multiple of these (after CMD_GET_CONTACTS)
#define RESP_CODE_END_OF_CONTACTS     4  // last reply to CMD_GET_CONTACTS
#define RESP_CODE_SELF_INFO           5  // reply to CMD_APP_START
#define RESP_CODE_SENT                6  // reply to CMD_SEND_TXT_MSG
#define RESP_CODE_CONTACT_MSG_RECV    7  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CHANNEL_MSG_RECV    8  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CURR_TIME           9  // a reply to CMD_GET_DEVICE_TIME
#define RESP_CODE_NO_MORE_MESSAGES    10 // a reply to CMD_SYNC_NEXT_MESSAGE
#define RESP_CODE_EXPORT_CONTACT      11
#define RESP_CODE_BATT_AND_STORAGE    12 // a reply to a CMD_GET_BATT_AND_STORAGE
#define RESP_CODE_DEVICE_INFO         13 // a reply to CMD_DEVICE_QEURY
#define RESP_CODE_PRIVATE_KEY         14 // a reply to CMD_EXPORT_PRIVATE_KEY
#define RESP_CODE_DISABLED            15
#define RESP_CODE_CONTACT_MSG_RECV_V3 16 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_MSG_RECV_V3 17 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_INFO        18 // a reply to CMD_GET_CHANNEL
#define RESP_CODE_SIGN_START          19
#define RESP_CODE_SIGNATURE           20
#define RESP_CODE_CUSTOM_VARS         21
#define RESP_CODE_ADVERT_PATH         22
#define RESP_CODE_TUNING_PARAMS       23
#define RESP_CODE_STATS               24   // v8+, second byte is stats type
#define RESP_CODE_AUTOADD_CONFIG      25
#define RESP_ALLOWED_REPEAT_FREQ      26
#define RESP_CODE_CHANNEL_DATA_RECV   27
#define MAX_CHANNEL_DATA_LENGTH       (MAX_FRAME_SIZE - 9)
#define RESP_CODE_DEFAULT_FLOOD_SCOPE 28   // v1.15+
#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
#define RESP_CODE_CLI_REPLY           29   // v14+, a reply to CMD_RUN_CLI_COMMAND
#endif

#define SEND_TIMEOUT_BASE_MILLIS        500
#define FLOOD_SEND_TIMEOUT_FACTOR       16.0f
#define DIRECT_SEND_PERHOP_FACTOR       6.0f
#define DIRECT_SEND_PERHOP_EXTRA_MILLIS 250
#define LAZY_CONTACTS_WRITE_DELAY       5000
#define USER_IDLE_SAVE_THRESHOLD       15000  // Defer saves until 15s after last keypress
#define CONTACTS_SAVE_INTERVAL       43200000  // 12h: cap chunked contact flush to twice a day

#define PUBLIC_GROUP_PSK                "izOH6cXN6mrJ5e26oRXNcg=="

// these are _pushed_ to client app at any time
#define PUSH_CODE_ADVERT                0x80
#define PUSH_CODE_PATH_UPDATED          0x81
#define PUSH_CODE_SEND_CONFIRMED        0x82
#define PUSH_CODE_MSG_WAITING           0x83
#define PUSH_CODE_RAW_DATA              0x84
#define PUSH_CODE_LOGIN_SUCCESS         0x85
#define PUSH_CODE_LOGIN_FAIL            0x86
#define PUSH_CODE_STATUS_RESPONSE       0x87
#define PUSH_CODE_LOG_RX_DATA           0x88
#define PUSH_CODE_TRACE_DATA            0x89
#define PUSH_CODE_NEW_ADVERT            0x8A
#define PUSH_CODE_TELEMETRY_RESPONSE    0x8B
#define PUSH_CODE_BINARY_RESPONSE       0x8C
#define PUSH_CODE_PATH_DISCOVERY_RESPONSE 0x8D
#define PUSH_CODE_CONTROL_DATA          0x8E   // v8+
#define PUSH_CODE_CONTACT_DELETED       0x8F // used to notify client app of deleted contact when overwriting oldest
#define PUSH_CODE_CONTACTS_FULL         0x90 // used to notify client app that contacts storage is full

#ifdef MECK_WATCH_EXT
// ---- Meck watch extensions (MECK_WATCH_EXT) ----
// Meck-only commands and responses for a thin client such as the Garmin app.
// Codes sit in ranges the standard protocol does not use: commands from 0x70,
// responses from 0x60 (standard responses stop at 28, pushes start at 0x80).
#define CMD_MECK_HELLO            0x70   // [ver] -> RESP_MECK_INFO; marks this client as the watch
#define CMD_MECK_GET_CANNED       0x71   // [slot] -> RESP_MECK_CANNED
#define CMD_MECK_GET_SENT_TRACK   0x72   // [n: 0 = most recent] -> RESP_MECK_SENT_TRACK
#define CMD_MECK_GET_SCOPE        0x73   // [idx] -> RESP_MECK_SCOPE
#define CMD_MECK_DISCOVER_START   0x74   // -> OK; runs the node's own 30 s discovery scan
#define CMD_MECK_DISCOVER_GET     0x75   // [n] -> RESP_MECK_DISCOVER
#define CMD_MECK_GET_FAV          0x76   // [n] -> RESP_MECK_FAV (n-th favourite contact)
#define CMD_MECK_RESOLVE          0x77   // [plen][pubkey prefix] -> RESP_MECK_RESOLVE

#define RESP_MECK_INFO            0x60   // [ext_ver][canned_slots][bph][scope_count]
#define RESP_MECK_CANNED          0x61   // [slot][text...] (empty text = unused slot)
#define RESP_MECK_SENT_TRACK      0x62   // [n][active][fingerprint*12][repeats][bph][count][hash*bph*count][snr*count]
#define RESP_MECK_CHANNEL_MSG     0x63   // [snr*4][scope_idx][path_len][channel_idx][txt_type][timestamp:4][path bytes][text]
#define RESP_MECK_SCOPE           0x64   // [idx][name...] (empty = no such scope)
#define RESP_MECK_DISCOVER        0x65   // [n][active][count] then, if n < count: [type][snr*4][path_len][known][pubkey:2][name...]
#define RESP_MECK_FAV             0x66   // [n][count] then, if n < count: [type][last_advert:4][pubkey:32][name...]
#define RESP_MECK_RESOLVE         0x67   // [plen][prefix][name...] (empty name = unknown)
#define MECK_WATCH_EXT_VER        1
// Meck Garmin LoRaGotchi (as Meck-P4; fish builds with MECK_LORAFISH): the
// watch draws the node's tank and fish screen. The hello reply gains a last
// byte, flags (1 = this node has LoRaGotchi); older watch apps ignore it.
#define CMD_MECK_FISH_PAGE        0x78   // [what: 0 tank, 1 fish screen][start item] -> RESP_MECK_FISH_PAGE
#define CMD_MECK_FISH_INPUT       0x79   // [kind: 0 key, 1 open fish screen, 2 tank hold, 3 page (key 1 next, 0 previous)][key] -> RESP_MECK_FISH_INPUT
#define RESP_MECK_FISH_PAGE       0x68   // see loRaFishWatchPage (ui-new/loragotchi/LoRaFish.cpp)
#define RESP_MECK_FISH_INPUT      0x69   // [result: 0 stay, 1 exit, 2 home (tank), 3 open fish screen]
#define MECK_WATCH_FLAG_LORAGOTCHI 0x01
#define MECK_WATCH_FLAG_LAND       0x02   // Land build: the watch draws the meadow and the Land pictures
#endif

#define ERR_CODE_UNSUPPORTED_CMD        1
#define ERR_CODE_NOT_FOUND              2
#define ERR_CODE_TABLE_FULL             3
#define ERR_CODE_BAD_STATE              4
#define ERR_CODE_FILE_IO_ERROR          5
#define ERR_CODE_ILLEGAL_ARG            6

#define MAX_SIGN_DATA_LEN               (8 * 1024) // 8K

// Auto-add config bitmask
// Bit 0: If set, overwrite oldest non-favourite contact when contacts file is full
// Bits 1-4: these indicate which contact types to auto-add when manual_contact_mode = 0x01
#define AUTO_ADD_OVERWRITE_OLDEST (1 << 0)  // 0x01 - overwrite oldest non-favourite when full
#define AUTO_ADD_CHAT             (1 << 1)  // 0x02 - auto-add Chat (Companion) (ADV_TYPE_CHAT)
#define AUTO_ADD_REPEATER         (1 << 2)  // 0x04 - auto-add Repeater (ADV_TYPE_REPEATER)
#define AUTO_ADD_ROOM_SERVER      (1 << 3)  // 0x08 - auto-add Room Server (ADV_TYPE_ROOM)
#define AUTO_ADD_SENSOR           (1 << 4)  // 0x10 - auto-add Sensor (ADV_TYPE_SENSOR)

// All type bits combined (excludes overwrite flag)
#define AUTO_ADD_ALL_TYPES (AUTO_ADD_CHAT | AUTO_ADD_REPEATER | \
                            AUTO_ADD_ROOM_SERVER | AUTO_ADD_SENSOR)

void MyMesh::writeOKFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_OK;
  _serial->writeFrame(buf, 1);
}
void MyMesh::writeErrFrame(uint8_t err_code) {
  uint8_t buf[2];
  buf[0] = RESP_CODE_ERR;
  buf[1] = err_code;
  _serial->writeFrame(buf, 2);
}

void MyMesh::writeDisabledFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_DISABLED;
  _serial->writeFrame(buf, 1);
}

size_t MyMesh::writeContactRespFrame(uint8_t code, const ContactInfo &contact) {
  int i = 0;
  out_frame[i++] = code;
  memcpy(&out_frame[i], contact.id.pub_key, PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  out_frame[i++] = contact.type;
  out_frame[i++] = contact.flags;
  out_frame[i++] = contact.out_path_len;
  memcpy(&out_frame[i], contact.out_path, MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  StrHelper::strzcpy((char *)&out_frame[i], contact.name, 32);
  i += 32;
  memcpy(&out_frame[i], &contact.last_advert_timestamp, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lat, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lon, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.lastmod, 4);
  i += 4;
  return _serial->writeFrame(out_frame, i);
}

void MyMesh::updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len) {
  int i = 0;
  uint8_t code = frame[i++]; // eg. CMD_ADD_UPDATE_CONTACT
  memcpy(contact.id.pub_key, &frame[i], PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  contact.type = frame[i++];
  contact.flags = frame[i++];
  contact.out_path_len = frame[i++];
  memcpy(contact.out_path, &frame[i], MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  memcpy(contact.name, &frame[i], 32);
  contact.name[sizeof(contact.name) - 1] = 0;   // the app is not trusted to NUL-terminate (upstream MeshCore #3945)
  i += 32;
  memcpy(&contact.last_advert_timestamp, &frame[i], 4);
  i += 4;
  if (len >= i + 8) { // optional fields
    memcpy(&contact.gps_lat, &frame[i], 4);
    i += 4;
    memcpy(&contact.gps_lon, &frame[i], 4);
    i += 4;
    if (len >= i + 4) {
      memcpy(&last_mod, &frame[i], 4);
    }
  }
}

bool MyMesh::Frame::isChannelMsg() const {
#ifdef MECK_WATCH_EXT
  if (buf[0] == RESP_MECK_CHANNEL_MSG) return true;
#endif
  return buf[0] == RESP_CODE_CHANNEL_MSG_RECV || buf[0] == RESP_CODE_CHANNEL_MSG_RECV_V3 ||
         buf[0] == RESP_CODE_CHANNEL_DATA_RECV;
}

#if defined(MECK_OFFLINE_QUEUE_PSRAM)

// Offline queue in PSRAM, used as a circular buffer (ported from the MeshCore
// fork's T-Beam 1W2 builds). offline_queue_head is the oldest frame; taking a
// frame advances the head instead of moving the rest of the queue down.
void MyMesh::initOfflineQueue() {
#if defined(BOARD_HAS_PSRAM) && defined(ESP32)
  if (offline_queue == nullptr) {
    offline_queue = (Frame*) ps_malloc(OFFLINE_QUEUE_SIZE * sizeof(Frame));
  }
#endif
  if (offline_queue == nullptr) {
    offline_queue = new Frame[OFFLINE_QUEUE_SIZE];
  }
  offline_queue_head = 0;
}

void MyMesh::addToOfflineQueue(const uint8_t frame[], int len) {
  if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {
    MESH_DEBUG_PRINTLN("WARN: offline_queue is full!");
    // Scan for the oldest channel message to evict (preserves direct messages)
    for (int i = 0; i < offline_queue_len; i++) {
      int idx = (offline_queue_head + i) % OFFLINE_QUEUE_SIZE;
      if (offline_queue[idx].isChannelMsg()) {
        MESH_DEBUG_PRINTLN("INFO: removed oldest channel message from queue.");
        // Shift logical entries from this position toward the tail by one slot
        for (int j = i; j < offline_queue_len - 1; j++) {
          int src = (offline_queue_head + j + 1) % OFFLINE_QUEUE_SIZE;
          int dst = (offline_queue_head + j)     % OFFLINE_QUEUE_SIZE;
          offline_queue[dst] = offline_queue[src];
        }
        int tail = (offline_queue_head + offline_queue_len - 1) % OFFLINE_QUEUE_SIZE;
        offline_queue[tail].len = len;
        memcpy(offline_queue[tail].buf, frame, len);
        return;
      }
    }
    MESH_DEBUG_PRINTLN("INFO: no channel messages to remove from queue.");
  } else {
    int tail = (offline_queue_head + offline_queue_len) % OFFLINE_QUEUE_SIZE;
    offline_queue[tail].len = len;
    memcpy(offline_queue[tail].buf, frame, len);
    offline_queue_len++;
  }
}

int MyMesh::getFromOfflineQueue(uint8_t frame[]) {
  if (offline_queue_len > 0) {                                  // check offline queue
    size_t len = offline_queue[offline_queue_head].len;         // take from head
    memcpy(frame, offline_queue[offline_queue_head].buf, len);
    offline_queue_head = (offline_queue_head + 1) % OFFLINE_QUEUE_SIZE;  // advance head
    offline_queue_len--;
    return len;
  }
  return 0; // queue is empty
}

#else

void MyMesh::addToOfflineQueue(const uint8_t frame[], int len) {
  if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {
    MESH_DEBUG_PRINTLN("WARN: offline_queue is full!");
    int pos = 0;
    while (pos < offline_queue_len) {
      if (offline_queue[pos].isChannelMsg()) {
        for (int i = pos; i < offline_queue_len - 1; i++) { // delete oldest channel msg from queue
          offline_queue[i] = offline_queue[i + 1];
        }
        MESH_DEBUG_PRINTLN("INFO: removed oldest channel message from queue.");
        offline_queue[offline_queue_len - 1].len = len;
        memcpy(offline_queue[offline_queue_len - 1].buf, frame, len);
        return;
      }
      pos++;
    }
    MESH_DEBUG_PRINTLN("INFO: no channel messages to remove from queue.");
  } else {
    offline_queue[offline_queue_len].len = len;
    memcpy(offline_queue[offline_queue_len].buf, frame, len);
    offline_queue_len++;
  }
}

int MyMesh::getFromOfflineQueue(uint8_t frame[]) {
  if (offline_queue_len > 0) {         // check offline queue
    size_t len = offline_queue[0].len; // take from top of queue
    memcpy(frame, offline_queue[0].buf, len);

    offline_queue_len--;
    for (int i = 0; i < offline_queue_len; i++) { // delete top item from queue
      offline_queue[i] = offline_queue[i + 1];
    }
    return len;
  }
  return 0; // queue is empty
}

#endif  // MECK_OFFLINE_QUEUE_PSRAM

float MyMesh::getAirtimeBudgetFactor() const {
  return _prefs.airtime_factor;
}

int MyMesh::getInterferenceThreshold() const {
  return _prefs.interference_threshold;
}

uint8_t MyMesh::getTxFailResetThreshold() const {
  return _prefs.tx_fail_reset_threshold;
}
uint8_t MyMesh::getRxFailRebootThreshold() const {
  return _prefs.rx_fail_reboot_threshold;
}
void MyMesh::onRxUnrecoverable() {
  board.reboot();
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

uint8_t MyMesh::getExtraAckTransmitCount() const {
  return _prefs.multi_acks;
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (uint32_t)(_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * 0.5f);
  return getRNG()->nextInt(0, 5*t + 1);
}

uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (uint32_t)(_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * 0.2f);
  return getRNG()->nextInt(0, 5*t + 1);
}

uint8_t MyMesh::getAutoAddMaxHops() const {
  if (_forceNextImport) return 0;  // explicit user add from Last Heard / Discovery: no hop limit
  return _prefs.autoadd_max_hops;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
#ifdef MECK_LORAFISH
  lorafish_last_rssi = rssi;
  lorafish_last_snr = snr;
  lorafish_last_rf_ms = millis();
  lorafish_rf_sample_seq++;
#endif
#ifdef MECK_WATCH_EXT
  if (_meck_client) return;   // the watch does not want the raw packet log
#endif
  if (_serial->isConnected() && len + 3 <= MAX_FRAME_SIZE) {
    int i = 0;
    out_frame[i++] = PUSH_CODE_LOG_RX_DATA;
    out_frame[i++] = (int8_t)(snr * 4);
    out_frame[i++] = (int8_t)(rssi);
    memcpy(&out_frame[i], raw, len);
    i += len;

    _serial->writeFrame(out_frame, i);
  }
}

void MyMesh::logRx(mesh::Packet* pkt, int len, float score) {
  if (_rxlog == nullptr) return;
  RxLogEntry& e = _rxlog[_rxlog_head];
  memset(&e, 0, sizeof(e));
  e.timestamp = getRTCClock()->getCurrentTime();
  e.header    = pkt->header;
  e.path_len  = pkt->path_len;
  e.size      = (uint16_t)len;
  e.snr       = pkt->_snr;
  e.payload0  = (pkt->payload_len > 0) ? pkt->payload[0] : 0;
  e.payload1  = (pkt->payload_len > 1) ? pkt->payload[1] : 0;
  pkt->calculatePacketHash(e.hash);
  uint16_t pbl = pkt->getPathByteLen();
  if (pbl > MAX_PATH_SIZE) pbl = MAX_PATH_SIZE;
  memcpy(e.path, pkt->path, pbl);
  // channel_name / text stay empty here; attached by onChannelMessageRecv() for
  // decryptable channel messages, matched on packet hash.
  _rxlog_head = (_rxlog_head + 1) % RXLOG_SIZE;
  if (_rxlog_count < RXLOG_SIZE) _rxlog_count++;
}

const RxLogEntry* MyMesh::getRxLogEntry(int idx) const {
  if (_rxlog == nullptr || idx < 0 || idx >= _rxlog_count) return nullptr;
  int oldest = (_rxlog_head - _rxlog_count + RXLOG_SIZE) % RXLOG_SIZE;
  return &_rxlog[(oldest + idx) % RXLOG_SIZE];
}

bool MyMesh::isAutoAddEnabled() const {
  return (_prefs.manual_add_contacts & 1) == 0;
}

bool MyMesh::shouldAutoAddContactType(uint8_t contact_type) const {
  if (_forceNextImport) return true;  // explicit user add from Last Heard / Discovery
  if ((_prefs.manual_add_contacts & 1) == 0) {
    return true;
  }
  
  uint8_t type_bit = 0;
  switch (contact_type) {
    case ADV_TYPE_CHAT:
      type_bit = AUTO_ADD_CHAT;
      break;
    case ADV_TYPE_REPEATER:
      type_bit = AUTO_ADD_REPEATER;
      break;
    case ADV_TYPE_ROOM:
      type_bit = AUTO_ADD_ROOM_SERVER;
      break;
    case ADV_TYPE_SENSOR:
      type_bit = AUTO_ADD_SENSOR;
      break;
    default:
      return false;  // Unknown type, don't auto-add
  }
  
  return (_prefs.autoadd_config & type_bit) != 0;
}

bool MyMesh::shouldOverwriteWhenFull() const {
  return (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) != 0;
}

void MyMesh::onContactOverwrite(const uint8_t* pub_key) {
  if (_serial && _serial->isConnected()) {   // _serial is NULL until startInterface() (upstream MeshCore #3782)
    out_frame[0] = PUSH_CODE_CONTACT_DELETED;
    memcpy(&out_frame[1], pub_key, PUB_KEY_SIZE);
    _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
  }
}

void MyMesh::onContactsFull() {
  if (_serial && _serial->isConnected()) {   // _serial is NULL until startInterface() (upstream MeshCore #3782)
    out_frame[0] = PUSH_CODE_CONTACTS_FULL;
    _serial->writeFrame(out_frame, 1);
  }
}

void MyMesh::onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len) {
  // Let the base class handle normal advert processing (auto-add, replay guard, etc.)
  BaseChatMesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len);

  // Unconditionally bump lastmod to local RTC time.
  // The base class replay guard early-returns without updating lastmod when
  // timestamp <= last_advert_timestamp, causing nodes with stuck or behind
  // clocks to sink to the bottom of the recency-sorted contacts list even
  // though we are actively hearing their adverts.
  ContactInfo* c = lookupContactByPubKey(id.pub_key, PUB_KEY_SIZE);
  if (c) {
    c->lastmod = getRTCClock()->getCurrentTime();
  }
}

void MyMesh::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  _forceNextImport = false;  // clear force-add flag (set by forceImportContact)
  if (_serial->isConnected()) {
    if (is_new) {
      writeContactRespFrame(PUSH_CODE_NEW_ADVERT, contact);
    } else {
      out_frame[0] = PUSH_CODE_ADVERT;
      memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
      _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
    }
  } 
#ifdef DISPLAY_CLASS
  if (_ui && !_prefs.buzzer_quiet) _ui->notify(UIEventType::newContactMessage); //buzz if enabled
#endif
#ifdef MECK_LORAFISH
  // The fish grows on adverts heard while no app is connected (as LoRaGotchi
  // DX's UITask::onDiscoveredContact).
  if (!_serial->isConnected()) loRaFishOnContactAdvert();
#endif

  // add inbound-path to mem cache
  if (path && mesh::Packet::isValidPathLen(path_len)) {  // check path is valid
    AdvertPath* p = advert_paths;
    uint32_t oldest = 0xFFFFFFFF;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {   // check if already in table, otherwise evict oldest
      if (memcmp(advert_paths[i].pubkey_prefix, contact.id.pub_key, sizeof(AdvertPath::pubkey_prefix)) == 0) {
        p = &advert_paths[i];   // found
        break;
      }
      if (advert_paths[i].recv_timestamp < oldest) {
        oldest = advert_paths[i].recv_timestamp;
        p = &advert_paths[i];
      }
    }

    memcpy(p->pubkey_prefix, contact.id.pub_key, sizeof(p->pubkey_prefix));
    strcpy(p->name, contact.name);
    p->type = contact.type;
    p->recv_timestamp = getRTCClock()->getCurrentTime();
    p->path_len = mesh::Packet::copyPath(p->path, path, path_len);
  }

  // Discovery list is strictly tag-validated CTL_TYPE_NODE_DISCOVER_RESP
  // entries (see onControlDataRecv). Passive adverts heard during the scan
  // window are not listed.

  if (!is_new) dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY); // only schedule lazy write for contacts that are in contacts[]
}

static int sort_by_recent(const void *a, const void *b) {
  return ((AdvertPath *) b)->recv_timestamp - ((AdvertPath *) a)->recv_timestamp;
}

int MyMesh::getRecentlyHeard(AdvertPath dest[], int max_num) {
  if (max_num > ADVERT_PATH_TABLE_SIZE) max_num = ADVERT_PATH_TABLE_SIZE;
  qsort(advert_paths, ADVERT_PATH_TABLE_SIZE, sizeof(advert_paths[0]), sort_by_recent);

  for (int i = 0; i < max_num; i++) {
    dest[i] = advert_paths[i];
  }
  return max_num;
}

void MyMesh::scheduleLazyContactSave() {
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

// A contact add/update/import arrived from the BLE companion app (not passive
// advert learning). Schedule the normal 5s lazy write AND clear the 12h flush
// cap so the change is persisted promptly -- otherwise a BLE import can be lost
// on reboot for up to CONTACTS_SAVE_INTERVAL. The 5s dirty debounce still
// coalesces a bulk sync into a single chunked save once the burst ends.
void MyMesh::scheduleAppContactSave() {
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  _nextContactSaveDue   = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

void MyMesh::onContactPathUpdated(const ContactInfo &contact) {
  out_frame[0] = PUSH_CODE_PATH_UPDATED;
  memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
  _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE); // NOTE: app may not be connected

  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

// Resolve a device-side tracked DM send when any of its attempts' acks
// arrives. Checked independently of expected_ack_table so a circular-table
// overwrite under load cannot strand a pending send.
void MyMesh::resolvePendingDMSend(uint32_t ack) {
  if (ack == 0) return;
  for (int i = 0; i < MAX_PENDING_DM_SENDS; i++) {
    PendingDMSend& p = pending_dm[i];
    if (!p.active) continue;
    for (int a = 0; a < p.attempt && a < 5; a++) {
      if (p.acks[a] != ack) continue;
      p.active = false;
      MESH_DEBUG_PRINTLN("UI: DM delivered (attempt %d/%d), ref=0x%08X",
                         p.attempt, p.total, p.send_ref);
      if (_ui) _ui->dmSendStatus(p.send_ref, DM_SEND_DELIVERED, p.attempt, p.total);
      break;
    }
  }
}

ContactInfo*  MyMesh::processAck(const uint8_t *data) {
  {
    uint32_t ack;
    memcpy(&ack, data, 4);
    resolvePendingDMSend(ack);
  }
#ifdef MECK_LORAFISH
  uint32_t guestHash; memcpy(&guestHash, data, 4);
  if (acknowledgeLoRaFishArrival(guestHash)) {
    return lookupContactByPubKey(loragotchiDXGuest.ownerKey, 32);
  }
  if (acknowledgeLoRaFishGuestReturn(guestHash)) {
    // Let BaseChatMesh consume the ACK and maintain the recipient's route.
    return lookupContactByPubKey(loragotchiDXGuest.ownerKey, 32);
  }
#endif
  // see if matches any in a table
  for (int i = 0; i < EXPECTED_ACK_TABLE_SIZE; i++) {
    if (memcmp(data, &expected_ack_table[i].ack, 4) == 0) { // got an ACK from recipient
      out_frame[0] = PUSH_CODE_SEND_CONFIRMED;
      memcpy(&out_frame[1], data, 4);
      uint32_t trip_time = _ms->getMillis() - expected_ack_table[i].msg_sent;
      memcpy(&out_frame[5], &trip_time, 4);
      _serial->writeFrame(out_frame, 9);

      // NOTE: the same ACK can be received multiple times!
      expected_ack_table[i].ack = 0; // clear expected hash, now that we have received ACK
      return expected_ack_table[i].contact;
    }
  }
  return checkConnectionsAck(data);
}

void MyMesh::queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt,
                          uint32_t sender_timestamp, const uint8_t *extra, int extra_len, const char *text) {
#ifdef MECK_LORAFISH
  // LoRaGotchi egg (LEG1|...) and visit (LFG1|...) messages are handled here
  // and kept out of the inbox and the app, as in LoRaGotchi DX.
  if (text && strncmp(text,"LEG1|",5)==0) {
    char reply[80]={};
    if (loragotchiEggMessage(from.id.pub_key,text,reply,sizeof(reply)) && reply[0]) {
      uint32_t hash=0,timeout=0;
      sendMessage(from,getRTCClock()->getCurrentTime(),0,reply,hash,timeout);
    }
    return;
  }
  if (text && strncmp(text,"LFG1|",5)==0) {
    expireLoRaFishReservation();
    unsigned long tx=0,fid=0;
    Serial.printf("[LFG1 PEER] RX from='%s' text=%s\n",from.name,text);

    const bool fromDestination=loragotchiDXHome.destinationKnown &&
        !memcmp(loragotchiDXHome.destinationKey,from.id.pub_key,32);
    if (strncmp(text,"LFG1|REQ|",9)==0) {
      unsigned st=2; char nm[24]="DX Fish";
      int n=sscanf(text+9,"%lu|%lu|%u|%23[^\n]",&tx,&fid,&st,nm);
      if(n>=3) {
        const bool sameTx=(loragotchiDXGuest.txid==tx && loragotchiDXGuest.fishid==fid &&
            loragotchiDXGuest.ownerKnown && !memcmp(from.id.pub_key,loragotchiDXGuest.ownerKey,32));
        char reply[80];
        if(sameTx && (loragotchiDXReservation.expired || loragotchiDXGuestReturn.status!=LoRaFishGuestReturn::Idle)) {
          if (!loragotchiDXReservation.expired && loragotchiDXGuestReturn.status != LoRaFishGuestReturn::Confirmed) return;
          snprintf(reply,sizeof(reply),"LFG1|RETURN|%lu|%lu|%c%s",tx,fid,loragotchiDXLocalColorCapable?'C':'M',
              loragotchiDXReservation.expired ? "|CANCEL1" : "");
          uint32_t hash=0,timeout=0;sendMessage(from,getRTCClock()->getCurrentTime(),0,reply,hash,timeout);
          return;
        }
        if((!loragotchiDXGuest.present && !loragotchiDXGuest.reserved) || sameTx) {
          if(!sameTx) {
            loragotchiDXGuest=LoRaGotchiDXGuestState{};
            loragotchiDXGuestReturn=LoRaFishGuestReturn{};
            loRaFishArrival=LoRaFishArrival{};
            memcpy(loragotchiDXGuest.ownerKey,from.id.pub_key,32);loragotchiDXGuest.ownerKnown=true;
            loragotchiDXGuest.txid=tx; loragotchiDXGuest.fishid=fid;
            loragotchiDXGuest.stage=(uint8_t)st;
            strncpy(loragotchiDXGuest.guestName,nm,sizeof(loragotchiDXGuest.guestName)-1);
            loragotchiDXGuest.guestName[sizeof(loragotchiDXGuest.guestName)-1]=0;
            strncpy(loragotchiDXGuest.homeName,from.name,sizeof(loragotchiDXGuest.homeName)-1);
            loragotchiDXGuest.homeName[sizeof(loragotchiDXGuest.homeName)-1]=0;
            loragotchiDXGuest.reserved=true;
            loragotchiDXReservation.start(millis());
            loragotchiDXSave();
          }
#if LORAGOTCHI_LAND_EDITION
          // Land build: the Land capability ACK (LoRagotchi-DX), so a Land peer sends its real animal.
          snprintf(reply,sizeof(reply),"LFG1|ACK|%lu|%lu|S1|L1",tx,fid);
#else
          snprintf(reply,sizeof(reply),"LFG1|ACK|%lu|%lu|S1",tx,fid);
#endif
        } else {
          snprintf(reply,sizeof(reply),"LFG1|BUSY|%lu|%lu",tx,fid);
        }
        uint32_t ack=0,to=0;
        int r=sendMessage(from,getRTCClock()->getCurrentTime(),0,reply,ack,to);
        Serial.printf("[LFG1 PEER] %s TX result=%d\n", sameTx || (!loragotchiDXGuest.present && loragotchiDXGuest.reserved) ? "ACK" : "BUSY",r);
      }
    } else if (strncmp(text,"LFG1|ACK|",9)==0 && fromDestination &&
        sscanf(text+9,"%lu|%lu",&tx,&fid)==2 &&
        loragotchiDXHome.pending && !loragotchiDXVisit.exhausted(millis()) &&
        loragotchiDXVisit.phase!=LoRaFishVisit::Commit &&
        tx==loragotchiDXHome.txid && fid==loragotchiDXHome.fishid) {
      loRaFishCommitFrame.prepare(from.id.pub_key, tx, fid,
        loragotchiDXLocalHasColorGenes, loragotchiDXLocalColorIndex,
        loragotchiDXLocalScalesColorIndex, loragotchiDXLocalEyesColorIndex,
        loragotchiDXLocalMonoPixelTint, loragotchiDXLocalMonoPanel,
        LoRaFishSpecies::wireSpecies(loragotchiDXLocalSpecies,text),
        LoRaFishSpecies::acknowledged(text));
      // Duplicate acceptance cannot reset the retry budget or appearance.
      loragotchiDXVisit.begin(LoRaFishVisit::Commit, millis());
      int r=sendLoRaFishCommit(from);
      Serial.printf("[LFG1 PEER] COMMIT TX result=%d; waiting for ARRIVED\n",r);
    } else if (strncmp(text,"LFG1|ARRIVED|",13)==0 && fromDestination &&
               sscanf(text+13,"%lu|%lu",&tx,&fid)==2 &&
               loragotchiDXHome.committing && tx==loragotchiDXHome.txid && fid==loragotchiDXHome.fishid) {
      loragotchiDXHome.pending=false;
      loragotchiDXHome.committing=false;
      loragotchiDXHome.away=true;
      // A user recall already in flight must continue despite late ARRIVED.
      if (loragotchiDXVisit.phase != LoRaFishVisit::Recall) loragotchiDXVisit.stop();
      loragotchiDXHome.returned=false;
      strncpy(loragotchiDXHome.destinationName,from.name,sizeof(loragotchiDXHome.destinationName)-1);
      loragotchiDXHome.destinationName[sizeof(loragotchiDXHome.destinationName)-1]=0;
      loragotchiDXSave();
      Serial.println("*** DX FISH CONFIRMED ARRIVED ***");
    } else if (strncmp(text,"LFG1|COMMIT|",12)==0 &&
           sscanf(text+12,"%lu|%lu",&tx,&fid)==2) {
      if((loragotchiDXGuest.reserved || loragotchiDXGuest.present || loragotchiDXReservation.expired ||
          loragotchiDXGuestReturn.status != LoRaFishGuestReturn::Idle) &&
         tx==loragotchiDXGuest.txid && fid==loragotchiDXGuest.fishid &&
         loragotchiDXGuest.ownerKnown && !memcmp(loragotchiDXGuest.ownerKey,from.id.pub_key,32)) {
        // Keep the completed transaction as a tombstone until a new visit.
        // A late COMMIT must replay RETURN, never resurrect the guest.
        if(loragotchiDXReservation.expired || loragotchiDXGuestReturn.status!=LoRaFishGuestReturn::Idle) {
          if (!loragotchiDXReservation.expired && loragotchiDXGuestReturn.status != LoRaFishGuestReturn::Confirmed) return;
          char returned[80];snprintf(returned,sizeof(returned),"LFG1|RETURN|%lu|%lu|%c%s",tx,fid,loragotchiDXLocalColorCapable?'C':'M',
              loragotchiDXReservation.expired ? "|CANCEL1" : "");
          uint32_t hash=0,timeout=0;sendMessage(from,getRTCClock()->getCurrentTime(),0,returned,hash,timeout);return;
        }
        uint16_t incomingSpecies=0; bool hasSpecies=false;
        if (!LoRaFishSpecies::extension(text,incomingSpecies,hasSpecies)) return;
        // First accepted metadata owns identity. Short/full duplicate retries
        // cannot downgrade or mutate it. Peer/key checks above still apply.
        if (!loragotchiDXGuest.present) loragotchiDXGuest.species=incomingSpecies;
        char colorMode='M'; unsigned bodyColor=0,scalesColor=0,eyesColor=0,monoPixelTint=0xFFFF;
        const int fields=sscanf(text+12,"%lu|%lu|%c|%u|%u|%u|%u",
            &tx,&fid,&colorMode,&bodyColor,&scalesColor,&eyesColor,&monoPixelTint);
        if (fields>=7 || !loragotchiDXGuest.present) {
          uint8_t hueBody=0, hueScales=0, hueEyes=0;
          const bool hasHues=fields>=7 && LoRaFishColour::extension(
              strstr(text,"|H1|"),hueBody,hueScales,hueEyes);
          loragotchiDXGuest.colorCapable=(fields>=4 && colorMode=='C');
          loragotchiDXGuest.color=(fields>=4 && bodyColor<=6) ? (uint8_t)bodyColor : 6;
          loragotchiDXGuest.scalesColor=(fields>=5 && scalesColor<=6) ? (uint8_t)scalesColor : loragotchiDXGuest.color;
          loragotchiDXGuest.eyesColor=(fields>=6 && eyesColor<=6) ? (uint8_t)eyesColor : loragotchiDXGuest.color;
          loragotchiDXGuest.monoPixelTint=(fields>=7 && monoPixelTint<=0xFFFF) ? (uint16_t)monoPixelTint : 0xFFFF;
          const char* panel=strstr(text, "|P1|"); unsigned panelValue=0;
          if (panel && sscanf(panel, "|P1|%u", &panelValue)==1 && panelValue < 3)
            loragotchiDXGuest.monoPanel=(uint8_t)panelValue;
          else loragotchiDXGuest.monoPanel=0;
          if (hasHues) {
            loragotchiDXGuest.color=hueBody; loragotchiDXGuest.scalesColor=hueScales;
            loragotchiDXGuest.eyesColor=hueEyes;
          }
        }
        const bool firstArrival = !loragotchiDXGuest.present;
        loragotchiDXGuest.reserved=false;
        loragotchiDXGuest.present=true;
        loragotchiDXSave();
        if(firstArrival)
          Serial.printf("*** DX FISH ARRIVED: %s from %s ***\n",loragotchiDXGuest.guestName,loragotchiDXGuest.homeName);
        else
          Serial.println("[LFG1 PEER] duplicate COMMIT; confirmation budget unchanged");

        // One bounded confirmation job per visit. Duplicate COMMITs cannot
        // restart its budget or bypass pacing, including after ACK/exhaustion.
        if (!loRaFishArrival.matches(from.id.pub_key, tx, fid))
          loRaFishArrival.start(from.id.pub_key, tx, fid, millis());
        serviceLoRaFishArrival();
      }
    } else if (strncmp(text,"LFG1|BUSY|",10)==0 && fromDestination && loragotchiDXHome.pending &&
        loragotchiDXVisit.phase!=LoRaFishVisit::Commit &&
        sscanf(text+10,"%lu|%lu",&tx,&fid)==2 && tx==loragotchiDXHome.txid && fid==loragotchiDXHome.fishid) {
      loragotchiDXHome.pending=false; loragotchiDXHome.committing=false; loragotchiDXHome.away=false; loragotchiDXSave();
      loragotchiDXVisit.stop();
      Serial.println("[LFG1 PEER] destination busy");
    } else if (strncmp(text,"LFG1|RECALL|",12)==0 &&
               sscanf(text+12,"%lu|%lu",&tx,&fid)==2) {
      if(tx==loragotchiDXGuest.txid && fid==loragotchiDXGuest.fishid &&
          loragotchiDXGuest.ownerKnown && !memcmp(loragotchiDXGuest.ownerKey,from.id.pub_key,32)) {
        if(loragotchiDXGuest.reserved) {
          loragotchiDXReservation.due=millis();expireLoRaFishReservation();
        }
        if(loragotchiDXGuest.present) returnLoRaFishGuest();
        else {
          char reply[80];snprintf(reply,sizeof(reply),"LFG1|RETURN|%lu|%lu|%c%s",tx,fid,
              loragotchiDXLocalColorCapable?'C':'M',loragotchiDXReservation.expired ? "|CANCEL1" : "");
          uint32_t ack=0,to=0;sendMessage(from,getRTCClock()->getCurrentTime(),0,reply,ack,to);
        }
      }
    } else if (strncmp(text,"LFG1|RETURN|",12)==0 && fromDestination &&
               (loragotchiDXHome.pending || loragotchiDXHome.committing || loragotchiDXHome.away) &&
               sscanf(text+12,"%lu|%lu",&tx,&fid)==2 &&
               tx==loragotchiDXHome.txid && fid==loragotchiDXHome.fishid) {
      char returnMode=0;
      const bool hasReturnMode=sscanf(text+12,"%lu|%lu|%c",&tx,&fid,&returnMode)==3;
      char cancelled[80];
      snprintf(cancelled,sizeof(cancelled),"LFG1|RETURN|%lu|%lu|%c|CANCEL1",tx,fid,returnMode);
      const bool cancelledReservation=hasReturnMode && strcmp(text,cancelled)==0;
      loragotchiDXReturnedFromMonochrome=!cancelledReservation && hasReturnMode && returnMode=='M';
      loragotchiDXHome.completedVisit = !cancelledReservation &&
          (loragotchiDXHome.committing || loragotchiDXHome.away);
      // Opt-in, backwards-compatible capability claim from the actual visit
      // destination, not inferred from its mutable display name or fish emoji.
      char communityReturn[80];
      snprintf(communityReturn,sizeof(communityReturn),"LFG1|RETURN|%lu|%lu|C|AQUARIUM1",tx,fid);
      loragotchiDXHome.communityVisit = loragotchiDXHome.completedVisit &&
          strcmp(text,communityReturn) == 0;
      loragotchiDXHome.pending=false; loragotchiDXHome.committing=false; loragotchiDXHome.away=false; loragotchiDXHome.returned=true; loragotchiDXSave();
      loragotchiDXVisit.stop();
      Serial.println("*** DX FISH RETURNED HOME ***");
    }
    return;
  }
#endif

  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV;
  }
  memcpy(&out_frame[i], from.id.pub_key, 6);
  i += 6; // just 6-byte prefix
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = txt_type;
  memcpy(&out_frame[i], &sender_timestamp, 4);
  i += 4;
  if (extra_len > 0) {
    memcpy(&out_frame[i], extra, extra_len);
    i += extra_len;
  }
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }

#ifdef DISPLAY_CLASS
  // we only want to show text messages on display, not cli data
  bool should_display = txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN;
  if (should_display && _ui) {
    const uint8_t* msg_path = (pkt->isRouteFlood() && pkt->path_len > 0) ? pkt->path : nullptr;

    // For signed messages (room server posts): the extra bytes contain the
    // original poster's pub_key prefix. Look up their name and format as
    // "PosterName: message" so the UI shows who actually wrote it.
    if (txt_type == TXT_TYPE_SIGNED_PLAIN && extra && extra_len >= 4) {
      ContactInfo* poster = lookupContactByPubKey(extra, extra_len);
      if (poster) {
        char formatted[MAX_PACKET_PAYLOAD];
        snprintf(formatted, sizeof(formatted), "%s: %s", poster->name, text);
        _ui->newMsg(path_len, from.name, formatted, offline_queue_len, msg_path, pkt->_snr);
      } else {
        // Poster not in contacts — show raw text (no name prefix)
        _ui->newMsg(path_len, from.name, text, offline_queue_len, msg_path, pkt->_snr);
      }
    } else {
      _ui->newMsg(path_len, from.name, text, offline_queue_len, msg_path, pkt->_snr);
    }

    if (!_prefs.buzzer_quiet) _ui->notify(UIEventType::contactMessage); //buzz if enabled
  }
#endif
}

bool MyMesh::filterRecvFloodPacket(mesh::Packet* packet) {
  // Check if this incoming flood packet is a repeat of a message we recently sent
  if (packet->payload_len >= SENT_FINGERPRINT_SIZE) {
    unsigned long now = millis();
    for (int i = 0; i < SENT_TRACK_SIZE; i++) {
      SentMsgTrack* t = &_sent_track[i];
      if (!t->active) continue;

      // Expire old entries
      if ((now - t->sent_millis) > SENT_TRACK_EXPIRY_MS) {
        t->active = false;
        continue;
      }

      // Compare payload fingerprint
      if (memcmp(packet->payload, t->fingerprint, SENT_FINGERPRINT_SIZE) == 0) {
        t->repeat_count++;
        MESH_DEBUG_PRINTLN("SentTrack: heard repeat #%d (SNR=%.1f)", t->repeat_count, packet->getSNR());

        // Record only the FIRST hop of each echo -- the repeater that heard our
        // transmission directly and re-flooded it. Later hops in the path are
        // downstream relays we did NOT hear directly, so they don't belong in
        // "Heard by". Dedup so each direct repeater is listed once.
        {
          uint8_t hops = packet->path_len & 63;
          uint8_t bph  = (packet->path_len >> 6) + 1;
          if (hops > 0 && bph >= 1 && bph <= 2) {
            bool seen = false;
            for (int e = 0; e < t->echo_count; e++) {
              if (memcmp(&t->echo_hash[e * bph], packet->path, bph) == 0) { seen = true; break; }
            }
            if (!seen && t->echo_count < SENT_ECHO_MAX) {
              t->echo_bph = bph;
              memcpy(&t->echo_hash[t->echo_count * bph], packet->path, bph);
              t->echo_snr[t->echo_count] = packet->_snr;
              t->echo_count++;
            }
          }
        }
        
#ifdef DISPLAY_CLASS
        if (_ui) {
          char buf[40];
          snprintf(buf, sizeof(buf), "Sent! (%d)", t->repeat_count);
          _ui->showAlert(buf, 2000);  // show/extend alert with updated count
        }
#endif
        break;  // found match, no need to check other entries
      }
    }
  }

  return false;  // never filter Ã¢â‚¬â€ let normal processing continue
}

bool MyMesh::allowPacketForward(const mesh::Packet* packet) {
  return _prefs.client_repeat != 0;
}

uint8_t MyMesh::getHeardBy(const uint8_t* payload, uint16_t payload_len,
                           uint8_t& out_bph, uint8_t& out_count,
                           uint8_t* out_hash, int8_t* out_snr, uint8_t max_src) const {
  out_bph = 0;
  out_count = 0;
  if (payload_len < SENT_FINGERPRINT_SIZE) return 0;
  unsigned long now = millis();
  for (int i = 0; i < SENT_TRACK_SIZE; i++) {
    const SentMsgTrack* t = &_sent_track[i];
    if (!t->active) continue;
    if ((now - t->sent_millis) > SENT_TRACK_EXPIRY_MS) continue;
    if (memcmp(payload, t->fingerprint, SENT_FINGERPRINT_SIZE) != 0) continue;
    out_bph = t->echo_bph;
    uint8_t n = (t->echo_count > max_src) ? max_src : t->echo_count;
    for (uint8_t e = 0; e < n; e++) {
      if (t->echo_bph) memcpy(&out_hash[e * t->echo_bph], &t->echo_hash[e * t->echo_bph], t->echo_bph);
      out_snr[e] = t->echo_snr[e];
    }
    out_count = n;
    return t->repeat_count;
  }
  return 0;
}

bool MyMesh::getLastSentFingerprint(uint8_t* out) const {
  int last = (_sent_track_idx - 1 + SENT_TRACK_SIZE) % SENT_TRACK_SIZE;
  const SentMsgTrack* t = &_sent_track[last];
  if (!t->active) return false;
  memcpy(out, t->fingerprint, SENT_FINGERPRINT_SIZE);
  return true;
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, getPathHashSize());
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // reserved for home region
    sendFlood(pkt, codes, delay_millis, getPathHashSize());
  }
}

void MyMesh::sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis) {
  Serial.printf("[sendFloodScoped] to '%s', delay=%lu, hash_mode=%d, bph=%d\n",
                recipient.name, delay_millis, _prefs.path_hash_mode, _prefs.path_hash_mode + 1);
  // Contact floods (DMs, acks, logins, requests): the BLE app's CMD 54 choice
  // first (explicit un-scoped, or its scope key), otherwise the device default
  TransportKey scope;
  if (send_unscoped) {
    memset(scope.key, 0, sizeof(scope.key));  // app explicitly requested un-scoped (ver 12+)
  } else if (!send_scope.isNull()) {
    memcpy(scope.key, send_scope.key, sizeof(scope.key));
  } else {
    memcpy(scope.key, _prefs.default_scope_key, sizeof(scope.key));
  }
  sendFloodScoped(scope, pkt, delay_millis);
}
void MyMesh::sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis) {
  // Capture payload fingerprint for repeat tracking before sending
  if (pkt->payload_len >= SENT_FINGERPRINT_SIZE) {
    SentMsgTrack* t = &_sent_track[_sent_track_idx];
    memcpy(t->fingerprint, pkt->payload, SENT_FINGERPRINT_SIZE);
    t->repeat_count = 0;
    t->echo_count = 0;
    t->echo_bph = 0;
    t->sent_millis = millis();
    t->active = true;
    _sent_track_idx = (_sent_track_idx + 1) % SENT_TRACK_SIZE;
    MESH_DEBUG_PRINTLN("SentTrack: captured fingerprint for channel msg");
  }

  // Scope priority: BLE app send_scope → per-channel scope → device default → unscoped
  TransportKey scope;
  if (send_unscoped) {
    // BLE app has explicitly requested un-scoped via CMD 54 (ver 12+) -- null key
    memset(scope.key, 0, sizeof(scope.key));
  } else if (!send_scope.isNull()) {
    // BLE app has set a scope via CMD 54 — use it (highest priority)
    memcpy(scope.key, send_scope.key, sizeof(scope.key));
  } else {
    // Per-channel key was derived when the channel was written; just copy it.
    static const uint8_t no_key[16] = { 0 };
    ChannelDetails cd;
    int ci = findChannelIdx(channel);
    if (ci >= 0 && getChannel(ci, cd) && memcmp(cd.scope_key, no_key, sizeof(no_key)) != 0) {
      memcpy(scope.key, cd.scope_key, sizeof(scope.key));
    } else {
      memcpy(scope.key, _prefs.default_scope_key, sizeof(scope.key));
    }
  }
  sendFloodScoped(scope, pkt, delay_millis);
}

// Derive-at-set, as the device default region does: the key is computed when
// the record is written and copied at send time. Shadows BaseChatMesh's
// setChannel for every caller that goes through MyMesh.
bool MyMesh::setChannel(int idx, const ChannelDetails& src) {
  ChannelDetails ch = src;
  if (ch.scope_name[0] != '\0') {
    TransportKey k;
    deriveScopeKey(ch.scope_name, k);
    memcpy(ch.scope_key, k.key, sizeof(ch.scope_key));
  } else {
    memset(ch.scope_key, 0, sizeof(ch.scope_key));
  }
  return BaseChatMesh::setChannel(idx, ch);
}

int MyMesh::deleteChannel(int idx) {
  // Find highest used channel slot (scan all: the companion app can leave gaps)
  int total = 0;
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    ChannelDetails ch;
    if (getChannel(i, ch) && ch.name[0] != '\0') total = i + 1;
  }
  if (idx <= 0 || idx >= total) return 0;

  // Shift later channels down, then clear the last slot
  for (int i = idx; i < total - 1; i++) {
    ChannelDetails next;
    if (getChannel(i + 1, next)) setChannel(i, next);
  }
  ChannelDetails empty;
  memset(&empty, 0, sizeof(empty));
  setChannel(total - 1, empty);
  saveChannels();
  channelRemoved(idx, total);
  return total;
}

void MyMesh::channelRemoved(int idx, int total) {
  for (int i = idx; i < total - 1; i++) {
    _prefs.channel_notif[i] = _prefs.channel_notif[i + 1];
  }
  _prefs.channel_notif[total - 1] = NOTIF_ALL;
  savePrefs();
#if defined(MECK_AUDIO_VARIANT) || defined(HAS_4G_MODEM)
  notifSounds.removeChannel(idx, total);
#endif

  // Messages still waiting for the app: drop this channel's, renumber the
  // ones for channels that moved
#if defined(MECK_OFFLINE_QUEUE_PSRAM)
  const int head = offline_queue_head;
#else
  const int head = 0;
#endif
  int kept = 0;
  for (int i = 0; i < offline_queue_len; i++) {
    Frame& f = offline_queue[(head + i) % OFFLINE_QUEUE_SIZE];
    if (f.isChannelMsg()) {
      uint8_t& ch = f.buf[f.buf[0] == RESP_CODE_CHANNEL_MSG_RECV ? 1 : 4];
      if (ch == idx) continue;
      if (ch > idx && ch < total) ch--;
    }
    if (kept != i) offline_queue[(head + kept) % OFFLINE_QUEUE_SIZE] = f;
    kept++;
  }
  offline_queue_len = kept;

#ifdef DISPLAY_CLASS
  if (_ui) _ui->channelRemoved(idx, total);
#endif
}

bool MyMesh::deriveScopeKey(const char* scopeName, TransportKey& keyOut) {
  if (!scopeName || scopeName[0] == '\0') {
    memset(keyOut.key, 0, sizeof(keyOut.key));
    return false;
  }
  // Region names are stored without '#' prefix in user-facing code,
  // but the key derivation prepends '#' (implicit auto hashtag region).
  char tmp[32];
  snprintf(tmp, sizeof(tmp), "#%s", scopeName);
  TransportKeyStore tempStore;
  tempStore.getAutoKeyFor(0, tmp, keyOut);
  return true;
}

bool MyMesh::getChannelScopeName(const mesh::GroupChannel& channel, char* out, size_t out_len) {
  if (out_len == 0) return false;
  out[0] = '\0';
  ChannelDetails ch;
  for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
    if (getChannel(i, ch) && ch.name[0] != '\0') {
      if (memcmp(ch.channel.secret, channel.secret, sizeof(channel.secret)) == 0) {
        strncpy(out, ch.scope_name, out_len - 1);
        out[out_len - 1] = '\0';
        return true;
      }
    }
  }
  return false;
}

// --- Region scope candidate list (display-only resolution of incoming channel msgs) ---
// Fixed set of nameable regions. Keys are precomputed once at boot in initScopeKeys().
const char* const MyMesh::SCOPE_NAMES[MyMesh::SCOPE_COUNT] = {
  "au",
  "au-nsw", "au-vic", "au-act", "au-sa", "au-wa", "au-tas", "au-nt", "au-qld",
  "au-nsw-syd", "au-nsw-bhs", "au-nsw-hun", "au-nsw-ntl", "au-nsw-wol",
  "au-nsw-cw", "au-nsw-wsi", "au-nsw-syd-iwc",
  "au-vic-mel", "au-vic-east", "au-vic-north", "au-vic-west",
  "au-act-cbr",
  "au-tas-hob",
  "au-qld-bne",
  "au-wa-per", "au-wa-fre", "au-wa-buy",
  "au-hume"
};

void MyMesh::initScopeKeys() {
  for (uint8_t i = 0; i < SCOPE_COUNT; i++) {
    deriveScopeKey(SCOPE_NAMES[i], _scope_keys[i]);
  }
}

uint8_t MyMesh::resolveScopeIndex(const mesh::Packet* pkt) const {
  if (!pkt || !pkt->hasTransportCodes()) return 0xFF;  // unscoped
  uint16_t code = pkt->transport_codes[0];
  for (uint8_t i = 0; i < SCOPE_COUNT; i++) {
    if (_scope_keys[i].calcTransportCode(pkt) == code) return i;
  }
  return 0xFE;  // scoped, but not one of the known regions
}

const char* MyMesh::getScopeName(uint8_t idx) const {
  if (idx == 0xFF) return nullptr;          // unscoped -- no region line
  if (idx == 0xFE) return "(reg unknown)";  // scoped but unmatched
  if (idx < SCOPE_COUNT) return SCOPE_NAMES[idx];
  return nullptr;
}

void MyMesh::onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection

  // Detect VE3 voice envelope and notify voice handler
  if (_voiceEnvHandler && text && strncmp(text, "VE3:", 4) == 0) {
    MESH_DEBUG_PRINTLN("Voice: VE3 envelope from %s: %s", from.name, text);
    _voiceEnvHandler(from.name, text);
  }

  // Intercept channel share messages -- auto-add the channel
  if (text && strncmp(text, MECK_CH_PREFIX, MECK_CH_PREFIX_LEN) == 0) {
    const char* payload = text + MECK_CH_PREFIX_LEN;
    const char* sep = strchr(payload, '|');
    if (sep && (sep - payload) > 0 && (sep - payload) < 32) {
      char chName[32];
      int nameLen = sep - payload;
      memcpy(chName, payload, nameLen);
      chName[nameLen] = '\0';

      // Parse hex secret (32 hex chars = 16 bytes)
      const char* hexStr = sep + 1;
      int hexLen = strlen(hexStr);
      if (hexLen >= 32) {
        uint8_t secret[16];
        mesh::Utils::fromHex(secret, 16, hexStr);

        // Check if channel already exists (by name)
        bool exists = false;
        for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
          ChannelDetails existing;
          if (getChannel(i, existing) && existing.name[0] != '\0'
              && strcmp(existing.name, chName) == 0) {
            exists = true;
            break;
          }
        }

        if (!exists) {
          // Find empty slot and add
          ChannelDetails newCh;
          memset(&newCh, 0, sizeof(newCh));
          strncpy(newCh.name, chName, sizeof(newCh.name));
          newCh.name[31] = '\0';
          memcpy(newCh.channel.secret, secret, 16);

          bool added = false;
          for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
            ChannelDetails existing;
            if (!getChannel(i, existing) || existing.name[0] == '\0') {
              if (setChannel(i, newCh)) {
                saveChannels();
                added = true;
                Serial.printf("Channel '%s' added from %s at idx %d\n",
                              chName, from.name, i);
              }
              break;
            }
          }

          if (added && _ui) {
            char buf[64];
            snprintf(buf, sizeof(buf), "Channel '%s' added from %s", chName, from.name);
            _ui->showAlert(buf, 3000);
          } else if (!added) {
            Serial.printf("Channel '%s' from %s: no empty slot\n", chName, from.name);
          }
        } else {
          Serial.printf("Channel '%s' from %s: already exists\n", chName, from.name);
        }
      }

      // Sanitise display text for the DM conversation
      char sanitised[64];
      snprintf(sanitised, sizeof(sanitised), "Shared channel: %s", chName);
      queueMessage(from, TXT_TYPE_PLAIN, pkt, sender_timestamp, NULL, 0, sanitised);
      return;
    }
  }

  queueMessage(from, TXT_TYPE_PLAIN, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                               const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
  queueMessage(from, TXT_TYPE_CLI_DATA, pkt, sender_timestamp, NULL, 0, text);

  // Forward CLI response to UI admin screen if admin session is active
#ifdef DISPLAY_CLASS
  if (_admin_contact_idx >= 0 && _ui) {
    _ui->onAdminCliResponse(from.name, text);
  }
#endif
}

void MyMesh::onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                                 const uint8_t *sender_prefix, const char *text) {
  markConnectionActive(from);
  // from.sync_since change needs to be persisted
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  queueMessage(from, TXT_TYPE_SIGNED_PLAIN, pkt, sender_timestamp, sender_prefix, 4, text);
}

void MyMesh::onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                                  const char *text) {
  int i = 0;
  uint8_t channel_idx = findChannelIdx(channel);
  uint8_t path_len = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
#ifdef MECK_WATCH_EXT
  if (_meck_client) {
    // Watch frame: carries the two things the node's own screen gets but the
    // standard frame omits -- the region index and the raw hop list. Converted
    // back to a standard frame for non-watch clients in CMD_SYNC_NEXT_MESSAGE.
    out_frame[i++] = RESP_MECK_CHANNEL_MSG;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = resolveScopeIndex(pkt);
    out_frame[i++] = path_len;
    out_frame[i++] = channel_idx;
    out_frame[i++] = TXT_TYPE_PLAIN;
    memcpy(&out_frame[i], &timestamp, 4);
    i += 4;
    int plen = (pkt->isRouteFlood() && pkt->path_len > 0) ? pkt->path_len : 0;
    memcpy(&out_frame[i], pkt->path, plen);
    i += plen;
  } else {
#endif
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
  }

  out_frame[i++] = channel_idx;
  out_frame[i++] = path_len;

  out_frame[i++] = TXT_TYPE_PLAIN;
  memcpy(&out_frame[i], &timestamp, 4);
  i += 4;
#ifdef MECK_WATCH_EXT
  }
#endif
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }

  // Rx Log: attach the decoded text + channel name to the matching captured
  // entry, found by packet hash. logRx() ran first and stored the header fields.
  if (_rxlog != nullptr) {
    uint8_t h[MAX_HASH_SIZE];
    pkt->calculatePacketHash(h);
    ChannelDetails cd;
    const char* cname = getChannel(channel_idx, cd) ? cd.name : "";
    int oldest = (_rxlog_head - _rxlog_count + RXLOG_SIZE) % RXLOG_SIZE;
    for (int n = _rxlog_count - 1; n >= 0; n--) {
      RxLogEntry& e = _rxlog[(oldest + n) % RXLOG_SIZE];
      if (e.text[0] == 0 && memcmp(e.hash, h, MAX_HASH_SIZE) == 0) {
        StrHelper::strncpy(e.text, text, sizeof(e.text));
        StrHelper::strncpy(e.channel_name, cname, sizeof(e.channel_name));
        break;
      }
    }
  }

#ifdef DISPLAY_CLASS
  // Get the channel name from the channel index
  const char *channel_name = "Unknown";
  ChannelDetails channel_details;
  if (getChannel(channel_idx, channel_details)) {
    channel_name = channel_details.name;
  }
  if (_ui) {
    const uint8_t* msg_path = (pkt->isRouteFlood() && pkt->path_len > 0) ? pkt->path : nullptr;
    uint8_t scope_idx = resolveScopeIndex(pkt);
    _ui->newMsg(path_len, channel_name, text, offline_queue_len, msg_path, pkt->_snr, scope_idx);
    if (!_prefs.buzzer_quiet) _ui->notify(UIEventType::channelMessage); //buzz if enabled
  }
#endif
}

// Channel datagram received (issue #19, upstream 9b842786): passed to the
// companion app as RESP_CODE_CHANNEL_DATA_RECV. Not shown on the device.
void MyMesh::onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                               const uint8_t *data, size_t data_len) {
  if (data_len > MAX_CHANNEL_DATA_LENGTH) {
    MESH_DEBUG_PRINTLN("onChannelDataRecv: dropping payload_len=%d exceeds frame limit=%d",
                       (uint32_t)data_len, (uint32_t)MAX_CHANNEL_DATA_LENGTH);
    return;
  }

  int i = 0;
  out_frame[i++] = RESP_CODE_CHANNEL_DATA_RECV;
  out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
  out_frame[i++] = 0; // reserved1
  out_frame[i++] = 0; // reserved2

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = (uint8_t)(data_type & 0xFF);
  out_frame[i++] = (uint8_t)(data_type >> 8);
  out_frame[i++] = (uint8_t)data_len;

  int copy_len = (int)data_len;
  if (copy_len > 0) {
    memcpy(&out_frame[i], data, copy_len);
    i += copy_len;
  }
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
}

void MyMesh::queueSentChannelMessage(uint8_t channel_idx, uint32_t timestamp, const char* sender, const char* text) {
  // Format message the same way as onChannelMessageRecv for BLE app sync
  // This allows sent messages from device keyboard to appear in the app
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
    out_frame[i++] = 0;  // SNR not applicable for sent messages
    out_frame[i++] = 0;  // reserved1
    out_frame[i++] = 0;  // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
  }

  out_frame[i++] = channel_idx;
  out_frame[i++] = 0;  // path_len = 0 indicates local/sent message

  out_frame[i++] = TXT_TYPE_PLAIN;
  memcpy(&out_frame[i], &timestamp, 4);
  i += 4;
  
  // Format as "sender: text" like the app expects
  char formatted[MAX_FRAME_SIZE];
  snprintf(formatted, sizeof(formatted), "%s: %s", sender, text);
  int tlen = strlen(formatted);
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], formatted, tlen);
  i += tlen;
  
  addToOfflineQueue(out_frame, i);

  // If app is connected, send push notification
  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING;
    _serial->writeFrame(frame, 1);
  }
}

bool MyMesh::uiSendDirectMessage(uint32_t contact_idx, const char* text,
                                 uint32_t* out_send_ref, uint8_t* out_total) {
  if (out_send_ref) *out_send_ref = 0;
  if (out_total) *out_total = 0;

  ContactInfo contact;
  if (!getContactByIdx(contact_idx, contact)) return false;

  ContactInfo* recipient = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!recipient) return false;

  // Plan the attempt count from the path state at first transmit:
  // no path -> 3 flood attempts, path set -> 4 direct then 1 flood after reset
  uint8_t total = (recipient->out_path_len == OUT_PATH_UNKNOWN) ? 3 : 5;

  uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
  uint32_t expected_ack, est_timeout;
  int result = sendMessage(*recipient, timestamp, 0, text, expected_ack, est_timeout);

  if (result == MSG_SEND_FAILED) {
    MESH_DEBUG_PRINTLN("UI: DM send failed to %s", recipient->name);
    return false;
  }

  // Track expected ACK for delivery confirmation
  if (expected_ack) {
    expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis();
    expected_ack_table[next_ack_idx].ack = expected_ack;
    expected_ack_table[next_ack_idx].contact = recipient;
    next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
  }

  // Tracked send: allocate a retry slot so the message gets app-style
  // retries and DM_SEND_* status pushes. If the table is full the send
  // stays single-shot and the caller shows no status (send_ref stays 0).
  if (out_send_ref) {
    for (int i = 0; i < MAX_PENDING_DM_SENDS; i++) {
      if (pending_dm[i].active) continue;
      PendingDMSend& p = pending_dm[i];
      memset(&p, 0, sizeof(p));
      p.active = true;
      p.attempt = 1;
      p.total = total;
      memcpy(p.contact_pub, recipient->id.pub_key, PUB_KEY_SIZE);
      p.timestamp = timestamp;
      p.send_ref = expected_ack ? expected_ack : 1;
      p.acks[0] = expected_ack;
      p.deadline = futureMillis(est_timeout);
      StrHelper::strncpy(p.text, text, sizeof(p.text));
      *out_send_ref = p.send_ref;
      if (out_total) *out_total = p.total;
      break;
    }
  }

  MESH_DEBUG_PRINTLN("UI: DM sent to %s (%s), ack=0x%08X timeout=%dms",
                     recipient->name, result == MSG_SEND_SENT_FLOOD ? "flood" : "direct",
                     expected_ack, est_timeout);
  return true;
}

bool MyMesh::uiSendRawToContact(uint32_t contact_idx, const uint8_t* data, uint8_t len) {
  ContactInfo contact;
  if (!getContactByIdx(contact_idx, contact)) return false;

  ContactInfo* recipient = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!recipient) return false;

  // Raw custom packets are direct-route only — cannot flood
  if (recipient->out_path_len == OUT_PATH_UNKNOWN) {
    MESH_DEBUG_PRINTLN("UI: Raw send to %s failed — no direct path", recipient->name);
    return false;
  }

  mesh::Packet* pkt = createRawData(data, len);
  if (!pkt) {
    MESH_DEBUG_PRINTLN("UI: Raw send to %s failed — packet pool empty", recipient->name);
    return false;
  }

  sendDirect(pkt, recipient->out_path, recipient->out_path_len);
  MESH_DEBUG_PRINTLN("UI: Raw sent %d bytes to %s (direct, path_len=0x%02X)",
                     len, recipient->name, recipient->out_path_len);
  return true;
}

bool MyMesh::uiLoginToRepeater(uint32_t contact_idx, const char* password, uint32_t& est_timeout_ms) {
  ContactInfo contact;
  if (!getContactByIdx(contact_idx, contact)) {
    Serial.println("[uiLogin] getContactByIdx FAILED");
    return false;
  }

  ContactInfo* recipient = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!recipient) {
    Serial.println("[uiLogin] lookupContactByPubKey FAILED");
    return false;
  }

  // Force flood routing for login — a mobile repeater's direct path may be stale.
  // The companion protocol does the same for telemetry requests.
  uint8_t save_path_len = recipient->out_path_len;
  recipient->out_path_len = OUT_PATH_UNKNOWN;

  // For room servers: reset sync_since to zero so the server pushes ALL posts.
  // The device has no persistent DM storage, so every session needs full history.
  // sync_since naturally updates as messages arrive (BaseChatMesh::onPeerDataRecv).
  if (recipient->type == ADV_TYPE_ROOM) {
    recipient->sync_since = 0;
  }

  Serial.printf("[uiLogin] Sending login to '%s' (idx=%d, path was 0x%02X, now 0x%02X, hash_mode=%d)\n",
                recipient->name, contact_idx, save_path_len, recipient->out_path_len, _prefs.path_hash_mode);

  int result = sendLogin(*recipient, password, est_timeout_ms);

  recipient->out_path_len = save_path_len;  // restore

  Serial.printf("[uiLogin] sendLogin result=%d est_timeout=%ums\n", result, est_timeout_ms);

  if (result == MSG_SEND_FAILED) {
    Serial.println("[uiLogin] FAILED - MSG_SEND_FAILED");
    est_timeout_ms = 0;
    return false;
  }

  clearPendingReqs();
  memcpy(&pending_login, recipient->id.pub_key, 4);
  _admin_contact_idx = contact_idx;

  Serial.printf("[uiLogin] SUCCESS - login sent to %s (flood), timeout=%dms\n",
                recipient->name, est_timeout_ms);
  return true;
}

bool MyMesh::uiSendCliCommand(uint32_t contact_idx, const char* command) {
  ContactInfo contact;
  if (!getContactByIdx(contact_idx, contact)) return false;

  ContactInfo* recipient = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!recipient) return false;

  uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
  uint32_t est_timeout;
  int result = sendCommandData(*recipient, timestamp, 0, TXT_TYPE_CLI_DATA, command, est_timeout);
  if (result == MSG_SEND_FAILED) {
    MESH_DEBUG_PRINTLN("UI: CLI command send failed to %s: %s", recipient->name, command);
    return false;
  }

  _admin_contact_idx = contact_idx;

  MESH_DEBUG_PRINTLN("UI: CLI command sent to %s (%s): %s, timeout=%dms",
                     recipient->name, result == MSG_SEND_SENT_FLOOD ? "flood" : "direct",
                     command, est_timeout);
  return true;
}

bool MyMesh::uiSendTelemetryRequest(uint32_t contact_idx) {
  ContactInfo contact;
  if (!getContactByIdx(contact_idx, contact)) return false;

  ContactInfo* recipient = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!recipient) return false;

  uint32_t tag, est_timeout;
  int result = sendRequest(*recipient, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
  if (result == MSG_SEND_FAILED) {
    MESH_DEBUG_PRINTLN("UI: Telemetry request send failed to %s", recipient->name);
    return false;
  }

  clearPendingReqs();
  pending_telemetry = tag;

  MESH_DEBUG_PRINTLN("UI: Telemetry request sent to %s (%s), timeout=%dms",
                     recipient->name, result == MSG_SEND_SENT_FLOOD ? "flood" : "direct",
                     est_timeout);
  return true;
}

bool MyMesh::setCustomPath(int contactIdx, const uint8_t* path, uint8_t pathLen, bool lock) {
  ContactInfo contact;
  if (!getContactByIdx(contactIdx, contact)) return false;

  ContactInfo* c = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!c) return false;

  c->out_path_len = pathLen;
  int byteLen = mesh::Packet::getPathByteLenFor(pathLen);
  if (byteLen > MAX_PATH_SIZE) byteLen = MAX_PATH_SIZE;
  memcpy(c->out_path, path, byteLen);
  c->lastmod = getRTCClock()->getCurrentTime();

  if (lock) {
    c->flags |= CONTACT_FLAG_CUSTOM_PATH;
  }

  MESH_DEBUG_PRINTLN("setCustomPath: contact %s, pathLen=0x%02X (%d hops, %dB/hop), lock=%d",
                     c->name, pathLen, pathLen & 0x3F, ((pathLen >> 6) & 3) + 1, lock);
  return true;
}

void MyMesh::clearCustomPath(int contactIdx) {
  ContactInfo contact;
  if (!getContactByIdx(contactIdx, contact)) return;

  ContactInfo* c = lookupContactByPubKey(contact.id.pub_key, PUB_KEY_SIZE);
  if (!c) return;

  c->out_path_len = OUT_PATH_UNKNOWN;
  memset(c->out_path, 0, MAX_PATH_SIZE);
  c->flags &= ~CONTACT_FLAG_CUSTOM_PATH;
  c->lastmod = getRTCClock()->getCurrentTime();

  MESH_DEBUG_PRINTLN("clearCustomPath: contact %s — reverted to auto-discovery", c->name);
}

uint8_t MyMesh::onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                 uint8_t len, uint8_t *reply) {
  if (data[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t permissions = 0;
    uint8_t cp = contact.flags >> 1; // LSB used as 'favourite' bit (so only use upper bits)

    if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_ALL) {
      permissions = TELEM_PERM_BASE;
    } else if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_FLAGS) {
      permissions = cp & TELEM_PERM_BASE;
    }

    if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_LOCATION;
    } else if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_LOCATION;
    }

    if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_ENVIRONMENT;
    } else if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_ENVIRONMENT;
    }

    uint8_t perm_mask = ~(data[1]);    // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions
    permissions &= perm_mask;

    if (permissions & TELEM_PERM_BASE) { // only respond if base permission bit is set
      telemetry.reset();
      telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      // query other sensors -- target specific
      sensors.querySensors(permissions, telemetry);

      memcpy(reply, &sender_timestamp,
             4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

      uint8_t tlen = telemetry.getSize();
      memcpy(&reply[4], telemetry.getBuffer(), tlen);
      return 4 + tlen;
    }
  }
  return 0; // unknown
}

void MyMesh::onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) {
  uint32_t tag;
  memcpy(&tag, data, 4);

  Serial.printf("[onContactResponse] from '%s', tag=0x%08X, len=%d, pending_login=0x%08X\n",
                contact.name, tag, len, pending_login);

  if (pending_login && memcmp(&pending_login, contact.id.pub_key, 4) == 0) { // check for login response
    // yes, is response to pending sendLogin()
    pending_login = 0;

    int i = 0;
    if (memcmp(&data[4], "OK", 2) == 0) { // legacy Repeater login OK response
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = 0; // legacy: is_admin = false
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6;                                     // pub_key_prefix

      #ifdef DISPLAY_CLASS
      // Notify UI of successful legacy login
      if (_ui) _ui->onAdminLoginResult(true, 0, tag);
      #endif
    } else if (data[4] == RESP_SERVER_LOGIN_OK) { // new login response
      uint16_t keep_alive_secs = ((uint16_t)data[5]) * 16;
      if (keep_alive_secs > 0) {
        startConnection(contact, keep_alive_secs);
      }
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = data[6]; // permissions (eg. is_admin)
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
      memcpy(&out_frame[i], &tag, 4);
      i += 4; // NEW: include server timestamp
      out_frame[i++] = data[7]; // NEW (v7): ACL permissions
      out_frame[i++] = data[12]; // FIRMWARE_VER_LEVEL

      #ifdef DISPLAY_CLASS
      // Notify UI of successful login
      if (_ui) _ui->onAdminLoginResult(true, data[6], tag);
      #endif
    } else {
      out_frame[i++] = PUSH_CODE_LOGIN_FAIL;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix

      #ifdef DISPLAY_CLASS
      // Notify UI of login failure
      if (_ui) _ui->onAdminLoginResult(false, 0, 0);
      #endif
    }
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && // check for status response
             pending_status &&
             memcmp(&pending_status, contact.id.pub_key, 4) == 0 // legacy matching scheme
                                                                 // FUTURE: tag == pending_status
  ) {
    pending_status = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_STATUS_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && tag == pending_telemetry) {  // check for matching response tag
    pending_telemetry = 0;
    MESH_DEBUG_PRINTLN("Telemetry response received from %s, len=%d", contact.name, len);

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);

    #ifdef DISPLAY_CLASS
    // Route telemetry data to UI (LPP buffer after the 4-byte tag)
    if (_ui) _ui->onAdminTelemetryResult(&data[4], len - 4);
    #endif
  } else if (len > 4 && tag == pending_req) {  // check for matching response tag
    pending_req = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], &tag, 4);   // app needs to match this to RESP_CODE_SENT.tag
    i += 4;
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else {   // let the app know about unknown/unhandled responses (eg. push telemetry packets)
    int i = 0;
    out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], data, len);
    i += len;
    _serial->writeFrame(out_frame, i);
  }
}

bool MyMesh::onContactPathRecv(ContactInfo& contact, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) {
  if (extra_type == PAYLOAD_TYPE_RESPONSE && extra_len > 4) {
    uint32_t tag;
    memcpy(&tag, extra, 4);

    if (tag == pending_discovery) {  // check for matching response tag)
      pending_discovery = 0;

      if (!mesh::Packet::isValidPathLen(in_path_len) || !mesh::Packet::isValidPathLen(out_path_len)) {
        MESH_DEBUG_PRINTLN("onContactPathRecv, invalid path sizes: %d, %d", in_path_len, out_path_len);
      } else {
        int i = 0;
        out_frame[i++] = PUSH_CODE_PATH_DISCOVERY_RESPONSE;
        out_frame[i++] = 0; // reserved
        memcpy(&out_frame[i], contact.id.pub_key, 6);
        i += 6; // pub_key_prefix
        out_frame[i++] = out_path_len;
        i += mesh::Packet::writePath(&out_frame[i], out_path, out_path_len);
        out_frame[i++] = in_path_len;
        i += mesh::Packet::writePath(&out_frame[i], in_path, in_path_len);
        // NOTE: telemetry data in 'extra' is discarded at present

        _serial->writeFrame(out_frame, i);
      }
      return false;  // DON'T send reciprocal path!
    }
  }
  // let base class handle received path and data
  // BUT: if this contact has a custom (manually set) path lock, don't let
  // auto-discovery overwrite it.  Skip the base class call entirely — ACKs
  // embedded in path responses will still be delivered via separate ACK packets.
  if (contact.flags & CONTACT_FLAG_CUSTOM_PATH) {
    MESH_DEBUG_PRINTLN("onContactPathRecv: skipping path update for custom-path contact %s", contact.name);
    return false;
  }
  return BaseChatMesh::onContactPathRecv(contact, in_path, in_path_len, out_path, out_path_len, extra_type, extra, extra_len);
}

void MyMesh::onControlDataRecv(mesh::Packet *packet) {
  // --- Active discovery response interception ---
  if (_discoveryActive && packet->payload_len >= 6) {
    uint8_t resp_type = packet->payload[0] & 0xF0;
    if (resp_type == CTL_TYPE_NODE_DISCOVER_RESP) {
      uint8_t node_type = packet->payload[0] & 0x0F;
      int8_t snr_scaled = (int8_t)packet->payload[1];   // SNR × 4 (how well repeater heard us)
      uint32_t tag;
      memcpy(&tag, &packet->payload[2], 4);

      // Validate: tag must match ours AND payload must include full 32-byte pubkey
      if (tag == _discoveryTag && packet->payload_len >= 6 + PUB_KEY_SIZE) {
        const uint8_t* pubkey = &packet->payload[6];

        // Dedup check against existing buffer entries (pre-seeded or earlier responses)
        for (int i = 0; i < _discoveredCount; i++) {
          if (_discovered[i].contact.id.matches(pubkey)) {
            // Already in buffer — update SNR (active discovery data is fresher)
            _discovered[i].snr = snr_scaled;
            Serial.printf("[Discovery] Updated SNR for %s: %d\n",
                          _discovered[i].contact.name, snr_scaled);
            return;
          }
        }

        // New node — add if room
        if (_discoveredCount < MAX_DISCOVERED_NODES) {
          DiscoveredNode& node = _discovered[_discoveredCount];
          memset(&node.contact, 0, sizeof(ContactInfo));
          memcpy(node.contact.id.pub_key, pubkey, PUB_KEY_SIZE);
          node.contact.type = node_type;
          node.snr = snr_scaled;
          node.path_len = packet->path_len;

          // Try to resolve name from contacts table
          ContactInfo* existing = lookupContactByPubKey(pubkey, PUB_KEY_SIZE);
          if (existing) {
            strncpy(node.contact.name, existing->name, sizeof(node.contact.name) - 1);
            node.already_in_contacts = true;
          } else {
            // Show hex prefix as placeholder name
            snprintf(node.contact.name, sizeof(node.contact.name),
                     "%02X%02X%02X%02X",
                     pubkey[0], pubkey[1], pubkey[2], pubkey[3]);
            node.already_in_contacts = false;
          }

          _discoveredCount++;
          Serial.printf("[Discovery] Active response: %s type=%d snr=%d hops=%d (total=%d)\n",
                        node.contact.name, node_type, snr_scaled, packet->path_len, _discoveredCount);
        }
      }
      return;  // consumed — don't forward discovery responses to BLE
    }
  }

  // --- Original BLE forwarding for non-discovery control data ---
  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_CONTROL_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = packet->path_len;
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), data received while app offline");
  }
}

void MyMesh::onRawDataRecv(mesh::Packet *packet) {
  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }

  // Log ALL incoming raw packets for diagnosis
  Serial.printf("onRawDataRecv: len=%d, magic=0x%02X, route=%s\n",
                packet->payload_len,
                packet->payload_len > 0 ? packet->payload[0] : 0,
                packet->isRouteDirect() ? "direct" : "flood");

  // Voice-over-LoRa (dz0ny VE3 protocol): intercept voice packets and fetch requests
  // before forwarding to BLE companion. In standalone mode (no BLE), this is the
  // only way to handle them. In BLE mode, we still intercept so on-device voice works.
  if (packet->payload_len > 1 && _voiceHandler) {
    uint8_t magic = packet->payload[0];
    if (magic == 0x56 || magic == 0x72) {  // Voice data (V) or fetch request (r)
      Serial.printf("onRawDataRecv: voice %s, payload_len=%d, first6=[%02X %02X %02X %02X %02X %02X]\n",
                     magic == 0x56 ? "PKT" : "FETCH", packet->payload_len,
                     packet->payload[0],
                     packet->payload_len > 1 ? packet->payload[1] : 0,
                     packet->payload_len > 2 ? packet->payload[2] : 0,
                     packet->payload_len > 3 ? packet->payload[3] : 0,
                     packet->payload_len > 4 ? packet->payload[4] : 0,
                     packet->payload_len > 5 ? packet->payload[5] : 0);
      _voiceHandler(magic, packet->payload, packet->payload_len);
      // Don't return — still forward to BLE companion if connected
    }
  }

  int i = 0;
  out_frame[i++] = PUSH_CODE_RAW_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = 0xFF; // reserved (possibly path_len in future)
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), data received while app offline");
  }
}

void MyMesh::onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  uint8_t path_sz = flags & 0x03;  // NEW v1.11+
  if (12 + path_len + (path_len >> path_sz) + 1 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onTraceRecv(), path_len is too long: %d", (uint32_t)path_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_TRACE_DATA;
  out_frame[i++] = 0; // reserved
  out_frame[i++] = path_len;
  out_frame[i++] = flags;
  memcpy(&out_frame[i], &tag, 4);
  i += 4;
  memcpy(&out_frame[i], &auth_code, 4);
  i += 4;
  memcpy(&out_frame[i], path_hashes, path_len);
  i += path_len;

  memcpy(&out_frame[i], path_snrs, path_len >> path_sz);
  i += path_len >> path_sz;
  out_frame[i++] = (int8_t)(packet->getSNR() * 4); // extra/final SNR (to this node)

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onTraceRecv(), data received while app offline");
  }

  // Route trace result to standalone UI (TraceScreen)
#ifdef DISPLAY_CLASS
  if (_ui) {
    _ui->onTraceResult(tag, flags, path_snrs, path_hashes, path_len,
                       (int8_t)(packet->getSNR() * 4));
  }
#endif
}

uint32_t MyMesh::calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const {
  return SEND_TIMEOUT_BASE_MILLIS + (FLOOD_SEND_TIMEOUT_FACTOR * pkt_airtime_millis);
}
uint32_t MyMesh::calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const {
  uint8_t hop_count = path_len & 63;  // extract hops, ignore mode bits
  return SEND_TIMEOUT_BASE_MILLIS +
         ((pkt_airtime_millis * DIRECT_SEND_PERHOP_FACTOR + DIRECT_SEND_PERHOP_EXTRA_MILLIS) *
          (hop_count + 1));
}

void MyMesh::onSendTimeout() {}

MyMesh::MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store, AbstractUITask* ui)
    : BaseChatMesh(radio, *new ArduinoMillis(), rng, rtc, *new StaticPoolPacketManager(16), tables),
      _serial(NULL), telemetry(MAX_PACKET_PAYLOAD - 4), _store(&store), _ui(ui) {
  _iter_started = false;
#ifdef MECK_BLE_SLOW_INTERVAL
  _iter_has_pending = false;
#endif
  _cli_rescue = false;
  offline_queue_len = 0;
#if defined(MECK_OFFLINE_QUEUE_PSRAM)
  offline_queue_head = 0;
  offline_queue = nullptr;   // allocated in begin(): PSRAM is not available during global init
#endif
  app_target_ver = 0;
#ifdef MECK_WATCH_EXT
  _meck_client = false;
#endif
  clearPendingReqs();
  next_ack_idx = 0;
  memset(pending_dm, 0, sizeof(pending_dm));
  sign_data = NULL;
  dirty_contacts_expiry = 0;
  _nextContactSaveDue = 0;
  advert_paths = nullptr;  // PSRAM-allocated in begin()
  _rxlog = nullptr;        // PSRAM-allocated in begin()
  _rxlog_head = 0;
  _rxlog_count = 0;
  memset(send_scope.key, 0, sizeof(send_scope.key));
  send_unscoped = false;
  memset(_sent_track, 0, sizeof(_sent_track));
  _sent_track_idx = 0;
  _admin_contact_idx = -1;
  _discoveredCount = 0;
  _discoveryActive = false;
  _discoveryTimeout = 0;
  _discoveryTag = 0;

  // defaults
  memset(&_prefs, 0, sizeof(_prefs));
  _prefs.airtime_factor = 1.0; // one half
  _prefs.rx_boosted_gain = 1;  // boosted RX gain on by default (agc_reset_interval 0 = off)
  _prefs.multi_acks = 1;      // redundant ACKs on by default
  strcpy(_prefs.node_name, "NONAME");
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.buzzer_quiet = 0;
  _prefs.gps_enabled = 0;       // GPS disabled by default
  _prefs.gps_interval = 0;      // No automatic GPS updates by default
  //_prefs.rx_delay_base = 10.0f;  enable once new algo fixed
}

void MyMesh::begin(bool has_display) {
  advert_paths = (AdvertPath*)ps_calloc(ADVERT_PATH_TABLE_SIZE, sizeof(AdvertPath));
  _rxlog = (RxLogEntry*)ps_calloc(RXLOG_SIZE, sizeof(RxLogEntry));
#if defined(MECK_OFFLINE_QUEUE_PSRAM)
  initOfflineQueue();
#endif
  BaseChatMesh::begin();

  if (!_store->loadMainIdentity(self_id)) {
    self_id = radio_new_identity(); // create new random identity
    int count = 0;
    while (count < 10 && (self_id.pub_key[0] == 0x00 || self_id.pub_key[0] == 0xFF)) { // reserved id hashes
      self_id = radio_new_identity();
      count++;
    }
    _store->saveMainIdentity(self_id);
  }

// if name is provided as a build flag, use that as default node name instead
#ifdef ADVERT_NAME
  strcpy(_prefs.node_name, ADVERT_NAME);
#else
  // use hex of first 4 bytes of identity public key as default node name
  char pub_key_hex[10];
  mesh::Utils::toHex(pub_key_hex, self_id.pub_key, 4);
  strcpy(_prefs.node_name, pub_key_hex);
#endif

  // load persisted prefs
  _store->loadPrefs(_prefs, sensors.node_lat, sensors.node_lon);

  // sanitise bad pref values
  _prefs.rx_delay_base = constrain(_prefs.rx_delay_base, 0, 20.0f);
  _prefs.airtime_factor = constrain(_prefs.airtime_factor, 0, 9.0f);
  _prefs.freq = constrain(_prefs.freq, 400.0f, 2500.0f);
  _prefs.bw = constrain(_prefs.bw, 7.8f, 500.0f);
  _prefs.sf = constrain(_prefs.sf, 5, 12);
  _prefs.cr = constrain(_prefs.cr, 5, 8);
  _prefs.tx_power_dbm = constrain(_prefs.tx_power_dbm, 1, MAX_LORA_TX_POWER);
  _prefs.buzzer_quiet = constrain(_prefs.buzzer_quiet, 0, 1);  // Ensure boolean 0 or 1
  _prefs.gps_enabled = constrain(_prefs.gps_enabled, 0, 1);  // Ensure boolean 0 or 1
  _prefs.gps_interval = constrain(_prefs.gps_interval, 0, 86400);  // Max 24 hours
  _prefs.utc_offset_hours = constrain(_prefs.utc_offset_hours, -12, 14);  // Valid timezone range
  // gps_baudrate: 0 means use compile-time default; validate known rates
  if (_prefs.gps_baudrate != 0 && _prefs.gps_baudrate != 4800 &&
      _prefs.gps_baudrate != 9600 && _prefs.gps_baudrate != 19200 &&
      _prefs.gps_baudrate != 38400 && _prefs.gps_baudrate != 57600 &&
      _prefs.gps_baudrate != 115200) {
    Serial.printf("PREFS: invalid gps_baudrate=%lu — reset to 0 (default)\n",
                  (unsigned long)_prefs.gps_baudrate);
    _prefs.gps_baudrate = 0;  // reset to default if invalid
  }
  // interference_threshold: 0 = disabled, minimum functional value is 14, max sane ~30
  if (_prefs.interference_threshold > 0 && _prefs.interference_threshold < 14) {
    _prefs.interference_threshold = 0;
  }
  if (_prefs.interference_threshold > 50) {
    Serial.printf("PREFS: invalid interference_threshold=%d — reset to 0 (disabled)\n",
                  _prefs.interference_threshold);
    _prefs.interference_threshold = 0;  // garbage from prefs upgrade — disable
  }
  // Clamp remaining v1.0 fields that may contain garbage after upgrade from older firmware
  if (_prefs.path_hash_mode > 2) _prefs.path_hash_mode = 0;
  if (_prefs.autoadd_max_hops > 64) _prefs.autoadd_max_hops = 0;
  if (_prefs.dark_mode > 1) _prefs.dark_mode = 0;
  if (_prefs.hint_shown > 1) _prefs.hint_shown = 0;

#ifdef BLE_PIN_CODE // 123456 by default
  if (_prefs.ble_pin == 0) {
#ifdef DISPLAY_CLASS
    if (has_display && BLE_PIN_CODE == 123456) {
      StdRNG rng;
      _active_ble_pin = rng.nextInt(100000, 999999); // random pin each session
    } else {
      _active_ble_pin = BLE_PIN_CODE; // otherwise static pin
    }
#else
    _active_ble_pin = BLE_PIN_CODE; // otherwise static pin
#endif
  } else {
    _active_ble_pin = _prefs.ble_pin;
  }
#else
  _active_ble_pin = 0;
#endif

  initContacts();    // allocate contacts array from PSRAM (deferred from constructor)
  resetContacts();
  _store->loadContacts(this);
  bootstrapRTCfromContacts();
  addChannel("Public", PUBLIC_GROUP_PSK); // pre-configure Andy's public channel
  _store->loadChannels(this);
#ifdef MECK_LORAFISH
  // LoRaGotchi's community channel: joined once, into a free slot, and never
  // over a saved channel (the fish shows a notice when none is free).
  const auto channelResult = LoRagotchiChannel::ensureJoined(*this);
  LoRagotchiChannel::startupResult = channelResult;
  if (channelResult == LoRagotchiChannel::Result::Added) saveChannels();
  MESH_DEBUG_PRINTLN("LoRagotchi hashtag channel: %u", unsigned(channelResult));
#endif

  radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_set_tx_power(_prefs.tx_power_dbm);

  initScopeKeys();  // precompute region-scope transport keys for incoming-message display
}

const char *MyMesh::getNodeName() {
  return _prefs.node_name;
}
NodePrefs *MyMesh::getNodePrefs() {
  return &_prefs;
}
uint32_t MyMesh::getBLEPin() {
  return _active_ble_pin;
}

struct FreqRange {
  uint32_t lower_freq, upper_freq;
};

// Companion repeat mode: the only frequencies it may be on (kHz), as
// upstream MeshCore. The Settings alert and serial CLI messages list them.
static FreqRange repeat_freq_ranges[] = {
  { 433000, 433000 },
  { 869495, 869495 },
  { 918000, 918000 }
};

bool MyMesh::isValidClientRepeatFreq(uint32_t f) const {
  for (int i = 0; i < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]); i++) {
    auto r = &repeat_freq_ranges[i];
    if (f >= r->lower_freq && f <= r->upper_freq) return true;
  }
  return false;
}

bool MyMesh::isFreqChangeAllowed(float freq_mhz) const {
  if (_prefs.client_repeat == 0) return true;
  return isValidClientRepeatFreq((uint32_t)(freq_mhz * 1000.0f + 0.5f));  // MHz to kHz, rounded
}

// Serial CLI reply when a frequency change is refused (repeat mode is on)
static void printRepeatFreqRefusal() {
  Serial.println("  Error: repeat mode is on, so freq must be 433.000, 869.495 or 918.000");
  Serial.println("  (turn repeat mode off in the companion app to use other frequencies)");
}

void MyMesh::startInterface(BaseSerialInterface &serial) {
  _serial = &serial;
#if defined(ESP32) && defined(BLE_PIN_CODE) && !defined(WIFI_SSID) && !defined(MECK_WIFI_COMPANION)
  // ESP32 BLE companion: do NOT power the BT controller at boot. With the
  // deferred-init SerialBLEInterface the controller stays down until the first
  // enable(), which now happens only when the user turns Bluetooth on from the
  // Bluetooth page. Reclaims the controller idle current in the standalone-first
  // default. USB-serial / WiFi
  // are unaffected and still enable at boot below.
#else
  serial.enable();
#endif
}

void MyMesh::handleCmdFrame(size_t len) {
  if (cmd_frame[0] == CMD_DEVICE_QEURY && len >= 2) { // sent when app establishes connection
    app_target_ver = cmd_frame[1];                    // which version of protocol does app understand

    int i = 0;
    out_frame[i++] = RESP_CODE_DEVICE_INFO;
    out_frame[i++] = FIRMWARE_VER_CODE;
    out_frame[i++] = MAX_CONTACTS / 2;   // v3+
    out_frame[i++] = MAX_GROUP_CHANNELS; // v3+
    memcpy(&out_frame[i], &_prefs.ble_pin, 4);
    i += 4;
    memset(&out_frame[i], 0, 12);
    strcpy((char *)&out_frame[i], FIRMWARE_BUILD_DATE);
    i += 12;
    StrHelper::strzcpy((char *)&out_frame[i], board.getManufacturerName(), 40);
    i += 40;
    StrHelper::strzcpy((char *)&out_frame[i], FIRMWARE_VERSION, 20);
    i += 20;
    out_frame[i++] = _prefs.client_repeat ? 1 : 0;   // v9+
    out_frame[i++] = _prefs.path_hash_mode;  // v10+
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_APP_START &&
             len >= 8) { // sent when app establishes connection, respond with node ID
#ifdef MECK_WATCH_EXT
    _meck_client = false;   // new client; the watch re-declares itself with CMD_MECK_HELLO
#endif
    //  cmd_frame[1..7]  reserved future
    char *app_name = (char *)&cmd_frame[8];
    cmd_frame[len] = 0; // make app_name null terminated
    MESH_DEBUG_PRINTLN("App %s connected", app_name);

    _iter_started = false; // stop any left-over ContactsIterator

#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
    // Companion builds: mark all channels/DMs as read on app connect
    if (_ui) _ui->markAllChannelsRead();
#endif
    int i = 0;
    out_frame[i++] = RESP_CODE_SELF_INFO;
    out_frame[i++] = ADV_TYPE_CHAT; // what this node Advert identifies as (maybe node's pronouns too?? :-)
    out_frame[i++] = _prefs.tx_power_dbm;
    out_frame[i++] = MAX_LORA_TX_POWER;
    memcpy(&out_frame[i], self_id.pub_key, PUB_KEY_SIZE);
    i += PUB_KEY_SIZE;

    int32_t lat, lon;
    lat = (sensors.node_lat * 1000000.0);
    lon = (sensors.node_lon * 1000000.0);
    memcpy(&out_frame[i], &lat, 4);
    i += 4;
    memcpy(&out_frame[i], &lon, 4);
    i += 4;
    out_frame[i++] = _prefs.multi_acks; // new v7+
    out_frame[i++] = _prefs.advert_loc_policy;
    out_frame[i++] = (_prefs.telemetry_mode_env << 4) | (_prefs.telemetry_mode_loc << 2) |
                     (_prefs.telemetry_mode_base); // v5+
    out_frame[i++] = _prefs.manual_add_contacts;

    uint32_t freq = _prefs.freq * 1000;
    memcpy(&out_frame[i], &freq, 4);
    i += 4;
    uint32_t bw = _prefs.bw * 1000;
    memcpy(&out_frame[i], &bw, 4);
    i += 4;
    out_frame[i++] = _prefs.sf;
    out_frame[i++] = _prefs.cr;

    int tlen = strlen(_prefs.node_name); // revisit: UTF_8 ??
    memcpy(&out_frame[i], _prefs.node_name, tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
#ifdef MECK_WATCH_EXT
  } else if (cmd_frame[0] == CMD_MECK_HELLO) {
    _meck_client = true;
    int i = 0;
    out_frame[i++] = RESP_MECK_INFO;
    out_frame[i++] = MECK_WATCH_EXT_VER;
    out_frame[i++] = CANNED_MSG_SLOTS;
    out_frame[i++] = getPathHashSize();   // bytes per hop in hop lists
    out_frame[i++] = SCOPE_COUNT;
#ifdef MECK_LORAFISH
#if LORAGOTCHI_LAND_EDITION
    out_frame[i++] = MECK_WATCH_FLAG_LORAGOTCHI | MECK_WATCH_FLAG_LAND;
#else
    out_frame[i++] = MECK_WATCH_FLAG_LORAGOTCHI;
#endif
#else
    out_frame[i++] = 0;
#endif
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_MECK_GET_CANNED && len >= 2) {
    uint8_t slot = cmd_frame[1];
    if (slot >= CANNED_MSG_SLOTS) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      int i = 0;
      out_frame[i++] = RESP_MECK_CANNED;
      out_frame[i++] = slot;
      int tlen = strlen(_prefs.canned_msgs[slot]);
      if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
      memcpy(&out_frame[i], _prefs.canned_msgs[slot], tlen);
      i += tlen;
      _serial->writeFrame(out_frame, i);
    }
  } else if (cmd_frame[0] == CMD_MECK_GET_SCOPE && len >= 2) {
    uint8_t idx = cmd_frame[1];
    const char* name = getScopeName(idx);
    int i = 0;
    out_frame[i++] = RESP_MECK_SCOPE;
    out_frame[i++] = idx;
    if (name != nullptr) {
      int tlen = strlen(name);
      if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
      memcpy(&out_frame[i], name, tlen);
      i += tlen;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_MECK_DISCOVER_START) {
    startDiscovery();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_MECK_DISCOVER_GET && len >= 2) {
    uint8_t n = cmd_frame[1];
    int count = getDiscoveredCount();
    int i = 0;
    out_frame[i++] = RESP_MECK_DISCOVER;
    out_frame[i++] = n;
    out_frame[i++] = isDiscoveryActive() ? 1 : 0;
    out_frame[i++] = (uint8_t)count;
    if (n < count) {
      const DiscoveredNode& d = getDiscovered(n);
      out_frame[i++] = d.contact.type;
      out_frame[i++] = (uint8_t)d.snr;
      out_frame[i++] = d.path_len;
      out_frame[i++] = d.already_in_contacts ? 1 : 0;
      memcpy(&out_frame[i], d.contact.id.pub_key, 2);
      i += 2;
      int tlen = strlen(d.contact.name);
      if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
      memcpy(&out_frame[i], d.contact.name, tlen);
      i += tlen;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_MECK_GET_FAV && len >= 2) {
    // n-th contact with the favourite bit (flags bit 0), in contact order
    uint8_t n = cmd_frame[1];
    int total = getNumContacts();
    int count = 0;
    bool found = false;
    ContactInfo hit;
    ContactInfo c;
    for (int k = 0; k < total; k++) {
      if (getContactByIdx(k, c) && (c.flags & 1)) {
        if (count == n) { hit = c; found = true; }
        count++;
      }
    }
    if (count > 255) count = 255;
    int i = 0;
    out_frame[i++] = RESP_MECK_FAV;
    out_frame[i++] = n;
    out_frame[i++] = (uint8_t)count;
    if (found) {
      out_frame[i++] = hit.type;
      memcpy(&out_frame[i], &hit.last_advert_timestamp, 4);
      i += 4;
      memcpy(&out_frame[i], hit.id.pub_key, PUB_KEY_SIZE);
      i += PUB_KEY_SIZE;
      int tlen = strlen(hit.name);
      if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
      memcpy(&out_frame[i], hit.name, tlen);
      i += tlen;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_MECK_RESOLVE && len >= 3) {
    uint8_t plen = cmd_frame[1];
    if (plen < 1 || plen > PUB_KEY_SIZE || len < 2 + plen) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      ContactInfo* c = lookupContactByPubKey(&cmd_frame[2], plen);
      int i = 0;
      out_frame[i++] = RESP_MECK_RESOLVE;
      out_frame[i++] = plen;
      memcpy(&out_frame[i], &cmd_frame[2], plen);
      i += plen;
      if (c != NULL && c->name[0] != '\0') {
        int tlen = strlen(c->name);
        if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
        memcpy(&out_frame[i], c->name, tlen);
        i += tlen;
      }
      _serial->writeFrame(out_frame, i);
    }
  } else if (cmd_frame[0] == CMD_MECK_GET_SENT_TRACK && len >= 2) {
    uint8_t n = cmd_frame[1];
    int i = 0;
    out_frame[i++] = RESP_MECK_SENT_TRACK;
    out_frame[i++] = n;
    if (n >= SENT_TRACK_SIZE) {
      out_frame[i++] = 0;   // no such slot
    } else {
      // n = 0 is the most recent send, n = 1 the one before, and so on
      const SentMsgTrack* t = &_sent_track[(_sent_track_idx - 1 - n + 2 * SENT_TRACK_SIZE) % SENT_TRACK_SIZE];
      bool live = t->active && (millis() - t->sent_millis) <= SENT_TRACK_EXPIRY_MS;
      out_frame[i++] = live ? 1 : 0;
      if (live) {
        memcpy(&out_frame[i], t->fingerprint, SENT_FINGERPRINT_SIZE);
        i += SENT_FINGERPRINT_SIZE;
        out_frame[i++] = t->repeat_count;
        out_frame[i++] = t->echo_bph;
        out_frame[i++] = t->echo_count;
        int hlen = t->echo_bph * t->echo_count;
        memcpy(&out_frame[i], t->echo_hash, hlen);
        i += hlen;
        memcpy(&out_frame[i], t->echo_snr, t->echo_count);
        i += t->echo_count;
      }
    }
    _serial->writeFrame(out_frame, i);
#ifdef MECK_LORAFISH
  } else if (cmd_frame[0] == CMD_MECK_FISH_PAGE && len >= 3) {
    // The tank or the fish screen, as items the watch draws itself. Asking
    // also marks it as showing that page.
    const uint8_t what = cmd_frame[1] ? 1 : 0;
    loRaFishWatchShowing(what == 0, what == 1);
    int i = 0;
    out_frame[i++] = RESP_MECK_FISH_PAGE;
    // At most 172 bytes a reply, as Meck-P4 (its frame size): fewer slices
    // on the watch's small-MTU link.
    i += loRaFishWatchPage(what, cmd_frame[2], &out_frame[i], (MAX_FRAME_SIZE < 172 ? MAX_FRAME_SIZE : 172) - i);
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_MECK_FISH_INPUT && len >= 3) {
    // A watch button on the tank or the fish screen (keys as Meck-P4's: 0 left,
    // 1 right, 2 up, 3 down, 4 enter, 5 back).
    const int r = loRaFishWatchInput(cmd_frame[1], cmd_frame[2]);
    int i = 0;
    out_frame[i++] = RESP_MECK_FISH_INPUT;
    out_frame[i++] = (uint8_t)r;
    _serial->writeFrame(out_frame, i);
#endif
#endif
  } else if (cmd_frame[0] == CMD_SEND_TXT_MSG && len >= 14) {
    int i = 1;
    uint8_t txt_type = cmd_frame[i++];
    uint8_t attempt = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    uint8_t *pub_key_prefix = &cmd_frame[i];
    i += 6;
    ContactInfo *recipient = lookupContactByPubKey(pub_key_prefix, 6);
    if (recipient && (txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND)) {
      char *text = (char *)&cmd_frame[i];
      int tlen = len - i;
      uint32_t est_timeout;
      text[tlen] = 0; // ensure null
      int result;
      uint32_t expected_ack;
      if (txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND) {
        msg_timestamp = getRTCClock()->getCurrentTimeUnique(); // Use node's RTC instead of app timestamp to avoid tripping replay protection
        result = sendCommandData(*recipient, msg_timestamp, attempt, txt_type, text, est_timeout);
        expected_ack = 0; // no Ack expected
      } else {
        result = sendMessage(*recipient, msg_timestamp, attempt, text, expected_ack, est_timeout);
      }
      // TODO: add expected ACK to table
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        if (expected_ack) {
          expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis(); // add to circular table
          expected_ack_table[next_ack_idx].ack = expected_ack;
          expected_ack_table[next_ack_idx].contact = recipient;
          next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
        }

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &expected_ack, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(recipient == NULL
                        ? ERR_CODE_NOT_FOUND
                        : ERR_CODE_UNSUPPORTED_CMD); // unknown recipient, or unsuported TXT_TYPE_*
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_TXT_MSG && len >= 7) { // send GroupChannel msg
    // 7 = code, txt_type, channel_idx and the 4 byte timestamp; the text may be empty.
    // Without this the text length below is computed as len - 7 and turns negative
    // (upstream MeshCore #3643).
    int i = 1;
    uint8_t txt_type = cmd_frame[i++]; // should be TXT_TYPE_PLAIN
    uint8_t channel_idx = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    const char *text = (char *)&cmd_frame[i];
    int text_len = len - i;
    cmd_frame[len] = '\0';  // Null-terminate for C string use

    if (txt_type != TXT_TYPE_PLAIN) {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    } else {
      ChannelDetails channel;
      bool success = getChannel(channel_idx, channel);
      if (success && sendGroupMessage(msg_timestamp, channel.channel, _prefs.node_name, text, len - i)) {
        writeOKFrame();
        #ifdef DISPLAY_CLASS
        if (_ui) {
          _ui->addSentChannelMessage(channel_idx, _prefs.node_name, text);
        }
#endif
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
      }
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_DATA) { // send GroupChannel datagram (issue #19, upstream 9b842786, ed326255)
    if (len < 4) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }
    int i = 1;
    uint8_t channel_idx = cmd_frame[i++];
    uint8_t path_len = cmd_frame[i++];

    // validate path len, allowing 0xFF for flood
    if (!mesh::Packet::isValidPathLen(path_len) && path_len != OUT_PATH_UNKNOWN) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA invalid path size: %d", path_len);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }

    // parse provided path if not flood
    uint8_t path[MAX_PATH_SIZE];
    if (path_len != OUT_PATH_UNKNOWN) {
      i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
    }

    uint16_t data_type = ((uint16_t)cmd_frame[i]) | (((uint16_t)cmd_frame[i + 1]) << 8);
    i += 2;
    const uint8_t *payload = &cmd_frame[i];
    int payload_len = (len > (size_t)i) ? (int)(len - i) : 0;

    ChannelDetails channel;
    if (!getChannel(channel_idx, channel)) {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    } else if (data_type == DATA_TYPE_RESERVED) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (payload_len > MAX_GROUP_DATA_LENGTH) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA payload too long: %d > %d", payload_len, MAX_GROUP_DATA_LENGTH);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (sendGroupData(channel.channel, path, path_len, data_type, payload, payload_len)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACTS) { // get Contact list
    if (_iter_started) {
      writeErrFrame(ERR_CODE_BAD_STATE); // iterator is currently busy
    } else {
      if (len >= 5) { // has optional 'since' param
        memcpy(&_iter_filter_since, &cmd_frame[1], 4);
      } else {
        _iter_filter_since = 0;
      }

      uint8_t reply[5];
      reply[0] = RESP_CODE_CONTACTS_START;
      uint32_t count = getNumContacts(); // total, NOT filtered count
      memcpy(&reply[1], &count, 4);
      _serial->writeFrame(reply, 5);

      // start iterator
      _iter = startContactsIterator();
      _iter_started = true;
      _most_recent_lastmod = 0;
#ifdef MECK_BLE_SLOW_INTERVAL
      _iter_has_pending = false;
#endif
    }
  } else if (cmd_frame[0] == CMD_SET_ADVERT_NAME && len >= 2) {
    int nlen = len - 1;
    if (nlen > sizeof(_prefs.node_name) - 1) nlen = sizeof(_prefs.node_name) - 1; // max len
    memcpy(_prefs.node_name, &cmd_frame[1], nlen);
    _prefs.node_name[nlen] = 0; // null terminator
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_ADVERT_LATLON && len >= 9) {
    int32_t lat, lon, alt = 0;
    memcpy(&lat, &cmd_frame[1], 4);
    memcpy(&lon, &cmd_frame[5], 4);
    if (len >= 13) {
      memcpy(&alt, &cmd_frame[9], 4); // for FUTURE support
    }
    if (lat <= 90 * 1E6 && lat >= -90 * 1E6 && lon <= 180 * 1E6 && lon >= -180 * 1E6) {
      sensors.node_lat = ((double)lat) / 1000000.0;
      sensors.node_lon = ((double)lon) / 1000000.0;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid geo coordinate
    }
  } else if (cmd_frame[0] == CMD_GET_DEVICE_TIME) {
    uint8_t reply[5];
    reply[0] = RESP_CODE_CURR_TIME;
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply[1], &now, 4);
    _serial->writeFrame(reply, 5);
  } else if (cmd_frame[0] == CMD_SET_DEVICE_TIME && len >= 5) {
    uint32_t secs;
    memcpy(&secs, &cmd_frame[1], 4);
    uint32_t curr = getRTCClock()->getCurrentTime();
    if (secs >= curr) {
      // Adjust stored advert timestamps if clock jumps significantly
      if (advert_paths && secs > curr + 60) {
        uint32_t delta = secs - curr;
        for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
          if (advert_paths[i].recv_timestamp > 0) {
            advert_paths[i].recv_timestamp += delta;
          }
        }
        Serial.printf("[ClockSync] Adjusted %d advert timestamps by +%lu seconds\n",
                      ADVERT_PATH_TABLE_SIZE, (unsigned long)delta);
      }
      getRTCClock()->setCurrentTime(secs);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SEND_SELF_ADVERT) {
    mesh::Packet* pkt;
    if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
      pkt = createSelfAdvert(_prefs.node_name);
    } else {
      pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
    }
    if (pkt) {
      if (len >= 2 && cmd_frame[1] == 1) { // optional param (1 = flood, 0 = zero hop)
        unsigned long delay_millis = 0;
        sendFlood(pkt, delay_millis, getPathHashSize());
      } else {
        sendZeroHop(pkt);
      }
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_RESET_PATH && len >= 1 + 32) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      // recipient->lastmod = ??   shouldn't be needed, app already has this version of contact
      scheduleAppContactSave();  // BLE app change: persist promptly, not on the 12h cap
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // unknown contact
    }
  } else if (cmd_frame[0] == CMD_ADD_UPDATE_CONTACT && len >= 1 + 32 + 2 + 1) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    uint32_t last_mod = getRTCClock()->getCurrentTime();  // fallback value if not present in cmd_frame
    if (recipient) {
      updateContactFromFrame(*recipient, last_mod, cmd_frame, len);
      recipient->lastmod = last_mod;
      scheduleAppContactSave();  // BLE app change: persist promptly, not on the 12h cap
      writeOKFrame();
    } else {
      ContactInfo contact;
      updateContactFromFrame(contact, last_mod, cmd_frame, len);
      contact.lastmod = last_mod;
      contact.sync_since = 0;
      if (addContact(contact)) {
        scheduleAppContactSave();  // BLE app change: persist promptly, not on the 12h cap
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_REMOVE_CONTACT) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient && removeContact(*recipient)) {
      scheduleAppContactSave();  // BLE app change: persist promptly, not on the 12h cap
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found, or unable to remove
    }
  } else if (cmd_frame[0] == CMD_SHARE_CONTACT) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      if (shareContactZeroHop(*recipient)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // unable to send
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACT_BY_KEY) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *contact = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (contact) {
      writeContactRespFrame(RESP_CODE_CONTACT, *contact);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found
    }
  } else if (cmd_frame[0] == CMD_EXPORT_CONTACT) {
    if (len < 1 + PUB_KEY_SIZE) {
      // export SELF
      mesh::Packet* pkt;
      if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = createSelfAdvert(_prefs.node_name);
      } else {
        pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        pkt->header |= ROUTE_TYPE_FLOOD; // would normally be sent in this mode

        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        uint8_t out_len = pkt->writeTo(&out_frame[1]);
        releasePacket(pkt); // undo the obtainNewPacket()
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // Error
      }
    } else {
      uint8_t *pub_key = &cmd_frame[1];
      ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
      uint8_t out_len;
      if (recipient && (out_len = exportContact(*recipient, &out_frame[1])) > 0) {
        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // not found
      }
    }
  } else if (cmd_frame[0] == CMD_IMPORT_CONTACT && len > 2 + 32 + 64) {
    if (importContact(&cmd_frame[1], len - 1)) {
      scheduleAppContactSave();  // BLE app import: persist promptly, not on the 12h cap
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SYNC_NEXT_MESSAGE) {
    int out_len;
    if ((out_len = getFromOfflineQueue(out_frame)) > 0) {
#ifdef MECK_WATCH_EXT
      if (!_meck_client && out_frame[0] == RESP_MECK_CHANNEL_MSG && out_len >= 10) {
        // Queued while the watch was the client: rebuild as a standard frame for
        // this client (V3 if it supports it, else V1) and drop the hop list.
        uint8_t snr = out_frame[1];
        uint8_t plen_byte = out_frame[3];
        uint8_t ch = out_frame[4];
        uint8_t txt_type = out_frame[5];
        uint8_t ts[4];
        memcpy(ts, &out_frame[6], 4);
        int plen = (plen_byte != 0xFF) ? plen_byte : 0;
        int text_off = 10 + plen;
        int tlen = out_len - text_off;
        if (tlen < 0) tlen = 0;
        uint8_t tmp[MAX_FRAME_SIZE];
        memcpy(tmp, &out_frame[text_off], tlen);
        int i = 0;
        if (app_target_ver >= 3) {
          out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
          out_frame[i++] = snr;
          out_frame[i++] = 0; // reserved1
          out_frame[i++] = 0; // reserved2
        } else {
          out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
        }
        out_frame[i++] = ch;
        out_frame[i++] = plen_byte;
        out_frame[i++] = txt_type;
        memcpy(&out_frame[i], ts, 4);
        i += 4;
        memcpy(&out_frame[i], tmp, tlen);
        i += tlen;
        out_len = i;
      }
#endif
      _serial->writeFrame(out_frame, out_len);
#ifdef DISPLAY_CLASS
      if (_ui) {
        _ui->msgRead(offline_queue_len);
        // Note: we intentionally do NOT mark channels/DMs as read here.
        // CMD_SYNC_NEXT_MESSAGE fires during the automatic bulk sync when
        // the BLE app connects — "synced to app" ≠ "read by user in app".
        // Unread counts only clear when the user navigates to that channel
        // on the device itself. The MeshCore BLE protocol has no "mark as
        // read" command from the app side, so this is the safest behaviour.
      }
#endif
    } else {
      out_frame[0] = RESP_CODE_NO_MORE_MESSAGES;
      _serial->writeFrame(out_frame, 1);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_PARAMS) {
    int i = 1;
    uint32_t freq;
    memcpy(&freq, &cmd_frame[i], 4);
    i += 4;
    uint32_t bw;
    memcpy(&bw, &cmd_frame[i], 4);
    i += 4;
    uint8_t sf = cmd_frame[i++];
    uint8_t cr = cmd_frame[i++];
    uint8_t repeat = 0;  // default - false
    if (len > i) {
      repeat = cmd_frame[i++];   // FIRMWARE_VER_CODE  9+
    }

    if (repeat && !isValidClientRepeatFreq(freq)) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (freq >= 300000 && freq <= 2500000 && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7000 &&
        bw <= 500000) {
      _prefs.sf = sf;
      _prefs.cr = cr;
      _prefs.freq = (float)freq / 1000.0;
      _prefs.bw = (float)bw / 1000.0;
      _prefs.client_repeat = repeat ? 1 : 0;
      savePrefs();

      radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      MESH_DEBUG_PRINTLN("OK: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);

      writeOKFrame();
    } else {
      MESH_DEBUG_PRINTLN("Error: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_TX_POWER) {
    if (cmd_frame[1] > MAX_LORA_TX_POWER) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.tx_power_dbm = cmd_frame[1];
      savePrefs();
      radio_set_tx_power(_prefs.tx_power_dbm);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SET_TUNING_PARAMS) {
    int i = 1;
    uint32_t rx, af;
    memcpy(&rx, &cmd_frame[i], 4);
    i += 4;
    memcpy(&af, &cmd_frame[i], 4);
    i += 4;
    _prefs.rx_delay_base = ((float)rx) / 1000.0f;
    _prefs.airtime_factor = ((float)af) / 1000.0f;
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_TUNING_PARAMS) {
    uint32_t rx = _prefs.rx_delay_base * 1000, af = _prefs.airtime_factor * 1000;
    int i = 0;
    out_frame[i++] = RESP_CODE_TUNING_PARAMS;
    memcpy(&out_frame[i], &rx, 4); i += 4;
    memcpy(&out_frame[i], &af, 4); i += 4;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SET_OTHER_PARAMS) {
    _prefs.manual_add_contacts = cmd_frame[1];
    if (len >= 3) {
      _prefs.telemetry_mode_base = cmd_frame[2] & 0x03; // v5+
      _prefs.telemetry_mode_loc = (cmd_frame[2] >> 2) & 0x03;
      _prefs.telemetry_mode_env = (cmd_frame[2] >> 4) & 0x03;

      if (len >= 4) {
        _prefs.advert_loc_policy = cmd_frame[3];
        if (len >= 5) {
          _prefs.multi_acks = cmd_frame[4];
        }
      }
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_PATH_HASH_MODE && cmd_frame[1] == 0 && len >= 3) {
    if (cmd_frame[2] >= 3) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.path_hash_mode = cmd_frame[2];
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_REBOOT && memcmp(&cmd_frame[1], "reboot", 6) == 0) {
    if (dirty_contacts_expiry) { // is there are pending dirty contacts write needed?
      saveContacts();
    }
    board.reboot();
  } else if (cmd_frame[0] == CMD_GET_BATT_AND_STORAGE) {
    uint8_t reply[11];
    int i = 0;
    reply[i++] = RESP_CODE_BATT_AND_STORAGE;
    uint16_t battery_millivolts = board.getBattMilliVolts();
    uint32_t used = _store->getStorageUsedKb();
    uint32_t total = _store->getStorageTotalKb();
    memcpy(&reply[i], &battery_millivolts, 2); i += 2;
    memcpy(&reply[i], &used, 4); i += 4;
    memcpy(&reply[i], &total, 4); i += 4;
    _serial->writeFrame(reply, i);
  } else if (cmd_frame[0] == CMD_EXPORT_PRIVATE_KEY) {
#if ENABLE_PRIVATE_KEY_EXPORT
    uint8_t reply[65];
    reply[0] = RESP_CODE_PRIVATE_KEY;
    self_id.writeTo(&reply[1], 64);
    _serial->writeFrame(reply, 65);
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_IMPORT_PRIVATE_KEY && len >= 65) {
#if ENABLE_PRIVATE_KEY_IMPORT
    if (!mesh::LocalIdentity::validatePrivateKey(&cmd_frame[1])) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid key
    } else {
        mesh::LocalIdentity identity;
        identity.readFrom(&cmd_frame[1], 64);
        if (_store->saveMainIdentity(identity)) {
          self_id = identity;
          writeOKFrame();
          // re-load contacts, to invalidate ecdh shared_secrets
          resetContacts();
          _store->loadContacts(this);
        } else {
          writeErrFrame(ERR_CODE_FILE_IO_ERROR);
        }
    }
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_SEND_RAW_DATA && len >= 6) {
    int i = 1;
    uint8_t path_len = cmd_frame[i++];
    if (path_len != OUT_PATH_UNKNOWN && mesh::Packet::isValidPathLen(path_len)
        && i + mesh::Packet::getPathByteLenFor(path_len) + 4 <= len) { // minimum 4 byte payload
      uint8_t *path = &cmd_frame[i];
      i += mesh::Packet::getPathByteLenFor(path_len);
      auto pkt = createRawData(&cmd_frame[i], len - i);
      if (pkt) {
        sendDirect(pkt, path, path_len);
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    } else {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // flood, not supported (yet)
    }
  } else if (cmd_frame[0] == CMD_SEND_LOGIN && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    char *password = (char *)&cmd_frame[1 + PUB_KEY_SIZE];
    cmd_frame[len] = 0; // ensure null terminator in password
    if (recipient) {
      uint32_t est_timeout;
      int result = sendLogin(*recipient, password, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        memcpy(&pending_login, recipient->id.pub_key, 4); // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &pending_login, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_ANON_REQ && len > 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    ContactInfo anon;
    if (recipient == NULL) { // FIRMWARE_VER_CODE 13+,  allow non-contact requests
      memset(&anon, 0, sizeof(anon));
      memcpy(anon.id.pub_key, pub_key, PUB_KEY_SIZE);
      anon.out_path_len = 0;   // default to zero-hop direct
      anon.type = ADV_TYPE_NONE;  // unknown
      anon.lastmod = getRTCClock()->getCurrentTime();

      if (addAnonContact(anon)) recipient = &anon;
    }
    uint8_t *data = &cmd_frame[1 + PUB_KEY_SIZE];
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendAnonReq(*recipient, data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL); // contacts full
    }
  } else if (cmd_frame[0] == CMD_SEND_STATUS_REQ && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_STATUS, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        // FUTURE:  pending_status = tag;  // match this in onContactResponse()
        memcpy(&pending_status, recipient->id.pub_key, 4); // legacy matching scheme
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_PATH_DISCOVERY_REQ && cmd_frame[1] == 0 && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[2];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      // 'Path Discovery' is just a special case of flood + Telemetry req
      uint8_t req_data[9];
      req_data[0] = REQ_TYPE_GET_TELEMETRY_DATA;
      req_data[1] = ~(TELEM_PERM_BASE);  // NEW: inverse permissions mask (ie. we only want BASE telemetry)
      memset(&req_data[2], 0, 3);  // reserved
      getRNG()->random(&req_data[5], 4);   // random blob to help make packet-hash unique
      auto save = recipient->out_path_len;    // temporarily force sendRequest() to flood
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      int result = sendRequest(*recipient, req_data, sizeof(req_data), tag, est_timeout);
      recipient->out_path_len = save;
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_discovery = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len >= 4 + PUB_KEY_SIZE) {  // can deprecate, in favour of CMD_SEND_BINARY_REQ
    uint8_t *pub_key = &cmd_frame[4];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_telemetry = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len == 4) {  // 'self' telemetry request
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], self_id.pub_key, 6);
    i += 6; // pub_key_prefix
    uint8_t tlen = telemetry.getSize();
    memcpy(&out_frame[i], telemetry.getBuffer(), tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_BINARY_REQ && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint8_t *req_data = &cmd_frame[1 + PUB_KEY_SIZE];
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, req_data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_HAS_CONNECTION && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    if (hasConnectionTo(pub_key)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_LOGOUT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    stopConnection(pub_key);
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_CHANNEL && len >= 2) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    if (getChannel(channel_idx, channel)) {
      int i = 0;
      out_frame[i++] = RESP_CODE_CHANNEL_INFO;
      out_frame[i++] = channel_idx;
      strcpy((char *)&out_frame[i], channel.name);
      i += 32;
      memcpy(&out_frame[i], channel.channel.secret, 16);
      i += 16; // NOTE: only 128-bit supported
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 32) {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // not supported (yet)
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 16) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    // Preserve existing scope_name if channel already exists
    ChannelDetails existing;
    if (getChannel(channel_idx, existing) && existing.name[0] != '\0') {
      memcpy(channel.scope_name, existing.scope_name, sizeof(channel.scope_name));
    }
    StrHelper::strncpy(channel.name, (char *)&cmd_frame[2], 32);
    memset(channel.channel.secret, 0, sizeof(channel.channel.secret));
    memcpy(channel.channel.secret, &cmd_frame[2 + 32], 16); // NOTE: only 128-bit supported
    if (setChannel(channel_idx, channel)) {
      saveChannels();
      // The app deletes a channel by blanking its slot; the others stay put
      if (channel.name[0] == '\0' && existing.name[0] != '\0') {
        channelRemoved(channel_idx, channel_idx + 1);
      }
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    }
  } else if (cmd_frame[0] == CMD_SIGN_START) {
    out_frame[0] = RESP_CODE_SIGN_START;
    out_frame[1] = 0; // reserved
    uint32_t len = MAX_SIGN_DATA_LEN;
    memcpy(&out_frame[2], &len, 4);
    _serial->writeFrame(out_frame, 6);

    if (sign_data) {
      free(sign_data);
    }
    sign_data = (uint8_t *)malloc(MAX_SIGN_DATA_LEN);
    sign_data_len = 0;
  } else if (cmd_frame[0] == CMD_SIGN_DATA && len > 1) {
    if (sign_data == NULL || sign_data_len + (len - 1) > MAX_SIGN_DATA_LEN) {
      writeErrFrame(sign_data == NULL ? ERR_CODE_BAD_STATE : ERR_CODE_TABLE_FULL); // error: too long
    } else {
      memcpy(&sign_data[sign_data_len], &cmd_frame[1], len - 1);
      sign_data_len += (len - 1);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SIGN_FINISH) {
    if (sign_data) {
      self_id.sign(&out_frame[1], sign_data, sign_data_len);

      free(sign_data); // don't need sign_data now
      sign_data = NULL;

      out_frame[0] = RESP_CODE_SIGNATURE;
      _serial->writeFrame(out_frame, 1 + SIGNATURE_SIZE);
    } else {
      writeErrFrame(ERR_CODE_BAD_STATE);
    }
  } else if (cmd_frame[0] == CMD_SEND_TRACE_PATH && len > 10 && len - 10 < MAX_PACKET_PAYLOAD-5) {
    uint8_t path_len = len - 10;
    uint8_t flags = cmd_frame[9];
    uint8_t path_sz = flags & 0x03;  // NEW v1.11+ 
    if ((path_len >> path_sz) > MAX_PATH_SIZE || (path_len % (1 << path_sz)) != 0) { // make sure is multiple of path_sz
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      uint32_t tag, auth;
      memcpy(&tag, &cmd_frame[1], 4);
      memcpy(&auth, &cmd_frame[5], 4);
      auto pkt = createTrace(tag, auth, flags);
      if (pkt) {
        Serial.printf("[BLE Trace] flags=%d, path_len=%d, path hex:", flags, path_len);
        for (int pi = 0; pi < path_len; pi++) Serial.printf(" %02X", cmd_frame[10 + pi]);
        Serial.println();
        sendDirect(pkt, &cmd_frame[10], path_len);

        uint32_t t = _radio->getEstAirtimeFor(pkt->payload_len + pkt->path_len + 2);
        uint32_t est_timeout = calcDirectTimeoutMillisFor(t, path_len >> path_sz);

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_SET_DEVICE_PIN && len >= 5) {

    // get pin from command frame
    uint32_t pin;
    memcpy(&pin, &cmd_frame[1], 4);

    // ensure pin is zero, or a valid 6 digit pin
    if (pin == 0 || (pin >= 100000 && pin <= 999999)) {
      _prefs.ble_pin = pin;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_CUSTOM_VARS) {
    out_frame[0] = RESP_CODE_CUSTOM_VARS;
    char *dp = (char *)&out_frame[1];
    for (int i = 0; i < sensors.getNumSettings() && dp - (char *)&out_frame[1] < 140; i++) {
      if (i > 0) {
        *dp++ = ',';
      }
      strcpy(dp, sensors.getSettingName(i));
      dp = strchr(dp, 0);
      *dp++ = ':';
      strcpy(dp, sensors.getSettingValue(i));
      dp = strchr(dp, 0);
    }
    _serial->writeFrame(out_frame, dp - (char *)out_frame);
  } else if (cmd_frame[0] == CMD_SET_CUSTOM_VAR && len >= 4) {
    cmd_frame[len] = 0;
    char *sp = (char *)&cmd_frame[1];
    char *np = strchr(sp, ':'); // look for separator char
    if (np) {
      *np++ = 0; // modify 'cmd_frame', replace ':' with null
      bool success = sensors.setSettingValue(sp, np);
      if (success) {
        #if ENV_INCLUDE_GPS == 1
        // Update node preferences for GPS settings
        if (strcmp(sp, "gps") == 0) {
          _prefs.gps_enabled = (np[0] == '1') ? 1 : 0;
          savePrefs();
        } else if (strcmp(sp, "gps_interval") == 0) {
          uint32_t interval_seconds = atoi(np);
          _prefs.gps_interval = constrain(interval_seconds, 0, 86400);
          savePrefs();
        }
        #endif
        // UTC offset for local clock display (works regardless of GPS)
        if (strcmp(sp, "utc_offset") == 0) {
          int offset = atoi(np);
          _prefs.utc_offset_hours = constrain(offset, -12, 14);
          savePrefs();
        }
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_ADVERT_PATH && len >= PUB_KEY_SIZE+2) {
    // FUTURE use:  uint8_t reserved = cmd_frame[1];
    uint8_t *pub_key = &cmd_frame[2];
    AdvertPath* found = NULL;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
      auto p = &advert_paths[i];
      if (memcmp(p->pubkey_prefix, pub_key, sizeof(p->pubkey_prefix)) == 0) {
        found = p;
        break;
      }
    }
    if (found) {
      int i = 0;
      out_frame[i++] = RESP_CODE_ADVERT_PATH;
      memcpy(&out_frame[i], &found->recv_timestamp, 4); i += 4;
      out_frame[i++] = found->path_len;
      i += mesh::Packet::writePath(&out_frame[i], found->path, found->path_len);
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_STATS && len >= 2) {
    uint8_t stats_type = cmd_frame[1];
    if (stats_type == STATS_TYPE_CORE) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_CORE;
      uint16_t battery_mv = board.getBattMilliVolts();
      uint32_t uptime_secs = _ms->getMillis() / 1000;
      uint8_t queue_len = (uint8_t)_mgr->getOutboundCount(0xFFFFFFFF);
      memcpy(&out_frame[i], &battery_mv, 2); i += 2;
      memcpy(&out_frame[i], &uptime_secs, 4); i += 4;
      memcpy(&out_frame[i], &_err_flags, 2); i += 2;
      out_frame[i++] = queue_len;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_RADIO) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_RADIO;
      int16_t noise_floor = (int16_t)_radio->getNoiseFloor();
      int8_t last_rssi = (int8_t)radio_driver.getLastRSSI();
      int8_t last_snr = (int8_t)(radio_driver.getLastSNR() * 4); // scaled by 4 for 0.25 dB precision
      uint32_t tx_air_secs = getTotalAirTime() / 1000;
      uint32_t rx_air_secs = getReceiveAirTime() / 1000;
      memcpy(&out_frame[i], &noise_floor, 2); i += 2;
      out_frame[i++] = last_rssi;
      out_frame[i++] = last_snr;
      memcpy(&out_frame[i], &tx_air_secs, 4); i += 4;
      memcpy(&out_frame[i], &rx_air_secs, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_PACKETS) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_PACKETS;
      uint32_t recv = radio_driver.getPacketsRecv();
      uint32_t sent = radio_driver.getPacketsSent();
      uint32_t n_sent_flood = getNumSentFlood();
      uint32_t n_sent_direct = getNumSentDirect();
      uint32_t n_recv_flood = getNumRecvFlood();
      uint32_t n_recv_direct = getNumRecvDirect();
      memcpy(&out_frame[i], &recv, 4); i += 4;
      memcpy(&out_frame[i], &sent, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_direct, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid stats sub-type
    }
  } else if (cmd_frame[0] == CMD_FACTORY_RESET && memcmp(&cmd_frame[1], "reset", 5) == 0) {
    if (_serial) {
      MESH_DEBUG_PRINTLN("Factory reset: disabling serial interface to prevent reconnects (BLE/WiFi)");
      _serial->disable(); // Phone app disconnects before we can send OK frame so it's safe here
    }
    bool success = _store->formatFileSystem();
    if (success) {
      writeOKFrame();
      delay(1000);
      board.reboot();  // doesn't return
    } else {
      writeErrFrame(ERR_CODE_FILE_IO_ERROR);
    }
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 0) {
    if (len >= 2 + 16) {
      memcpy(send_scope.key, &cmd_frame[2], sizeof(send_scope.key));  // set curr scope TransportKey
      Serial.printf("[CMD54] Per-channel scope key set (%d bytes)\n", len - 2);
    } else {
      memset(send_scope.key, 0, sizeof(send_scope.key));  // set scope to null
      Serial.println("[CMD54] Per-channel scope cleared");
    }
    send_unscoped = false;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 1) {  // ver 12+
    send_unscoped = true;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_DEFAULT_FLOOD_SCOPE && len >= 1) {
    // v1.15+ — set device-wide default flood scope (name[31] + key[16])
    if (len >= 1+31+16) {
      int n = strlen((char *) &cmd_frame[1]);
      if (n > 0 && n < 31) {
        strcpy(_prefs.default_scope_name, (char *) &cmd_frame[1]);
        memcpy(_prefs.default_scope_key, &cmd_frame[1+31], 16);
        savePrefs();
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      // Clear default scope (unscoped)
      memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));
      memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_GET_DEFAULT_FLOOD_SCOPE) {
    // v1.15+ — query current default flood scope
    out_frame[0] = RESP_CODE_DEFAULT_FLOOD_SCOPE;
    if (strlen(_prefs.default_scope_name) > 0) {
      memcpy(&out_frame[1], _prefs.default_scope_name, 31);
      memcpy(&out_frame[1+31], _prefs.default_scope_key, 16);
      _serial->writeFrame(out_frame, 1+31+16);
    } else {
      _serial->writeFrame(out_frame, 1);  // no name or key means null/unscoped
    }
  } else if (cmd_frame[0] == CMD_SEND_CONTROL_DATA && len >= 2 && (cmd_frame[1] & 0x80) != 0) {
    auto resp = createControlData(&cmd_frame[1], len - 1);
    if (resp) {
      sendZeroHop(resp);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_SET_AUTOADD_CONFIG) {
    _prefs.autoadd_config = cmd_frame[1];
    if (len >= 3) {
      _prefs.autoadd_max_hops = min(cmd_frame[2], (uint8_t)64);
    }
    savePrefs();
    writeOKFrame();  
  } else if (cmd_frame[0] == CMD_GET_AUTOADD_CONFIG) {
    int i = 0;
    out_frame[i++] = RESP_CODE_AUTOADD_CONFIG;
    out_frame[i++] = _prefs.autoadd_config;
    out_frame[i++] = _prefs.autoadd_max_hops;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_GET_ALLOWED_REPEAT_FREQ) {
    int i = 0;
    out_frame[i++] = RESP_ALLOWED_REPEAT_FREQ;
    for (int k = 0; k < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]) && i + 8 < sizeof(out_frame); k++) {
      auto r = &repeat_freq_ranges[k];
      memcpy(&out_frame[i], &r->lower_freq, 4); i += 4;
      memcpy(&out_frame[i], &r->upper_freq, 4); i += 4;
    }
    _serial->writeFrame(out_frame, i);
#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
  } else if (cmd_frame[0] == CMD_RUN_CLI_COMMAND && len >= 3) {
    // App command line (upstream MeshCore, v14+), in every Bluetooth and WiFi
    // companion build. handleAppCliCommand() answers the node, radio and
    // tuning commands; the combined Bluetooth + WiFi builds also answer
    // upstream's wifi.* commands. Anything else gets "Unknown command", as
    // upstream replies to a command it does not have.
    char *text = (char *)&cmd_frame[1];
    text[len - 1] = 0;  // ensure null
    while (*text == ' ') text++;  // skip leading spaces
    char reply_buf[166];
    char *reply = reply_buf;
    reply_buf[0] = 0;
    if (strlen(text) > 4 && text[2] == '|') {  // optional prefix: reflect it back
      memcpy(reply, text, 3);
      reply += 3;
      *reply = 0;
      text += 3;
    }
    bool handled = handleAppCliCommand(text, reply);
#if defined(BLE_PIN_CODE) && defined(MECK_WIFI_COMPANION)
    if (!handled) handled = meckCompanionCommand(text, reply);   // wifi.* commands
#endif
    if (!handled) {
      strcat(reply_buf, "Unknown command");
    }
    out_frame[0] = RESP_CODE_CLI_REPLY;
    int rlen = strlen(reply_buf);
    memcpy(&out_frame[1], reply_buf, rlen);
    _serial->writeFrame(out_frame, 1 + rlen);
#endif
  } else {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    MESH_DEBUG_PRINTLN("ERROR: unknown command: %02X", cmd_frame[0]);
  }
}

#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
// App command line (message 66): the node, radio and tuning commands of
// upstream MeshCore's companion CLI (v1.18/v1.19), answered from Meck's own
// settings. Command names and reply wording follow upstream; value limits
// follow Meck's serial CLI and Settings screen. Radio changes are applied
// straight away, as Meck's serial CLI and the app's radio settings do.
// Returns false for a command it does not have.
bool MyMesh::handleAppCliCommand(const char* command, char* reply) {
  if (strcmp(command, "reboot") == 0) {
    if (dirty_contacts_expiry) { // is there are pending dirty contacts write needed?
      saveContacts();
    }
    board.reboot();  // doesn't return
    return true;
  }

  if (memcmp(command, "set name ", 9) == 0) {
    const char* val = &command[9];
    // same rules as the serial CLI's "set name"
    bool valid = true;
    const char* p = val;
    while (*p) {
      if (*p == '[' || *p == ']' || *p == '/' || *p == '\\' ||
          *p == ':' || *p == ',' || *p == '?' || *p == '*') {
        valid = false;
        break;
      }
      p++;
    }
    if (valid && strlen(val) > 0) {
      strncpy(_prefs.node_name, val, sizeof(_prefs.node_name) - 1);
      _prefs.node_name[sizeof(_prefs.node_name) - 1] = '\0';
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, bad chars");
    }
    return true;
  }
  if (strcmp(command, "get name") == 0) {
    sprintf(reply, "> %s", _prefs.node_name);
    return true;
  }

  if (memcmp(command, "set pin ", 8) == 0) {
    _prefs.ble_pin = atoi(&command[8]);
    savePrefs();
    sprintf(reply, "> pin is now %06d", _prefs.ble_pin);
    return true;
  }

  if (strcmp(command, "board") == 0) {
    strcpy(reply, board.getManufacturerName());
    return true;
  }
  if (strcmp(command, "ver") == 0) {
    sprintf(reply, "%s (Build: %s)", FIRMWARE_VERSION, FIRMWARE_BUILD_DATE);
    return true;
  }

  // ---- radio ----
  if (strcmp(command, "get radio") == 0) {
    char freq[16], bw[16];
    strcpy(freq, StrHelper::ftoa(_prefs.freq));
    strcpy(bw, StrHelper::ftoa3(_prefs.bw));
    sprintf(reply, "> %s,%s,%d,%d", freq, bw, (int)_prefs.sf, (int)_prefs.cr);
    return true;
  }
  if (memcmp(command, "set radio ", 10) == 0) {
    char tmp[64];
    strncpy(tmp, &command[10], sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    const char* parts[4];
    int num = mesh::Utils::parseTextParts(tmp, parts, 4);
    float freq = num > 0 ? strtof(parts[0], nullptr) : 0.0f;
    float bw   = num > 1 ? strtof(parts[1], nullptr) : 0.0f;
    int sf     = num > 2 ? atoi(parts[2]) : 0;
    int cr     = num > 3 ? atoi(parts[3]) : 0;
    if (freq >= 400.0f && freq <= 928.0f && !isFreqChangeAllowed(freq)) {
      strcpy(reply, "Error: repeat mode is on, so freq must be 433.000, 869.495 or 918.000");
    } else if (freq >= 400.0f && freq <= 928.0f && bw >= 7.8f && bw <= 500.0f
        && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8) {
      _prefs.freq = freq;
      _prefs.bw = bw;
      _prefs.sf = (uint8_t)sf;
      _prefs.cr = (uint8_t)cr;
      savePrefs();
      radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      radio_set_tx_power(_prefs.tx_power_dbm);
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, invalid radio params");
    }
    return true;
  }
  if (strcmp(command, "get freq") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs.freq));
    return true;
  }

  if (strcmp(command, "get af") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs.airtime_factor));
    return true;
  }
  if (memcmp(command, "set af ", 7) == 0) {
    char* end;
    float af = strtof(&command[7], &end);
    if (end == &command[7] || !(af >= 0.0f && af <= 9.0f)) {
      strcpy(reply, "ERROR: af must be 0-9");
    } else {
      _prefs.airtime_factor = af;
      savePrefs();
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get dutycycle") == 0) {
    float dc = 100.0f / (_prefs.airtime_factor + 1.0f);
    int dc_int = (int)dc;
    int dc_frac = (int)((dc - dc_int) * 10.0f + 0.5f);
    sprintf(reply, "> %d.%d%%", dc_int, dc_frac);
    return true;
  }
  if (memcmp(command, "set dutycycle ", 14) == 0) {
    char* end;
    float dc = strtof(&command[14], &end);
    if (end == &command[14] || !(dc >= 10.0f && dc <= 100.0f)) {   // 10% = af 9, the most Meck's "af" allows
      strcpy(reply, "ERROR: dutycycle must be 10-100");
    } else {
      _prefs.airtime_factor = (100.0f / dc) - 1.0f;
      savePrefs();
      float actual = 100.0f / (_prefs.airtime_factor + 1.0f);
      int a_int = (int)actual;
      int a_frac = (int)((actual - a_int) * 10.0f + 0.5f);
      sprintf(reply, "OK - %d.%d%%", a_int, a_frac);
    }
    return true;
  }

  if (strcmp(command, "get int.thresh") == 0) {
    sprintf(reply, "> %d", (int)_prefs.interference_threshold);
    return true;
  }
  if (memcmp(command, "set int.thresh ", 15) == 0) {
    int val = atoi(&command[15]);
    if (val == 0 || (val >= 14 && val <= 255)) {   // as the serial CLI: 0 = off, or 14 and above
      _prefs.interference_threshold = (uint8_t)val;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: use 0 (disabled) or 14+");
    }
    return true;
  }

  if (strcmp(command, "get radio.rxgain") == 0) {
    sprintf(reply, "> %s", _prefs.rx_boosted_gain != 0 ? "on" : "off");
    return true;
  }
  if (memcmp(command, "set radio.rxgain ", 17) == 0) {
    _prefs.rx_boosted_gain = (memcmp(&command[17], "on", 2) == 0) ? 1 : 0;
    savePrefs();   // the main loop applies it within 500 ms, as for the Settings row
    strcpy(reply, "OK");
    return true;
  }

  if (memcmp(command, "get tx", 6) == 0 && (command[6] == 0 || command[6] == ' ')) {
    sprintf(reply, "> %d", (int)_prefs.tx_power_dbm);
    return true;
  }
  if (memcmp(command, "set tx ", 7) == 0) {
    int tx = atoi(&command[7]);
    if (tx >= 1 && tx <= MAX_LORA_TX_POWER) {   // as the serial CLI
      _prefs.tx_power_dbm = (uint8_t)tx;
      savePrefs();
      radio_set_tx_power(_prefs.tx_power_dbm);
      strcpy(reply, "OK");
    } else {
      sprintf(reply, "Error: tx out of range (1-%d)", (int)MAX_LORA_TX_POWER);
    }
    return true;
  }

  if (strcmp(command, "get rxdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(_prefs.rx_delay_base));
    return true;
  }
  if (memcmp(command, "set rxdelay ", 12) == 0) {
    float db = atof(&command[12]);
    if (db >= 0 && db <= 20.0f) {
      _prefs.rx_delay_base = db;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0-20");
    }
    return true;
  }

  if (strcmp(command, "get agc.reset.interval") == 0) {
    sprintf(reply, "> %d", ((int)_prefs.agc_reset_interval) * 4);
    return true;
  }
  if (memcmp(command, "set agc.reset.interval ", 23) == 0) {
    int secs = atoi(&command[23]);
    secs = constrain(secs, 0, 255 * 4);
    _prefs.agc_reset_interval = (uint8_t)(secs / 4);   // stored in units of 4 s, as the Settings row stores it
    savePrefs();
    sprintf(reply, "OK - interval rounded to %d", ((int)_prefs.agc_reset_interval) * 4);
    return true;
  }

  if (strcmp(command, "get path.hash.mode") == 0) {
    sprintf(reply, "> %d", (int)_prefs.path_hash_mode);
    return true;
  }
  if (memcmp(command, "set path.hash.mode ", 19) == 0) {
    int mode = atoi(&command[19]);
    if (mode >= 0 && mode <= 2) {
      _prefs.path_hash_mode = (uint8_t)mode;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0,1, or 2");
    }
    return true;
  }

  if (strcmp(command, "get multi.acks") == 0) {
    sprintf(reply, "> %d", (int)_prefs.multi_acks);
    return true;
  }
  if (memcmp(command, "set multi.acks ", 15) == 0) {
    int val = atoi(&command[15]);
    if (val == 0 || val == 1) {   // as the serial CLI
      _prefs.multi_acks = (uint8_t)val;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: use 0 or 1");
    }
    return true;
  }

  return false;  // not handled
}
#endif

void MyMesh::enterCLIRescue() {
  _cli_rescue = true;
  cli_command[0] = 0;
  Serial.println("========= CLI Rescue =========");
}

void MyMesh::checkCLIRescueCmd() {
  int len = strlen(cli_command);
  bool line_complete = false;
  while (Serial.available() && len < sizeof(cli_command)-1) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (len > 0) {
        line_complete = true;
        Serial.println();  // echo newline
      }
      break;  // stop reading — remaining LF (from CR+LF) is consumed next loop
    }
    cli_command[len++] = c;
    cli_command[len] = 0;
    Serial.print(c);  // echo
  }
  if (len == sizeof(cli_command)-1) {  // buffer full — force processing
    line_complete = true;
  }

  if (line_complete && len > 0) {
    cli_command[len] = 0;  // ensure null terminated

    // =====================================================================
    // GET commands — read settings
    // =====================================================================
    if (memcmp(cli_command, "get ", 4) == 0) {
      const char* key = &cli_command[4];

      if (strcmp(key, "name") == 0) {
        Serial.printf("  > %s\n", _prefs.node_name);
      } else if (strcmp(key, "freq") == 0) {
        Serial.printf("  > %.3f\n", _prefs.freq);
      } else if (strcmp(key, "bw") == 0) {
        Serial.printf("  > %.1f\n", _prefs.bw);
      } else if (strcmp(key, "sf") == 0) {
        Serial.printf("  > %d\n", _prefs.sf);
      } else if (strcmp(key, "cr") == 0) {
        Serial.printf("  > %d\n", _prefs.cr);
      } else if (strcmp(key, "tx") == 0) {
        Serial.printf("  > %d\n", _prefs.tx_power_dbm);
      } else if (strcmp(key, "utc") == 0) {
        Serial.printf("  > %d\n", _prefs.utc_offset_hours);
      } else if (strcmp(key, "notify") == 0) {
        Serial.printf("  > %s\n", _prefs.kb_flash_notify ? "on" : "off");
      } else if (strcmp(key, "path.hash.mode") == 0) {
        Serial.printf("  > %d (%d-byte path hashes)\n", _prefs.path_hash_mode, _prefs.path_hash_mode + 1);
      } else if (strcmp(key, "gps") == 0) {
        Serial.printf("  > %s (interval: %ds)\n",
            _prefs.gps_enabled ? "on" : "off", _prefs.gps_interval);
      } else if (strcmp(key, "pin") == 0) {
        Serial.printf("  > %06d\n", _prefs.ble_pin);

      // --- Mesh tuning parameters ---
      } else if (strcmp(key, "rxdelay") == 0) {
        Serial.printf("  > %.1f\n", _prefs.rx_delay_base);
      } else if (strcmp(key, "af") == 0) {
        Serial.printf("  > %.1f\n", _prefs.airtime_factor);
      } else if (strcmp(key, "multi.acks") == 0) {
        Serial.printf("  > %d\n", _prefs.multi_acks);
      } else if (strcmp(key, "int.thresh") == 0) {
        Serial.printf("  > %d\n", _prefs.interference_threshold);
      } else if (strcmp(key, "tx.fail.threshold") == 0) {
        Serial.printf("  > %d\n", _prefs.tx_fail_reset_threshold);
      } else if (strcmp(key, "rx.fail.threshold") == 0) {
        Serial.printf("  > %d\n", _prefs.rx_fail_reboot_threshold);
      } else if (strcmp(key, "gps.baud") == 0) {
        uint32_t effective = _prefs.gps_baudrate ? _prefs.gps_baudrate : GPS_BAUDRATE;
        Serial.printf("  > %lu (effective: %lu)\n",
            (unsigned long)_prefs.gps_baudrate, (unsigned long)effective);

      } else if (strcmp(key, "region") == 0) {
        if (_prefs.default_scope_name[0]) {
          Serial.printf("  > %s\n", _prefs.default_scope_name);
        } else {
          Serial.println("  > (none — unscoped)");
        }
      } else if (memcmp(key, "channel.scope ", 14) == 0) {
        int idx = atoi(&key[14]);
        if (idx >= 0 && idx < MAX_GROUP_CHANNELS) {
          ChannelDetails ch;
          if (getChannel(idx, ch) && ch.name[0] != '\0') {
            Serial.printf("  > %s scope: %s\n", ch.name,
                ch.scope_name[0] ? ch.scope_name : "(device default)");
          } else {
            Serial.printf("  Error: channel %d is empty\n", idx);
          }
        } else {
          Serial.println("  Error: invalid channel index");
        }

      } else if (strcmp(key, "radio") == 0) {
        Serial.printf("  > freq=%.3f bw=%.1f sf=%d cr=%d tx=%d\n",
            _prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr, _prefs.tx_power_dbm);
      } else if (strcmp(key, "pubkey") == 0) {
        char hex[PUB_KEY_SIZE * 2 + 1];
        mesh::Utils::toHex(hex, self_id.pub_key, PUB_KEY_SIZE);
        Serial.printf("  > %s\n", hex);
      } else if (strcmp(key, "firmware") == 0) {
        Serial.printf("  > %s\n", FIRMWARE_VERSION);
      } else if (strcmp(key, "channels") == 0) {
        bool found = false;
        for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
          ChannelDetails ch;
          if (getChannel(i, ch) && ch.name[0] != '\0') {
            if (ch.scope_name[0]) {
              Serial.printf("  [%d] %s [%s]\n", i, ch.name, ch.scope_name);
            } else {
              Serial.printf("  [%d] %s [*]\n", i, ch.name);
            }
            found = true;
          } else {
            break;
          }
        }
        if (!found) Serial.println("  (no channels)");
      } else if (strcmp(key, "presets") == 0) {
        Serial.println("  Available radio presets:");
        for (int i = 0; i < (int)NUM_RADIO_PRESETS; i++) {
          Serial.printf("    %2d  %-30s  %.3f MHz  BW%.1f  SF%d  CR%d  TX%d\n",
              i, RADIO_PRESETS[i].name, RADIO_PRESETS[i].freq,
              RADIO_PRESETS[i].bw, RADIO_PRESETS[i].sf,
              RADIO_PRESETS[i].cr, RADIO_PRESETS[i].tx_power);
        }
#ifdef HAS_4G_MODEM
      } else if (strcmp(key, "modem") == 0) {
        Serial.printf("  > %s\n", ModemManager::loadEnabledConfig() ? "on" : "off");
      } else if (strcmp(key, "apn") == 0) {
        Serial.printf("  > %s\n", modemManager.getAPN());
      } else if (strcmp(key, "imei") == 0) {
        Serial.printf("  > %s\n", modemManager.getIMEI());
#endif
      } else if (strcmp(key, "all") == 0) {
        Serial.println("  === Meck Device Settings ===");
        Serial.printf("  name:       %s\n", _prefs.node_name);
        Serial.printf("  freq:       %.3f\n", _prefs.freq);
        Serial.printf("  bw:         %.1f\n", _prefs.bw);
        Serial.printf("  sf:         %d\n", _prefs.sf);
        Serial.printf("  cr:         %d\n", _prefs.cr);
        Serial.printf("  tx:         %d\n", _prefs.tx_power_dbm);
        Serial.printf("  utc:        %d\n", _prefs.utc_offset_hours);
        Serial.printf("  notify:     %s\n", _prefs.kb_flash_notify ? "on" : "off");
        Serial.printf("  path.hash:  %d (%d-byte)\n", _prefs.path_hash_mode, _prefs.path_hash_mode + 1);
        Serial.printf("  gps:        %s (interval: %ds)\n",
            _prefs.gps_enabled ? "on" : "off", _prefs.gps_interval);
        Serial.printf("  pin:        %06d\n", _prefs.ble_pin);
        Serial.printf("  rxdelay:    %.1f\n", _prefs.rx_delay_base);
        Serial.printf("  af:         %.1f\n", _prefs.airtime_factor);
        Serial.printf("  multi.acks: %d\n", _prefs.multi_acks);
        Serial.printf("  int.thresh: %d\n", _prefs.interference_threshold);
        Serial.printf("  tx.fail:    %d\n", _prefs.tx_fail_reset_threshold);
        Serial.printf("  rx.fail:    %d\n", _prefs.rx_fail_reboot_threshold);
        {
          uint32_t eff_baud = _prefs.gps_baudrate ? _prefs.gps_baudrate : GPS_BAUDRATE;
          Serial.printf("  gps.baud:   %lu\n", (unsigned long)eff_baud);
        }
        Serial.printf("  region:     %s\n",
            _prefs.default_scope_name[0] ? _prefs.default_scope_name : "(none — unscoped)");
#ifdef HAS_4G_MODEM
        Serial.printf("  modem:      %s\n", ModemManager::loadEnabledConfig() ? "on" : "off");
        Serial.printf("  apn:        %s\n", modemManager.getAPN());
        Serial.printf("  imei:       %s\n", modemManager.getIMEI());
#endif
        // Contact auto-add
        {
          const char* mode = (_prefs.manual_add_contacts & 1) == 0 ? "auto" :
              (_prefs.autoadd_config & AUTO_ADD_ALL_TYPES) == 0 ? "manual" : "custom";
          Serial.printf("  contacts:   %s", mode);
          if ((_prefs.manual_add_contacts & 1) != 0 && (_prefs.autoadd_config & AUTO_ADD_ALL_TYPES) != 0) {
            Serial.printf(" [%s%s%s%s]",
              (_prefs.autoadd_config & AUTO_ADD_CHAT) ? "C" : "",
              (_prefs.autoadd_config & AUTO_ADD_REPEATER) ? "R" : "",
              (_prefs.autoadd_config & AUTO_ADD_ROOM_SERVER) ? "S" : "",
              (_prefs.autoadd_config & AUTO_ADD_SENSOR) ? "N" : "");
          }
          Serial.printf(" maxhops:%d\n", _prefs.autoadd_max_hops);
        }
        // Detect current preset
        bool presetFound = false;
        int picked = pickedPresetIndex(_prefs);   // shown first if the settings still match it
        for (int n = (picked >= 0 ? -1 : 0); n < (int)NUM_RADIO_PRESETS; n++) {
          int i = (n < 0) ? picked : n;
          if (_prefs.freq == RADIO_PRESETS[i].freq && _prefs.bw == RADIO_PRESETS[i].bw &&
              _prefs.sf == RADIO_PRESETS[i].sf && _prefs.cr == RADIO_PRESETS[i].cr) {
            Serial.printf("  preset:     %s\n", RADIO_PRESETS[i].name);
            presetFound = true;
            break;
          }
        }
        if (!presetFound) Serial.println("  preset:     (custom)");
        Serial.printf("  firmware:   %s\n", FIRMWARE_VERSION);
        char hex[PUB_KEY_SIZE * 2 + 1];
        mesh::Utils::toHex(hex, self_id.pub_key, PUB_KEY_SIZE);
        Serial.printf("  pubkey:     %s\n", hex);
        {
          uint32_t clk = getRTCClock()->getCurrentTime();
          if (clk > 1704067200UL) {
            Serial.printf("  clock:      %lu (valid)\n", (unsigned long)clk);
          } else {
            Serial.printf("  clock:      not set\n");
          }
        }
        // List channels
        Serial.println("  channels:");
        bool chFound = false;
        for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
          ChannelDetails ch;
          if (getChannel(i, ch) && ch.name[0] != '\0') {
            if (ch.scope_name[0]) {
              Serial.printf("    [%d] %s [%s]\n", i, ch.name, ch.scope_name);
            } else {
              Serial.printf("    [%d] %s [*]\n", i, ch.name);
            }
            chFound = true;
          } else {
            break;
          }
        }
        if (!chFound) Serial.println("    (none)");

      // --- Contact auto-add settings ---
      } else if (strcmp(key, "contact.mode") == 0) {
        if ((_prefs.manual_add_contacts & 1) == 0) {
          Serial.println("  > auto");
        } else if ((_prefs.autoadd_config & AUTO_ADD_ALL_TYPES) == 0) {
          Serial.println("  > manual");
        } else {
          Serial.println("  > custom");
        }
      } else if (strcmp(key, "contact.autoadd") == 0) {
        Serial.printf("  > chat:%s rptr:%s room:%s sensor:%s overwrite:%s\n",
          (_prefs.autoadd_config & AUTO_ADD_CHAT) ? "on" : "off",
          (_prefs.autoadd_config & AUTO_ADD_REPEATER) ? "on" : "off",
          (_prefs.autoadd_config & AUTO_ADD_ROOM_SERVER) ? "on" : "off",
          (_prefs.autoadd_config & AUTO_ADD_SENSOR) ? "on" : "off",
          (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) ? "on" : "off");
      } else if (strcmp(key, "contact.maxhops") == 0) {
        if (_prefs.autoadd_max_hops == 0) {
          Serial.println("  > 0 (no limit)");
        } else {
          Serial.printf("  > %d\n", _prefs.autoadd_max_hops);
        }

      } else {
        Serial.printf("  Error: unknown key '%s' (try 'help')\n", key);
      }

    // =====================================================================
    // SET commands — write settings
    // =====================================================================
    } else if (memcmp(cli_command, "set ", 4) == 0) {
      const char* config = &cli_command[4];

      if (memcmp(config, "name ", 5) == 0) {
        const char* val = &config[5];
        // Validate name (same rules as CommonCLI)
        bool valid = true;
        const char* p = val;
        while (*p) {
          if (*p == '[' || *p == ']' || *p == '/' || *p == '\\' ||
              *p == ':' || *p == ',' || *p == '?' || *p == '*') {
            valid = false;
            break;
          }
          p++;
        }
        if (valid && strlen(val) > 0) {
          strncpy(_prefs.node_name, val, sizeof(_prefs.node_name) - 1);
          _prefs.node_name[sizeof(_prefs.node_name) - 1] = '\0';
          savePrefs();
          Serial.printf("  > name = %s\n", _prefs.node_name);
        } else {
          Serial.println("  Error: invalid name (no []/:,?* chars)");
        }

      } else if (memcmp(config, "freq ", 5) == 0) {
        float f = atof(&config[5]);
        if (f >= 400.0f && f <= 928.0f && !isFreqChangeAllowed(f)) {
          printRepeatFreqRefusal();
        } else if (f >= 400.0f && f <= 928.0f) {
          _prefs.freq = f;
          savePrefs();
          radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
          Serial.printf("  > freq = %.3f (applied)\n", _prefs.freq);
        } else {
          Serial.println("  Error: freq out of range (400-928)");
        }

      } else if (memcmp(config, "bw ", 3) == 0) {
        float bw = atof(&config[3]);
        if (bw >= 7.8f && bw <= 500.0f) {
          _prefs.bw = bw;
          savePrefs();
          radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
          Serial.printf("  > bw = %.1f (applied)\n", _prefs.bw);
        } else {
          Serial.println("  Error: bw out of range (7.8-500)");
        }

      } else if (memcmp(config, "sf ", 3) == 0) {
        int sf = atoi(&config[3]);
        if (sf >= 5 && sf <= 12) {
          _prefs.sf = (uint8_t)sf;
          savePrefs();
          radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
          Serial.printf("  > sf = %d (applied)\n", _prefs.sf);
        } else {
          Serial.println("  Error: sf out of range (5-12)");
        }

      } else if (memcmp(config, "cr ", 3) == 0) {
        int cr = atoi(&config[3]);
        if (cr >= 5 && cr <= 8) {
          _prefs.cr = (uint8_t)cr;
          savePrefs();
          radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
          Serial.printf("  > cr = %d (applied)\n", _prefs.cr);
        } else {
          Serial.println("  Error: cr out of range (5-8)");
        }

      } else if (memcmp(config, "tx ", 3) == 0) {
        int tx = atoi(&config[3]);
        if (tx >= 1 && tx <= MAX_LORA_TX_POWER) {
          _prefs.tx_power_dbm = (uint8_t)tx;
          savePrefs();
          radio_set_tx_power(_prefs.tx_power_dbm);
          Serial.printf("  > tx = %d (applied)\n", _prefs.tx_power_dbm);
        } else {
          Serial.printf("  Error: tx out of range (1-%d)\n", MAX_LORA_TX_POWER);
        }

      } else if (memcmp(config, "utc ", 4) == 0) {
        int utc = atoi(&config[4]);
        if (utc >= -12 && utc <= 14) {
          _prefs.utc_offset_hours = (int8_t)utc;
          savePrefs();
          Serial.printf("  > utc = %d\n", _prefs.utc_offset_hours);
        } else {
          Serial.println("  Error: utc out of range (-12 to 14)");
        }

      } else if (memcmp(config, "notify ", 7) == 0) {
        if (strcmp(&config[7], "on") == 0) {
          _prefs.kb_flash_notify = 1;
        } else if (strcmp(&config[7], "off") == 0) {
          _prefs.kb_flash_notify = 0;
        } else {
          Serial.println("  Error: use 'on' or 'off'");
          cli_command[0] = 0;
          return;
        }
        savePrefs();
        Serial.printf("  > notify = %s\n", _prefs.kb_flash_notify ? "on" : "off");

      } else if (memcmp(config, "path.hash.mode ", 15) == 0) {
        int mode = atoi(&config[15]);
        if (mode >= 0 && mode <= 2) {
          _prefs.path_hash_mode = (uint8_t)mode;
          savePrefs();
          Serial.printf("  > path.hash.mode = %d (%d-byte path hashes)\n", mode, mode + 1);
        } else {
          Serial.println("  Error: mode must be 0, 1, or 2 (1-byte, 2-byte, 3-byte)");
        }

      } else if (memcmp(config, "pin ", 4) == 0) {
        _prefs.ble_pin = atoi(&config[4]);
        savePrefs();
        Serial.printf("  > pin is now %06d\n", _prefs.ble_pin);

      } else if (memcmp(config, "radio ", 6) == 0) {
        // Composite: "set radio <freq> <bw> <sf> <cr>"
        char tmp[64];
        strncpy(tmp, &config[6], sizeof(tmp) - 1);
        tmp[sizeof(tmp) - 1] = '\0';
        const char* parts[4];
        int num = mesh::Utils::parseTextParts(tmp, parts, 4);
        if (num == 4) {
          float freq = strtof(parts[0], nullptr);
          float bw   = strtof(parts[1], nullptr);
          int sf     = atoi(parts[2]);
          int cr     = atoi(parts[3]);
          if (freq >= 400.0f && freq <= 928.0f && !isFreqChangeAllowed(freq)) {
            printRepeatFreqRefusal();
          } else if (freq >= 400.0f && freq <= 928.0f && bw >= 7.8f && bw <= 500.0f
              && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8) {
            _prefs.freq = freq;
            _prefs.bw = bw;
            _prefs.sf = (uint8_t)sf;
            _prefs.cr = (uint8_t)cr;
            savePrefs();
            radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
            radio_set_tx_power(_prefs.tx_power_dbm);
            Serial.printf("  > radio = %.3f/%.1f/SF%d/CR%d TX:%d (applied)\n",
                _prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr, _prefs.tx_power_dbm);
          } else {
            Serial.println("  Error: invalid radio params");
          }
        } else {
          Serial.println("  Usage: set radio <freq>,<bw>,<sf>,<cr> (e.g. 910.525,62.5,7,5)");
        }

      } else if (memcmp(config, "preset ", 7) == 0) {
        const char* name = &config[7];
        // Try exact match first (case-insensitive)
        bool found = false;
        for (int i = 0; i < (int)NUM_RADIO_PRESETS; i++) {
          if (strcasecmp(RADIO_PRESETS[i].name, name) == 0) {
            if (!isFreqChangeAllowed(RADIO_PRESETS[i].freq)) {
              printRepeatFreqRefusal();
              found = true;   // matched, but not applied
              break;
            }
            setPrefsFromPreset(_prefs, RADIO_PRESETS[i]);
            savePrefs();
            radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
            radio_set_tx_power(_prefs.tx_power_dbm);
            Serial.printf("  > Applied preset '%s' (%.3f/%.1f/SF%d/CR%d TX:%d)\n",
                RADIO_PRESETS[i].name, _prefs.freq, _prefs.bw,
                _prefs.sf, _prefs.cr, _prefs.tx_power_dbm);
            if (RADIO_PRESETS[i].path_hash_size > 0) {
              Serial.printf("  > path.hash.mode = %d (%d-byte path hashes)\n",
                  _prefs.path_hash_mode, _prefs.path_hash_mode + 1);
            }
            found = true;
            break;
          }
        }
        // Try by index number if name didn't match
        if (!found) {
          char* endp;
          long idx = strtol(name, &endp, 10);
          if (endp != name && *endp == '\0' && idx >= 0 && idx < (int)NUM_RADIO_PRESETS
              && !isFreqChangeAllowed(RADIO_PRESETS[idx].freq)) {
            printRepeatFreqRefusal();
            found = true;   // matched, but not applied
          } else if (endp != name && *endp == '\0' && idx >= 0 && idx < (int)NUM_RADIO_PRESETS) {
            setPrefsFromPreset(_prefs, RADIO_PRESETS[idx]);
            savePrefs();
            radio_set_params(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
            radio_set_tx_power(_prefs.tx_power_dbm);
            Serial.printf("  > Applied preset '%s' (%.3f/%.1f/SF%d/CR%d TX:%d)\n",
                RADIO_PRESETS[idx].name, _prefs.freq, _prefs.bw,
                _prefs.sf, _prefs.cr, _prefs.tx_power_dbm);
            if (RADIO_PRESETS[idx].path_hash_size > 0) {
              Serial.printf("  > path.hash.mode = %d (%d-byte path hashes)\n",
                  _prefs.path_hash_mode, _prefs.path_hash_mode + 1);
            }
            found = true;
          }
        }
        if (!found) {
          Serial.printf("  Error: unknown preset '%s' (try 'get presets')\n", name);
        }

      } else if (memcmp(config, "channel.add ", 12) == 0) {
        const char* name = &config[12];
        if (strlen(name) == 0) {
          Serial.println("  Error: channel name required");
          cli_command[0] = 0;
          return;
        }
        // Build channel name with # prefix if not present
        char chanName[32];
        if (name[0] == '#') {
          strncpy(chanName, name, sizeof(chanName));
        } else {
          chanName[0] = '#';
          strncpy(&chanName[1], name, sizeof(chanName) - 1);
        }
        chanName[31] = '\0';

        // Generate 128-bit PSK from SHA-256 of channel name
        ChannelDetails newCh;
        memset(&newCh, 0, sizeof(newCh));
        strncpy(newCh.name, chanName, sizeof(newCh.name));
        newCh.name[31] = '\0';

        uint8_t hash[32];
        mesh::Utils::sha256(hash, 32, (const uint8_t*)chanName, strlen(chanName));
        memcpy(newCh.channel.secret, hash, 16);

        // Find next empty slot
        bool added = false;
        for (uint8_t i = 0; i < MAX_GROUP_CHANNELS; i++) {
          ChannelDetails existing;
          if (!getChannel(i, existing) || existing.name[0] == '\0') {
            if (setChannel(i, newCh)) {
              saveChannels();
              Serial.printf("  > Added channel '%s' at slot %d\n", chanName, i);
              added = true;
            }
            break;
          }
        }
        if (!added) Serial.println("  Error: no empty channel slots");

      } else if (memcmp(config, "channel.del ", 12) == 0) {
        int idx = atoi(&config[12]);
        if (idx <= 0) {
          Serial.println("  Error: cannot delete channel 0 (public)");
        } else if (idx >= MAX_GROUP_CHANNELS) {
          Serial.printf("  Error: index out of range (1-%d)\n", MAX_GROUP_CHANNELS - 1);
        } else {
          // Verify channel exists
          ChannelDetails ch;
          if (!getChannel(idx, ch) || ch.name[0] == '\0') {
            Serial.printf("  Error: no channel at index %d\n", idx);
          } else {
            int total = deleteChannel(idx);
            Serial.printf("  > Deleted channel %d ('%s'), compacted %d channels\n",
                idx, ch.name, total);
          }
        }

#ifdef HAS_4G_MODEM
      } else if (memcmp(config, "apn ", 4) == 0) {
        const char* apn = &config[4];
        if (strlen(apn) > 0) {
          modemManager.setAPN(apn);
          Serial.printf("  > apn = %s\n", apn);
        } else {
          ModemManager::saveAPNConfig("");
          Serial.println("  > apn cleared (will auto-detect on next boot)");
        }

      } else if (strcmp(config, "modem on") == 0) {
        ModemManager::saveEnabledConfig(true);
        modemManager.begin();
        Serial.println("  > modem enabled");

      } else if (strcmp(config, "modem off") == 0) {
        ModemManager::saveEnabledConfig(false);
        modemManager.shutdown();
        Serial.println("  > modem disabled");
#endif

      // --- Mesh tuning parameters ---
      } else if (memcmp(config, "rxdelay ", 8) == 0) {
        float val = atof(&config[8]);
        if (val >= 0.0f && val <= 20.0f) {
          _prefs.rx_delay_base = val;
          savePrefs();
          Serial.printf("  > rxdelay = %.1f\n", _prefs.rx_delay_base);
        } else {
          Serial.println("  Error: rxdelay out of range (0-20)");
        }

      } else if (memcmp(config, "af ", 3) == 0) {
        float val = atof(&config[3]);
        if (val >= 0.0f && val <= 9.0f) {
          _prefs.airtime_factor = val;
          savePrefs();
          Serial.printf("  > af = %.1f\n", _prefs.airtime_factor);
        } else {
          Serial.println("  Error: af out of range (0-9)");
        }

      } else if (memcmp(config, "multi.acks ", 11) == 0) {
        int val = atoi(&config[11]);
        if (val == 0 || val == 1) {
          _prefs.multi_acks = (uint8_t)val;
          savePrefs();
          Serial.printf("  > multi.acks = %d\n", _prefs.multi_acks);
        } else {
          Serial.println("  Error: use 0 or 1");
        }

      // Interference threshold — not recommended unless the device is in a high
      // RF interference environment (low noise floor with significant fluctuations).
      // Enabling adds ~4s receive delay per packet for channel activity scanning.
      } else if (memcmp(config, "int.thresh ", 11) == 0) {
        int val = atoi(&config[11]);
        if (val == 0) {
          _prefs.interference_threshold = 0;
          savePrefs();
          Serial.println("  > int.thresh = 0 (disabled)");
        } else if (val >= 14 && val <= 255) {
          _prefs.interference_threshold = (uint8_t)val;
          savePrefs();
          Serial.printf("  > int.thresh = %d (enabled — adds ~4s rx delay)\n",
              _prefs.interference_threshold);
          Serial.println("  Note: only recommended for high RF interference environments");
        } else {
          Serial.println("  Error: use 0 (disabled) or 14+ (typical: 14)");
        }

      } else if (memcmp(config, "tx.fail.threshold ", 18) == 0) {
        int val = atoi(&config[18]);
        if (val < 0) val = 0;
        if (val > 10) val = 10;
        _prefs.tx_fail_reset_threshold = (uint8_t)val;
        savePrefs();
        if (val == 0) {
          Serial.println("  > tx fail reset disabled");
        } else {
          Serial.printf("  > tx fail reset after %d failures\n", val);
        }

      } else if (memcmp(config, "rx.fail.threshold ", 18) == 0) {
        int val = atoi(&config[18]);
        if (val < 0) val = 0;
        if (val > 10) val = 10;
        _prefs.rx_fail_reboot_threshold = (uint8_t)val;
        savePrefs();
        if (val == 0) {
          Serial.println("  > rx fail reboot disabled");
        } else {
          Serial.printf("  > reboot after %d rx recovery failures\n", val);
        }

      } else if (memcmp(config, "gps.baud ", 9) == 0) {
        uint32_t val = (uint32_t)atol(&config[9]);
        if (val == 0 || val == 4800 || val == 9600 || val == 19200 ||
            val == 38400 || val == 57600 || val == 115200) {
          _prefs.gps_baudrate = val;
          savePrefs();
          uint32_t effective = val ? val : GPS_BAUDRATE;
          Serial.printf("  > gps.baud = %lu (effective: %lu, reboot to apply)\n",
              (unsigned long)val, (unsigned long)effective);
        } else {
          Serial.println("  Error: use 0 (default), 4800, 9600, 19200, 38400, 57600, or 115200");
        }

      // Region scope commands
      } else if (memcmp(config, "region ", 7) == 0) {
        const char* name = &config[7];
        if (strcmp(name, "none") == 0 || strcmp(name, "clear") == 0 || name[0] == '\0') {
          memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));
          memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
          savePrefs();
          Serial.println("  > region cleared (unscoped)");
        } else if (strlen(name) < 31) {
          strncpy(_prefs.default_scope_name, name, sizeof(_prefs.default_scope_name));
          _prefs.default_scope_name[30] = '\0';
          TransportKey key;
          deriveScopeKey(name, key);
          memcpy(_prefs.default_scope_key, key.key, sizeof(_prefs.default_scope_key));
          savePrefs();
          Serial.printf("  > region = %s\n", _prefs.default_scope_name);
        } else {
          Serial.println("  Error: region name too long (max 29 chars)");
        }
      } else if (memcmp(config, "channel.scope ", 14) == 0) {
        // set channel.scope <idx> <name>   (or "set channel.scope <idx> none" to clear)
        int idx = atoi(&config[14]);
        const char* rest = strchr(&config[14], ' ');
        if (idx >= 0 && idx < MAX_GROUP_CHANNELS && rest) {
          rest++;  // skip space
          ChannelDetails ch;
          if (getChannel(idx, ch) && ch.name[0] != '\0') {
            if (strcmp(rest, "none") == 0 || strcmp(rest, "clear") == 0) {
              memset(ch.scope_name, 0, sizeof(ch.scope_name));
            } else if (strlen(rest) < 31) {
              strncpy(ch.scope_name, rest, sizeof(ch.scope_name));
              ch.scope_name[30] = '\0';
            } else {
              Serial.println("  Error: scope name too long (max 29 chars)");
              cli_command[0] = 0;
              return;
            }
            setChannel(idx, ch);
            saveChannels();
            Serial.printf("  > %s scope = %s\n", ch.name,
                ch.scope_name[0] ? ch.scope_name : "(device default)");
          } else {
            Serial.printf("  Error: channel %d is empty\n", idx);
          }
        } else {
          Serial.println("  Usage: set channel.scope <idx> <name|none>");
        }

      } else if (memcmp(config, "backlight ", 10) == 0) {
        Serial.println("  Error: backlight not available on this device");

      // --- Contact auto-add settings ---
      } else if (memcmp(config, "contact.mode ", 13) == 0) {
        const char* val = &config[13];
        if (strcmp(val, "auto") == 0) {
          _prefs.manual_add_contacts &= ~1;
          savePrefs();
          Serial.println("  > auto-add all");
        } else if (strcmp(val, "custom") == 0) {
          _prefs.manual_add_contacts |= 1;
          if ((_prefs.autoadd_config & AUTO_ADD_ALL_TYPES) == 0) {
            _prefs.autoadd_config |= AUTO_ADD_ALL_TYPES;
          }
          savePrefs();
          Serial.println("  > custom (use contact.autoadd to configure)");
        } else if (strcmp(val, "manual") == 0) {
          _prefs.manual_add_contacts |= 1;
          _prefs.autoadd_config &= ~AUTO_ADD_ALL_TYPES;
          savePrefs();
          Serial.println("  > manual only (no auto-add)");
        } else if (strcmp(val, "repeater-only") == 0) {
          _prefs.manual_add_contacts |= 1;
          _prefs.autoadd_config = (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) | AUTO_ADD_REPEATER;
          savePrefs();
          Serial.println("  > auto-add repeaters only");
        } else {
          Serial.println("  Error: auto|custom|manual|repeater-only");
        }
      } else if (memcmp(config, "contact.autoadd ", 16) == 0) {
        const char* rest = &config[16];
        uint8_t bit = 0;
        const char* val = NULL;
        if (memcmp(rest, "chat ", 5) == 0)           { bit = AUTO_ADD_CHAT; val = &rest[5]; }
        else if (memcmp(rest, "repeater ", 9) == 0)   { bit = AUTO_ADD_REPEATER; val = &rest[9]; }
        else if (memcmp(rest, "room ", 5) == 0)       { bit = AUTO_ADD_ROOM_SERVER; val = &rest[5]; }
        else if (memcmp(rest, "sensor ", 7) == 0)     { bit = AUTO_ADD_SENSOR; val = &rest[7]; }
        else if (memcmp(rest, "overwrite ", 10) == 0) { bit = AUTO_ADD_OVERWRITE_OLDEST; val = &rest[10]; }

        if (bit && val) {
          if (strcmp(val, "on") == 0)       { _prefs.autoadd_config |= bit; savePrefs(); Serial.println("  > OK"); }
          else if (strcmp(val, "off") == 0) { _prefs.autoadd_config &= ~bit; savePrefs(); Serial.println("  > OK"); }
          else { Serial.println("  Error: on|off"); }
        } else {
          Serial.println("  Error: chat|repeater|room|sensor|overwrite on|off");
        }
      } else if (memcmp(config, "contact.maxhops ", 16) == 0) {
        int h = atoi(&config[16]);
        if (h >= 0 && h <= 64) {
          _prefs.autoadd_max_hops = (uint8_t)h;
          savePrefs();
          Serial.printf("  > maxhops = %d%s\n", h, h == 0 ? " (no limit)" : "");
        } else {
          Serial.println("  Error: 0-64 (0=no limit, 1=direct only, 2=up to 1 hop...)");
        }

      } else {
        Serial.printf("  Error: unknown setting '%s' (try 'help')\n", config);
      }

    // =====================================================================
    // CLOCK commands (standalone — matches repeater admin convention)
    // =====================================================================
    } else if (memcmp(cli_command, "clock sync ", 11) == 0) {
      uint32_t epoch = (uint32_t)strtoul(&cli_command[11], nullptr, 10);
      if (epoch > 1704067200UL && epoch < 2082758400UL) {
        // Adjust stored advert timestamps if clock jumps significantly
        uint32_t curr = getRTCClock()->getCurrentTime();
        if (advert_paths && epoch > curr + 60) {
          uint32_t delta = epoch - curr;
          for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
            if (advert_paths[i].recv_timestamp > 0) {
              advert_paths[i].recv_timestamp += delta;
            }
          }
          Serial.printf("  > adjusted advert timestamps by +%lu seconds\n", (unsigned long)delta);
        }
        getRTCClock()->setCurrentTime(epoch);
        Serial.printf("  > clock synced to %lu\n", (unsigned long)epoch);
      } else {
        Serial.println("  Error: invalid epoch (must be 2024-2036 range)");
        Serial.println("  Hint: on macOS/Linux run: date +%s");
      }
    } else if (strcmp(cli_command, "clock sync") == 0) {
      // Bare "clock sync" without a value — show usage
      Serial.println("  Usage: clock sync <unix_epoch>");
      Serial.println("  Hint: on macOS/Linux run: date +%s");
    } else if (strcmp(cli_command, "clock") == 0) {
      uint32_t t = getRTCClock()->getCurrentTime();
      if (t > 1704067200UL) {
        // Break epoch into human-readable UTC
        uint32_t ep = t;
        int s = ep % 60; ep /= 60;
        int mi = ep % 60; ep /= 60;
        int h  = ep % 24; ep /= 24;
        int yr = 1970;
        while (true) { int d = ((yr%4==0&&yr%100!=0)||yr%400==0)?366:365; if(ep<(uint32_t)d) break; ep-=d; yr++; }
        int mo = 1;
        while (true) {
          static const uint8_t dm[]={31,28,31,30,31,30,31,31,30,31,30,31};
          int d = (mo==2&&((yr%4==0&&yr%100!=0)||yr%400==0))?29:dm[mo-1];
          if(ep<(uint32_t)d) break; ep-=d; mo++;
        }
        int dy = ep + 1;
        Serial.printf("  > %04d-%02d-%02d %02d:%02d:%02d UTC (epoch: %lu)\n",
                      yr, mo, dy, h, mi, s, (unsigned long)t);
      } else {
        Serial.printf("  > not set (epoch: %lu)\n", (unsigned long)t);
      }

    // =====================================================================
    // HELP command
    // =====================================================================
    } else if (strcmp(cli_command, "help") == 0) {
      Serial.println("=== Meck Serial CLI ===");
      Serial.println("  get <key>                Read a setting");
      Serial.println("  set <key> <value>        Write a setting");
      Serial.println("");
      Serial.println("  Settings keys:");
      Serial.println("    name, freq, bw, sf, cr, tx, utc, notify, pin");
      Serial.println("    path.hash.mode         Path hash size (0=1B, 1=2B, 2=3B)");
      Serial.println("");
      Serial.println("  Mesh tuning:");
      Serial.println("    rxdelay <0-20>         Rx delay base (0=disabled)");
      Serial.println("    af <0-9>               Airtime factor");
      Serial.println("    multi.acks <0|1>       Redundant ACKs (default: 1)");
      Serial.println("    int.thresh <0|14+>     Interference threshold dB (0=off, 14=typical)");
      Serial.println("    tx.fail.threshold <0-10>  TX fail radio reset (0=off, default 3)");
      Serial.println("    rx.fail.threshold <0-10>  RX stuck reboot (0=off, default 3)");
      Serial.println("    gps.baud <rate>        GPS baud (0=default, reboot to apply)");
      Serial.println("");
      Serial.println("  Clock:");
      Serial.println("    clock                  Show current RTC time (UTC)");
      Serial.println("    clock sync <epoch>     Set RTC from Unix timestamp");
      Serial.println("    Hint: on macOS/Linux run: date +%s");
      Serial.println("");
      Serial.println("  Compound commands:");
      Serial.println("    get all                Dump all settings");
      Serial.println("    get radio              Show all radio params");
      Serial.println("    get channels           List channels");
      Serial.println("    get presets            List radio presets");
      Serial.println("    get pubkey             Show public key");
      Serial.println("    get firmware           Show firmware version");
      Serial.println("    set radio <f>,<bw>,<sf>,<cr>   Set all radio params");
      Serial.println("    set preset <name|num>  Apply radio preset");
      Serial.println("    set channel.add <name> Add hashtag channel");
      Serial.println("    set channel.del <idx>  Delete channel by index");
      Serial.println("");
      Serial.println("  Regions:");
      Serial.println("    get/set region         Device default region (e.g. au-nsw)");
      Serial.println("    set region none        Clear default region (unscoped)");
      Serial.println("    get channel.scope <i>  Show scope for channel i");
      Serial.println("    set channel.scope <i> <name|none>");
      Serial.println("");
      Serial.println("  Contact auto-add:");
      Serial.println("    contact.mode             auto|custom|manual|repeater-only");
      Serial.println("    contact.autoadd          Show type toggles");
      Serial.println("    contact.autoadd <type> on|off  chat|repeater|room|sensor|overwrite");
      Serial.println("    contact.maxhops <0-64>   Auto-add limit: 0=none, 1=direct only, 2=up to 1 hop, 3=up to 2...");
#ifdef HAS_4G_MODEM
      Serial.println("");
      Serial.println("  4G modem:");
      Serial.println("    get/set apn, get imei, set modem on/off");
#endif
      Serial.println("");
      Serial.println("  System:");
      Serial.println("    rebuild   Erase & rebuild filesystem");
      Serial.println("    erase     Format filesystem");
      Serial.println("    reboot    Restart device");
      Serial.println("    ls / cat / rm   File operations");

    // =====================================================================
    // Existing system commands (unchanged)
    // =====================================================================
    } else if (strcmp(cli_command, "rebuild") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        _store->saveMainIdentity(self_id);
        savePrefs();
        saveContacts();
        saveChannels();
        Serial.println("  > erase and rebuild done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (strcmp(cli_command, "erase") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        Serial.println("  > erase done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (memcmp(cli_command, "ls", 2) == 0) {

      // get path from command e.g: "ls /adafruit"
      const char *path = &cli_command[3];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }
      Serial.printf("Listing files in %s\n", path);

      // log each file and directory
      File root = _store->openRead(path);
      if (is_fs2 == false) {
        if (root) {
          File file = root.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  UserData%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] UserData%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root.openNextFile();
          }
          root.close();
        }
      }

      if (is_fs2 == true || strlen(path) == 0 || strcmp(path, "/") == 0) {
        if (_store->getSecondaryFS() != nullptr) {
          File root2 = _store->openRead(_store->getSecondaryFS(), path);
          File file = root2.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  ExtraFS%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] ExtraFS%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root2.openNextFile();
          }
          root2.close();
        }
      }
    } else if (memcmp(cli_command, "cat", 3) == 0) {

      // get path from command e.g: "cat /contacts3"
      const char *path = &cli_command[4];
      
      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      } else {
        Serial.println("Invalid path provided, must start with UserData/ or ExtraFS/");
        cli_command[0] = 0;
        return;
      }

      // log file content as hex
      File file = _store->openRead(path);
      if (is_fs2 == true) {
        file = _store->openRead(_store->getSecondaryFS(), path);
      }
      if(file){

        // get file content
        int file_size = file.available();
        uint8_t buffer[file_size];
        file.read(buffer, file_size);

        // print hex
        mesh::Utils::printHex(Serial, buffer, file_size);
        Serial.print("\n");

        file.close();

      }

    } else if (memcmp(cli_command, "rm ", 3) == 0) {
      // get path from command e.g: "rm /adv_blobs"
      const char *path = &cli_command[3];
      MESH_DEBUG_PRINTLN("Removing file: %s", path);
      // ensure path is not empty, or root dir
      if(!path || strlen(path) == 0 || strcmp(path, "/") == 0){
        Serial.println("Invalid path provided");
      } else {
      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }

        // remove file
        bool removed;
        if (is_fs2) {
          MESH_DEBUG_PRINTLN("Removing file from ExtraFS: %s", path);
          removed = _store->removeFile(_store->getSecondaryFS(), path);
        } else {
          MESH_DEBUG_PRINTLN("Removing file from UserData: %s", path);
          removed = _store->removeFile(path);
        }
        if(removed){
          Serial.println("File removed");
        } else {
          Serial.println("Failed to remove file");
        }

      }

    }
#if defined(LilyGo_TDeck_Pro_Max)
    else if (strncmp(cli_command, "buzz", 4) == 0 &&
             (cli_command[4] == '\0' || cli_command[4] == ' ')) {
      // Fire a DRV2605 library-1 effect to confirm the motor works.
      // "buzz" uses effect 1 (strong click); "buzz <n>" fires effect n.
      // Lazy-inits the driver (and, on the MAX, its motor power rail).
      static DRV2605Haptic haptic;
      static bool haptic_ready = false;
      if (!haptic_ready) {
#if defined(LilyGo_TDeck_Pro_Max)
        board.motorEnable();       // MAX: motor rail is behind an XL9555 pin
        delay(10);                 // let the motor rail settle before I2C
#endif
        haptic_ready = haptic.begin();
      }
      if (haptic_ready) {
        int effect = 1;
        const char* arg = cli_command + 4;
        while (*arg == ' ') arg++;
        if (*arg) effect = atoi(arg);
        if (effect < 1 || effect > 123) effect = 1;
        haptic.buzz((uint8_t)effect);
        Serial.printf("  > buzz: effect %d\n", effect);
      } else {
        Serial.println("  > buzz: DRV2605 not found");
      }
    }
#endif
    else if (strcmp(cli_command, "reboot") == 0) {
      board.reboot();  // doesn't return
    } else {
      Serial.println("  Error: unknown command (try 'help')");
    }

    cli_command[0] = 0;  // reset command buffer
  }
}

void MyMesh::checkSerialInterface() {
  size_t len = _serial->checkRecvFrame(cmd_frame);
  if (len > 0) {
    handleCmdFrame(len);
  } else if (_iter_started              // check if our ContactsIterator is 'running'
             && !_serial->isWriteBusy() // don't spam the Serial Interface too quickly!
  ) {
    // Batch-fill: queue multiple contacts per loop iteration so the BLE
    // send queue stays saturated during sync.  writeFrame() returns 0
    // when the queue is full, which naturally throttles us.
    ContactInfo contact;
    bool done = false;
    int queued = 0;
    while (!done && queued < 8) {   // up to 8 per iteration to avoid starving loop()
#ifdef MECK_BLE_SLOW_INTERVAL
      // A contact that found the send queue full last time goes first, so none
      // are skipped (ported from the MeshCore fork's delete-me branch, 5105e1ed;
      // its 10 Dec 2026 T-Beam 1W2 log lost about 2 in 5 contacts to a full queue).
      if (_iter_has_pending) {
        if (writeContactRespFrame(RESP_CODE_CONTACT, _iter_pending) == 0) {
          if (!_serial->isConnected()) { _iter_started = false; _iter_has_pending = false; }  // app gone
          break;   // still full: try again next time
        }
        _iter_has_pending = false;
        queued++;
        if (_iter_pending.lastmod > _most_recent_lastmod) {
          _most_recent_lastmod = _iter_pending.lastmod;
        }
        continue;
      }
#endif
      if (_iter.hasNext(this, contact)) {
        if (contact.lastmod > _iter_filter_since) { // apply the 'since' filter
#ifdef MECK_BLE_SLOW_INTERVAL
          if (writeContactRespFrame(RESP_CODE_CONTACT, contact) == 0) {
            if (_serial->isConnected()) {
              _iter_pending = contact;   // queue full: keep it and send it first next time
              _iter_has_pending = true;
            } else {
              _iter_started = false;     // app gone: stop; the next app starts the list again
            }
            break;
          }
#else
          if (writeContactRespFrame(RESP_CODE_CONTACT, contact) == 0) break;  // queue full
#endif
          queued++;
          if (contact.lastmod > _most_recent_lastmod) {
            _most_recent_lastmod = contact.lastmod;
          }
        }
      } else { // EOF
        out_frame[0] = RESP_CODE_END_OF_CONTACTS;
        memcpy(&out_frame[1], &_most_recent_lastmod,
               4); // include the most recent lastmod, so app can update their 'since'
#ifdef MECK_BLE_SLOW_INTERVAL
        if (_serial->writeFrame(out_frame, 5) == 0 && _serial->isConnected()) {
          break;   // send queue full: the end-of-list frame goes next time (EOF repeats)
        }
#else
        _serial->writeFrame(out_frame, 5);
#endif
        _iter_started = false;
        done = true;
      }
    }
  //} else if (!_serial->isWriteBusy()) {
  //  checkConnections();    // TODO - deprecate the 'Connections' stuff
  }
}

// Retry engine for device-side tracked DM sends. Each pass: any pending send
// whose current attempt window (per-attempt est_timeout, hop-aware for direct)
// has elapsed either resends with the attempt counter bumped, or is marked
// failed once its planned attempts are exhausted. Before the final attempt of
// a 5-attempt (path set) plan, the path is reset so the last try goes flood.
void MyMesh::sweepPendingDMSends() {
  for (int i = 0; i < MAX_PENDING_DM_SENDS; i++) {
    PendingDMSend& p = pending_dm[i];
    if (!p.active) continue;
    if (!millisHasNowPassed(p.deadline)) continue;

    if (p.attempt >= p.total) {
      // All attempts exhausted without an ack
      p.active = false;
      MESH_DEBUG_PRINTLN("UI: DM failed after %d attempts, ref=0x%08X", p.attempt, p.send_ref);
      if (_ui) _ui->dmSendStatus(p.send_ref, DM_SEND_FAILED, p.attempt, p.total);
      continue;
    }

    ContactInfo* recipient = lookupContactByPubKey(p.contact_pub, PUB_KEY_SIZE);
    if (recipient == NULL) {
      // Contact removed mid-flight -- nothing left to send to
      p.active = false;
      if (_ui) _ui->dmSendStatus(p.send_ref, DM_SEND_FAILED, p.attempt, p.total);
      continue;
    }

    uint8_t next_attempt = p.attempt + 1;
    if (p.total == 5 && next_attempt == p.total) {
      resetPathTo(*recipient);   // final attempt: drop the set path, go flood
    }

    uint32_t expected_ack, est_timeout;
    int result = sendMessage(*recipient, p.timestamp, next_attempt - 1, p.text,
                             expected_ack, est_timeout);
    if (result == MSG_SEND_FAILED) {
      if (next_attempt >= p.total) {
        // Final attempt never left the radio -- give up now
        p.active = false;
        if (_ui) _ui->dmSendStatus(p.send_ref, DM_SEND_FAILED, p.attempt, p.total);
      } else {
        p.deadline = futureMillis(2000);  // packet pool busy -- retry this attempt shortly
      }
      continue;
    }

    p.attempt = next_attempt;
    p.acks[next_attempt - 1] = expected_ack;
    p.deadline = futureMillis(est_timeout);

    if (expected_ack) {
      expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis();
      expected_ack_table[next_ack_idx].ack = expected_ack;
      expected_ack_table[next_ack_idx].contact = recipient;
      next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
    }

    MESH_DEBUG_PRINTLN("UI: DM retry %d/%d to %s (%s)", p.attempt, p.total, recipient->name,
                       result == MSG_SEND_SENT_FLOOD ? "flood" : "direct");
    if (_ui) _ui->dmSendStatus(p.send_ref, DM_SEND_SENDING, p.attempt, p.total);
  }
}

#ifdef MECK_LORAFISH
bool MyMesh::acknowledgeLoRaFishGuestReturn(uint32_t hash) {
  if (!loragotchiDXGuestReturn.acknowledge(hash)) return false;
  loragotchiDXGuest.present = false;
  loragotchiDXGuest.reserved = false;
  loragotchiDXSave();
  return true;
}

int MyMesh::sendLoRaFishCommit(const ContactInfo& destination) {
  if ((!loragotchiDXHome.pending && !loragotchiDXHome.committing) ||
      !loragotchiDXHome.destinationKnown ||
      memcmp(destination.id.pub_key, loragotchiDXHome.destinationKey, 32))
    return MSG_SEND_FAILED;
  const char* payload = loRaFishCommitFrame.forVisit(destination.id.pub_key,
      loragotchiDXHome.txid, loragotchiDXHome.fishid);
  if (!payload) return MSG_SEND_FAILED;
  if (!loRaFishQueueReady()) return MSG_SEND_FAILED;
  uint32_t ack = 0, timeout = 0;
  int result = sendMessage(destination, getRTCClock()->getCurrentTime(),
      loragotchiDXVisit.attempts, payload, ack, timeout);
  loragotchiDXVisit.sent(millis(), timeout, loRaFishRandom(), result >= 0);
  if (result >= 0 && !loragotchiDXHome.committing) {
    loragotchiDXHome.pending = false;
    loragotchiDXHome.committing = true;
    loragotchiDXSave();
  }
  return result;
}

bool MyMesh::loRaFishQueueReady() const {
  // Conservative local backpressure: don't add retries behind any queued TX,
  // or while a packet is on-air. Shared MeshCore queue/radio policy is untouched.
  return _mgr->getOutboundCount(0xFFFFFFFF) == 0 && _radio->isInRecvMode() && !_radio->isReceiving();
}

bool MyMesh::loRaFishTxPending() const {
  // Incoming traffic blocks a new send, but must not extend a response window.
  return _mgr->getOutboundCount(0xFFFFFFFF) != 0 || !_radio->isInRecvMode();
}

uint32_t MyMesh::loRaFishRandom() {
  uint32_t value;
  getRNG()->random(reinterpret_cast<uint8_t*>(&value), sizeof(value));
  return value;
}

void MyMesh::trackLoRaFishRequest(const char* request, uint32_t timeout) {
  loragotchiDXVisit.begin(LoRaFishVisit::Request, millis());
  strncpy(loragotchiDXVisit.request, request, sizeof(loragotchiDXVisit.request)-1);
  loragotchiDXVisit.request[sizeof(loragotchiDXVisit.request)-1] = 0;
  loragotchiDXVisit.sent(millis(), timeout, loRaFishRandom(), true);
}

bool MyMesh::recallLoRaFish() {
  if ((!loragotchiDXHome.committing && !loragotchiDXHome.away) ||
      !loragotchiDXHome.destinationKnown) return false;
  if (loragotchiDXVisit.phase != LoRaFishVisit::Recall)
    loragotchiDXVisit.begin(LoRaFishVisit::Recall, millis());
  serviceLoRaFishVisit();
  return true;
}

void MyMesh::expireLoRaFishReservation() {
  if (loragotchiDXGuest.reserved && !loragotchiDXGuest.present &&
      loragotchiDXGuestReturn.status == LoRaFishGuestReturn::Idle &&
      LoRaFishTiming::reached(millis(), loragotchiDXReservation.due)) {
    loragotchiDXGuest.reserved = false;
    // Keep this peer/transaction as a cancellation tombstone until next intake.
    loragotchiDXReservation.expired = true;
    loragotchiDXSave();
  }
}

void MyMesh::serviceLoRaFishVisit() {
  expireLoRaFishReservation();
  if (!loragotchiDXHome.pending && !loragotchiDXHome.committing && !loragotchiDXHome.away) {
    if (loragotchiDXVisit.running()) loragotchiDXVisit.stop();
    return;
  }
  const uint32_t now = millis();
  if (!loragotchiDXVisit.running()) return;
  loragotchiDXVisit.observeTx(now, loRaFishTxPending());
  if (loragotchiDXVisit.exhausted(now)) {
    if (loragotchiDXHome.committing || loragotchiDXHome.away) {
      // A queued COMMIT may have arrived. Preserve identity and accept late
      // ARRIVED/RETURN; only explicit application confirmation ends the visit.
      loragotchiDXVisit.phase = LoRaFishVisit::Unconfirmed;
    } else {
      loragotchiDXHome.pending = false;
      loragotchiDXVisit.phase = LoRaFishVisit::NoReply;
      loragotchiDXSave();
    }
    return;
  }
  if (!loRaFishQueueReady() || !loragotchiDXVisit.ready(now)) return;
  auto* destination = loragotchiDXHome.destinationKnown ?
      lookupContactByPubKey(loragotchiDXHome.destinationKey, 32) : nullptr;
  if (!destination) return; // no fallback to a reordered contact; deadline still runs
  if (loragotchiDXVisit.phase == LoRaFishVisit::Commit) {
    sendLoRaFishCommit(*destination);
    return;
  }
  char recall[80];
  snprintf(recall, sizeof(recall), "LFG1|RECALL|%lu|%lu",
      (unsigned long)loragotchiDXHome.txid, (unsigned long)loragotchiDXHome.fishid);
  const char* payload = loragotchiDXVisit.phase == LoRaFishVisit::Request ?
      loragotchiDXVisit.request : recall;
  if (!payload[0]) return;
  uint32_t ack = 0, timeout = 0;
  int result = sendMessage(*destination, getRTCClock()->getCurrentTime(),
      loragotchiDXVisit.attempts, payload, ack, timeout);
  loragotchiDXVisit.sent(now, timeout, loRaFishRandom(), result >= 0);
}

bool MyMesh::acknowledgeLoRaFishArrival(uint32_t hash) {
  if (!loragotchiDXGuest.present || !loragotchiDXGuest.ownerKnown ||
      loragotchiDXGuestReturn.status != LoRaFishGuestReturn::Idle ||
      !loRaFishArrival.matches(loragotchiDXGuest.ownerKey,
          loragotchiDXGuest.txid, loragotchiDXGuest.fishid)) return false;
  if (!loRaFishArrival.acknowledge(hash)) return false;
  Serial.println("[LFG1 PEER] ARRIVED transport ACK received");
  return true;
}

void MyMesh::serviceLoRaFishArrival() {
  if (!loRaFishArrival.active) return;
  if (!loragotchiDXGuest.present || !loragotchiDXGuest.ownerKnown ||
      loragotchiDXGuestReturn.status != LoRaFishGuestReturn::Idle ||
      !loRaFishArrival.matches(loragotchiDXGuest.ownerKey,
          loragotchiDXGuest.txid, loragotchiDXGuest.fishid)) {
    loRaFishArrival = LoRaFishArrival{};
    return;
  }
  auto& retry = loRaFishArrival.retry;
  if (!retry.running()) return;
  const uint32_t now = millis();
  retry.observeTx(now, loRaFishTxPending());
  if (retry.exhausted(now)) {
    retry.phase = LoRaFishVisit::Unconfirmed;
    Serial.println("[LFG1 PEER] ARRIVED retry budget exhausted; visitor retained");
    return;
  }
  if (!retry.ready(now) || !loRaFishQueueReady()) return;
  auto* owner = lookupContactByPubKey(loRaFishArrival.ownerKey, 32);
  if (!owner) return;
  char reply[80];
  snprintf(reply, sizeof(reply), "LFG1|ARRIVED|%lu|%lu",
      (unsigned long)loRaFishArrival.txid, (unsigned long)loRaFishArrival.fishid);
  uint32_t hash = 0, timeout = 0;
  int result = sendMessage(*owner, getRTCClock()->getCurrentTime(), retry.attempts,
      reply, hash, timeout);
  loRaFishArrival.sent(hash, now, timeout, loRaFishRandom(), result >= 0);
  Serial.printf("[LFG1 PEER] ARRIVED TX result=%d attempt=%u\n", result, retry.attempts);
}

bool MyMesh::returnLoRaFishGuest() {
  if(!loragotchiDXGuest.ownerKnown || (!loragotchiDXGuest.present && !loragotchiDXGuest.reserved))return false;
  if(loragotchiDXGuestReturn.status==LoRaFishGuestReturn::Pending)return true;
  loRaFishArrival = LoRaFishArrival{};
  loragotchiDXGuestReturn.start(millis());return true;
}
void MyMesh::serviceLoRaFishGuestReturn() {
  if(!loragotchiDXGuestReturn.ready(millis()))return;
  uint32_t hash=0,timeout=0;
  bool success = false;
  auto* owner=lookupContactByPubKey(loragotchiDXGuest.ownerKey,32);
  if(owner) {
    char msg[80];snprintf(msg,sizeof(msg),"LFG1|RETURN|%lu|%lu|%c",
        (unsigned long)loragotchiDXGuest.txid,(unsigned long)loragotchiDXGuest.fishid,
        loragotchiDXLocalColorCapable?'C':'M');
    success = sendMessage(*owner,getRTCClock()->getCurrentTime(),
        loragotchiDXGuestReturn.attempts,msg,hash,timeout) >= 0;
  }
  loragotchiDXGuestReturn.sent(hash,millis(),timeout,success);
}

// The fish menu's Send Advert. Local is what advert() sends; Flood keeps the
// configured default scope and hash mode.
bool MyMesh::loRaFishAdvert(bool flood) {
  mesh::Packet* pkt;
  if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = createSelfAdvert(_prefs.node_name);
  } else {
    pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
  }
  if (!pkt) return false;
  if (flood) {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
    sendFloodScoped(default_scope, pkt, 0);
  } else {
    sendZeroHop(pkt);
  }
  return true;
}
#endif

void MyMesh::loop() {
  BaseChatMesh::loop();
#ifdef MECK_LORAFISH
  serviceLoRaFishVisit();
  serviceLoRaFishGuestReturn();
  serviceLoRaFishArrival();
#endif

  // Device-side DM retry engine
  sweepPendingDMSends();

  // Always check USB serial for text CLI commands (independent of BLE)
  checkCLIRescueCmd();

  // Process BLE/WiFi companion app binary frames
  if (!_cli_rescue) {
    checkSerialInterface();
  }

  // is there are pending dirty contacts write needed?
  bool userActive = _lastUserInput && (millis() - _lastUserInput) < USER_IDLE_SAVE_THRESHOLD;
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
#if defined(STM32_PLATFORM)
    // STM32: blocking save (fast on internal flash, no chunking needed)
    if (!_deferSaves && !userActive) {
      _store->saveContacts(this);
      dirty_contacts_expiry = 0;
    } else {
      dirty_contacts_expiry = futureMillis(2000);
    }
#else
    if (_deferSaves || userActive) {
      // Voice session or active keyboard use -- push save forward
      dirty_contacts_expiry = futureMillis(2000);
    } else if (!_store->isSaveInProgress()) {
      // Cap the chunked flush to CONTACTS_SAVE_INTERVAL (twice a day): anchor
      // the next-due time on the first dirty pass, then only write once it is
      // reached. Cleared after a save so the next dirty event re-anchors.
      if (_nextContactSaveDue == 0) _nextContactSaveDue = futureMillis(CONTACTS_SAVE_INTERVAL);
      if (millisHasNowPassed(_nextContactSaveDue)) {
        _store->beginSaveContacts(this);
        dirty_contacts_expiry = 0;
        _nextContactSaveDue = 0;
      }
    }
#endif
  }

#if !defined(STM32_PLATFORM)
  // Drive chunked contact save -- write a batch each loop iteration
  // Paused while user is actively pressing keys or voice session is receiving
  if (_store->isSaveInProgress() && !_deferSaves && !userActive) {
    if (!_store->saveContactsChunk(20)) {  // 20 contacts per chunk (~3KB, ~30ms)
      _store->finishSaveContacts();  // Done or error -- verify and commit
    }
  }
#endif

  // Discovery scan timeout
  if (_discoveryActive && millisHasNowPassed(_discoveryTimeout)) {
    _discoveryActive = false;
    Serial.printf("[Discovery] Scan complete: %d nodes found\n", _discoveredCount);
  }

#ifdef DISPLAY_CLASS
#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION) || defined(WIFI_SSID) || defined(SERIAL_RX)
  if (_ui) _ui->setHasConnection(_serial->isConnected());
#else
  // Standalone build: no companion app. ArduinoSerialInterface::isConnected()
  // is hardcoded to return true, which would make hasConnection() permanently
  // true here -- marking every received message read on arrival and preventing
  // the unread counter (and DM counter / new-message screen wake) from updating.
  if (_ui) _ui->setHasConnection(false);
#endif
#endif
#if defined(BLE_PIN_CODE) && defined(MECK_WIFI_COMPANION)
  meckCompanionPoll();  // app's "set wifi.enabled": switch once its reply has gone
#endif
}

bool MyMesh::advert() {
  mesh::Packet* pkt;
  if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = createSelfAdvert(_prefs.node_name);
  } else {
    pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
  }
  if (pkt) {
    sendZeroHop(pkt);
    return true;
  } else {
    return false;
  }
}

void MyMesh::startDiscovery(uint32_t duration_ms) {
  _discoveredCount = 0;
  _discoveryActive = true;
  _discoveryTimeout = futureMillis(duration_ms);
  _discoveryTag = getRNG()->nextInt(1, 0xFFFFFFFF);

  Serial.printf("[Discovery] Active scan started (%lu ms, tag=%08X)\n",
                duration_ms, _discoveryTag);

  // --- Send active discovery request (CTL_TYPE_NODE_DISCOVER_REQ) ---
  // Repeaters with firmware v1.11+ will respond with their pubkey + SNR
  uint8_t ctl_payload[10];
  ctl_payload[0] = CTL_TYPE_NODE_DISCOVER_REQ;  // 0x80, prefix_only=0 (full 32-byte pubkeys)
  ctl_payload[1] = (1 << ADV_TYPE_REPEATER)     // repeaters
                 | (1 << ADV_TYPE_ROOM);         // rooms (repeaters with chat)
  memcpy(&ctl_payload[2], &_discoveryTag, 4);    // random correlation tag
  uint32_t since = 0;                            // accept all firmware versions
  memcpy(&ctl_payload[6], &since, 4);

  auto pkt = createControlData(ctl_payload, sizeof(ctl_payload));
  if (pkt) {
    sendZeroHop(pkt);
    Serial.println("[Discovery] Sent CTL_TYPE_NODE_DISCOVER_REQ (zero-hop)");
  } else {
    Serial.println("[Discovery] ERROR: createControlData returned NULL (packet pool full?)");
  }
}

void MyMesh::stopDiscovery() {
  _discoveryActive = false;
}

bool MyMesh::forceImportContact(const uint8_t* blob, uint8_t len) {
  _forceNextImport = true;
  bool ok = importContact(blob, len);
  if (!ok) _forceNextImport = false;  // clear if importContact failed (no loopback queued)
  return ok;
}

bool MyMesh::addDiscoveredToContacts(int idx) {
  if (idx < 0 || idx >= _discoveredCount) return false;
  if (_discovered[idx].already_in_contacts) return true;  // already there

  // Retrieve cached raw advert packet and import it
  uint8_t buf[256];
  int plen = getBlobByKey(_discovered[idx].contact.id.pub_key, PUB_KEY_SIZE, buf);
  if (plen > 0) {
    bool ok = forceImportContact(buf, (uint8_t)plen);
    if (ok) {
      _discovered[idx].already_in_contacts = true;
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      MESH_DEBUG_PRINTLN("Discovery: added contact '%s'", _discovered[idx].contact.name);
    }
    return ok;
  }
  MESH_DEBUG_PRINTLN("Discovery: no cached advert blob for contact '%s'", _discovered[idx].contact.name);
  return false;
}