#pragma once
// Text helpers for main.c, kept apart so they can be tested on a computer

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int type; char user[52]; char pass[52]; } auth_t;

// Copies the next "quoted" text on this line. Returns where it ended, or NULL.
static const char *quoted(const char *p, char *out, size_t len) {
    const char *eol = p + strcspn(p, "\r\n");
    const char *a = memchr(p, '"', eol - p);
    if (!a) return NULL;
    const char *b = memchr(a + 1, '"', eol - a - 1);
    if (!b || (size_t)(b - a) > len) return NULL;
    memcpy(out, a + 1, b - a - 1);
    out[b - a - 1] = 0;
    return b + 1;
}

// +CGDCONT: 1,"IP","example.apn","0.0.0.0",0,0
static bool parseContext(const char *resp, char *type, size_t typeLen, char *apn, size_t apnLen) {
    const char *p = strstr(resp, "+CGDCONT: 1,");
    if (!p) return false;
    p = quoted(p, type, typeLen);
    return p && quoted(p, apn, apnLen);
}

// The network can add ".mnc001.mcc001.gprs" to the name. That part isn't ours.
static void stripOperator(char *apn) {
    char *p = strstr(apn, ".mnc");
    if (!p) p = strstr(apn, ".MNC");
    if (p) *p = 0;
}

// +CGAUTH: 1,0   or   +CGAUTH: 1,1,"user","password"
static void parseAuth(const char *resp, auth_t *a) {
    memset(a, 0, sizeof(*a));
    const char *p = strstr(resp, "+CGAUTH: 1,");
    if (!p) return;
    p += 11;
    a->type = atoi(p);
    p = quoted(p, a->user, sizeof(a->user));
    if (p) quoted(p, a->pass, sizeof(a->pass));
}

// +CCLK: "26/12/23,14:30:05+44"   local time, then the zone in quarter hours
// False if the modem has not had the time from the network yet
static bool parseClock(const char *resp, uint32_t *utc, int *zoneMinutes) {
    const char *p = strstr(resp, "+CCLK:");
    int y, mo, d, h, mi, s, q, n = 0;
    char sign;
    if (!p || sscanf(p, "+CCLK: \"%d/%d/%d,%d:%d:%d%c%d%n", &y, &mo, &d, &h, &mi, &s, &sign, &q, &n) != 8 || !n) return false;
    if (y < 24 || y > 50 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) return false;
    if ((sign != '+' && sign != '-') || q < 0 || q > 56) return false;
    if (sign == '-') q = -q;
    // Days since 1970, counting years from March
    int yy = 2000 + y - (mo <= 2), m = mo + (mo > 2 ? -3 : 9);
    int32_t days = 365 * yy + yy / 4 - yy / 100 + yy / 400 + (153 * m + 2) / 5 + d - 1 - 719468;
    *zoneMinutes = q * 15;
    *utc = (uint32_t)days * 86400u + h * 3600 + mi * 60 + s - q * 900;
    return true;
}

static void durationText(char *out, size_t len, uint32_t s) {
    if (s < 60)        snprintf(out, len, "%lu s", (unsigned long)s);
    else if (s < 3600) snprintf(out, len, "%lu min %lu s", (unsigned long)(s / 60), (unsigned long)(s % 60));
    else               snprintf(out, len, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
}

static void sizeText(char *out, size_t len, uint64_t bytes) {
    if (bytes < 1000000) snprintf(out, len, "%.1f KB", bytes / 1000.0);
    else                 snprintf(out, len, "%.2f MB", bytes / 1000000.0);
}

static bool isPrivate(uint32_t ip) {
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 22) == (0x64400000u >> 22);
}

// Blanks IP addresses, links and long keys in a log line, in place
static void blankPrivate(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (strncmp(r, "http://", 7) == 0 || strncmp(r, "https://", 8) == 0) {
            r += strcspn(r, " \r\n\"");
            memcpy(w, "<link>", 6);
            w += 6;
            continue;
        }
        int hex = 0;
        while (isxdigit((unsigned char)r[hex])) hex++;
        if (hex >= 16) {
            memcpy(w, "<key>", 5);
            w += 5;
            r += hex;
            continue;
        }
        int a, b, c, d, n = 0;
        bool startsNumber = isdigit((unsigned char)*r) && (r == s || !(isdigit((unsigned char)r[-1]) || r[-1] == '.'));
        if (startsNumber && sscanf(r, "%3d.%3d.%3d.%3d%n", &a, &b, &c, &d, &n) == 4 && n > 0) {
            memcpy(w, "<ip>", 4);
            w += 4;
            r += n;
            continue;
        }
        // copy the whole run of hex digits, so a run is only judged once
        if (hex == 0) hex = 1;
        if (startsNumber) hex = 1;
        while (hex--) *w++ = *r++;
    }
    *w = 0;
}
