#include "RemoteActivity.h"

#include <Arduino.h>       // millis, esp_restart path
#include <BlePushGatt.h>   // g_bleConnected, sendRemoteFrame
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <remote_evt.h>     // 24B encoder + event ids + rm_mode_param

#include <esp_system.h>     // esp_restart

#include <cstdio>          // snprintf
#include <string>          // truncated info lines

#include "RemoteKeyMap.h"                          // R7 §1: vol+/- == tilt L/R
#include "activities/util/ConfirmationActivity.h"  // R6 §3: local exit dialog
#include "fontIds.h"

namespace {

namespace L = remotelayout;

// R7-U1 §2: ONE face for both measuring and drawing. UI_12/UI_10 are the
// chained families (Latin bitmap -> builtin UI TTF at the SAME pt -> SD -> PUA),
// so getTextWidth() and drawText() resolve to the same glyphs. NOTOSANS_16/18
// are NOT usable here: their CJK glyph-miss path lands on the reader face at
// the reader's point size, which is why 30736 drew ~30 px Han into 24 px rows.
constexpr int kFontText = UI_12_FONT_ID;  // 12pt = 25 px em: title, keys, pills
constexpr int kFontInfo = UI_10_FONT_ID;  // 10pt = 21 px em: five info lines
// 150 DPI raster (EpdFontData.h:9): pt * 150 / 72. Used only to centre a text
// box vertically — getLineHeight() returns the Latin bitmap's advanceY, which
// under-reports the CJK variant's real height, so it must not drive layout.
constexpr int kEmText = 25;  // 12pt
constexpr int kEmInfo = 21;  // 10pt

// 34-remoteproto: 9 cells, row-major. Event ids are identical in both modes
// (handoff §2.3 / design §2.3); only labels and param differ by mode.
constexpr uint8_t kGridEvent[9] = {3, 1, 4, 5, 9, 6, 7, 8, 2};
// R6 §4: right-hand volume keys are explicitly labelled + / -. U+2212 for the
// minus so the glyph matches the design doc's VOL- wording.
const char* const kGridVideo[9] = {"上一", "播放", "下一", "音量+", "主页", "音量−", "翻页", "返回", "暂停"};
const char* const kGridMouse[9] = {"上移", "播放暂停", "下移", "左移", "主页", "右移", "轻点", "返回", "翻页"};

}  // namespace

RemoteActivity::RemoteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("Remote", renderer, mappedInput) {}

RemoteActivity::~RemoteActivity() {
  // HeaderBackTapTarget is not used here; nothing global to clear.
}

const char* RemoteActivity::gridLabel(uint8_t mode, int cell) {
  return mode == 1 ? kGridMouse[cell] : kGridVideo[cell];
}

uint8_t RemoteActivity::gridEvent(int cell) { return kGridEvent[cell]; }

uint32_t RemoteActivity::gridParam(uint8_t mode, int cell) {
  const uint8_t ev = kGridEvent[cell];
  if (ev == 8 || ev == 9) return 0;              // BACK / HOME always 0
  if (mode == 0) return 0;                        // video mode: 0 for ev1/2/3..7
  if (ev == 1 || ev == 2) return 1;               // mouse toggle/page: mode only
  return rm_mode_param(step_);                    // ev3..7: 1 | (step << 2)
}

void RemoteActivity::sendRemoteEvent(uint8_t event, uint32_t param, int source) {
  // R4 arbitration: at most one frame per loop pass, and 30ms same-source
  // debounce on top of the InputManager's global 5ms. Never call a raw encoder
  // from anywhere else.
  if (frameSentThisLoop_) return;
  const unsigned long now = millis();
  if (source == lastSource_ && (now - lastSendMs_) < kDebounceMs) return;

  uint8_t frame[REMOTE_EVT_LEN];
  remote_evt_encode(frame, event, 0, millis(), param, seq_);
  ++seq_;  // 32-bit natural wrap; power-on 0, never persisted

  const bool queued = blepushgatt::sendRemoteFrame(frame, REMOTE_EVT_LEN);
  frameSentThisLoop_ = true;
  lastSendMs_ = now;
  lastSource_ = source;
  // R6 §4: side physical keys have no on-screen label; annotate the event=5/6
  // log line so the volume+/volume- path stays auditable.
  const char* volNote = event == REMOTE_EVT_VOL_UP     ? "(vol+/grid)"
                        : event == REMOTE_EVT_VOL_DOWN ? "(vol-/grid)"
                        : event == REMOTE_EVT_TILT_L   ? "(tiltL=up)"
                        : event == REMOTE_EVT_TILT_R   ? "(tiltR=down)"
                                                       : "";
  LOG_INF("REMOTE", "REMOTE_EVT seq=%u event=%u%s len=%u param=%u notify=%s",
          (unsigned)(seq_ - 1), (unsigned)event, volNote, (unsigned)REMOTE_EVT_LEN, (unsigned)param,
          queued ? "queued" : "err");
  if (!queued) LOG_INF("REMOTE", "not_ready (STATUS CCCD unsubscribed or link down)");
  requestUpdate();
}

bool RemoteActivity::handleBackLongPress() {
  // R1: must be polled BEFORE wasReleased(Back). wasLongPressed is one-shot and
  // internally calls suppressNextRelease(Back); ActivityManager::loop():114
  // consumes that suppression, so the same hold never emits ev8.
  if (mappedInput.wasLongPressed(MappedInputManager::Button::Back, kExitHoldMs)) {
    LOG_INF("REMOTE", "BACK held >=%lums: force exit (ev8 suppressed)", kExitHoldMs);
    esp_restart();
    return true;
  }
  return false;
}

bool RemoteActivity::handlePhysicalKeys() {
  // R7 §1 + R7-U3: side volume keys carry Pico TILT semantics, not volume.
  //   mouse mode : vol+ -> ev10 TILT_L, vol- -> ev11 TILT_R  (verified good, unchanged)
  //   video mode : vol+ -> ev11 TILT_R, vol- -> ev10 TILT_L  (R7-U3: pair swapped)
  // Only the event id differs by mode; param still shares rm_mode_param() with
  // the grid: 0 in video, 1|(step<<2) in mouse.
  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    sendRemoteEvent(remotekey::sideVolumeEvent(true, mode_ == 1),
                    remotekey::volumeParam(mode_ == 1, step_), 100);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    sendRemoteEvent(remotekey::sideVolumeEvent(false, mode_ == 1),
                    remotekey::volumeParam(mode_ == 1, step_), 101);
    return true;
  }
  // Short BACK -> ev8(param=0). Long-press was already handled in loop().
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    sendRemoteEvent(REMOTE_EVT_BACK, 0, 102);
    return true;
  }
  // Under-screen Left/Right -> ev10/ev11 (physical-key reuse of tilt semantics).
  // All four front buttons were locked to factory bits at remote boot (R3), so
  // these logical keys are the same physical bits long-press uses.
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    sendRemoteEvent(remotekey::volumeEvent(true), remotekey::volumeParam(mode_ == 1, step_), 103);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    sendRemoteEvent(remotekey::volumeEvent(false), remotekey::volumeParam(mode_ == 1, step_), 104);
    return true;
  }
  return false;
}

void RemoteActivity::requestExitWithConfirmation() {
  // R6 §3: header-band tap (arrow / title / blank) opens a LOCAL confirmation.
  // No 24B frame, no protocol change. Confirm -> the same esp_restart() path
  // R1 uses to leave the one-shot REMOTE boot mode; cancel -> stay here.
  if (exitConfirmPending_) return;
  exitConfirmPending_ = true;
  const std::string heading = tr(STR_REMOTE_EXIT_TITLE);
  const std::string body = tr(STR_REMOTE_EXIT_BODY);
  startActivityForResult(
      std::make_unique<ConfirmationActivity>(renderer, mappedInput, heading, body, tr(STR_CANCEL),
                                             tr(STR_REMOTE_EXIT_CONFIRM)),
      [this](const ActivityResult& result) {
        exitConfirmPending_ = false;
        if (result.isCancelled) {
          requestUpdate();
          return;
        }
        LOG_INF("REMOTE", "header exit confirmed: restart to normal boot mode");
        esp_restart();
      });
}

bool RemoteActivity::handleTouchGrid() {
  int tx = 0, ty = 0;
  if (!mappedInput.wasScreenTapped(tx, ty)) return false;

  // R6 §3: the FULL header band x=[0,480] y=[44,86] is one "back" target.
  // The production hit test lives in RemoteLayout.h and is shared verbatim
  // with the host-side assertions, so painter and dispatcher cannot drift.
  const L::Zone zone = L::hitTest(tx, ty);
  if (zone == L::Zone::Header) {
    LOG_INF("REMOTE", "header band tap (%d,%d): exit confirmation", tx, ty);
    requestExitWithConfirmation();
    return true;
  }

  // Two mode pills (video / mouse). Tap the OTHER pill = switch mode locally
  // (no frame); tap the CURRENT pill = no action. Long-press current pill is
  // handled in loop() via wasScreenLongPress() -> cycle step.
  if (zone == L::Zone::PillVideo || zone == L::Zone::PillMouse) {
    const uint8_t target = zone == L::Zone::PillMouse ? 1 : 0;
    if (target != mode_) {
      mode_ = target;
      LOG_INF("REMOTE", "mode switch -> %s (local, no frame)", mode_ ? "mouse" : "video");
      requestUpdate();
    }
    return true;  // current pill tap = no action, still consumed
  }

  // 3x3 grid: per-cell hitbox derived from the shared layout (visual +/- 4,
  // row-1 top clipped to the 92 buffer edge). Event/param mapping untouched.
  if (zone == L::Zone::Grid) {
    const int cell = L::gridCellAt(tx, ty);
    if (cell >= 0) {
      sendRemoteEvent(gridEvent(cell), gridParam(mode_, cell), 200 + cell);
      return true;
    }
  }
  return false;
}

void RemoteActivity::onEnter() {
  Activity::onEnter();
  connected_ = blepushgatt::g_bleConnected.load(std::memory_order_acquire);
  // Single repaint path: the framework calls render() which paints + displays.
  requestUpdate();
}

void RemoteActivity::loop() {
  frameSentThisLoop_ = false;  // R4: reset the one-frame-per-pass arbiter

  // R1: long-press BACK has priority over every other input and over the short
  // release. Poll it first.
  if (handleBackLongPress()) return;

  // Design §2 / UI令15: long-press the CURRENT mode pill cycles step (local
  // only, no frame). Uses the SDK touch long-press classifier, which returns
  // the contact coordinates and self-suppresses the ensuing finger lift so
  // the tap can't also flip mode.
  if (mappedInput.hasTouch()) {
    int lx = 0, ly = 0;
    if (mappedInput.wasScreenLongPress(lx, ly)) {
      const bool inVideo = L::inside(lx, ly, L::pillHit(false));
      const bool inMouse = L::inside(lx, ly, L::pillHit(true));
      if (inVideo || inMouse) {
        // Long-press is meaningful on the CURRENT pill only; on the other pill
        // treat it as a mode switch (tap semantics) to avoid surprise.
        if ((inVideo && mode_ == 0) || (inMouse && mode_ == 1)) {
          step_ = (step_ + 1) % 3;  // big(1)->mid(5)->small(9)->big
          LOG_INF("REMOTE", "pill long-press: step -> %u (param=%u, local)", (unsigned)step_,
                  (unsigned)rm_mode_param(step_));
        } else {
          mode_ = inMouse ? 1 : 0;
          LOG_INF("REMOTE", "pill long-press (other): switch mode -> %u (local)", (unsigned)mode_);
        }
        requestUpdate();
        return;
      }
    }
  }

  bool changed = handleTouchGrid();
  if (!changed) changed = handlePhysicalKeys();
  if (changed) {
    const bool nowConnected = blepushgatt::g_bleConnected.load(std::memory_order_acquire);
    if (nowConnected != connected_) {
      connected_ = nowConnected;
      requestUpdate();
    }
  }
}

void RemoteActivity::render(RenderLock&& lock) {
  paint(lock);
}

#if defined(REMOTE_LAYOUT_RULER) && REMOTE_LAYOUT_RULER
// R7-U1 §1 — calibration only. Four 10 px crosses at the corners, a centre
// cross, and 50 px ticks along every edge. If a field unit's glass ever
// disagrees with BoardConfig (768x552), flash with -DREMOTE_LAYOUT_RULER=1,
// photograph the frame, and read the offset of the crosses from the bezel.
void RemoteActivity::paintCalibrationRuler() {
  auto cross = [&](int x, int y, int arm) {
    renderer.drawLine(x - arm, y, x + arm, y, 1, true);
    renderer.drawLine(x, y - arm, x, y + arm, 1, true);
  };
  const int x1 = L::kVisibleX + L::kVisibleW - 1;
  const int y1 = L::kVisibleY + L::kVisibleH - 1;
  cross(L::kVisibleX + 5, L::kVisibleY + 5, 5);
  cross(x1 - 5, L::kVisibleY + 5, 5);
  cross(L::kVisibleX + 5, y1 - 5, 5);
  cross(x1 - 5, y1 - 5, 5);
  cross(L::kVisibleX + L::kVisibleW / 2, L::kVisibleY + L::kVisibleH / 2, 10);

  for (int x = L::kVisibleX; x < L::kVisibleX + L::kVisibleW; x += 50) {
    const int len = (x % 100 == 0) ? 8 : 4;
    renderer.drawLine(x, L::kVisibleY, x, L::kVisibleY + len, 1, true);
    renderer.drawLine(x, y1, x, y1 - len, 1, true);
  }
  for (int y = L::kVisibleY; y < L::kVisibleY + L::kVisibleH; y += 50) {
    const int len = (y % 100 == 0) ? 8 : 4;
    renderer.drawLine(L::kVisibleX, y, L::kVisibleX + len, y, 1, true);
    renderer.drawLine(x1, y, x1 - len, y, 1, true);
  }
}
#endif

void RemoteActivity::paint(RenderLock& /*lock*/) {
  renderer.clearScreen();

#if defined(REMOTE_LAYOUT_RULER) && REMOTE_LAYOUT_RULER
  paintCalibrationRuler();
  renderer.displayBuffer();
  return;
#endif

  // ---- header band 40..90: chevron + title, both at the grid's left margin.
  // The chevron is drawn as two strokes, not a glyph: 30736 showed the ASCII
  // "<" vanishing when the font was swapped, and a stroke cannot go missing.
  {
    const int cy = (L::kHeaderTop + L::kHeaderVisualBottom) / 2;  // 65
    const int cx = L::kMarginX;                                  // 66
    renderer.drawLine(cx + 10, cy - 8, cx + 2, cy, 2, true);
    renderer.drawLine(cx + 2, cy, cx + 10, cy + 8, 2, true);
    // Clear of the 12 px chevron; box centred in the 50 px band.
    renderer.drawText(kFontText, cx + 24, L::kHeaderTop + (L::kHeaderVisualBottom - L::kHeaderTop - kEmText) / 2,
                      "遥控器", true, EpdFontFamily::BOLD);
  }

  // ---- 3x3 grid: 110..530, 130x130 r16, label 12pt centred both ways.
  // R7-U2: vertical placement comes from the shared centredTextY(), the same
  // call the pills make. No per-site magic numbers.
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      const int x = L::kColX[col], y = L::kRowTop[row];
      renderer.drawRoundedRect(x, y, L::kCellW, L::kCellH, 1, L::kRadiusCell, true);
      const char* label = gridLabel(mode_, row * 3 + col);
      const int tw = renderer.getTextWidth(kFontText, label);  // same face as draw
      renderer.drawText(kFontText, x + (L::kCellW - tw) / 2, L::centredTextY(y, L::kCellH, L::kUi12Ink), label);
    }
  }

  // ---- two mode pills 560..600: 160x40, radius 20. Active = filled.
  // R7-U2: both branches take the ONE value pillTextY() returns; only fill,
  // stroke and colour differ between them.
  auto drawPill = [&](int x, const char* label, bool active, bool mouse) {
    const int tw = renderer.getTextWidth(kFontText, label);
    const int ty = L::pillTextY(mouse);
    if (active) {
      renderer.fillRoundedRect(x, L::kPillTop, L::kPillW, L::kPillH, L::kRadiusPill, Color::Black);
      renderer.drawText(kFontText, x + (L::kPillW - tw) / 2, ty, label, false);
    } else {
      renderer.drawRoundedRect(x, L::kPillTop, L::kPillW, L::kPillH, 1, L::kRadiusPill, true);
      renderer.drawText(kFontText, x + (L::kPillW - tw) / 2, ty, label, true);
    }
  };
  drawPill(L::kPillVideoX, "模式：视频", mode_ == 0, false);
  drawPill(L::kPillMouseX, "模式：鼠标", mode_ == 1, true);

  // ---- info band 616..736: five lines, 24 px pitch, centred on the glass
  // axis (276), each measured and truncated against kTextMaxW = 512 so a longer
  // translation can never run off the panel again.
  char buf[48];
  snprintf(buf, sizeof(buf), "步长：%s (param=%u)", (step_ == 0 ? "大" : step_ == 1 ? "中" : "小"),
           (unsigned)rm_mode_param(step_));
  const char* lines[L::kInfoLines] = {
      connected_ ? "已连接 · 可直接按键" : "未连接 · 等待重连",
      buf,
      "点别的模式钮切态 · 长按调步长",
      "音量键/屏下键=翻页",
      "点左上返回",
  };
  for (int i = 0; i < L::kInfoLines; ++i) {
    const int y = L::kInfoTop + i * L::kInfoLineH + (L::kInfoLineH - kEmInfo) / 2;
    int tw = renderer.getTextWidth(kFontInfo, lines[i]);
    if (tw > L::kTextMaxW) {
      // Hard guard: log the offending width, then draw the clipped form so the
      // line physically cannot cross the 20 px side margin.
      LOG_ERR("REMOTE", "info line %d over-wide: %d > %d (%s)", i, tw, L::kTextMaxW, lines[i]);
      const std::string fitted = renderer.truncatedText(kFontInfo, lines[i], L::kTextMaxW);
      renderer.drawText(kFontInfo, L::kTextCentreX - renderer.getTextWidth(kFontInfo, fitted.c_str()) / 2, y,
                        fitted.c_str());
      continue;
    }
    renderer.drawText(kFontInfo, L::kTextCentreX - tw / 2, y, lines[i]);
  }

  renderer.displayBuffer();
}
