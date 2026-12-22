#pragma once
#include "Mode.h"

namespace remote { class Frame; }

class RemoteMode : public DisplayMode {
 public:
  const char* id() const override { return "remote"; }
  uint8_t modeConst() const override { return MODE_REMOTE; }
  void invalidate(const Settings&) override;
  void service(const Settings& s) override;
  void refresh() { interval_ = 0; }

 private:
  const char* download(const Settings& s, remote::Frame& frame, String& tag);
  const char* fetch(const Settings& s);
  uint32_t last_ = 0, interval_ = 0;
  uint8_t failures_ = 0;
  bool showing_ = false;
  String etag_;
};

extern RemoteMode g_remoteMode;
