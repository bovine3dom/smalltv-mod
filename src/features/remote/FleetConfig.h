#pragma once
#include "Settings.h"
#include <memory>
#include <new>

namespace remote {
// Validate every key before calling the importer. Reject WiFi, credentials, VPN, etc.
template <class Save>
bool applyFleet(Settings& s, JsonObjectConst src, Save save, bool& changed) {
  changed = false;
  if (src.isNull()) return false;
  for (const auto& entry : src) {
    const char* key = entry.key().c_str();
    if (!strcmp(key, "brightness") || !strcmp(key, "rotation")) {
      int maxValue = !strcmp(key, "brightness") ? 100 : 3;
      if (!entry.value().is<uint8_t>() || entry.value().as<int>() > maxValue) return false;
    } else if (!strcmp(key, "mode")) {
      if (entry.value() != "remote" || !src["remote"]["url"].is<const char*>()) return false;
    } else if (!strcmp(key, "remote")) {
      if (!entry.value().is<JsonObjectConst>()) return false;
      for (const auto& field : entry.value().as<JsonObjectConst>()) {
        const char* name = field.key().c_str();
        if (!strcmp(name, "url")) {
          const char* url = field.value().as<const char*>();
          const char prefix[] = "https://compute.olie.science/smalltv/?key=";
          if (!url || strncmp(url, prefix, sizeof(prefix)-1) || !url[sizeof(prefix)-1] || !RemoteSettings::validUrl(url)) return false;
        } else if (!strcmp(name, "pollSec")) {
          if (!field.value().is<int>() || field.value().as<int>() < 5 || field.value().as<int>() > 3600) return false;
        } else return false;
      }
    } else if (!strcmp(key, "clock")) {
      if (!entry.value().is<JsonObjectConst>()) return false;
      for (const auto& field : entry.value().as<JsonObjectConst>()) {
        const char* name = field.key().c_str();
        if (!strcmp(name, "nightEnabled")) {
          if (!field.value().is<bool>()) return false;
        } else if (!strcmp(name, "nightLevel")) {
          if (!field.value().is<uint8_t>() || field.value().as<int>() > 100) return false;
        } else if (!strcmp(name, "nightStart") || !strcmp(name, "nightEnd") ||
                   !strcmp(name, "tz") || !strcmp(name, "tzPosix")) {
          const char* value = field.value().as<const char*>();
          if (!value || !*value || strlen(value) > 80) return false;
        } else return false;
      }
    } else return false;
  }
  // ETags live in RAM. On a reboot compare effective values before writing flash.
  std::unique_ptr<Settings> next(new (std::nothrow) Settings(s));
  if (!next) return false;
  settingsApplyJson(*next, src);
  if (s.mode == next->mode && s.remote.url == next->remote.url && s.remote.pollSec == next->remote.pollSec &&
      s.brightness == next->brightness && s.rotation == next->rotation && s.clock.tz == next->clock.tz &&
      s.clock.tzPosix == next->clock.tzPosix && s.clock.nightEnabled == next->clock.nightEnabled &&
      s.clock.nightLevel == next->clock.nightLevel && s.clock.nightStartMin == next->clock.nightStartMin &&
      s.clock.nightEndMin == next->clock.nightEndMin) return true;
  if (!save(*next)) return false;
  s = *next;
  changed = true;
  return true;
}
}  // namespace remote
