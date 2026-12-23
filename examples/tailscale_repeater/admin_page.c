// The repeater's admin page, served over Tailscale only.
//
// The panes, their labels and the console follow Remote Terminal for MeshCore's
// repeater screens (github.com/jkingsman/Remote-Terminal-for-MeshCore, MIT):
//
// Copyright 2026 Jack Kingsman <jack@jackkingsman.me>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of
// this software and associated documentation files (the "Software"), to deal in the
// Software without restriction, including without limitation the rights to use, copy,
// modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
// and to permit persons to whom the Software is furnished to do so, subject to the
// following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
// INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
// HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
// CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
// OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

#include "meck_tailscale.h"

// ---------------------------------------------------------------------------
// Questions for the main loop, which owns the mesh. The web server has one task,
// so there is never more than one question at a time.
// ---------------------------------------------------------------------------
#define OUT_LEN 16384
#define IN_LEN  141        // CommonCLI copies commands into a buffer about this size
enum { IDLE, ASKED, ANSWERED, ABANDONED };
static atomic_int s_ask;
static mts_ask_t s_kind;
static char s_in[160], *s_out;

bool mtsAsked(mts_ask_t *kind, char **in, char **out, size_t *len) {
    int now = s_ask;
    if (now == ABANDONED) { s_ask = IDLE; return false; }
    if (now != ASKED) return false;
    *kind = s_kind; *in = s_in; *out = s_out; *len = OUT_LEN;
    s_out[0] = 0;
    return true;
}

void mtsAnswered(void) {
    int was = ASKED;
    if (!atomic_compare_exchange_strong(&s_ask, &was, ANSWERED)) s_ask = IDLE;
}

// Returns the answer, or NULL if the main loop was busy for too long
static const char *ask(mts_ask_t kind, const char *in) {
    for (int i = 0; s_ask != IDLE; i++) {
        if (i >= 800) return NULL;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_kind = kind;
    memset(s_in, 0, sizeof(s_in));
    strlcpy(s_in, in, sizeof(s_in));
    s_ask = ASKED;
    for (int i = 0; s_ask != ANSWERED; i++) {
        if (i >= 800) {
            int was = ASKED;
            if (atomic_compare_exchange_strong(&s_ask, &was, ABANDONED)) return NULL;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return s_out;
}
static void askDone(void) { memset(s_in, 0, sizeof(s_in)); s_ask = IDLE; }

// ---------------------------------------------------------------------------
// Logins
// ---------------------------------------------------------------------------
#define SESSIONS   4
#define SESSION_S  (12 * 3600)
#define MAX_WRONG  5          // then nobody can try for a minute
static struct { char id[33]; int64_t until; } s_session[SESSIONS];
static uint8_t s_seed[32];
static atomic_bool s_logout;
static int s_wrong;
static int64_t s_lockedUntil;

static int64_t nowS(void) { return esp_timer_get_time() / 1000000; }

void mtsLogout(void) { s_logout = true; }

void mtsAdminSeed(const uint8_t *seed, size_t len) { mbedtls_sha256(seed, len, s_seed, 0); }

// Without Wi-Fi or Bluetooth on, the chip's own random numbers are not good enough
// alone, so they are mixed with noise from the LoRa radio
static void newId(char *id) {
    uint8_t mix[48], h[32];
    memcpy(mix, s_seed, 32);
    esp_fill_random(mix + 32, 16);
    mbedtls_sha256(mix, sizeof(mix), h, 0);
    for (int i = 0; i < 16; i++) sprintf(id + 2 * i, "%02x", h[i]);
    h[0] ^= 0xFF;
    mbedtls_sha256(h, sizeof(h), s_seed, 0);
}

static int sessionOf(httpd_req_t *req) {
    if (atomic_exchange(&s_logout, false)) memset(s_session, 0, sizeof(s_session));
    char id[33];
    size_t len = sizeof(id);
    if (httpd_req_get_cookie_val(req, "meck", id, &len) != ESP_OK || strlen(id) != 32) return -1;
    for (int i = 0; i < SESSIONS; i++) {
        if (s_session[i].until <= nowS()) continue;
        uint8_t diff = 0;
        for (int k = 0; k < 32; k++) diff |= id[k] ^ s_session[i].id[k];
        if (!diff) return i;
    }
    return -1;
}

static esp_err_t say(httpd_req_t *req, const char *status, const char *text) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

// Tailscale only, and for posts only from our own page: other sites can't send this header
static bool allowed(httpd_req_t *req, const char **path) {
    if (!mtsVisitor(req, path)) return false;
    char h[4];
    if (req->method == HTTP_POST && httpd_req_get_hdr_value_str(req, "X-Meck", h, sizeof(h)) != ESP_OK) {
        say(req, "403 Forbidden", "Not from this page");
        return false;
    }
    return true;
}

static bool body(httpd_req_t *req, char *out, size_t len) {
    if (req->content_len >= len) return false;
    size_t n = 0;
    while (n < req->content_len) {
        int r = httpd_req_recv(req, out + n, req->content_len - n);
        if (r <= 0) return false;
        n += r;
    }
    out[n] = 0;
    return strlen(out) == n;
}

static esp_err_t loginHandler(httpd_req_t *req) {
    const char *path;
    char pw[32];
    if (!allowed(req, &path)) return ESP_OK;
    if (nowS() < s_lockedUntil) return say(req, "429 Too Many Requests", "Too many wrong passwords. Wait a minute.");
    const char *a = ask(MTS_ASK_LOGIN, body(req, pw, sizeof(pw)) ? pw : "");
    memset(pw, 0, sizeof(pw));
    if (!a) return say(req, "503 Service Unavailable", "The repeater is busy. Try again.");
    char answer = a[0];
    askDone();
    if (answer == 'u') return say(req, "403 Forbidden", "Set the admin password on the repeater itself first, in Settings.");
    if (answer != 'y') {
        mtsNote("Admin page: wrong password");
        if (++s_wrong >= MAX_WRONG) { s_wrong = 0; s_lockedUntil = nowS() + 60; }
        return say(req, "401 Unauthorized", "Wrong password");
    }
    s_wrong = 0;
    sessionOf(req);     // ends old logins if the password has changed
    int slot = 0;
    for (int i = 1; i < SESSIONS; i++) if (s_session[i].until < s_session[slot].until) slot = i;
    newId(s_session[slot].id);
    s_session[slot].until = nowS() + SESSION_S;
    char cookie[100];
    snprintf(cookie, sizeof(cookie), "meck=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%d", s_session[slot].id, SESSION_S);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    mtsNote("Admin page: logged in");
    return say(req, "200 OK", "ok");
}

static esp_err_t logoutHandler(httpd_req_t *req) {
    const char *path;
    if (!allowed(req, &path)) return ESP_OK;
    int i = sessionOf(req);
    if (i >= 0) memset(&s_session[i], 0, sizeof(s_session[i]));
    return say(req, "200 OK", "ok");
}

static esp_err_t statusHandler(httpd_req_t *req) {
    const char *path;
    if (!allowed(req, &path)) return ESP_OK;
    if (sessionOf(req) < 0) return say(req, "401 Unauthorized", "Log in first");
    const char *a = ask(MTS_ASK_STATUS, "");
    if (!a) return say(req, "503 Service Unavailable", "The repeater is busy. Try again.");
    char net[160];
    mtsNetJson(net, sizeof(net), path);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr_chunk(req, "{\"net\":");
    httpd_resp_sendstr_chunk(req, net);
    httpd_resp_sendstr_chunk(req, ",\"node\":");
    httpd_resp_sendstr_chunk(req, a[0] ? a : "null");
    httpd_resp_sendstr_chunk(req, "}");
    askDone();
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t commandHandler(httpd_req_t *req) {
    const char *path;
    char cmd[IN_LEN];
    if (!allowed(req, &path)) return ESP_OK;
    if (sessionOf(req) < 0) return say(req, "401 Unauthorized", "Log in first");
    if (!body(req, cmd, sizeof(cmd))) return say(req, "400 Bad Request", "That command is too long");
    const char *a = ask(MTS_ASK_COMMAND, cmd);
    memset(cmd, 0, sizeof(cmd));
    if (!a) return say(req, "503 Service Unavailable", "The repeater is busy. Try again.");
    esp_err_t err = say(req, "200 OK", a);
    memset(s_out, 0, 512);
    askDone();
    return err;
}

// ---------------------------------------------------------------------------
static const char PAGE[] =
"<!DOCTYPE html><html lang=en><head><meta charset=utf-8>"
"<meta name=viewport content='width=device-width,initial-scale=1'><title>Meck repeater</title><style>"
":root{color-scheme:light dark;--line:#8885;--dim:#777;--card:#8881}"
"*{box-sizing:border-box}body{font:16px/1.45 system-ui,sans-serif;margin:0 auto;padding:1em;max-width:64em}"
"[hidden]{display:none!important}h1{font-size:1.35em;margin:0}h2{font-size:1em;margin:0 0 .5em}"
"header{display:flex;gap:.5em;align-items:center;flex-wrap:wrap;margin-bottom:.3em}header h1{flex:1;min-width:8em;overflow-wrap:anywhere}"
"#panes{display:grid;gap:1em;grid-template-columns:repeat(auto-fit,minmax(18em,1fr));margin-top:1em}"
"section{border:1px solid var(--line);border-radius:.6em;padding:.8em;background:var(--card);min-width:0}"
".wide{grid-column:1/-1}dl{display:grid;grid-template-columns:auto 1fr;gap:.2em 1em;margin:0}"
"dt{color:var(--dim)}dd{margin:0;text-align:right;overflow-wrap:anywhere}"
"table{width:100%;border-collapse:collapse}th{text-align:left;color:var(--dim);font-weight:400}td,th{padding:.2em .4em .2em 0}"
"td:nth-child(n+2),th:nth-child(n+2){text-align:right;white-space:nowrap}td small{color:var(--dim);display:block}td{overflow-wrap:anywhere}"
"button,input{font:inherit;padding:.5em .8em;border:1px solid var(--line);border-radius:.5em}button{cursor:pointer}"
"button:disabled{opacity:.5}form{display:flex;gap:.5em}input{flex:1;min-width:0}"
"#log{font:14px/1.4 ui-monospace,monospace;height:15em;overflow:auto;white-space:pre-wrap;overflow-wrap:anywhere;margin:0 0 .6em}"
"#msg{min-height:1.5em;margin:0;color:var(--dim)}.row{display:flex;gap:.5em;flex-wrap:wrap}#login{max-width:24em;margin:3em auto}"
"</style></head><body>"
"<div id=login hidden><h1>Meck repeater</h1><p>Log in with the repeater's admin password.</p>"
"<form id=lf><input id=pw type=password maxlength=15 autocomplete=current-password aria-label='Admin password'><button>Log in</button></form>"
"<p id=lm role=status></p></div>"
"<div id=main hidden><header><h1 id=name></h1><button id=re>Refresh</button><button id=out>Log out</button></header><p id=msg role=status></p>"
"<div id=panes><section><h2>Telemetry</h2><dl id=tele></dl></section>"
"<section><h2>Radio Settings</h2><dl id=radio></dl></section>"
"<section><h2>Node Info</h2><dl id=node></dl></section>"
"<section><h2>4G and Tailscale</h2><dl id=net></dl></section>"
"<section class=wide><h2>Neighbours</h2><table><thead><tr><th>Name<th>SNR<th>Last heard</tr></thead><tbody id=nb></tbody></table><p id=nn></p></section>"
"<section class=wide><h2>Console</h2><div id=log role=log tabindex=0></div>"
"<form id=cf><input id=cmd maxlength=140 autocomplete=off autocapitalize=none autocorrect=off spellcheck=false aria-label='Command' placeholder='Command, such as get radio'><button>Send</button></form></section>"
"<section class=wide><h2>Actions</h2><div class=row><button id=adv>Flood advert</button><button id=rb>Reboot</button></div></section>"
"</div></div><script>"
"const $=i=>document.getElementById(i);"
"const dur=s=>{const d=s/86400|0,h=s%86400/3600|0,m=s%3600/60|0;return d?d+'d '+h+'h '+m+'m':h?h+'h '+m+'m':m?m+'m '+(s%60)+'s':s+'s'};"
"const size=b=>b<1e6?(b/1e3).toFixed(1)+' KB':(b/1e6).toFixed(2)+' MB';const n=x=>x.toLocaleString();"
"function rows(id,list){$(id).replaceChildren(...list.flatMap(([k,v])=>{const a=document.createElement('dt'),b=document.createElement('dd');a.textContent=k;b.textContent=v;return[a,b]}))}"
"function view(on){$('main').hidden=!on;$('login').hidden=on;if(!on)$('pw').focus()}"
"async function call(url,body){const c=new AbortController(),t=setTimeout(()=>c.abort(),30000);"
"try{const r=await fetch(url,body===undefined?{signal:c.signal}:{method:'POST',body,headers:{'X-Meck':'1'},signal:c.signal});"
"const text=await r.text();return{ok:r.ok,status:r.status,text}}"
"catch(e){return{ok:false,status:0,text:'No answer from the repeater'}}finally{clearTimeout(t)}}"
"async function load(){$('re').disabled=true;$('msg').textContent='Loading';const r=await call('/api/status');$('re').disabled=false;"
"if(r.status==401){view(false);return}view(true);if(!r.ok){$('msg').textContent=r.text;return}"
"const o=JSON.parse(r.text),d=o.node,w=o.net;if(!d){$('msg').textContent='The repeater sent no figures';return}"
"const pct=a=>d.up?' ('+(a/d.up*100).toFixed(2)+'%)':'';"
"document.title=d.name;$('name').textContent=d.name;$('msg').textContent='Updated '+new Date().toLocaleTimeString();"
"rows('tele',[['Battery',(d.mv/1000).toFixed(3)+' V, '+Math.abs(d.ma)+' mA '+(d.ma<0?'out':'in')],['Uptime',dur(d.up)],['TX Airtime',dur(d.txair)+pct(d.txair)],['RX Airtime',dur(d.rxair)+pct(d.rxair)],"
"['Noise Floor',d.noise+' dBm'],['Last RSSI',d.rssi+' dBm'],['Last SNR',d.snr+' dB'],['Packets',n(d.rx)+' rx / '+n(d.sent)+' tx'],['Flood',n(d.frx)+' rx / '+n(d.ftx)+' tx'],['Direct',n(d.drx)+' rx / '+n(d.dtx)+' tx'],"
"['Duplicates',n(d.fdup)+' flood / '+n(d.ddup)+' direct'],['TX Queue',d.queue],['Debug Flags',d.flags]]);"
"rows('radio',[['Radio',d.freq+' MHz, SF'+d.sf+', BW '+d.bw+', CR'+d.cr],['TX Power',d.tx+' dBm'],['Airtime Factor',d.af],['Duty Cycle Limit',Math.round(100/(d.af+1))+'%'],['Repeat Mode',d.repeat?'on':'off'],['Max Flood Hops',d.hops],"
"['Local Advert',d.adv?d.adv+' min':'off'],['Flood Advert',d.fadv?d.fadv+' h':'off']]);"
"rows('node',[['Firmware',d.fw],['Public Key',d.key],['Clock',new Date(d.clock*1000).toLocaleString()],['Lat / Lon',d.lat||d.lon?d.lat+', '+d.lon:'not set']]);"
"rows('net',[['Your connection',w.path],['4G method',w.method],['Data since start',size(w.sent)+' sent, '+size(w.got)+' received'],['Tailscale drops',w.drops]]);"
"$('nb').replaceChildren(...d.nb.sort((a,b)=>b[2]-a[2]).map(b=>{const t=document.createElement('tr'),c=[0,1,2].map(()=>document.createElement('td')),s=document.createElement('small');"
"c[0].textContent=b[1]||'(no name)';s.textContent=b[0];c[0].append(s);c[1].textContent=b[2].toFixed(1)+' dB';c[2].textContent=dur(b[3])+' ago';t.append(...c);return t}));"
"$('nn').textContent=d.nb.length?'':'None heard yet. Repeaters show up here when their own advert arrives directly.'}"
"function log(t){const l=$('log');l.append(t+'\\n');l.scrollTop=l.scrollHeight}"
"async function run(c){log('> '+c);const r=await call('/api/command',c);if(r.status==401){view(false);return}log(r.text||'(no reply)')}"
"$('lf').onsubmit=async e=>{e.preventDefault();$('lm').textContent='Logging in';const r=await call('/api/login',$('pw').value);$('pw').value='';if(r.ok){$('lm').textContent='';load()}else $('lm').textContent=r.text};"
"$('cf').onsubmit=async e=>{e.preventDefault();const c=$('cmd').value;$('cmd').value='';await run(c)};"
"$('re').onclick=load;$('out').onclick=async()=>{await call('/api/logout','');$('log').textContent='';view(false)};$('adv').onclick=()=>run('advert');"
"let armed;$('rb').onclick=()=>{const b=$('rb');if(armed){clearTimeout(armed);armed=0;b.textContent='Reboot';run('reboot')}else{b.textContent='Confirm reboot';armed=setTimeout(()=>{armed=0;b.textContent='Reboot'},5000)}};"
"load()</script></body></html>";

static esp_err_t pageHandler(httpd_req_t *req) {
    const char *path;
    if (!allowed(req, &path)) return ESP_OK;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Security-Policy",
        "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; "
        "base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
    return httpd_resp_send(req, PAGE, sizeof(PAGE) - 1);
}

void mtsAdminRegister(void *server) {
    s_out = heap_caps_calloc(1, OUT_LEN, MALLOC_CAP_SPIRAM);
    if (!s_out) { mtsNote("The admin page could not start (memory)"); return; }
    static const httpd_uri_t uri[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = pageHandler },
        { .uri = "/api/status",  .method = HTTP_GET,  .handler = statusHandler },
        { .uri = "/api/login",   .method = HTTP_POST, .handler = loginHandler },
        { .uri = "/api/logout",  .method = HTTP_POST, .handler = logoutHandler },
        { .uri = "/api/command", .method = HTTP_POST, .handler = commandHandler },
    };
    for (size_t i = 0; i < sizeof(uri) / sizeof(uri[0]); i++) httpd_register_uri_handler(server, &uri[i]);
}
