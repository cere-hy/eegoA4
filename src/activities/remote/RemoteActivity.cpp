#include "RemoteActivity.h"

#include <Arduino.h>       // millis, esp_restart path
#include <BlePushGatt.h>   // g_bleConnected, sendRemoteFrame
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <remote_evt.h>     // 24B encoder + event ids + rm_mode_param

#include <esp_system.h>     // esp_restart

#include <cstdio>          // snprintf

#include "fontIds.h"

namespace {

// 34-remoteproto: 9 cells, row-major. Event ids are identical in both modes
// (handoff §2.3 / design §2.3); only labels and param differ by mode.
constexpr uint8_t kGridEvent[9] = {3, 1, 4, 5, 9, 6, 7, 8, 2};
const char* const kGridVideo[9] = {"上一", "播放", "下一", "音量+", "主页", "音量-", "翻页", "返回", "暂停"};
const char* const kGridMouse[9] = {"上移", "播放暂停", "下移", "左移", "主页", "右移", "轻点", "返回", "翻页"};

// Geometry (34-batch v2 corrected): 480x800, key 140x140, margin 18, gap 12.
// 18+140+12+140+12+140+18 = 480. Row tops y=104/256/408. Hot zone +4px.
constexpr int kScreenW = 480;
constexpr int kMargin = 18;
constexpr int kCell = 140;
constexpr int kGap = 12;
constexpr int kRowTop[3] = {104, 256, 408};
constexpr int kHotPad = 4;
constexpr int kInfoTop = 560;   // info band below the grid
constexpr int kInfoH = 134;
constexpr int kPillTop = 708;

int cellX(int col) { return kMargin + col * (kCell + kGap); }
int cellY(int row) { return kRowTop[row]; }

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
  LOG_INF("REMOTE", "REMOTE_EVT seq=%u event=%u len=%u param=%u notify=%s",
          (unsigned)(seq_ - 1), (unsigned)event, (unsigned)REMOTE_EVT_LEN, (unsigned)param,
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
  // Side Up/Down -> ev5/ev6, param ALWAYS 0 in both modes (volume +/-).
  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    sendRemoteEvent(REMOTE_EVT_VOL_UP, 0, 100);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    sendRemoteEvent(REMOTE_EVT_VOL_DOWN, 0, 101);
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
    sendRemoteEvent(REMOTE_EVT_TILT_L, mode_ == 1 ? rm_mode_param(step_) : 0, 103);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    sendRemoteEvent(REMOTE_EVT_TILT_R, mode_ == 1 ? rm_mode_param(step_) : 0, 104);
    return true;
  }
  return false;
}

bool RemoteActivity::handleTouchGrid() {
  int tx = 0, ty = 0;
  if (!mappedInput.wasScreenTapped(tx, ty)) return false;

  // Header back arrow (top-left band) -> force exit.
  if (ty < 60 && tx < 70) {
    LOG_INF("REMOTE", "header back tap: exit");
    esp_restart();
    return true;
  }

  // Two mode pills (video / mouse). Tap the OTHER pill = switch mode locally
  // (no frame); tap the CURRENT pill = no action. Long-press current pill is
  // handled in loop() via wasLongPressed(Confirm,600) -> cycle step.
  const int pillW = 180, pillH = 40;
  const int pillVideoX = 40, pillMouseX = kScreenW - 40 - pillW;
  const bool inVideo = tx >= pillVideoX - kHotPad && tx < pillVideoX + pillW + kHotPad &&
                       ty >= kPillTop - kHotPad && ty < kPillTop + pillH + kHotPad;
  const bool inMouse = tx >= pillMouseX - kHotPad && tx < pillMouseX + pillW + kHotPad &&
                       ty >= kPillTop - kHotPad && ty < kPillTop + pillH + kHotPad;
  if (inVideo || inMouse) {
    const uint8_t target = inMouse ? 1 : 0;
    if (target != mode_) {
      mode_ = target;
      LOG_INF("REMOTE", "mode switch -> %s (local, no frame)", mode_ ? "mouse" : "video");
      requestUpdate();
    }
    return true;  // current pill tap = no action, still consumed
  }

  // 3x3 grid tap (hot zone expanded by kHotPad on all sides).
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      const int x = cellX(col), y = cellY(row);
      if (tx >= x - kHotPad && tx < x + kCell + kHotPad && ty >= y - kHotPad && ty < y + kCell + kHotPad) {
        const int cell = row * 3 + col;
        sendRemoteEvent(gridEvent(cell), gridParam(mode_, cell), 200 + cell);
        return true;
      }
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
      const int pillW = 180, pillH = 40;
      const int pillVideoX = 40, pillMouseX = kScreenW - 40 - pillW;
      const bool inVideo = lx >= pillVideoX - kHotPad && lx < pillVideoX + pillW + kHotPad &&
                           ly >= kPillTop - kHotPad && ly < kPillTop + pillH + kHotPad;
      const bool inMouse = lx >= pillMouseX - kHotPad && lx < pillMouseX + pillW + kHotPad &&
                           ly >= kPillTop - kHotPad && ly < kPillTop + pillH + kHotPad;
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

void RemoteActivity::paint(RenderLock& /*lock*/) {
  renderer.clearScreen();

  // Header: back arrow + title.
  renderer.drawText(UI_12_FONT_ID, 18, 40, "<", true, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, 60, 40, "遥控器", true, EpdFontFamily::BOLD);

  // 3x3 grid.
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      const int x = cellX(col), y = cellY(row);
      renderer.drawRect(x, y, kCell, kCell, true);  // normal: thin frame
      const char* label = gridLabel(mode_, row * 3 + col);
      const int tw = renderer.getTextWidth(NOTOSANS_14_FONT_ID, label);
      renderer.drawText(NOTOSANS_14_FONT_ID, x + (kCell - tw) / 2, y + kCell / 2 - 10, label);
    }
  }

  // Two mode pills; current one inverted + thick frame.
  const int pillW = 180, pillH = 40;
  const int pillVideoX = 40, pillMouseX = kScreenW - 40 - pillW;
  auto drawPill = [&](int x, const char* label, bool active) {
    if (active) {
      renderer.fillRect(x, kPillTop, pillW, pillH, true);        // inverted fill
      renderer.drawRect(x, kPillTop, pillW, pillH, 2, false);    // thick frame
      const int tw = renderer.getTextWidth(NOTOSANS_14_FONT_ID, label);
      renderer.drawText(NOTOSANS_14_FONT_ID, x + (pillW - tw) / 2, kPillTop + 12, label, false);
    } else {
      renderer.drawRect(x, kPillTop, pillW, pillH, true);        // thin frame
      const int tw = renderer.getTextWidth(NOTOSANS_14_FONT_ID, label);
      renderer.drawText(NOTOSANS_14_FONT_ID, x + (pillW - tw) / 2, kPillTop + 12, label, true);
    }
  };
  drawPill(pillVideoX, "模式：视频", mode_ == 0);
  drawPill(pillMouseX, "模式：鼠标", mode_ == 1);

  // Info band (134px, four lines): link / ack / step / exit hint.
  renderer.fillRect(0, kInfoTop, kScreenW, kInfoH, false);
  const int lh = 24;
  int ly = kInfoTop + 6;
  renderer.drawText(SMALL_FONT_ID, 18, ly, connected_ ? "已连接 · 可直接按键" : "未连接 · 等待重连"); ly += lh;
  char buf[48];
  snprintf(buf, sizeof(buf), "步长：%s（param=%u）", (step_ == 0 ? "大" : step_ == 1 ? "中" : "小"),
           (unsigned)rm_mode_param(step_));
  renderer.drawText(SMALL_FONT_ID, 18, ly, buf); ly += lh;
  renderer.drawText(SMALL_FONT_ID, 18, ly, "点另一模式钮=切态 · 长按当前钮=调步长"); ly += lh;
  renderer.drawText(SMALL_FONT_ID, 18, ly, "返回：点左上 < 或长按屏下中键");

  renderer.displayBuffer();
}
