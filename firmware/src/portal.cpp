#include "portal.h"
#include "config.h"
#include "programs.h"
#include "ui.h"
#include "board.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <SPIFFS.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>

namespace Portal {

std::function<bool(int, String&)> onRun;
std::function<void()>             onStop;
std::function<String()>           statusJson;
std::function<void(int)>          onSelect;

static WebServer        http(HTTP_PORT);
static WebSocketsServer ws(WS_PORT);
static DNSServer        dns;
static bool             up        = false;
static char             ipStr[20] = "0.0.0.0";
static uint32_t         lastSeen  = 0;
static uint32_t         gSaveFlashUntil = 0;   // LED confirmation after a save

static void touch() { lastSeen = millis(); }

// -----------------------------------------------------------------------------
//  helpers
// -----------------------------------------------------------------------------
static void sendJson(int code, const String& body)
{
    http.sendHeader("Access-Control-Allow-Origin", "*");
    http.sendHeader("Cache-Control", "no-store");
    http.send(code, "application/json", body);
}

static void sendOk()  { sendJson(200, "{\"ok\":true}"); }

// A POST carrying application/json is not a "simple" request, so a browser on
// another origin sends an OPTIONS preflight first. Without an answer to that,
// saving from a localhost-hosted copy of the editor fails before it starts.
static void routeCors()
{
    http.sendHeader("Access-Control-Allow-Origin",  "*");
    http.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    http.sendHeader("Access-Control-Allow-Headers", "Content-Type");
    http.sendHeader("Access-Control-Max-Age",       "600");
    http.send(204, "text/plain", "");
}

static void sendErr(const String& msg)
{
    JsonDocument d;
    d["ok"]    = false;
    d["error"] = msg;
    String s; serializeJson(d, s);
    sendJson(400, s);
}

static int slotArg()
{
    if (!http.hasArg("slot")) return -1;
    int s = http.arg("slot").toInt();
    return (s >= 0 && s < MAX_SLOTS) ? s : -1;
}

// -----------------------------------------------------------------------------
//  routes
// -----------------------------------------------------------------------------
static void routeIndex()
{
    touch();
    File f = SPIFFS.open("/index.html", "r");
    if (!f) {
        http.send(500, "text/plain",
                  "index.html is missing from the device filesystem.\n\n"
                  "Run:  pio run -t uploadfs\n");
        return;
    }
    http.sendHeader("Cache-Control", "no-store");
    http.streamFile(f, "text/html");
    f.close();
}

static void routeList()
{
    touch();
    JsonDocument d;
    d["ok"] = true;
    JsonArray arr = d["slots"].to<JsonArray>();
    for (int i = 0; i < MAX_SLOTS; i++) {
        JsonObject o = arr.add<JsonObject>();
        const ProgramMeta& m = Programs::meta(i);
        o["slot"] = i;
        o["used"] = m.used;
        o["name"] = m.used ? m.name : "";
    }
    d["fsFree"] = (uint32_t)(SPIFFS.totalBytes() - SPIFFS.usedBytes());
    String s; serializeJson(d, s);
    sendJson(200, s);
}

static void routeGetProgram()
{
    touch();
    int slot = slotArg();
    if (slot < 0) { sendErr("bad slot"); return; }
    String json = Programs::load(slot);
    if (json.isEmpty()) { sendJson(200, "{\"ok\":true,\"empty\":true}"); return; }
    http.sendHeader("Access-Control-Allow-Origin", "*");
    http.sendHeader("Cache-Control", "no-store");
    http.send(200, "application/json", json);
}

static void routeSaveProgram()
{
    touch();
    int slot = slotArg();
    if (slot < 0) { sendErr("bad slot"); return; }

    String body = http.arg("plain");
    if (body.isEmpty()) { sendErr("empty body"); return; }

    String err;
    if (!Programs::save(slot, body, err)) { sendErr(err); return; }

    // Compile immediately so the user finds out about a bad program while their
    // phone is still in their hand, not when they press run three hours later.
    // validate() flattens into a scratch buffer rather than the live one, so
    // this is safe even while a different program is mid-execution.
    String cerr;
    int n = Programs::validate(slot, cerr);
    if (n < 0) {
        Programs::erase(slot);
        sendErr(String("rejected: ") + cerr);
        return;
    }

    // Say so on the device too. Until now the only confirmation was a toast on
    // the phone, so you could not tell from across the room whether it landed.
    // Names can be 23 characters; UI::toast clips to what the row fits.
    char msg[48];
    snprintf(msg, sizeof(msg), "saved %d: %s", slot + 1, Programs::meta(slot).name);
    UI::toast(msg, 1800);
    Board::setLed(true);
    gSaveFlashUntil = millis() + 250;

    JsonDocument d;
    d["ok"]           = true;
    d["slot"]         = slot;
    d["instructions"] = n;
    String s; serializeJson(d, s);
    sendJson(200, s);
    broadcastStatus();
}

static void routeDelete()
{
    touch();
    int slot = slotArg();
    if (slot < 0) { sendErr("bad slot"); return; }
    Programs::erase(slot);
    sendOk();
    broadcastStatus();
}

static void routeRun()
{
    touch();
    int slot = slotArg();
    if (slot < 0) { sendErr("bad slot"); return; }
    if (!onRun)   { sendErr("no run handler"); return; }

    String err;
    if (!onRun(slot, err)) { sendErr(err); return; }
    sendOk();
    broadcastStatus();
}

static void routeStop()
{
    touch();
    if (onStop) onStop();
    sendOk();
    broadcastStatus();
}

static void routeSelect()
{
    touch();
    int slot = slotArg();
    if (slot < 0) { sendErr("bad slot"); return; }
    if (onSelect) onSelect(slot);
    sendOk();
    broadcastStatus();
}

static void routeStatus()
{
    touch();
    sendJson(200, statusJson ? statusJson() : "{}");
}

// -----------------------------------------------------------------------------
//  Captive portal
// -----------------------------------------------------------------------------
//  Every operating system checks for a captive portal by fetching a known URL
//  and comparing the answer against what it expects. Serving our page contents
//  with a 200 does mark the network as "captive", but only a 302 reliably makes
//  the phone offer to open it - which is the difference between the editor
//  appearing on its own and the user having to find "Manage router" by hand.
//
//  Returns true when the request was answered with a redirect.
// -----------------------------------------------------------------------------
//  Redirects always point at the IP, never at BRAND_HOSTNAME. The hostname
//  only resolves if the phone actually asks our DNS server, and plenty do not:
//  Android's Private DNS and browser-level DNS-over-HTTPS both send the query
//  somewhere else entirely, where "macrobox.box" does not exist. The result is
//  a redirect to a page that never loads - which looks exactly like the portal
//  being broken. An IP needs no lookup and cannot fail this way.
static void sendRedirectToDevice()
{
    http.sendHeader("Location", String("http://") + ipStr + "/", true);
    http.sendHeader("Cache-Control", "no-store, must-revalidate");
    http.send(302, "text/plain", "");
}

static bool captiveRedirect()
{
    String host = http.hostHeader();
    if (host.length() == 0 || host == ipStr || host.startsWith(ipStr)
        || host == BRAND_HOSTNAME) {
        return false;                       // genuinely addressed to us
    }
    sendRedirectToDevice();
    return true;
}

// The probe URLs themselves, which must redirect even when addressed to us.
static void routeProbe()
{
    touch();
    sendRedirectToDevice();
}

static void routeNotFound()
{
    touch();
    if (captiveRedirect()) return;
    routeIndex();
}

// -----------------------------------------------------------------------------
//  websocket
// -----------------------------------------------------------------------------
static void wsEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t len)
{
    touch();
    // WebSocketsServer takes a non-const String&, so the payload has to live in
    // a named local - passing statusJson() straight in will not bind.
    switch (type) {
    case WStype_CONNECTED:
        if (statusJson) { String s = statusJson(); ws.sendTXT(num, s); }
        break;
    case WStype_TEXT: {
        // The socket is status-only in this direction; commands go over HTTP
        // where errors are easier to surface. A ping keeps the link warm.
        if (len == 4 && !memcmp(payload, "ping", 4) && statusJson) {
            String s = statusJson();
            ws.sendTXT(num, s);
        }
        break;
    }
    default:
        break;
    }
}

void broadcastStatus()
{
    if (!up || !statusJson) return;
    if (ws.connectedClients() == 0) return;
    String s = statusJson();
    ws.broadcastTXT(s);
}

// -----------------------------------------------------------------------------
//  lifecycle
// -----------------------------------------------------------------------------
bool begin()
{
    if (up) return true;

    WiFi.persistent(false);
    WiFi.mode(WIFI_AP);

    // Spell out every parameter instead of leaning on defaults: channel 1,
    // not hidden, room for four clients. Leaving the channel to chance is a
    // good way to end up on something a phone scans lazily.
    const int  channel   = 1;
    const int  hidden    = 0;
    const int  maxClient = 4;
    if (!WiFi.softAP(AP_SSID, AP_PASS, channel, hidden, maxClient)) {
        Serial.println("[ap] softAP failed");
        WiFi.mode(WIFI_OFF);
        return false;
    }
    WiFi.setSleep(false);        // AP responsiveness over a few mA

    IPAddress addr = WiFi.softAPIP();
    strncpy(ipStr, addr.toString().c_str(), sizeof(ipStr) - 1);

    Serial.printf("[ap] ssid=\"%s\" hidden=%d ch=%d mac=%s\n",
                  WiFi.softAPSSID().c_str(), hidden, channel,
                  WiFi.softAPmacAddress().c_str());

    // Desktops get macrobox.local from this. Android ignores mDNS, which is
    // why the wildcard DNS and BRAND_HOSTNAME above still carry the load.
    if (MDNS.begin(BRAND_MDNS)) {
        MDNS.addService("http", "tcp", HTTP_PORT);
        Serial.printf("[ap] mdns: %s.local\n", BRAND_MDNS);
    }

    dns.start(53, "*", addr);           // captive portal redirect

    http.on("/",            HTTP_GET,  routeIndex);
    http.on("/api/list",    HTTP_GET,  routeList);
    http.on("/api/prog",    HTTP_GET,  routeGetProgram);
    http.on("/api/prog",    HTTP_POST, routeSaveProgram);
    http.on("/api/delete",  HTTP_GET,  routeDelete);
    http.on("/api/run",     HTTP_GET,  routeRun);
    http.on("/api/stop",    HTTP_GET,  routeStop);
    http.on("/api/select",  HTTP_GET,  routeSelect);
    http.on("/api/status",  HTTP_GET,  routeStatus);

    // CORS preflight, for the editor running from localhost
    http.on("/api/prog",    HTTP_OPTIONS, routeCors);
    http.on("/api/run",     HTTP_OPTIONS, routeCors);
    http.on("/api/stop",    HTTP_OPTIONS, routeCors);
    http.on("/api/select",  HTTP_OPTIONS, routeCors);
    http.on("/api/delete",  HTTP_OPTIONS, routeCors);
    http.on("/api/status",  HTTP_OPTIONS, routeCors);

    // Captive-portal probes, one per operating system. Each vendor uses its
    // own URL and there is no common standard, so they are simply listed.
    http.on("/generate_204",              HTTP_GET, routeProbe);  // Android
    http.on("/gen_204",                   HTTP_GET, routeProbe);  // Android
    http.on("/hotspot-detect.html",       HTTP_GET, routeProbe);  // Apple
    http.on("/library/test/success.html", HTTP_GET, routeProbe);  // Apple
    http.on("/connecttest.txt",           HTTP_GET, routeProbe);  // Windows
    http.on("/ncsi.txt",                  HTTP_GET, routeProbe);  // Windows
    http.on("/redirect",                  HTTP_GET, routeProbe);  // Windows
    http.on("/canonical.html",            HTTP_GET, routeProbe);  // Firefox
    http.on("/success.txt",               HTTP_GET, routeProbe);  // Firefox

    http.onNotFound(routeNotFound);
    http.begin();

    ws.begin();
    ws.onEvent(wsEvent);

    up       = true;
    lastSeen = millis();
    Serial.printf("[ap] \"%s\" up at http://%s  (pass: %s)\n", AP_SSID, ipStr, AP_PASS);
    return true;
}

void end()
{
    if (!up) return;
    ws.close();
    http.stop();
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    up = false;
    strcpy(ipStr, "0.0.0.0");
    Serial.println("[ap] down");
}

void loop()
{
    if (!up) return;
    dns.processNextRequest();
    http.handleClient();
    ws.loop();

    // End the save confirmation flash. main.cpp owns the LED the rest of the
    // time, so this only has to undo what routeSaveProgram turned on.
    if (gSaveFlashUntil && millis() > gSaveFlashUntil) {
        gSaveFlashUntil = 0;
        Board::setLed(false);
    }
}

bool        active()   { return up; }
int         clients()  { return up ? WiFi.softAPgetStationNum() : 0; }
const char* ip()       { return ipStr; }
const char* hostname() { return BRAND_HOSTNAME; }
const char* ssid()    { return AP_SSID; }
const char* pass()    { return AP_PASS; }
uint32_t    idleMs()  { return millis() - lastSeen; }

} // namespace Portal
