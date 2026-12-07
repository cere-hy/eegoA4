#include "RemoteBootMode.h"

#include <Logging.h>

#include <atomic>

#include "CrossPointSettings.h"

namespace remoteboot {

namespace {
std::atomic<bool> s_active{false};
}

void lockFactoryButtonMap() {
  // 34-remoteproto R3 fix: the remote boot is a dedicated, deterministic mode.
  // Pin all four logical front buttons back to their factory physical bits so
  // a user's ButtonRemapActivity remap cannot make short-press (logical Back)
  // and long-press (also logical Back) diverge. Defaults from
  // CrossPointSettings.h:93-96: Back=0 Confirm=1 Left=2 Right=3.
  SETTINGS.frontButtonBack = CrossPointSettings::FRONT_HW_BACK;
  SETTINGS.frontButtonConfirm = CrossPointSettings::FRONT_HW_CONFIRM;
  SETTINGS.frontButtonLeft = CrossPointSettings::FRONT_HW_LEFT;
  SETTINGS.frontButtonRight = CrossPointSettings::FRONT_HW_RIGHT;
  LOG_INF("RBOOT", "front-button map locked to factory: B=%u C=%u L=%u R=%u",
          (unsigned)SETTINGS.frontButtonBack, (unsigned)SETTINGS.frontButtonConfirm,
          (unsigned)SETTINGS.frontButtonLeft, (unsigned)SETTINGS.frontButtonRight);
}

void activate() {
  lockFactoryButtonMap();
  s_active.store(true, std::memory_order_release);
  LOG_INF("RBOOT", "remote-control boot active");
}

bool active() { return s_active.load(std::memory_order_acquire); }

}  // namespace remoteboot
