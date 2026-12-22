#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include "Settings.h"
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
}
