#include "Platform.h"
#include "RemoteMode.h"
#include "RemoteFrame.h"
#include "Gfx.h"
#include "Net.h"
#if defined(SMALLTV_FAMILY_ESP32)
#include "RemoteTLS.h"
#endif

RemoteMode g_remoteMode;

static void drawRow(int y, uint16_t* pixels) {
  for (int i = 0; i < 240; ++i) pixels[i] = gfxTint(pixels[i]);
  gfxBlitRow(pixels, 240);
  if (y % 16 == 15) yield();
}

static bool paint(remote::Frame& frame) {
  gfxBlitBegin();
  bool drawn = frame.display(drawRow);
  gfxBlitEnd();
  return drawn;
}

void RemoteMode::invalidate(const Settings&) {
  showing_ = false;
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
  etag_ = tag;
  return nullptr;
}

void RemoteMode::service(const Settings& s) {
  if (millis() - last_ < interval_) return;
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
    failures_ = 0;
    return;
  }
  Serial.printf("[remote] %s\n", error);
  if (failures_ < 3) ++failures_;
  if (!showing_) gfxMessage("Remote PNG", error, C_RED);
  uint32_t retry = 5000UL << (failures_ - 1);
  if (interval_ > retry) interval_ = retry;
}
