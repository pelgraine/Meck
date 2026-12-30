#pragma once

#include <Arduino.h>
#include <Mesh.h>
#include "AbstractUITask.h"

#ifdef MECK_LORAFISH
// LoRaGotchi DX fish (ui-new/loragotchi/LoRaFish.cpp): DX visit state and radio samples,
// as in LoRaGotchi DX's MyMesh.h.
#include <stddef.h>
#include "loragotchi/LoRaFishGuestReturn.h"
#include "loragotchi/LoRaFishVisit.h"
#include "loragotchi/LoRaFishSpecies.h"
extern float lorafish_last_rssi;
extern float lorafish_last_snr;
extern unsigned long lorafish_last_rf_ms;
extern uint32_t lorafish_rf_sample_seq;

struct LoRaGotchiDXHomeState {
  bool pending=false, committing=false, away=false, returned=false;
  uint32_t txid=0, fishid=0, destinationIndex=0;
  char destinationName[32]="";
  uint8_t destinationKey[32]={}; bool destinationKnown=false;
  bool completedVisit=false;  // Consumed once by the care loop, even on a very short visit.
  bool communityVisit=false;
};

// Independent visitor slot. A node can have its own fish away while hosting one guest.
struct LoRaGotchiDXGuestState {
  bool reserved=false, present=false;
  uint8_t ownerKey[32]={}; bool ownerKnown=false;
  uint32_t txid=0, fishid=0;
  uint16_t species=LoRaFishSpecies::TropicalFish;
  uint8_t stage=2;
  uint8_t color=0;
  uint8_t scalesColor=0;
  uint8_t eyesColor=0;
  uint16_t monoPixelTint=0xFFFF;
  uint8_t monoPanel=0; // 0 Blue, 1 White, 2 Yellow/Blue; supplied by P1 extension.
  bool colorCapable=false;
  char guestName[24]="DX Fish";
  char homeName[32]="";
};

extern LoRaGotchiDXHomeState loragotchiDXHome;
extern LoRaGotchiDXGuestState loragotchiDXGuest;
extern LoRaFishGuestReturn loragotchiDXGuestReturn;
extern LoRaFishVisit loragotchiDXVisit;
extern LoRaFishReservation loragotchiDXReservation;
extern bool loragotchiDXLocalColorCapable;
extern bool loragotchiDXLocalHasColorGenes;
extern uint8_t loragotchiDXLocalColorIndex;
extern uint8_t loragotchiDXLocalScalesColorIndex;
extern uint8_t loragotchiDXLocalEyesColorIndex;
extern uint8_t loragotchiDXLocalMonoPanel;
extern uint16_t loragotchiDXLocalSpecies;
extern uint16_t loragotchiDXLocalMonoPixelTint;
extern bool loragotchiDXReturnedFromMonochrome;
bool loragotchiEggMessage(const uint8_t* key, const char* text, char* reply, size_t size);
void loragotchiDXLoad();
void loragotchiDXSave();
#endif

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 11

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "17 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "Meck v1.16"
#endif

#if defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include "NodePrefs.h"

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>

// Custom path lock flag — bit 7 of ContactInfo.flags
// When set, onContactPathRecv skips auto-updating this contact's out_path.
// Bits 0-6 remain available (bit 0 = favourite, bits 1-3 = telemetry perms).
#define CONTACT_FLAG_CUSTOM_PATH  0x80

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

struct AdvertPath {
  uint8_t pubkey_prefix[8];
  uint8_t path_len;
  uint8_t type;             // ADV_TYPE_* (Chat/Repeater/Room/Sensor)
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

// Discovery scan — transient buffer for on-device node discovery
#define MAX_DISCOVERED_NODES 20

struct DiscoveredNode {
  ContactInfo contact;
  uint8_t path_len;
  int8_t snr;                 // SNR x 4 from active discovery response (0 if pre-seeded)
  bool already_in_contacts;   // true if contact was auto-added or already known
};

// Channel share DM prefix
#define MECK_CH_PREFIX "[MECK:CH]"
#define MECK_CH_PREFIX_LEN 9

// Rx Log -- on-device packet sniffer ring buffer that mirrors the MeshCore app's
// Rx Log. logRx() captures every received packet (including foreign relays, since
// it fires pre-filter) into header fields; for decryptable channel messages the
// decoded "name: msg" text and channel name are attached later by
// onChannelMessageRecv(), matched on packet hash. RAM only, lost on reboot.
#define RXLOG_SIZE        100
#define RXLOG_TEXT_LEN    64
#define RXLOG_CHNAME_LEN  16

struct RxLogEntry {
  uint32_t timestamp;                       // local RTC at receive
  uint8_t  header;                          // route type + payload type + ver (Packet::header)
  uint8_t  path_len;                        // hop count (low 6 bits) + bytes-per-hop mode (high 2)
  uint16_t size;                            // wire length (getRawLength)
  int8_t   snr;                             // SNR x4 (snr / 4.0 = dB)
  uint8_t  payload0;                        // first payload byte: channel hash, or dest hash (addressed)
  uint8_t  payload1;                        // second payload byte: src hash (addressed types only)
  uint8_t  hash[MAX_HASH_SIZE];             // packet hash
  uint8_t  path[MAX_PATH_SIZE];             // hop hashes (layout per path_len)
  char     channel_name[RXLOG_CHNAME_LEN];  // decrypted channel name (no '#'); empty if undecoded
  char     text[RXLOG_TEXT_LEN];            // decoded "name: msg"; empty if undecoded
};

class MyMesh : public BaseChatMesh, public DataStoreHost {
public:
  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store, AbstractUITask* ui=NULL);

  void begin(bool has_display);
  void startInterface(BaseSerialInterface &serial);

  const char *getNodeName();
  NodePrefs *getNodePrefs();
  uint32_t getBLEPin();

  // Every channel write goes through here (screens, serial, phone sync, boot
  // load, import): derives scope_key from scope_name once, so sending is a
  // byte copy. Public: the screens and MeckImport call it directly.
  bool setChannel(int idx, const ChannelDetails& src);
  // Delete a channel, with its saved messages, and move the later ones down a
  // slot (see channelRemoved). Returns how many slots were in use before, or 0
  // if idx is not a channel that can be deleted (0 is Public).
  int deleteChannel(int idx);

  // RX packet counter for the radio details page. Returns the number of packets
  // (flood + direct) received since boot, less a baseline. resetRxPacketCount()
  // snaps the baseline to the current total so the displayed count can be zeroed
  // when radio params change. RAM only; reset on boot via Dispatcher::begin().
  uint32_t getRxPacketCount() const { return (getNumRecvFlood() + getNumRecvDirect()) - _rx_count_baseline; }
  void resetRxPacketCount() { _rx_count_baseline = getNumRecvFlood() + getNumRecvDirect(); }

  // Rx Log accessors for the Rx Log screen. Entries are ordered oldest..newest.
  int  getRxLogCount() const { return _rxlog_count; }
  const RxLogEntry* getRxLogEntry(int idx) const;  // idx 0 = oldest; nullptr if out of range
  void clearRxLog() { _rxlog_head = 0; _rxlog_count = 0; }

  void loop();
  void handleCmdFrame(size_t len);
  bool advert();
#ifdef MECK_LORAFISH
  // LoRaGotchi fish: visits, returns and the fish menu's advert (ui-new/loragotchi/LoRaFish.cpp).
  int sendLoRaFishCommit(const ContactInfo& destination);
  void trackLoRaFishRequest(const char* request, uint32_t timeout);
  bool recallLoRaFish();
  void serviceLoRaFishVisit();
  void expireLoRaFishReservation();
  bool loRaFishQueueReady() const;
  bool loRaFishTxPending() const;
  uint32_t loRaFishRandom();
  bool acknowledgeLoRaFishArrival(uint32_t hash);
  void serviceLoRaFishArrival();
  bool returnLoRaFishGuest();
  bool acknowledgeLoRaFishGuestReturn(uint32_t hash);
  void serviceLoRaFishGuestReturn();
  bool loRaFishAdvert(bool flood);
#endif
  void enterCLIRescue();

  int  getRecentlyHeard(AdvertPath dest[], int max_num);

  // Discovery scan — on-device node discovery
  void startDiscovery(uint32_t duration_ms = 30000);
  void stopDiscovery();
  bool isDiscoveryActive() const { return _discoveryActive; }
  int  getDiscoveredCount() const { return _discoveredCount; }
  const DiscoveredNode& getDiscovered(int idx) const { return _discovered[idx]; }
  bool addDiscoveredToContacts(int idx);  // promote a discovered node into contacts

  // Last Heard — public wrappers for contact add/remove from UI
  void scheduleLazyContactSave();
  void scheduleAppContactSave();   // BLE app add/update/import: bypass the 12h flush cap
  int getContactBlob(const uint8_t key[], int key_len, uint8_t dest_buf[]) {
    return getBlobByKey(key, key_len, dest_buf);
  }
  // Force-add a contact from a raw advert blob, bypassing auto-add settings.
  // Used by Last Heard and Discovery when the user explicitly selects a node to add.
  bool forceImportContact(const uint8_t* blob, uint8_t len);
  
  // Queue a sent channel message for BLE app sync
  void queueSentChannelMessage(uint8_t channel_idx, uint32_t timestamp, const char* sender, const char* text);

  // Send a direct message from the UI (no BLE dependency)
  // Pass out_send_ref to opt into a tracked send with app-style retries and
  // dmSendStatus() pushes; out_total receives the planned attempt count.
  // Callers that leave both NULL get the original single-transmit behaviour.
  bool uiSendDirectMessage(uint32_t contact_idx, const char* text,
                           uint32_t* out_send_ref = NULL, uint8_t* out_total = NULL);

  // Send raw binary data to a contact (PAYLOAD_TYPE_RAW_CUSTOM, direct route only)
  // Used for dz0ny VE3 voice protocol: voice packets (0x56) and fetch requests (0x72)
  bool uiSendRawToContact(uint32_t contact_idx, const uint8_t* data, uint8_t len);

  // Voice-over-LoRa: callback for incoming raw voice packets (dz0ny VE3 protocol)
  // magic 0x56 = voice data packet, 0x72 = fetch request
  typedef void (*VoiceRawHandler)(uint8_t magic, const uint8_t* payload, uint8_t len);
  void setVoiceHandler(VoiceRawHandler h) { _voiceHandler = h; }

  // Voice-over-LoRa: callback for incoming VE3 envelope in a DM
  // Called with sender name, sender public key and the VE3 text (e.g. "VE3:a:1:3:2")
  typedef void (*VoiceEnvelopeHandler)(const char* senderName, const uint8_t* senderPubKey, const char* ve3Text);
  void setVoiceEnvelopeHandler(VoiceEnvelopeHandler h) { _voiceEnvHandler = h; }

  // Defer contact saves while voice packets are being received
  // (SD writes block SPI bus shared with LoRa radio)
  void setDeferSaves(bool defer) { _deferSaves = defer; }
  bool isDeferSaves() const { return _deferSaves; }

  // Notify that the user pressed a key — defers contact saves until idle.
  // Call from main.cpp keyboard handler on every keypress.
  void notifyUserInput() { _lastUserInput = millis(); }

  // Repeater admin - UI-initiated operations
  bool uiLoginToRepeater(uint32_t contact_idx, const char* password, uint32_t& est_timeout_ms);
  bool uiSendCliCommand(uint32_t contact_idx, const char* command);
  bool uiSendTelemetryRequest(uint32_t contact_idx);
  int  getAdminContactIdx() const { return _admin_contact_idx; }

  // Custom path editor — set or clear a manually configured path for a contact
  // When locked, automatic path discovery will not overwrite this contact's path.
  bool setCustomPath(int contactIdx, const uint8_t* path, uint8_t pathLen, bool lock);
  void clearCustomPath(int contactIdx);

  // Region scope helpers (public — used by SettingsScreen)
  // Derive a TransportKey from a region scope name (e.g. "au-nsw" → "#au-nsw" → SHA256 → key).
  // Returns true if name is non-empty and key was derived; false if name is empty (unscoped).
  bool deriveScopeKey(const char* scopeName, TransportKey& keyOut);
  // Look up per-channel scope name by GroupChannel secret match. Returns nullptr if no scope set.
  // Copies the channel's region name into out (empty string if none or
  // unknown). Returns true if the channel was found. Copy-out, because the
  // record is a local copy and a pointer into it would be dangling.
  bool getChannelScopeName(const mesh::GroupChannel& channel, char* out, size_t out_len);
  // Resolve a region scope index (as produced by resolveScopeIndex during onChannelMessageRecv)
  // to a display name. Returns nullptr for unscoped, "(reg unknown)" for scoped-but-unmatched,
  // otherwise the candidate region name. Used by the channel path-detail overlay.
  const char* getScopeName(uint8_t idx) const;

  // Companion repeat mode (switched on from the app): while it is on, the
  // frequency may only change to an allowed repeat frequency. True when a
  // change to freq_mhz is allowed (repeat off, or an allowed frequency).
  // Public: SettingsScreen and MeckImport call it before changing freq.
  bool isFreqChangeAllowed(float freq_mhz) const;


protected:
  float getAirtimeBudgetFactor() const override;
  // Settings > Experimental Features > AGC Reset Int (stored as seconds / 4,
  // 0 = off), as upstream's companion does
  int getAGCResetInterval() const override { return ((int)_prefs.agc_reset_interval) * 4000; }
  int getInterferenceThreshold() const override;
  uint8_t getTxFailResetThreshold() const override;
  uint8_t getRxFailRebootThreshold() const override;
  void onRxUnrecoverable() override;
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  uint8_t getAutoAddMaxHops() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  uint8_t getPathHashSize() const override { return _prefs.path_hash_mode + 1; }
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis=0);

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  void logRx(mesh::Packet* pkt, int len, float score) override;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  void onContactsFull() override;
  void onContactOverwrite(const uint8_t* pub_key) override;
  void onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
  void savePrefs() { _store->savePrefs(_prefs, sensors.node_lat, sensors.node_lon); }
  void saveChannels() {
    _store->saveChannels(this);
  }
  void saveContacts() {
    _store->saveContacts(this);
  }
  // Before a restart other than the app's reboot command: save contacts
  // still waiting for their delayed write, as CMD_REBOOT does
  void saveContactsIfDirty() {
    if (dirty_contacts_expiry) saveContacts();
  }
  // Settings > Experimental Features > Delete all contacts (Meck-P4 port).
  // Empties the in-RAM contact table (BaseChatMesh::resetContacts is
  // protected) and saves the empty set. A chunked background save still in
  // progress is closed first, so it cannot later put an older list back.
  void purgeAllContacts() {
    if (_store->isSaveInProgress()) _store->finishSaveContacts();
    resetContacts();
    _store->saveContacts(this);
  }
  void saveMainIdentity() {
    _store->saveMainIdentity(self_id);
  }

  // "Heard by" repeat data for a sent message (for the repeat overlay). Finds the
  // sent-track matching 'payload' and copies up to 'max_src' echo sources into the
  // caller's buffers. Returns total repeat_count (0 if not/no longer tracked).
  // out_hash receives out_count * out_bph bytes; out_snr receives out_count values.
  uint8_t getHeardBy(const uint8_t* payload, uint16_t payload_len,
                     uint8_t& out_bph, uint8_t& out_count,
                     uint8_t* out_hash, int8_t* out_snr, uint8_t max_src) const;

  // Fingerprint of the most-recently tracked send (channel message). The UI calls
  // this right after a send to tag the displayed bubble, so getHeardBy can later
  // match it. Returns false if there is no active recent send.
  bool getLastSentFingerprint(uint8_t* out) const;

private:
  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  size_t writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  // Everything else filed by channel number, after channel idx has gone and
  // channels idx + 1 to total - 1 have moved down a slot: notification
  // setting, tone, messages waiting for the app, and saved messages. Pass
  // total = idx + 1 when no other channel moved.
  void channelRemoved(int idx, int total);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
#if defined(MECK_OFFLINE_QUEUE_PSRAM)
  void initOfflineQueue();
#endif
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
#if defined(BLE_PIN_CODE) || defined(MECK_WIFI_COMPANION)
  bool handleAppCliCommand(const char* command, char* reply);   // app command line (message 66)
#endif
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  DataStore* _store;
  NodePrefs _prefs;
  VoiceRawHandler _voiceHandler = nullptr;
  VoiceEnvelopeHandler _voiceEnvHandler = nullptr;
  mutable bool _forceNextImport = false;
  bool _deferSaves = false;
  unsigned long _lastUserInput = 0;  // millis() of last keypress -- defer saves until idle
  uint32_t _rx_count_baseline = 0;   // baseline for RX packet counter (radio page); RAM only
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ
  BaseSerialInterface *_serial;
  AbstractUITask* _ui;

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
#ifdef MECK_BLE_SLOW_INTERVAL
  ContactInfo _iter_pending;   // contact that found the send queue full; sent first next time
  bool _iter_has_pending;
#endif
  bool _cli_rescue;
  char cli_command[80];
  uint8_t app_target_ver;
#ifdef MECK_WATCH_EXT
  bool _meck_client;   // current client sent CMD_MECK_HELLO (Garmin watch); cleared on CMD_APP_START
#endif
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;
  unsigned long _nextContactSaveDue;   // ESP32 chunked save: next scheduled flush (0 = unscheduled)

  TransportKey send_scope;
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)

  // --- Region scope resolution for incoming channel messages (display only) ---
  // A received scoped flood/direct packet carries a one-way transport code. We match
  // it against this fixed candidate list, whose keys are precomputed once at boot in
  // initScopeKeys(). resolveScopeIndex() returns an index into SCOPE_NAMES, 0xFF for
  // unscoped packets, or 0xFE for scoped-but-unmatched. Result is held in RAM only
  // (per-message), never persisted.
  static const uint8_t SCOPE_COUNT = 28;
  static const char* const SCOPE_NAMES[SCOPE_COUNT];
  TransportKey _scope_keys[SCOPE_COUNT];
  void initScopeKeys();
  uint8_t resolveScopeIndex(const mesh::Packet* pkt) const;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
#if defined(MECK_OFFLINE_QUEUE_PSRAM)
  // The queue is held in PSRAM (allocated in begin() by initOfflineQueue())
  // and used as a circular buffer, as on the MeshCore fork's T-Beam 1W2
  // builds. Internal memory cannot hold a 1,024-slot queue.
  int offline_queue_head;   // index of the oldest queued frame
  Frame* offline_queue;
#else
  Frame offline_queue[OFFLINE_QUEUE_SIZE];
#endif

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    ContactInfo* contact;
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  // Device-side tracked DM sends with app-style retries:
  //   no path set  -> 3 attempts, all flood
  //   path set     -> 5 attempts: 4 direct on the set path, then path reset
  //                   and a final flood attempt
  // Each attempt is a real transmit with the attempt counter bumped, so each
  // has its own expected ack (the attempt bits are inside the ack hash).
  // Session only -- a reboot abandons any in-flight sequence.
  #define MAX_PENDING_DM_SENDS 4
  struct PendingDMSend {
    bool active;
    uint8_t attempt;                    // attempts sent so far (1-based)
    uint8_t total;                      // planned attempts (3 or 5)
    uint8_t contact_pub[PUB_KEY_SIZE];  // recipient (idx can shift, pub key cannot)
    uint32_t timestamp;                 // original msg timestamp, reused per attempt
    uint32_t send_ref;                  // UI handle (= attempt-1 expected ack)
    uint32_t acks[5];                   // expected ack per attempt
    unsigned long deadline;             // futureMillis() for the current attempt
    char text[MAX_TEXT_LEN + 1];        // raw text kept for resends
  };
  PendingDMSend pending_dm[MAX_PENDING_DM_SENDS];
  void sweepPendingDMSends();
  void resolvePendingDMSend(uint32_t ack);

  #ifndef ADVERT_PATH_TABLE_SIZE
    #define ADVERT_PATH_TABLE_SIZE   1000
  #endif
  AdvertPath* advert_paths;  // PSRAM-allocated in begin(), size = ADVERT_PATH_TABLE_SIZE

  // Rx Log ring buffer (PSRAM-allocated in begin(), size RXLOG_SIZE). RAM only.
  RxLogEntry* _rxlog;
  int _rxlog_head;   // index where the next entry will be written
  int _rxlog_count;  // number of valid entries (<= RXLOG_SIZE)

    // Sent message repeat tracking
  #define SENT_TRACK_SIZE          4
  #define SENT_FINGERPRINT_SIZE    12
  #define SENT_TRACK_EXPIRY_MS     600000  // keep heard-by viewable for 10 minutes
  #define SENT_ECHO_MAX            8       // distinct "heard by" repeaters stored per send
  struct SentMsgTrack {
    uint8_t fingerprint[SENT_FINGERPRINT_SIZE];
    uint8_t repeat_count;
    unsigned long sent_millis;
    bool active;
    // "Heard by": which repeaters re-flooded this message and how well we heard
    // each. Captured from the first hop of each echo packet in filterRecvFloodPacket.
    uint8_t echo_bph;                       // bytes-per-hop of stored hashes (1 or 2)
    uint8_t echo_count;                     // distinct repeaters recorded (<= SENT_ECHO_MAX)
    uint8_t echo_hash[SENT_ECHO_MAX * 2];   // first-hop hash of each source
    int8_t  echo_snr[SENT_ECHO_MAX];        // SNR (quarter-dB) heard from each source
  };
  SentMsgTrack _sent_track[SENT_TRACK_SIZE];
  int _sent_track_idx;  // next slot in circular buffer
  int _admin_contact_idx;  // contact index for active admin session (-1 if none)

  // Discovery scan state
  DiscoveredNode _discovered[MAX_DISCOVERED_NODES];
  int _discoveredCount;
  bool _discoveryActive;
  unsigned long _discoveryTimeout;
  uint32_t _discoveryTag;      // random correlation tag for active discovery
};

extern MyMesh the_mesh;