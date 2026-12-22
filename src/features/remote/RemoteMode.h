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
  bool showOffline(const Settings& s);

 private:
  const char* download(const Settings& s, remote::Frame& frame, String& tag);
  const char* fetch(const Settings& s);
  uint32_t last_ = 0, interval_ = 0;
  uint8_t failures_ = 0;
  bool showing_ = false, triedRestore_ = false;
  uint32_t savedAt_ = 0, savedUrl_ = 0;
  uint8_t badge_ = 0;
  void snapshot(const Settings& s, const remote::Frame& frame);
  void showFailure(bool connected);
  String etag_;
};

extern RemoteMode g_remoteMode;
