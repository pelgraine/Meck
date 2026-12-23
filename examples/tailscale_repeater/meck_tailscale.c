// Tailscale over the board's own 4G modem. See meck_tailscale.h.
//
// Meck's ModemManager must be off in this build: both use the modem's wires.

#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "ml_build_config.h"   // before the other MicroLink headers: they depend on it
#include "microlink.h"
#include "microlink_internal.h"
#include "ml_at_validate.h"
#include "ml_cellular.h"

#include "meck_tailscale.h"
#include "meck_tailscale_text.h"

#include "esp_netif_sntp.h"

static uint32_t now_s(void) { return (uint32_t)(esp_timer_get_time() / 1000000); }
static void wait_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

static void print(const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 1) n = sizeof(line) - 1;
    if (n > 0) mtsHwWrite(line, n);
}

// ---------------------------------------------------------------------------
// Messages. ev() keeps a line for the screen and the report. MicroLink's own log
// is kept for the report only.
// ---------------------------------------------------------------------------
#define LOG_LINES 300
#define LOG_WIDTH 168
static char (*s_log)[LOG_WIDTH];
static atomic_uint s_logNext;

static int logHook(const char *fmt, va_list ap) {
    char line[LOG_WIDTH];
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    if (s_log) strlcpy(s_log[atomic_fetch_add(&s_logNext, 1) % LOG_LINES], line, LOG_WIDTH);
    return n;
}

#define EVENTS 60
static struct { uint32_t t; char text[110]; } s_ev[EVENTS];
static atomic_uint s_evNext;

static atomic_bool s_changed;
static void screenChanged(void) { s_changed = true; }

static void ev(const char *fmt, ...) {
    unsigned i = atomic_fetch_add(&s_evNext, 1) % EVENTS;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_ev[i].text, sizeof(s_ev[i].text), fmt, ap);
    va_end(ap);
    s_ev[i].t = now_s();
    screenChanged();
}

static char s_notice[120];   // shown at the top of the screen in place of the address

// Something basic is wrong: say so and wait for ever, change nothing
static void stopHere(const char *what, esp_err_t err) {
    snprintf(s_notice, sizeof(s_notice), "STOPPED: %s (%s). Nothing was erased.",
             what, esp_err_to_name(err));
    screenChanged();
    for (;;) wait_ms(10000);
}

// ---------------------------------------------------------------------------
// Modem power and battery. Timings as in Meck's ModemManager.
// ---------------------------------------------------------------------------
static void modemOff(void) {
    mtsHwModemKey(false);
    mtsHwModemPower(false);
}

static void modemPowerCycle(void) {
    modemOff();
    wait_ms(3000);
    mtsHwModemPower(true);
    wait_ms(600);
    mtsHwModemKey(true);
    wait_ms(100);
    mtsHwModemKey(false);
    wait_ms(1200);
    mtsHwModemKey(true);
    wait_ms(5000);
}

// Read by the main loop, because the gauge shares its wires with the keyboard
static atomic_int s_mv, s_ma;
void mtsSetBattery(int millivolts, int milliamps) { s_mv = millivolts; s_ma = milliamps; }

static void batteryText(char *out, size_t len, bool brief) {
    int mv = s_mv, ma = s_ma;
    if (mv > 0) {
        snprintf(out, len, "%d.%02d V, %d mA %s", mv / 1000, mv % 1000 / 10, abs(ma),
                 ma < 0 ? (brief ? "out" : "going out") : (brief ? "in" : "coming in"));
    } else {
        snprintf(out, len, "no reading");
    }
}

// ---------------------------------------------------------------------------
// The modem's own saved settings. MicroLink overwrites them, so the originals
// are kept from the first run and put back by "restore".
// ---------------------------------------------------------------------------
static struct { char type[12]; char apn[ML_AT_APN_MAX + 1]; auth_t auth; } s_orig;
static bool s_haveOrig;

static void loadOrig(void) {
    nvs_handle_t h;
    size_t len = sizeof(s_orig);
    if (nvs_open("maxtest", NVS_READONLY, &h) != ESP_OK) return;
    s_haveOrig = nvs_get_blob(h, "orig", &s_orig, &len) == ESP_OK && len == sizeof(s_orig);
    nvs_close(h);
}

static void readOrig(void) {
    char resp[512];
    ml_cellular_send_at_cmd("AT+CGDCONT?", resp, sizeof(resp), 5000);
    char full[ML_AT_APN_MAX + 1];
    if (!parseContext(resp, s_orig.type, sizeof(s_orig.type), full, sizeof(full))) {
        strcpy(s_orig.type, "IP");
        full[0] = 0;
    }
    strlcpy(s_orig.apn, full, sizeof(s_orig.apn));
    stripOperator(s_orig.apn);
    ml_cellular_send_at_cmd("AT+CGAUTH?", resp, sizeof(resp), 9000);
    parseAuth(resp, &s_orig.auth);

    nvs_handle_t h;
    esp_err_t err = nvs_open("maxtest", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "orig", &s_orig, sizeof(s_orig));
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) stopHere("the modem's settings could not be noted down", err);
    s_haveOrig = true;
    ev("Noted the modem's settings: APN %s, type %s, login type %d",
       s_orig.apn[0] ? s_orig.apn : "(blank)", s_orig.type, s_orig.auth.type);
}

// ---------------------------------------------------------------------------
// 4G connection
// ---------------------------------------------------------------------------
static ml_cellular_info_t s_modem;   // from the last time it connected
static int s_dials;

static esp_err_t modemStart(const char *apn) {
    ml_cellular_config_t cfg = {
        .tx_pin = CONFIG_ML_CELLULAR_TX_PIN,
        .rx_pin = CONFIG_ML_CELLULAR_RX_PIN,
        .baud_rate = 115200,
        .apn = apn,
    };
    esp_err_t err = ml_cellular_init(&cfg);
    ml_cellular_get_info(&s_modem);
    if (strncmp(s_modem.firmware, "+CGMR: ", 7) == 0)
        memmove(s_modem.firmware, s_modem.firmware + 7, strlen(s_modem.firmware + 7) + 1);
    return err;
}

// ---------------------------------------------------------------------------
// The time. First from the phone network, which also gives the time zone, as in
// Meck's ModemManager. This has to happen before 4G data starts, because the modem
// takes no commands after that. Then from the internet, checked again every 3 hours.
// ---------------------------------------------------------------------------
static atomic_bool s_newTime, s_haveZone;
static atomic_int s_zone;

uint32_t mtsNewTime(void) { return atomic_exchange(&s_newTime, false) ? (uint32_t)time(NULL) : 0; }

bool mtsTimeZone(int *minutes) {
    *minutes = s_zone;
    return s_haveZone;
}

static void loadZone(void) {   // the last one, for starts with 4G off
    nvs_handle_t h;
    int32_t z;
    if (nvs_open("maxtest", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_i32(h, "zone", &z) == ESP_OK) { s_zone = z; s_haveZone = true; }
    nvs_close(h);
}

static void networkTime(void) {
    char resp[128];
    uint32_t utc;
    int zone;
    for (int i = 0; i < 5; i++) {
        if (i) wait_ms(2000);
        ml_cellular_send_at_cmd("AT+CCLK?", resp, sizeof(resp), 3000);
        if (!parseClock(resp, &utc, &zone)) continue;
        struct timeval tv = { .tv_sec = utc };
        settimeofday(&tv, NULL);
        bool changed = !s_haveZone || s_zone != zone;
        s_zone = zone;
        s_haveZone = true;
        s_newTime = true;
        ev("Time from the phone network, UTC%c%d:%02d", zone < 0 ? '-' : '+', abs(zone) / 60, abs(zone) % 60);
        nvs_handle_t h;
        if (changed && nvs_open("maxtest", NVS_READWRITE, &h) == ESP_OK) {
            if (nvs_set_i32(h, "zone", zone) == ESP_OK) nvs_commit(h);
            nvs_close(h);
        }
        return;
    }
    ev("The phone network did not give the time");
}

static void internetTime(struct timeval *tv) {
    static bool said;
    s_newTime = true;
    if (!said) ev("Time from the internet");
    said = true;
}

static void timeStart(void) {
    static bool started;
    if (started) return;
    started = true;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = internetTime;
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) ev("Internet time could not start: %s", esp_err_to_name(err));
}

static bool linkUp(void) {
    ev("Turning the modem on");
    modemPowerCycle();
    esp_err_t err = modemStart(s_haveOrig && s_orig.apn[0] ? s_orig.apn : NULL);
    if (err == ESP_OK) {
        ev("Modem %s, network %s, signal %d dBm", s_modem.model,
           s_modem.operator_name[0] ? s_modem.operator_name : "(no name)", s_modem.rssi_dbm);
        if (!s_haveOrig) {
            readOrig();
            if (s_orig.apn[0] && ml_at_valid_apn(s_orig.apn)) {
                ml_cellular_deinit();
                err = modemStart(s_orig.apn);
            }
        }
    }
    if (err != ESP_OK) {
        ev("Modem not ready: %s (model %s, SIM %s, network %s)", esp_err_to_name(err),
           s_modem.model[0] ? s_modem.model : "no answer", s_modem.sim_ready ? "ok" : "not ready",
           s_modem.registered ? "found" : "not found");
        ml_cellular_deinit();
        return false;
    }

    networkTime();
    ev("Connecting 4G data");
    err = ml_cellular_connect();
    s_dials++;
    if (err != ESP_OK) {
        ev("No 4G data by either method: %s", esp_err_to_name(err));
        ml_cellular_deinit();
        return false;
    }
    ev("4G data is on, by the %s method",
       ml_cellular_get_data_mode() == ML_DATA_MODE_PPP ? "fast" : "slow");
    return true;
}

static const char *methodText(void) {
    switch (ml_cellular_get_data_mode()) {
        case ML_DATA_MODE_PPP:       return "fast";
        case ML_DATA_MODE_AT_SOCKET: return "slow";
        default:                     return "none";
    }
}

// ---------------------------------------------------------------------------
// Tailscale (MicroLink). Only the main task starts and stops it; the page and
// the report hold s_mlLock while they look at it.
// ---------------------------------------------------------------------------
static microlink_t *s_ml;
static SemaphoreHandle_t s_mlLock;
static char s_key[128];          // typed key, in memory only
static char s_address[16];       // this device's Tailscale address
static char s_link[MICROLINK_AUTH_URL_MAX];   // login link, blank when not needed
static uint32_t s_joinedAt;      // seconds after start, 0 = never
static const char *s_login = "not joined";
static bool s_linkShown;
static int s_drops;
static atomic_int s_pages, s_refused;
static volatile bool s_wantKey, s_wantRestore;

static bool vpnUp(void) {
    microlink_config_t cfg = {
        .auth_key = s_key,
        .device_name = TAILSCALE_NAME,
        .enable_derp = true, .enable_stun = true, .enable_disco = true,
        .max_peers = CONFIG_ML_MAX_PEERS,
    };
    microlink_t *ml = microlink_init(&cfg);
    if (!ml) { ev("MicroLink could not start (memory?)"); return false; }
    esp_err_t err = microlink_start(ml);
    if (err != ESP_OK) {
        ev("MicroLink could not start: %s", esp_err_to_name(err));
        microlink_destroy(ml);
        return false;
    }
    xSemaphoreTake(s_mlLock, portMAX_DELAY);
    s_ml = ml;
    xSemaphoreGive(s_mlLock);
    ev("Contacting Tailscale");
    return true;
}

static void vpnDown(void) {
    xSemaphoreTake(s_mlLock, portMAX_DELAY);
    microlink_t *ml = s_ml;
    s_ml = NULL;
    xSemaphoreGive(s_mlLock);
    if (!ml) return;
    for (int i = 0; i < 4 && microlink_stop(ml) == ESP_ERR_TIMEOUT; i++) {}
    microlink_destroy(ml);
}

static void showLink(void) {
    char url[MICROLINK_AUTH_URL_MAX];
    if (microlink_get_auth_url(s_ml, url, sizeof(url)) != ESP_OK || strcmp(url, s_link) == 0) return;
    strlcpy(s_link, url, sizeof(s_link));
    screenChanged();
}

typedef enum { END_LOST, END_KEY, END_RESTORE, END_OFF } end_t;

static atomic_bool s_enabled = true, s_isOff;
void mtsEnable(bool on) { s_enabled = on; if (on) s_isOff = false; screenChanged(); }
bool mtsIsOff(void) { return s_isOff; }

// Watches the connection until it is lost or something is typed
static end_t watch(void) {
    microlink_state_t last = ML_STATE_IDLE;
    uint32_t badSince = 0, shown = 0;
    for (;;) {
        wait_ms(500);
        if (s_wantRestore) return END_RESTORE;
        if (s_wantKey) return END_KEY;
        if (!s_enabled) return END_OFF;

        microlink_state_t st = microlink_get_state(s_ml);
        uint32_t t = now_s();
        if (st != last) {
            if (st == ML_STATE_NEEDS_LOGIN) {
                ev("Waiting for you to sign in with the link");
                s_linkShown = true;
                showLink();
                shown = t;
            } else if (st == ML_STATE_CONNECTED) {
                microlink_ip_to_str(microlink_get_vpn_ip(s_ml), s_address);
                if (!s_joinedAt) {
                    s_joinedAt = t;
                    s_login = s_key[0] ? "typed key" : s_linkShown ? "login link" : "remembered";
                    ev("Joined Tailscale (login: %s)", s_login);
                } else {
                    ev("Tailscale is connected again");
                }
                s_link[0] = 0;
                screenChanged();
            } else if (st == ML_STATE_RECONNECTING && !s_joinedAt) {
                ev("Tailscale could not be reached yet, trying again");
            } else if (st == ML_STATE_RECONNECTING) {
                s_drops++;
                ev("Tailscale connection dropped, trying again");
            } else if (st == ML_STATE_AUTH_FAILED) {
                ev("Tailscale refused the login, or this device needs approving in the admin console");
            }
            last = st;
        }
        if (st == ML_STATE_NEEDS_LOGIN && t - shown >= 60) { showLink(); shown = t; }

        // Start over if 4G has gone, or if Tailscale has been out for 5 minutes
        ml_cellular_state_t cell = ml_cellular_get_state();
        bool link = cell == ML_CELL_STATE_PPP_CONNECTED || cell == ML_CELL_STATE_DATA_CONNECTED;
        bool ok = link && (st == ML_STATE_CONNECTED || st == ML_STATE_NEEDS_LOGIN ||
                           st == ML_STATE_AUTH_FAILED);
        if (ok) { badSince = 0; continue; }
        if (!badSince) badSince = t ? t : 1;
        if (t - badSince >= (link ? 300 : 15)) {
            ev(link ? "No Tailscale for 5 minutes, starting the modem again"
                    : "4G connection lost, starting the modem again");
            return END_LOST;
        }
    }
}

// ---------------------------------------------------------------------------
// The page
// ---------------------------------------------------------------------------
static bool ip4Of(const struct sockaddr_storage *ss, uint32_t *ip) {
    if (ss->ss_family == AF_INET) {
        *ip = ntohl(((const struct sockaddr_in *)ss)->sin_addr.s_addr);
        return true;
    }
    if (ss->ss_family == AF_INET6) {   // an IPv4 visitor on a dual socket
        const uint8_t *a = (const uint8_t *)&((const struct sockaddr_in6 *)ss)->sin6_addr;
        static const uint8_t mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
        if (memcmp(a, mapped, 12) != 0) return false;
        *ip = ((uint32_t)a[12] << 24) | (a[13] << 16) | (a[14] << 8) | a[15];
        return true;
    }
    return false;
}

// True if this visitor came in over Tailscale. *path says how they are connected.
static bool visitor(httpd_req_t *req, const char **path) {
    struct sockaddr_storage ss;
    socklen_t sl = sizeof(ss);
    uint32_t mine = 0, theirs = 0;
    int fd = httpd_req_to_sockfd(req);
    if (getsockname(fd, (struct sockaddr *)&ss, &sl) == 0) ip4Of(&ss, &mine);
    sl = sizeof(ss);
    if (getpeername(fd, (struct sockaddr *)&ss, &sl) == 0) ip4Of(&ss, &theirs);

    uint32_t vpn = 0;
    *path = "not known";
    xSemaphoreTake(s_mlLock, portMAX_DELAY);
    if (s_ml) {
        vpn = microlink_get_vpn_ip(s_ml);
        int n = microlink_get_peer_count(s_ml);
        microlink_peer_info_t p;
        for (int i = 0; i < n; i++) {
            if (microlink_get_peer_info(s_ml, i, &p) == ESP_OK && p.vpn_ip == theirs) {
                *path = p.direct_path ? "direct" : "relayed";
            }
        }
    }
    xSemaphoreGive(s_mlLock);

    if (vpn && mine == vpn) return true;
    s_refused++;
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Only available over Tailscale");
    return false;
}

bool mtsVisitor(struct httpd_req *req, const char **path) {
    if (!visitor(req, path)) return false;
    if (strcmp(req->uri, "/") == 0 && s_pages++ == 0) ev("The admin page was opened (%s)", *path);
    return true;
}
void mtsNote(const char *text) { ev("%s", text); }

void mtsNetJson(char *out, size_t len, const char *path) {
    uint64_t bu, bd;
    ml_cellular_get_bytes(&bu, &bd);
    snprintf(out, len, "{\"path\":\"%s\",\"method\":\"%s\",\"sent\":%llu,\"got\":%llu,\"drops\":%d}",
             path, methodText(), (unsigned long long)bu, (unsigned long long)bd, s_drops);
}

static void pageStart(void) {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.lru_purge_enable = true;
    httpd_handle_t h;
    esp_err_t err = httpd_start(&h, &cfg);
    if (err != ESP_OK) { ev("The page could not start: %s", esp_err_to_name(err)); return; }
    mtsAdminRegister(h);
}

// ---------------------------------------------------------------------------
// The report. Addresses, links and long keys are blanked in the log lines.
// ---------------------------------------------------------------------------
static bool isPpp(esp_netif_t *n, void *arg) {
    const char *d = esp_netif_get_desc(n);
    return d && strcmp(d, "ml_ppp") == 0;
}

static const char *resetText(void) {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_EXT:     return "reset button";
        case ESP_RST_SW:      return "software";
        case ESP_RST_USB:     return "USB";
        case ESP_RST_PANIC:   return "CRASH";
        case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "CRASH (watchdog)";
        case ESP_RST_BROWNOUT: return "LOW VOLTAGE";
        default:              return "other";
    }
}

static void report(void) {
    char a[64], b[24], c[24];
    uint64_t bu, bd;
    print("\n===== START (copy from here) =====\n");
    print("%s, built %s %s\n", FIRMWARE_VERSION, __DATE__, __TIME__);
    durationText(a, sizeof(a), now_s());
    print("Running for: %s. Last restart: %s (%d)\n", a, resetText(), (int)esp_reset_reason());
    print("Modem: %s, firmware %s\n", s_modem.model[0] ? s_modem.model : "no answer", s_modem.firmware);
    print("Network: %s, signal %d dBm when it connected\n", s_modem.operator_name, s_modem.rssi_dbm);
    print("APN: %s, type %s, login type %d (before the test)\n",
           s_haveOrig ? (s_orig.apn[0] ? s_orig.apn : "(blank)") : "(not read)",
           s_orig.type, s_orig.auth.type);

    esp_netif_ip_info_t ip;
    esp_netif_t *ppp = esp_netif_find_if(isPpp, NULL);
    const char *carrier = "not known";
    if (ppp && esp_netif_get_ip_info(ppp, &ip) == ESP_OK && ip.ip.addr)
        carrier = isPrivate(ntohl(ip.ip.addr)) ? "private" : "public";
    print("4G method: %s. Address from the carrier: %s. Times connected: %d\n",
           methodText(), carrier, s_dials);

    xSemaphoreTake(s_mlLock, portMAX_DELAY);
    if (s_ml) {
        int n = microlink_get_peer_count(s_ml), direct = 0;
        microlink_peer_info_t p;
        for (int i = 0; i < n; i++)
            if (microlink_get_peer_info(s_ml, i, &p) == ESP_OK && p.direct_path) direct++;
        print("Tailscale: %s. Other devices: %d, direct: %d\n",
               microlink_is_connected(s_ml) ? "connected" : "NOT connected", n, direct);
        print("Relay in use: %u. Relays:", s_ml->derp_home_region);
        for (int i = 0; i < s_ml->derp_region_count; i++)
            print(" %u=%s", s_ml->derp_regions[i].region_id, s_ml->derp_regions[i].code);
        print("\n");
    } else {
        print("Tailscale: not running\n");
    }
    xSemaphoreGive(s_mlLock);
    if (s_joinedAt) print("Joined %lu s after start, login: %s. Drops since: %d\n",
                           (unsigned long)s_joinedAt, s_login, s_drops);
    else            print("Never joined since start\n");

    print("Page: opened %d times, refused %d times\n", (int)s_pages, (int)s_refused);
    ml_cellular_get_bytes(&bu, &bd);
    sizeText(b, sizeof(b), bu);
    sizeText(c, sizeof(c), bd);
    print("Data since start: %s sent, %s received\n", b, c);
    batteryText(a, sizeof(a), false);
    print("Battery: %s\n", a);
    print("Free memory: %u KB (lowest %u KB), PSRAM %u KB\n",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    nvs_stats_t ns;
    if (nvs_get_stats(NULL, &ns) == ESP_OK)
        print("Saved-settings space: %u of %u free\n", (unsigned)ns.free_entries, (unsigned)ns.total_entries);

    print("--- What happened ---\n");
    unsigned next = s_evNext;
    for (unsigned i = next > EVENTS ? next - EVENTS : 0; i < next; i++) {
        print("%4lu s  %s\n", (unsigned long)s_ev[i % EVENTS].t, s_ev[i % EVENTS].text);
        wait_ms(5);
    }

    // Everything if it never joined, otherwise warnings and errors only
    print("--- %s ---\n", s_joinedAt ? "Warnings" : "Full log");
    unsigned end = s_logNext;
    for (unsigned i = end > LOG_LINES ? end - LOG_LINES : 0; i < end; i++) {
        char line[LOG_WIDTH];
        strlcpy(line, s_log[i % LOG_LINES], sizeof(line));
        if (s_joinedAt && line[0] != 'W' && line[0] != 'E') continue;
        blankPrivate(line);
        line[strcspn(line, "\r\n")] = 0;
        print("%s\n", line);
        wait_ms(5);
    }
    print("===== END (copy to here) =====\n\n");
}

// ---------------------------------------------------------------------------
// Typed commands
// ---------------------------------------------------------------------------
void mtsSerial(void) {
    static char line[sizeof(s_key) > 160 ? sizeof(s_key) : 160];
    static size_t n;
    static bool wantKey;
    for (int c; (c = mtsHwRead()) >= 0;) {
        if (c == 8 || c == 127) {
            if (n) { n--; print("\b \b"); }
            continue;
        }
        if (c != '\r' && c != '\n') {
            if (c >= ' ' && c < 127 && n < sizeof(line) - 1) {
                line[n++] = c;
                print("%c", wantKey ? '*' : c);
            }
            continue;
        }
        if (n == 0 && c == '\r' && !wantKey) { line[0] = 0; mtsLine(line); }   // a blank line ends "region load"
        if (n == 0) continue;
        line[n] = 0;
        n = 0;
        print("\n");
        if (wantKey) {
            wantKey = false;
            if (strncmp(line, "tskey-auth-", 11) != 0) {
                print("That doesn't look like a Tailscale auth key (they start with tskey-auth-). Nothing changed.\n");
            } else {
                strlcpy(s_key, line, sizeof(s_key));
                s_wantKey = true;
                print("Trying the key. This can take a minute or two. The screen shows how it goes.\n");
            }
            memset(line, 0, sizeof(line));
        } else if (strcmp(line, "report") == 0) {
            report();
        } else if (strcmp(line, "key") == 0) {
            wantKey = true;
            print("Paste the Tailscale key and press Enter. Only stars are shown, and it isn't saved.\n");
        } else if (strcmp(line, "restore") == 0) {
            s_wantRestore = true;
            print("Putting the modem's settings back. This can take a few minutes. Wait for DONE on the screen.\n");
        } else if (mtsLine(line)) {
        } else {
            print("Commands: report, key, restore\n");
        }
    }
}

// ---------------------------------------------------------------------------
// restore: puts the modem's own settings back and switches it off
// ---------------------------------------------------------------------------
static bool atOk(const char *cmd) {
    char resp[256];
    return ml_cellular_send_at_cmd(cmd, resp, sizeof(resp), 9000) > 0 && strstr(resp, "OK");
}

static bool restoreModem(void) {
    if (!s_haveOrig) return true;   // never read, so never changed
    modemPowerCycle();
    if (modemStart(NULL) != ESP_OK) { ml_cellular_deinit(); return false; }

    char cmd[256], resp[512], type[12] = "", apn[ML_AT_APN_MAX + 1] = "";
    auth_t auth;
    atOk("AT+CGACT=0,1");
    snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"%s\",\"%s\"", s_orig.type, s_orig.apn);
    bool ok = atOk(cmd);
    if (s_orig.auth.type == 0) strcpy(cmd, "AT+CGAUTH=1,0");
    else snprintf(cmd, sizeof(cmd), "AT+CGAUTH=1,%d,\"%s\",\"%s\"",   // password first on this modem
                  s_orig.auth.type, s_orig.auth.pass, s_orig.auth.user);
    ok = atOk(cmd) && ok;

    ml_cellular_send_at_cmd("AT+CGDCONT?", resp, sizeof(resp), 5000);
    parseContext(resp, type, sizeof(type), apn, sizeof(apn));
    stripOperator(apn);
    ml_cellular_send_at_cmd("AT+CGAUTH?", resp, sizeof(resp), 9000);
    parseAuth(resp, &auth);
    ev("Modem now has: APN %s, type %s, login type %d", apn[0] ? apn : "(blank)", type, auth.type);
    ok = ok && auth.type == s_orig.auth.type && (!s_orig.apn[0] || strcmp(apn, s_orig.apn) == 0);

    atOk("AT+CPOF");
    wait_ms(3000);
    ml_cellular_deinit();
    return ok;
}

static void restoreAndStop(void) {
    for (;;) {
        s_wantRestore = false;
        strcpy(s_notice, "Putting the modem's settings back. Wait for DONE here.");
        screenChanged();
        bool ok = restoreModem();
        modemOff();
        strcpy(s_notice, ok ? "DONE. The modem's settings are back and it is off. You can write your backup back now."
                            : "NOT DONE. The modem's settings could not be put back. Type restore to try again.");
        print("%s\n", s_notice);
        ev(ok ? "The modem's settings are back" : "The modem's settings could not be put back");
        while (!s_wantRestore) wait_ms(200);
    }
}

// ---------------------------------------------------------------------------
// What the home screen shows
// ---------------------------------------------------------------------------
bool mtsChanged(void) { return atomic_exchange(&s_changed, false); }

void mtsStatus(mts_status_t *s) {
    memset(s, 0, sizeof(*s));
    if (s_notice[0]) {
        strlcpy(s->heading, s_notice, sizeof(s->heading));
    } else if (!s_enabled) {
        strcpy(s->heading, "4G is off, so the admin page is too. Turn it on in Settings.");
    } else if (s_link[0]) {
        strcpy(s->heading, "Open this link and sign in, to add this repeater to Tailscale:");
        strlcpy(s->link, s_link, sizeof(s->link));
    } else if (s_address[0]) {
        strcpy(s->heading, "On your phone, with Tailscale on, open:");
        snprintf(s->address, sizeof(s->address), "http://%s/", s_address);
    } else {
        strcpy(s->heading, "Connecting. This can take a minute.");
    }

    bool running, up;
    xSemaphoreTake(s_mlLock, portMAX_DELAY);
    running = s_ml != NULL;
    up = running && microlink_is_connected(s_ml);
    xSemaphoreGive(s_mlLock);

    uint64_t bu, bd;
    ml_cellular_get_bytes(&bu, &bd);
    int i = 0;
    s->row[i].name = "Running";
    durationText(s->row[i++].value, sizeof(s->row[0].value), now_s());
    s->row[i].name = "4G";
    snprintf(s->row[i++].value, sizeof(s->row[0].value), "%s", running ? methodText() : "not connected");
    s->row[i].name = "Tailscale";
    strcpy(s->row[i++].value, up ? "connected" : "not connected");
    s->row[i].name = "Drops";
    snprintf(s->row[i++].value, sizeof(s->row[0].value), "%d", s_drops);
    s->row[i].name = "Page loads";
    snprintf(s->row[i++].value, sizeof(s->row[0].value), "%d", (int)s_pages);
    s->row[i].name = "Sent";
    sizeText(s->row[i++].value, sizeof(s->row[0].value), bu);
    s->row[i].name = "Received";
    sizeText(s->row[i++].value, sizeof(s->row[0].value), bd);
    s->row[i].name = "Battery";
    batteryText(s->row[i++].value, sizeof(s->row[0].value), true);

    unsigned next = s_evNext;
    for (unsigned e = next > MTS_NOTES ? next - MTS_NOTES : 0; e < next; e++)
        snprintf(s->note[s->notes++], sizeof(s->note[0]), "%lu s  %s",
                 (unsigned long)s_ev[e % EVENTS].t, s_ev[e % EVENTS].text);
}

// ---------------------------------------------------------------------------
static void tailscaleTask(void *arg) {
    s_log = heap_caps_calloc(LOG_LINES, LOG_WIDTH, MALLOC_CAP_SPIRAM);
    if (!s_log) stopHere("no PSRAM found", ESP_ERR_NO_MEM);
    esp_log_set_vprintf(logHook);
    loadOrig();
    loadZone();
    screenChanged();
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK) stopHere("the network could not start", err);
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) stopHere("the network could not start", err);
    pageStart();

    uint32_t pause = 30;
    for (;;) {
        if (s_wantRestore) restoreAndStop();
        if (!s_enabled) {
            modemOff();
            s_address[0] = s_link[0] = 0;
            s_isOff = true;
            ev("4G is off");
            while (!s_enabled && !s_wantRestore) wait_ms(100);
            pause = 30;
            continue;
        }
        if (!linkUp()) {
            modemOff();
            ev("Trying again in %lu s", (unsigned long)pause);
            for (uint32_t i = 0; i < pause * 5 && !s_wantRestore && s_enabled; i++) wait_ms(200);
            pause = pause < 150 ? pause * 2 : 300;
            continue;
        }
        pause = 30;
        timeStart();
        end_t why = END_KEY;
        while (why == END_KEY) {
            s_wantKey = false;
            why = vpnUp() ? watch() : END_LOST;
            vpnDown();
        }
        ml_cellular_deinit();
        if (why == END_LOST) wait_ms(5000);
    }
}

void mtsStart(void) {
    s_mlLock = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCore(tailscaleTask, "tailscale", 10240, NULL, 1, NULL, 0);
}
