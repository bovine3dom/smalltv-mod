#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
#include "features/remote/FleetConfig.h"
#include <cassert>
#include <cstdio>

FSClass LittleFS;
EspClass ESP;

static void apply(Settings& s, const char* json) {
  JsonDocument doc;
  assert(!deserializeJson(doc, json));
  settingsApplyJson(s, doc.as<JsonObjectConst>());
}

int main() {
  Settings s;
  s.setDefaults();
  assert(s.remote.pollSec == 60 && !s.remote.url.length());
  apply(s, R"({"mode":"remote","remote":{"url":"http://example.test:3000/?key=private","pollSec":30}})");
  assert(s.mode == MODE_REMOTE && s.remote.pollSec == 30);
  JsonDocument doc;
  settingsToJson(s, doc.to<JsonObject>(), false);
  assert(doc["mode"] == "remote" && doc["remote"]["url"] == s.remote.url);
  settingsToJson(s, doc.to<JsonObject>(), true);
  Settings copy;
  copy.setDefaults();
  settingsApplyJson(copy, doc.as<JsonObjectConst>());
  assert(copy.remote.url == "http://example.test:3000/?key=private" && copy.remote.pollSec == 30);
  apply(copy, R"({"remote":{"pollSec":1}})");
  assert(copy.remote.url == s.remote.url && copy.remote.pollSec == 5);
  assert(!RemoteSettings::validUrl("https:///path"));
  assert(!RemoteSettings::validUrl("https://"));
  assert(!RemoteSettings::validUrl("ftp://example.test/"));
  apply(copy, R"({"remote":{"url":"https://example.test/smalltv/?key=private"}})");
  assert(copy.remote.url == "https://example.test/smalltv/?key=private");
  assert(!RemoteSettings::validUrl("http://example.test/\r\n"));
  apply(copy, R"({"remote":{"url":"","pollSec":4000}})");
  assert(!copy.remote.url.length() && copy.remote.pollSec == 3600);
  apply(copy, R"({"auth":{"user":"other","pass":"locked"}})");
  assert(!copy.auth.pass.length());
  copy.auth.pass = "existing";
  apply(copy, R"({"auth":{"pass":"changed"}})");
  assert(copy.auth.pass == "existing");
  apply(copy, R"({"auth":{"removePass":true}})");
  assert(!copy.auth.pass.length());

  int writes = 0;
  bool changed;
  auto pull = [&](const char* text, bool diskOk) {
    JsonDocument input;
    assert(!deserializeJson(input, text));
    return remote::applyFleet(copy, input.as<JsonObjectConst>(),
      [&](const Settings&) { ++writes; return diskOk; }, changed);
  };
  const char* update = R"({"brightness":39,"rotation":2,"mode":"remote","remote":{"url":"https://compute.olie.science/smalltv/?key=bins","pollSec":40},"clock":{"nightEnabled":true,"nightStart":"22:19","nightLevel":8}})";
  assert(!pull(update, false) && !changed && !copy.remote.url.length());
  assert(pull(update, true) && changed && copy.remote.pollSec == 40);
  assert(copy.brightness == 39 && copy.rotation == 2 && copy.clock.nightStartMin == 1339);
  assert(pull(update, true) && !changed && writes == 2);
  assert(!pull(R"({"auth":{"pass":"new"}})", true));
  assert(!pull(R"({"brightness":2,"wifi":[]})", true));
  assert(!pull(R"({"clock":{"lat":0}})", true));
  assert(!pull(R"({"remote":{"url":"http://other/"}})", true));
  assert(!pull(R"({"remote":{"pollSec":1}})", true));
  assert(copy.brightness == 39 && writes == 2);
  puts("Remote settings, restricted fleet patches and atomic saves passed");
}
