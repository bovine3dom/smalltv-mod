#ifdef SMALLTV_C2_SDC2
#include "Platform.h"
#include "Fleet.h"
#include "FleetConfig.h"
#include "RemoteTLS.h"
#include "Clock.h"
#include "Gfx.h"
#include "Net.h"
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <mbedtls/sha256.h>

extern void appInvalidate();
extern void appApplyBrightness();

// Give setup and the first display service a chance to run before confirming
// the new partition. A reset during early boot lets the bootloader roll back.
extern "C" bool verifyRollbackLater() { return true; }

namespace {
constexpr char endpoint[] = "https://compute.olie.science/smalltv/manage";
const char* status = "Waiting for first check";
String tag;
uint32_t attempted = 0;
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
  attempted = store.getUInt("attempted", 0);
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

const char* install(HTTPClient& http) {
  const int length = http.getSize();
  const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
  const long revision = http.header("X-SmallTV-Revision").toInt();
  const String expected = http.header("X-SmallTV-SHA256");
  if (!slot || length < 320 || size_t(length) > slot->size || expected.length() != 64 ||
      revision <= REMOTE_REVISION || uint32_t(revision) <= attempted) return "Invalid update";
  std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[2048]);
  if (!buffer) return "Low RAM for update";
  esp_ota_handle_t ota;
  if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) return "OTA partition busy";
  auto& stream = http.getStream();
  uint32_t last = millis();
  for (int left = length; left > 0;) {
    int n = stream.available();
    if (n <= 0) {
      if (!stream.connected() || millis() - last > 15000) {
        esp_ota_abort(ota);
        return "Update interrupted";
      }
      delay(1);
      continue;
    }
    if (n > 2048) n = 2048;
    if (n > left) n = left;
    n = stream.read(buffer.get(), n);
    if (n <= 0 || esp_ota_write(ota, buffer.get(), n) != ESP_OK) {
      esp_ota_abort(ota);
      return "Update write failed";
    }
    left -= n;
    last = millis();
    yield();
  }
  http.end();
  if (esp_ota_end(ota) != ESP_OK) return "Invalid firmware image";
  uint8_t digest[32];
  char actual[65];
  if (esp_partition_get_sha256(slot, digest) != ESP_OK) return "Image check failed";
  hex(digest, sizeof digest, actual);
  if (expected != actual) return "Image hash mismatch";
  // Persist the attempt across rollback. A faulty build is tried only once.
  Preferences store;
  if (!store.begin("smalltv", false) || !store.putUInt("attempted", revision)) return "Cannot record update";
  if (esp_ota_set_boot_partition(slot) != ESP_OK) {
    store.putUInt("attempted", attempted);
    return "Cannot activate update";
  }
  ESP.restart();
  return "Restarting";
}

const char* pull(String& body, String& nextTag) {
  if (!identity()) return "Identity storage failed";
  RemoteTLS tls;
  HTTPClient http;
  http.setReuse(false);
  http.setAcceptEncoding("identity");
  http.setConnectTimeout(8000);
  http.setTimeout(15000);
  String url = String(endpoint) + "?version=" + REMOTE_REVISION + "&chip=" + (platformChipId() & 65535) + "&attempted=" + attempted;
  if (!http.begin(tls, url)) return "Management URL error";
  const char* names[] = {"Content-Type", "ETag", "X-SmallTV-Revision", "X-SmallTV-SHA256"};
  http.collectHeaders(names, 4);
  http.addHeader("Authorization", String("Bearer ") + token);
  if (tag.length()) http.addHeader("If-None-Match", tag);
  int code = http.GET();
  if (code == 304 && tag.length()) return "Up to date";
  if (code != 200) return "Check failed";
  if (http.header("Content-Type") == "application/octet-stream") return install(http);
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
  static bool checkedBoot = false;
  static const uint32_t start = millis();
  static uint32_t last = start, interval = 45000;
  if (!checkedBoot && millis() - start >= 30000) {
    checkedBoot = true;
    Serial.println("smalltv:sdc2:remote:" REMOTE_REVISION_STR);
    esp_ota_img_states_t state;
    if (!safeMode && esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) esp_ota_mark_app_valid_cancel_rollback();
  }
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
