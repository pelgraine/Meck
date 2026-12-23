#pragma once
// Tailscale over the board's own 4G modem, using MicroLink (lib/microlink, MIT).
// Joins your tailnet and serves the repeater's admin page there.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MTS_ROWS   8
#define MTS_NOTES 12

typedef struct {
  char heading[120];                                     // what to do now
  char address[48];                                      // page address, or blank
  char link[260];                                        // login link, or blank
  struct { const char* name; char value[40]; } row[MTS_ROWS];
  char note[MTS_NOTES][130];                             // latest messages, oldest first
  int notes;
} mts_status_t;

void mtsStart(void);                    // call once, at the end of setup()
void mtsStatus(mts_status_t* out);      // everything the home screen shows
bool mtsChanged(void);                  // true once after each new message
void mtsSetBattery(int millivolts, int milliamps);   // milliamps < 0: going out
void mtsSerial(void);                   // typed commands: report, key, restore

// ---- For the main loop: the web pages never touch the mesh themselves ----
typedef enum { MTS_ASK_LOGIN = 1, MTS_ASK_STATUS, MTS_ASK_COMMAND } mts_ask_t;
bool mtsAsked(mts_ask_t* kind, char** in, char** out, size_t* len);  // something to answer?
void mtsAnswered(void);                 // the answer is in *out
void mtsEnable(bool on);                // 4G and Tailscale. The modem loses power when off
bool mtsIsOff(void);                    // the modem is really off
void mtsLogout(void);                   // the password changed: end every login
void mtsAdminSeed(const uint8_t* seed, size_t len);   // random bytes for the login cookies
uint32_t mtsNewTime(void);              // UTC seconds, once after each clock sync, else 0
bool mtsTimeZone(int* minutes);         // ahead of UTC, as the phone network gave it. False: not known
bool mtsLine(char* line);               // a typed line that isn't one of the commands above

// ---- Between meck_tailscale.c and the admin page ----
struct httpd_req;
bool mtsVisitor(struct httpd_req* req, const char** path);   // came in over Tailscale?
void mtsNote(const char* text);
void mtsNetJson(char* out, size_t len, const char* path);
void mtsAdminRegister(void* server);

// Provided by board_hw.cpp
void mtsHwModemPower(bool on);
void mtsHwModemKey(bool on);
int  mtsHwRead(void);                   // next typed character, or -1
void mtsHwWrite(const char* s, size_t n);

#ifdef __cplusplus
}
#endif
