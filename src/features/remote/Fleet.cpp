#ifdef SMALLTV_C2_SDC2
#include "Platform.h"
#include "Fleet.h"
#include "FleetConfig.h"
#include "RemoteTLS.h"
#include "Clock.h"
#include "Gfx.h"
#include "Net.h"
#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/sha256.h>

extern void appInvalidate();
extern void appApplyBrightness();

namespace {
constexpr char endpoint[] = "https://compute.olie.science/smalltv/manage";
const char* status = "Waiting for first check";
String tag;
char token[33] = {};
char deviceId[25] = {};

void hex(const uint8_t* src, size_t n, char* dst) {
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    *dst++ = digits[src[i] >> 4];
    *dst++ = digits[src[i] & 15];
  }
  *dst = 0;
}

bool identity() {
  if (*token) return true;
  Preferences store;
  if (!store.begin("smalltv", false)) return false;
  uint8_t raw[16];
  if (store.getBytes("identity", raw, sizeof raw) != sizeof raw) {
    esp_fill_random(raw, sizeof raw);
    if (store.putBytes("identity", raw, sizeof raw) != sizeof raw) return false;
  }
  hex(raw, sizeof raw, token);
  uint8_t digest[32];
  if (mbedtls_sha256(reinterpret_cast<const uint8_t*>(token), 32, digest, 0) != 0) {
    token[0] = 0;
    return false;
  }
  hex(digest, 12, deviceId);
  return true;
}

const char* pull(String& body, String& nextTag) {
  if (!identity()) return "Identity storage failed";
  RemoteTLS tls;
  HTTPClient http;
  http.setReuse(false);
  http.setAcceptEncoding("identity");
  http.setConnectTimeout(8000);
  http.setTimeout(15000);
  String url = String(endpoint) + "?version=" + REMOTE_REVISION + "&chip=" + (platformChipId() & 65535);
  if (!http.begin(tls, url)) return "Management URL error";
  const char* names[] = {"Content-Type", "ETag"};
  http.collectHeaders(names, 2);
  http.addHeader("Authorization", String("Bearer ") + token);
  if (tag.length()) http.addHeader("If-None-Match", tag);
  int code = http.GET();
  if (code == 304 && tag.length()) return "Up to date";
  if (code != 200) return "Check failed";
  int size = http.getSize();
  if (http.header("Content-Type") != "application/json" || size < 2 || size > 1536) return "Invalid settings reply";
  nextTag = http.header("ETag");
  if (nextTag.length() != 66 || nextTag.indexOf('\r') >= 0 || nextTag.indexOf('\n') >= 0) return "Bad settings tag";
  body = http.getString();
  return body.length() == size_t(size) ? nullptr : "Incomplete settings";
}
}  // namespace

const char* fleetStatus() {
  static char text[96];
  snprintf(text, sizeof text, "%s%s%s", status, *deviceId ? " | ID " : "", deviceId);
  return text;
}

void fleetService(Settings& s, bool safeMode) {
  static const uint32_t start = millis();
  static uint32_t last = start, interval = 45000;
  if (millis() - last < interval || !netConnected() || !platformTimeValid()) return;
  String body, nextTag;
  const char* result = pull(body, nextTag);
  last = millis();
  interval = 300000;
  if (result) { status = result; return; }
  JsonDocument doc;
  bool changed = false;
  if (deserializeJson(doc, body) || doc.overflowed() || !remote::applyFleet(s, doc.as<JsonObjectConst>(), saveSettings, changed)) {
    status = "Settings rejected";
    return;
  }
  tag = nextTag;
  status = "Up to date";
  if (!changed || safeMode) return;
  clockReapply(s);
  appApplyBrightness();
  gfxApplyColors(s);
  appInvalidate();
}
#endif
