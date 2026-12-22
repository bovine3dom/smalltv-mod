#include "Platform.h"
#include "RemoteMode.h"
#include "RemoteFrame.h"
#include "Gfx.h"
#include "Net.h"
#include <LittleFS.h>
#include <Arduino_GFX_Library.h>
#if defined(SMALLTV_FAMILY_ESP32)
#include "RemoteTLS.h"
#endif

RemoteMode g_remoteMode;

static void drawRow(int y, uint16_t* pixels) {
  for (int i = 0; i < 240; ++i) pixels[i] = gfxTint(pixels[i]);
  gfxBlitRow(pixels, 240);
  if (y % 16 == 15) yield();
}

// Use a fingerprint to avoid saving a URL or restoring another screen's data.
static uint32_t urlId(const String& url) {
  uint32_t id = 2166136261u;
  for (size_t i = 0; i < url.length(); ++i) id = (id ^ uint8_t(url[i])) * 16777619u;
  return id;
}

void RemoteMode::snapshot(const Settings& s, const remote::Frame& frame) {
  uint32_t id = urlId(s.remote.url);
  // Limit flash wear. The live display retains the latest frame on every failure.
  if (savedAt_ && savedUrl_ == id && millis() - savedAt_ < 900000UL) return;
  savedAt_ = millis();
  savedUrl_ = id;
  File f = LittleFS.open("/remote.tmp", "w");
  if (!f) return;
  bool ok = f.write(reinterpret_cast<uint8_t*>(&id), sizeof id) == sizeof id &&
            f.write(frame.payload(), frame.size()) == frame.size();
  f.close();
  if (!ok || !LittleFS.rename("/remote.tmp", "/remote.frame")) LittleFS.remove("/remote.tmp");
}

static bool paint(remote::Frame& frame) {
  gfxBlitBegin();
  bool drawn = frame.display(drawRow);
  gfxBlitEnd();
  return drawn;
}

bool RemoteMode::showOffline(const Settings& s) {
  if (!showing_ && !triedRestore_ && s.remote.url.length()) {
    triedRestore_ = true;
    File f = LittleFS.open("/remote.frame", "r");
    uint32_t id;
    if (!f || f.read(reinterpret_cast<uint8_t*>(&id), sizeof id) != sizeof id ||
        id != urlId(s.remote.url)) return false;
    remote::Frame frame;
    if (!frame.restore(f.size() - sizeof id, [&](uint8_t* p, size_t n) {
          return f.read(p, n) == n;
        })) return false;
    f.close();
    showing_ = paint(frame);
  }
  if (showing_) showFailure(netConnected());
  return showing_;
}

void RemoteMode::showFailure(bool connected) {
  uint8_t next = connected ? 1 : 2;
  if (badge_ == next) return;
  badge_ = next;
  etag_ = "";  // Request a full repaint on recovery, even for an unchanged PNG.
  static const uint16_t monitor[16] = {
    0,0x7ffe,0x4002,0x4002,0x4422,0x4002,0x4182,0x4242,
    0x4002,0x7ffe,0x7ffe,0x0180,0x0180,0x0ff0,0,0
  };
  static const uint16_t radio[16] = {
    0,0,0x07e0,0x1ff8,0x381c,0x6006,0x07e0,0x1ff8,
    0x1818,0,0x03c0,0x0660,0,0x0180,0x0180,0
  };
  uint16_t pixels[16 * 16];
  for (int y = 0; y < 16; ++y) {
    for (int x = 0; x < 16; ++x) {
      bool lit = (connected ? monitor : radio)[y] & (0x8000 >> x);
      bool slash = x >= 1 && x <= 14 && y >= 1 && y <= 14 && (x == y || x == y + 1);
      pixels[y * 16 + x] = gfxTint(slash ? 0xf800 : lit ? 0xffff : 0);
    }
  }
  gfxDev()->draw16bitRGBBitmap(0, 0, pixels, 16, 16);
}

void RemoteMode::invalidate(const Settings&) {
  showing_ = false;
  triedRestore_ = false;
  badge_ = 0;
  etag_ = "";
  failures_ = 0;
  refresh();
}

// Return only fixed messages. The URL and response can contain device secrets.
const char* RemoteMode::download(const Settings& s, remote::Frame& frame, String& tag) {
  if (!netConnected()) return "Waiting for WiFi";
  std::unique_ptr<NetClient> client;
  const bool https = s.remote.url.startsWith("https://");
  if (https) {
#if defined(SMALLTV_FAMILY_ESP32)
    if (!platformTimeValid()) return "Waiting for time";
    client.reset(new (std::nothrow) RemoteTLS());
#else
    return "HTTPS needs ESP32";
#endif
  } else {
    client.reset(new (std::nothrow) WiFiClient());
  }
  if (!client) return "Low memory";
  HTTPClient http;
  http.setTimeout(s.httpTimeout);
#if defined(SMALLTV_FAMILY_ESP32)
  http.setConnectTimeout(s.httpTimeout);
#endif
  http.setReuse(false);
#if defined(SMALLTV_FAMILY_ESP32)
  // HTTPClient only sends Accept-Encoding in HTTP/1.1 mode. Ask proxies
  // to preserve the PNG and its Content-Length through the TLS hop.
  http.setAcceptEncoding("identity");
#else
  http.useHTTP10(true);
#endif
  if (!http.begin(*client, s.remote.url)) return "Check image URL";
  const char* headers[] = {"ETag", "Transfer-Encoding"};
  http.collectHeaders(headers, 2);
  http.addHeader("Accept", "image/png");
  if (showing_ && etag_.length()) http.addHeader("If-None-Match", etag_);
  int code = http.GET();
  if (code == 304 && showing_ && etag_.length()) return nullptr;
  if (code == 401 || code == 403) return "Check access key";
  if (https && code < 0) return "HTTPS request failed";
  if (code != 200) return "HTTP request failed";
  if (http.header("Transfer-Encoding").length()) return "Use Content-Length";
  int length = http.getSize();
  if (length < 0) return "Missing Content-Length";
  if (length > (int)remote::Frame::limit) return "PNG exceeds 24 KB";
  if (length < 57) return "Incomplete PNG";
  tag = http.header("ETag");
  if (tag.length() > 80 || tag.indexOf('\r') >= 0 || tag.indexOf('\n') >= 0) tag = "";
  NetClient& stream = http.getStream();
  uint32_t started = millis();
  bool complete = frame.receive(length, [&](uint8_t* dst, size_t n) {
    while (n) {
      if (millis() - started >= s.httpTimeout) return false;
      int available = stream.available();
      if (available <= 0) {
        if (!stream.connected()) return false;
        delay(1);
        continue;
      }
      int got = stream.read(dst, n < (size_t)available ? n : (size_t)available);
      if (got <= 0) return false;
      dst += got;
      n -= got;
    }
    yield();
    return true;
  });
  http.end();
  return complete ? nullptr : frame.error();
}

const char* RemoteMode::fetch(const Settings& s) {
  // Destroy HTTP and TLS state before allocating any DEFLATE tables.
  remote::Frame frame;
  String tag;
  const char* error = download(s, frame, tag);
  if (error || !frame.received()) return error;  // 304 keeps the old screen
  if (!paint(frame)) {
    Serial.printf("[remote] %s: heap %u, largest %u\n", frame.error(),
                  (unsigned)ESP.getFreeHeap(), (unsigned)platformMaxFreeBlock());
    return frame.error();
  }
  snapshot(s, frame);
  etag_ = tag;
  return nullptr;
}

void RemoteMode::service(const Settings& s) {
  if (showing_ && !netConnected()) showFailure(false);
  if (millis() - last_ < interval_ && !(badge_ == 2 && netConnected())) return;
  if (!s.remote.url.length()) {
    gfxMessage("Remote PNG", "Set the image URL", C_WHITE);
    last_ = millis();
    interval_ = 60000;
    return;
  }
  const char* error = fetch(s);
  last_ = millis();
  interval_ = (uint32_t)s.remote.pollSec * 1000UL;
  if (!error) {
    showing_ = true;
    badge_ = 0;
    failures_ = 0;
    return;
  }
  Serial.printf("[remote] %s\n", error);
  if (failures_ < 3) ++failures_;
  // Only use a full diagnostic when this screen has never had a valid frame.
  if (!showOffline(s)) gfxMessage("Remote PNG", error, C_RED);
  uint32_t retry = 5000UL << (failures_ - 1);
  if (interval_ > retry) interval_ = retry;
}
