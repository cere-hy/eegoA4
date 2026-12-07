#include "BootMode.h"

#include <Logging.h>
#include <nvs.h>
#include <nvs_flash.h>

namespace bootmode {

void set(Mode mode) {
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened != ESP_OK) {
    LOG_ERR("BOOTM", "nvs_open(boot_mode) failed: 0x%X", static_cast<unsigned>(opened));
    return;
  }
  esp_err_t err = nvs_set_u8(handle, kKey, static_cast<uint8_t>(mode));
  if (err == ESP_OK) {
    // Immediate commit — a power cut right after esp_restart() must still show
    // the new value on the next boot. Same pattern as DeviceSecret.cpp.
    err = nvs_commit(handle);
  }
  nvs_close(handle);
  if (err != ESP_OK) {
    LOG_ERR("BOOTM", "boot_mode write/commit failed: 0x%X", static_cast<unsigned>(err));
    return;
  }
  LOG_INF("BOOTM", "boot_mode=%u committed", static_cast<unsigned>(mode));
}

Mode consume() {
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(kNamespace, NVS_READWRITE, &handle);
  if (opened != ESP_OK) {
    LOG_ERR("BOOTM", "nvs_open(boot_mode) failed: 0x%X; assuming NORMAL", static_cast<unsigned>(opened));
    return Mode::NORMAL;
  }

  uint8_t raw = static_cast<uint8_t>(Mode::NORMAL);
  const esp_err_t read = nvs_get_u8(handle, kKey, &raw);
  // 34-remoteproto: accept WIFI and REMOTE; anything else (incl. a corrupt value)
  // collapses to NORMAL. Both are one-shot modes consumed identically.
  Mode observed = Mode::NORMAL;
  if (read == ESP_OK) {
    if (raw == static_cast<uint8_t>(Mode::WIFI)) observed = Mode::WIFI;
    else if (raw == static_cast<uint8_t>(Mode::REMOTE)) observed = Mode::REMOTE;
  }

  // Consume: a WIFI/REMOTE request is one-shot. Write it back to NORMAL
  // immediately so a later power cut during this session can never re-enter
  // the special mode. Destructive read: entering the mode already clears NVS,
  // so exiting (restart) needs no boot_mode manipulation.
  if (observed != Mode::NORMAL) {
    const esp_err_t err = nvs_set_u8(handle, kKey, static_cast<uint8_t>(Mode::NORMAL)) == ESP_OK
                              ? nvs_commit(handle)
                              : ESP_FAIL;
    if (err == ESP_OK) {
      LOG_INF("BOOTM", "boot_mode=%u consumed; reset to NORMAL", static_cast<unsigned>(observed));
    } else {
      LOG_ERR("BOOTM", "boot_mode consume commit failed: 0x%X", static_cast<unsigned>(err));
    }
  }
  nvs_close(handle);
  return observed;
}

}  // namespace bootmode
