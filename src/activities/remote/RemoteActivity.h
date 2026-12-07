#pragma once

// 34-remoteproto / R7-U1: remote-control page, laid out on the real visible
// area 552x768 (BoardConfig 768x552 rotated; not 480x800).
// Touch grid (two-mode 3x3) + two mode pills + side Up/Down +
// under-screen Left/Back/Right. Every key funnels through one sendRemoteEvent()
// arbitration point; device only emits 24B frames, all handling is on the APK.
//
// R7: the side volume keys no longer emit ev5/ev6 — they carry Pico tilt
// semantics (vol+ -> ev10, vol- -> ev11). ev5/ev6 now belong to grid cells
// 3 and 5 only. See RemoteKeyMap.h.
#include "activities/Activity.h"
#include "activities/remote/RemoteLayout.h"

#include <cstdint>

class RemoteActivity final : public Activity {
 public:
  RemoteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  ~RemoteActivity() override;

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }  // keep BLE + panel alive
  bool isHomeActivity() const override { return false; }

 private:
  // 0 = video, 1 = mouse. Step index 0=big(1) 1=mid(5) 2=small(9).
  uint8_t mode_ = 0;
  uint8_t step_ = 1;  // default mid (5), per 41-batch in-service value
  uint32_t seq_ = 0;  // power-on 0, no NVS, 32-bit wrap
  unsigned long lastSendMs_ = 0;
  int lastSource_ = -1;       // source id for the 30ms same-source debounce
  bool frameSentThisLoop_ = false;

  bool connected_ = false;    // snapshot of BLE link for the info band
  bool exitConfirmPending_ = false;  // R6 §3: guard against stacked exit dialogs
  static constexpr unsigned long kExitHoldMs = 600;  // R1: long-press BACK exit
  static constexpr unsigned long kDebounceMs = 30;   // R4: same-source debounce

  // Single arbitration + send entry. All keys call this, never a raw encoder.
  void sendRemoteEvent(uint8_t event, uint32_t param, int source);

  // Input handling split by source; each returns true if it consumed input.
  bool handleBackLongPress();   // R1: wasLongPressed(Back,600) -> esp_restart
  bool handleTouchGrid();       // 3x3 tap targets + 2 pills + full-width header band
  bool handlePhysicalKeys();    // side Up/Down + under-screen Left/Back/Right
  void requestExitWithConfirmation();  // R6 §3: local dialog, no frame

  void paint(RenderLock& lock);
  // R7-U1 §1: calibration frame (corner crosses + 50 px edge ticks). Compiled in
  // only with -DREMOTE_LAYOUT_RULER=1; never part of a shipped build. Reading it
  // back from a photo yields the glass origin/size if a unit ever disagrees with
  // the BoardConfig 768x552 value.
  void paintCalibrationRuler();

  static const char* gridLabel(uint8_t mode, int cell);
  static uint8_t gridEvent(int cell);      // event id per cell (mode-independent ids)
  uint32_t gridParam(uint8_t mode, int cell);  // needs step_
};
