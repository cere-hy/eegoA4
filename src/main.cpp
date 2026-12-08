#include <Arduino.h>
#include <BlePageTurner.h>
#include <AiResultSink.h>
#include <BlePushGatt.h>
#include <PushTextSink.h>  // B6.5 S2: text-push GATT glue (BEGIN→READY handshake)
#ifdef PUSH_TEST_INJECT_WRITE_FAIL
extern "C" void push_test_set_fail_point(int p);  // 000-39b1a-t: test-only, defined in PushTextSink.cpp
#endif
#include <ScenePush.h>  // diag-pace: non-blocking pacer for multi-frame 0x1A bursts
#include <WallpaperDecoderApi.h>  // 000-39b2: palette PNG -> 2bpp direct wallpaper
#include <WallpaperReceiverApi.h>  // 000-39b2c: wallpaper RX -> .part -> decode -> rename -> pending
#include <BoardConfig.h>
#include <Epub.h>
#include <FontCacheManager.h>
#include <FontDecompressor.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <PageWave.h>  // 41c-R1: NVS page_wave -> freeink::g_pageWave
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalMemory.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <Logging.h>
#include <HeapWatch.h>  // 41f: internal-heap low-water sentinel
#include <PushEmbeddedFont.h>  // S3c+ global字级 fallback install
#include <SPI.h>
#include <TrustedTime.h>
#include <VectorFontSupport.h>
#include <WiFi.h>
#include <XteinkDetect.h>
#include <builtinFonts/all.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <time.h>

#include <atomic>
#include <cstdarg>
#include <cstring>

#include "BootMode.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "KOReaderCredentialStore.h"
#include "LcpPassphraseStore.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "OpdsTokenStore.h"
#include "RecentBooksStore.h"
#include "RemoteBootMode.h"  // 34-remoteproto: remote-control boot latch + button-map lock
#include "SdCardFontSystem.h"
#include "WifiCredentialStore.h"
#include "WifiTransferMode.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "platform/UsbSerialJtagHandoff.h"
#include "util/ButtonNavigator.h"
#include "util/PluginEvents.h"
#include "util/ScreenshotUtil.h"
#include "util/SlideSwitch.h"
#include "util/Timezones.h"

#if CROSSPOINT_VECTOR_FONTS
// Rendering (incl. FreeType TTF rasterization) runs on the Arduino loop task.
// The default 8 KB stack overflows inside FreeType's FT_Open_Face / variable-font
// parsing. This runtime override applies even with the prebuilt (dio_opi) core,
// where CONFIG_ARDUINO_LOOP_STACK_SIZE from sdkconfig is baked in and ignored.
// Vector-font boards only: without TTF the stock loop stack has always sufficed,
// and non-PSRAM boards need the 16KB back in DRAM.
SET_LOOP_TASK_STACK_SIZE(24 * 1024)
#endif

GfxRenderer renderer(display);
MappedInputManager mappedInputManager(gpio, renderer);
ActivityManager activityManager(renderer, mappedInputManager);
FontDecompressor fontDecompressor;
SdCardFontSystem sdFontSystem;
FontCacheManager fontCacheManager(renderer.getFontMap(), renderer.getSdCardFonts(), renderer.getTtfFonts());
static unsigned long allowSleepAt = 0;

// Fonts
// S3c+: the built-in Noto Sans fonts use MUTABLE EpdFontData copies so their
// glyphMissHandler/vectorBitmapHandler can be wired to the embedded PUSH/FAST
// face (字级 fallback: current font -> builtin.ttf -> PIF1 -> SD -> placeholder).
// All baked metrics/kerning/interval tables are copied byte-for-byte; only the
// miss path is added. installGlobalFallback() is called after the embedded face
// is built in setup(), but the handlers use a stable holder so wiring is once.
static EpdFontData g_noto14reg(notosans_14_regular), g_noto14bold(notosans_14_bold),
    g_noto14italic(notosans_14_italic), g_noto14bi(notosans_14_bolditalic);
EpdFont notosans14RegularFont(&g_noto14reg);
EpdFont notosans14BoldFont(&g_noto14bold);
EpdFont notosans14ItalicFont(&g_noto14italic);
EpdFont notosans14BoldItalicFont(&g_noto14bi);
EpdFontFamily notosans14FontFamily(14, &notosans14RegularFont, &notosans14BoldFont, &notosans14ItalicFont,
                                   &notosans14BoldItalicFont);
#ifndef OMIT_FONTS
static EpdFontData g_noto12reg(notosans_12_regular), g_noto12bold(notosans_12_bold),
    g_noto12italic(notosans_12_italic), g_noto12bi(notosans_12_bolditalic);
EpdFont notosans12RegularFont(&g_noto12reg);
EpdFont notosans12BoldFont(&g_noto12bold);
EpdFont notosans12ItalicFont(&g_noto12italic);
EpdFont notosans12BoldItalicFont(&g_noto12bi);
EpdFontFamily notosans12FontFamily(12, &notosans12RegularFont, &notosans12BoldFont, &notosans12ItalicFont,
                                   &notosans12BoldItalicFont);
static EpdFontData g_noto16reg(notosans_16_regular), g_noto16bold(notosans_16_bold),
    g_noto16italic(notosans_16_italic), g_noto16bi(notosans_16_bolditalic);
EpdFont notosans16RegularFont(&g_noto16reg);
EpdFont notosans16BoldFont(&g_noto16bold);
EpdFont notosans16ItalicFont(&g_noto16italic);
EpdFont notosans16BoldItalicFont(&g_noto16bi);
EpdFontFamily notosans16FontFamily(16, &notosans16RegularFont, &notosans16BoldFont, &notosans16ItalicFont,
                                   &notosans16BoldItalicFont);
static EpdFontData g_noto18reg(notosans_18_regular), g_noto18bold(notosans_18_bold),
    g_noto18italic(notosans_18_italic), g_noto18bi(notosans_18_bolditalic);
EpdFont notosans18RegularFont(&g_noto18reg);
EpdFont notosans18BoldFont(&g_noto18bold);
EpdFont notosans18ItalicFont(&g_noto18italic);
EpdFont notosans18BoldItalicFont(&g_noto18bi);
EpdFontFamily notosans18FontFamily(18, &notosans18RegularFont, &notosans18BoldFont, &notosans18ItalicFont,
                                   &notosans18BoldItalicFont);

#endif  // OMIT_FONTS

EpdFont smallFont(&ubuntu_8_regular);
EpdFontFamily smallFontFamily(8, &smallFont);

EpdFont ui10RegularFont(&ubuntu_10_regular);
EpdFont ui10BoldFont(&ubuntu_10_bold);
EpdFontFamily ui10FontFamily(10, &ui10RegularFont, &ui10BoldFont);

EpdFont ui12RegularFont(&ubuntu_12_regular);
EpdFont ui12BoldFont(&ubuntu_12_bold);
EpdFontFamily ui12FontFamily(12, &ui12RegularFont, &ui12BoldFont);

// Definitions for SilentRestart.h. RTC_NOINIT survives ESP.restart() but not power loss.
RTC_NOINIT_ATTR uint32_t silentRebootMagic;
RTC_NOINIT_ATTR uint32_t silentRebootTarget;
RTC_NOINIT_ATTR uint32_t silentRebootPayload;
constexpr uint32_t SILENT_REBOOT_MAGIC = 0xC1EAB007;
constexpr uint32_t SILENT_REBOOT_TARGET_HOME = 0;
constexpr uint32_t SILENT_REBOOT_TARGET_READER = 1;
constexpr uint32_t SILENT_REBOOT_TARGET_SETTINGS = 2;
constexpr uint32_t SILENT_REBOOT_TARGET_JOIN_NETWORK = 3;
constexpr uint32_t SILENT_REBOOT_TARGET_MAX = SILENT_REBOOT_TARGET_JOIN_NETWORK;
constexpr uint32_t SILENT_REBOOT_LIGHT_ON = 1U << 0;
constexpr uint32_t SILENT_REBOOT_SUPPRESS_POWER = 1U << 1;

// How the device is coming back to life, resolved once at boot. Both resume
// flows suppress the splash and leave the panel holding its pre-boot frame; a
// plain boot shows the splash. See setup() for the resolution.
enum class BootResume : uint8_t {
  Splash,          // cold boot, flash, panic, or plain reboot
  Silent,          // heap-defrag ESP.restart() (RTC flag; lost on power loss)
  SplashlessWake,  // wake from deep sleep with the splash suppressed by the SD flag
};

// Latched true once enterDeepSleep() commits to sleeping, before it tears down
// the current activity. WiFi activities call silentRestart() in onExit() to
// clear heap fragmentation on the way out, but deep sleep is a full chip reset
// on wake and already clears the heap, so rebooting here would just power the
// device back up against the user's sleep gesture. Never cleared:
// startDeepSleep() does not return, so a set latch only ends at the wakeup reset.
static bool deepSleepInProgress = false;
static unsigned long lastInputTime = 0;

// Screens that block auto-sleep can hold one static image for as long as they
// run. Once input stops, power the panel down as sleep does; the next paint wakes it.
static void idleDisplayWhileAwake() {
  constexpr unsigned long kIdleAfterMs = 30000;
  if (!activityManager.preventAutoSleep() || millis() - lastInputTime < kIdleAfterMs) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (lock.ownsLock()) display.controllerIdle();
}

// A silent restart is internal maintenance, so the light must come back exactly
// as the user left it. SETTINGS.frontlightOn is the saved preference and
// legitimately diverges from the live state (a wake with Restore Light on Wake
// off leaves the light off while the saved "was on" preference is kept), so
// carry the live state across the reboot instead of re-deriving it from
// settings. Cleared with the magic in setup().
static void armSilentReboot(const uint32_t target) {
  silentRebootTarget = target;
  silentRebootPayload = Frontlight.isOn() ? SILENT_REBOOT_LIGHT_ON : 0;
  if (mappedInputManager.suppressPowerAfterRestart()) silentRebootPayload |= SILENT_REBOOT_SUPPRESS_POWER;
  silentRebootMagic = SILENT_REBOOT_MAGIC;
}

// Returns instead of rebooting when sleep supersedes the reboot; callers keep
// running in that case.
static void silentRestartTo(const uint32_t target, const char* targetName) {
  if (deepSleepInProgress) return;  // sleeping supersedes the heap-defrag reboot
  armSilentReboot(target);
  LOG_DBG("MAIN", "Silent restart (target=%s)", targetName);
  // E-ink retains the previous frame until the target's first paint lands
  // (~2-3s). Without an overlay, users don't see the reboot and fire input
  // through to the new activity. On Home, Select on the default
  // selectorIndex=0 opens the most-recent book, looking like a trampoline back
  // to the reader they just exited.
  GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
  delay(50);
  ESP.restart();
}

void silentRestart() { silentRestartTo(SILENT_REBOOT_TARGET_HOME, "home"); }

void silentRestartToReader() { silentRestartTo(SILENT_REBOOT_TARGET_READER, "reader"); }

void silentRestartToSettings() { silentRestartTo(SILENT_REBOOT_TARGET_SETTINGS, "settings"); }

void silentRestartToJoinNetwork() {
  if (deepSleepInProgress) return;
#if FREEINK_CAP_TOUCH
  // A software reset would cycle touch/frontlight rails; those boards proceed
  // into Join Network without the fresh-heap reboot (return, don't stop WiFi —
  // this runs on the way *in*, unlike the exit-time silentRestart()).
  if (BoardConfig::hasTouch()) return;
#endif
  armSilentReboot(SILENT_REBOOT_TARGET_JOIN_NETWORK);
  LOG_DBG("MAIN", "Silent restart (target=join-network)");
  GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
  delay(50);
  ESP.restart();
}

void restartToHomeAfterStorageHandoff() {
  if (deepSleepInProgress) return;  // sleeping supersedes the storage handoff reboot
  armSilentReboot(SILENT_REBOOT_TARGET_HOME);
  LOG_DBG("MAIN", "Restart after storage handoff (target=home)");
  GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
  delay(50);
  handoffUsbOtgToSerialJtag();
  ESP.restart();
}

void toggleFrontlight() {
  if (!Frontlight.present()) return;
  const bool lightOn = !Frontlight.isOn();
  Frontlight.setOn(lightOn);
  SETTINGS.frontlightOn = lightOn ? 1 : 0;
  SETTINGS.saveToFile();
  LOG_INF("LIGHT", "Frontlight toggled %s", lightOn ? "on" : "off");
}

// Applies the slide switch's position to the bound function at boot, on each
// change, and when its binding changes; the physical position stays the source
// of truth, as on stock.
void handleSlideSwitch() {
  static int appliedAction = -1;
  static int appliedOn = -1;
  if (!gpio.hasToggleSwitch()) return;
  // Compare the position, not the change edge: transfer loops poll input and
  // clear the edge before this runs.
  const bool on = gpio.isToggleSwitchOn();
  if (appliedAction == SETTINGS.slideSwitchAction && appliedOn == static_cast<int>(on)) return;
  appliedAction = SETTINGS.slideSwitchAction;
  appliedOn = on;
  switch (SETTINGS.slideSwitchAction) {
    case CrossPointSettings::SLIDE_SWITCH_NIGHT_MODE:
      if ((SETTINGS.screenInverted != 0) == on) return;
      SETTINGS.screenInverted = on ? 1 : 0;
      break;
    case CrossPointSettings::SLIDE_SWITCH_TOUCH_CONTROLS:
      if ((SETTINGS.touchReaderControls != CrossPointSettings::TOUCH_READER_OFF) == on) return;
      SETTINGS.touchReaderControls = on ? CrossPointSettings::TOUCH_READER_ON : CrossPointSettings::TOUCH_READER_OFF;
      break;
    default:
      // Also compare the saved state: setup() lit the light from the switch
      // without updating it.
      if (!Frontlight.present() || (Frontlight.isOn() == on && (SETTINGS.frontlightOn != 0) == on)) return;
      Frontlight.setOn(on);
      SETTINGS.frontlightOn = on ? 1 : 0;
      break;
  }
  SETTINGS.saveToFile();
  activityManager.requestUpdate();
  LOG_INF("SWITCH", "Slide switch %s", on ? "on" : "off");
}

// Bluetooth page turner (lib/BlePageTurner): what the module may ask of this firmware. The module
// owns the radio; loop() tells it what is on screen, and the screen changes and sleep ask it to stop.
namespace pageturner {
std::atomic<bool> holdsCpu{false};

bleturner::Heap heap() {
  const auto h = HalMemory::getInternalHeap();
  return {h.freeBytes, h.largestBlockBytes};
}

// Runs on the radio's start task. Only TRIES the render lock: the render task can hold it through a
// chapter build that is waiting for this very radio.
bool releaseCaches() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return false;
  fontCacheManager.releaseSdFontCaches();
  return true;
}

bool deliver(const bleturner::Action action) {
  switch (action) {
    case bleturner::Action::NextPage:
      return activityManager.remoteTurn(true, false);
    case bleturner::Action::PrevPage:
      return activityManager.remoteTurn(false, false);
    case bleturner::Action::NextChapter:
      return activityManager.remoteTurn(true, true);
    case bleturner::Action::PrevChapter:
      return activityManager.remoteTurn(false, true);
    case bleturner::Action::Confirm:
      return activityManager.remoteClick(RemoteButton::Confirm);
    case bleturner::Action::Back:
      return activityManager.remoteClick(RemoteButton::Back);
    case bleturner::Action::ReaderMenu:
      return activityManager.remoteShortcut(true);
    case bleturner::Action::SaveQuote:
      return activityManager.remoteShortcut(false);
    case bleturner::Action::None:
      return false;
  }
  return false;
}

bool yieldForRadio() { return true; }  // the reader keeps no parser alive between pages
// §7 one radio, one master: while the system-level push peripheral owns the
// radio, the HID page-turner central refuses to come up (beginOwned checks this
// before port::begin()). This is connection-level exclusivity, not page-based.
bool fileTransferActive() { return blepushgatt::radioOwned(); }
void restartIntoBook() { silentRestartToReader(); }

// The radio needs a steady clock while it is up or changing state.
void holdFullSpeed(const bool hold) {
  holdsCpu.store(hold);
  if (hold) powerManager.setPowerSaving(false);
}

void log(const bool error, const char* format, va_list args) {
#ifdef ENABLE_SERIAL_LOG
  if (!error && LOG_LEVEL < 1) return;
  char line[160];
  vsnprintf(line, sizeof(line), format, args);
  logPrintf(error ? "ERR" : "INF", "BLE", "%s", line);
#else
  (void)error;
  (void)format;
  (void)args;
#endif
}

const bleturner::Host host{heap,          releaseCaches, deliver, yieldForRadio, fileTransferActive, restartIntoBook,
                           holdFullSpeed, log,           nullptr};
}  // namespace pageturner

constexpr char SLEEP_FRAME_FILE[] = "/.crosspoint/sleep_frame.bin";

static void saveSleepFrameBuffer() {
  HalFile file;
  if (!Storage.openFileForWrite("SLP", SLEEP_FRAME_FILE, file)) return;
  file.write(renderer.getFrameBuffer(), renderer.getBufferSize());
  file.close();
}

static bool loadSleepFrameBuffer() {
  HalFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) return false;
  const size_t bufferSize = display.getBufferSize();
  const size_t bytesRead = file.read(display.getFrameBuffer(), bufferSize);
  file.close();
  if (bytesRead != bufferSize) {
    Storage.remove(SLEEP_FRAME_FILE);
    return false;
  }
  Storage.remove(SLEEP_FRAME_FILE);
  return true;
}

// Plugin-event delivery on the way into deep sleep. sleep.enter is delivered
// now — over the live connection, or by bringing WiFi up when a plugin
// subscribes (e.g. fetching a fresh /sleep.bmp so THIS sleep shows it — the
// drain runs before goToSleep() renders the sleep screen). The connect path
// is bounded (join deadline + drain event budget), skipped on low battery,
// and sleep is never blocked on the network: a failed join or delivery just
// sleeps with the previous image and the queued events retry on the next
// drain (at-least-once). The caller's WiFi shutdown tears the radio down
// either way. Deferrable events already queued (reader.exit) ride along in
// the same drain.
static void deliverSleepPluginEvents(const bool allowNetwork) {
  // Activity-owned state must be queued before sleep.enter and before this
  // same-sleep drain. The hook is idempotent with ordinary activity teardown.
  activityManager.prepareForSleep();

  // Sleeping straight out of a book is the common flow, but the reader's own
  // reader.exit only fires later, inside goToSleep() — after this drain. Carry
  // the book and progress on sleep.enter itself so a sync handler bound to it
  // pushes current progress on THIS connection, not the next one.
  pluginevents::Var vars[3];
  size_t varCount = 0;
  char percent[8];
  char endPercent[8];
  const ScreenshotInfo info = activityManager.getScreenshotInfo();
  if (info.readerType != ScreenshotInfo::ReaderType::None && !APP_STATE.openEpubPath.empty()) {
    snprintf(percent, sizeof(percent), "%d", info.progressPercent);
    snprintf(endPercent, sizeof(endPercent), "%d", info.endProgressPercent);
    vars[varCount++] = {"book", APP_STATE.openEpubPath.c_str()};
    vars[varCount++] = {"percent", percent};
    vars[varCount++] = {"end_percent", endPercent};
  }
  pluginevents::emit(pluginevents::Event::SleepEnter, vars, varCount);
  if (!allowNetwork) return;
  if (WiFi.status() == WL_CONNECTED) {
    pluginevents::drain(&renderer);
    return;
  }
  // Any connect-flagged queued event justifies the join, not only
  // sleep.enter: reader.session is queued while reading and delivered on this
  // same sleep, and a progress-sync plugin usually subscribes to it alone.
  if (!pluginevents::wantsConnectAny()) return;
  if (powerManager.getBatteryPercentage() < 20) return;
  // Sleep can be the first WiFi use since boot or deep-sleep wake.
  WIFI_STORE.loadFromFile();
  const auto cred = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (!cred) return;

  GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred->ssid.c_str(), cred->password.c_str());
  const unsigned long joinDeadline = millis() + 10000;
  while (WiFi.status() != WL_CONNECTED && millis() < joinDeadline) {
    delay(100);
  }
  if (WiFi.status() == WL_CONNECTED) {
    trustedtime::startSync();  // snap the clock floor while the network is up
    pluginevents::drain(&renderer);
  } else {
    LOG_DBG("MAIN", "Sleep-event WiFi join timed out; deferring delivery");
  }
}

#if FREEINK_DEVICE_PICCO
// Charge strip along the bottom of the retained sleep screen.
static void drawSleepChargeStrip(const bool charging, const uint16_t percent) {
  RenderLock lock;
  const int h = renderer.getLineHeight(SMALL_FONT_ID) + 12;
  const int y = renderer.getScreenHeight() - h;
  renderer.fillRect(0, y, renderer.getScreenWidth(), h, false);
  char text[48];
  snprintf(text, sizeof(text), "%s  %u%%", charging ? tr(STR_CHARGING) : tr(STR_CHARGED), percent);
  renderer.drawCenteredText(SMALL_FONT_ID, y + 6, text);
  if (!renderer.displayRetainedGrayscaleOverlay(0, y, renderer.getScreenWidth(), h)) {
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  }
}

// Shows the charge strip while the power HAL holds sleep on USB power, and
// removes it again if USB goes away. Returns true when the power button ended
// the hold.
static bool holdSleepWhileUsbPowered() {
  if (!gpio.isUsbConnected()) return false;
  // Keep the sleep frame so unplugging can remove the strip. 48 KB of PSRAM,
  // freed when the hold ends.
  const size_t frameSize = renderer.getBufferSize();
  auto* const sleepFrame = static_cast<uint8_t*>(heap_caps_malloc(frameSize, MALLOC_CAP_SPIRAM));
  if (sleepFrame) memcpy(sleepFrame, renderer.getFrameBuffer(), frameSize);
  const bool buttonPressed = powerManager.holdWhileUsbPowered(gpio, drawSleepChargeStrip);
  if (!buttonPressed) {
    RenderLock lock;
    if (sleepFrame) memcpy(renderer.getFrameBuffer(), sleepFrame, frameSize);
    const int h = renderer.getLineHeight(SMALL_FONT_ID) + 12;
    const int y = renderer.getScreenHeight() - h;
    if (!renderer.displayRetainedGrayscaleOverlay(0, y, renderer.getScreenWidth(), h, true) && sleepFrame) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    }
  }
  heap_caps_free(sleepFrame);
  return buttonPressed;
}
#endif

// Enter deep sleep mode
void enterDeepSleep(bool fromTimeout = false) {
  HalPowerManager::Lock powerLock;  // Ensure we are at normal CPU frequency for sleep preparation
  APP_STATE.lastSleepFromReader = activityManager.isReaderActivity();

  // Sleep may end in a power-off (battery death, latch); persist the clock
  // floor now so a later cold boot resumes from it.
  trustedtime::note();

  // Stop Bluetooth before plugin delivery can start WiFi; a timeout defers delivery.
  // b65-s3c-pf9d: WiFi-transfer mode never started BLE, so there is nothing to
  // stop — skip the BLE API entirely (dual-judgment gate).
  deepSleepInProgress = true;
  const bool bluetoothStopped = WIFI_TRANSFER_ACTIVE() ? true : bleturner::beforeSleep(2000);
  if (!bluetoothStopped) LOG_ERR("SLP", "Bluetooth did not stop; deferring sleep-event delivery");
  deliverSleepPluginEvents(bluetoothStopped);

  const bool isQuickResumeSleep =
      SETTINGS.sleepScreen == CrossPointSettings::SLEEP_SCREEN_MODE::QUICK_RESUME ||
      (fromTimeout &&
       SETTINGS.quickResumeSleepScreen == CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT);
  // Every sleep mode leaves a complete retained frame on the e-ink panel. Keep
  // it visible until the first useful reader or home paint replaces it.
  APP_STATE.showBootScreen = false;

  APP_STATE.saveToFile();

  activityManager.goToSleep(fromTimeout);

  if (isQuickResumeSleep) {
    saveSleepFrameBuffer();
  } else if (Storage.exists(SLEEP_FRAME_FILE)) {
    // A stale Quick Resume frame must not replace the selected sleep screen during wake.
    Storage.remove(SLEEP_FRAME_FILE);
  }

  // Tear down WiFi so the modem power domain isn't held alive across deep sleep.
  // Wake from deep sleep is effectively a chip reset, so no state needs to survive.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }

#if FREEINK_DEVICE_PICCO
  // The I2C LED driver keeps its state through deep sleep; switch it off here
  // (SETTINGS.frontlightOn keeps the preference for restore-on-wake).
  Frontlight.setOn(false);
  const bool wakeOnHeldButton = holdSleepWhileUsbPowered();
#else
  const bool wakeOnHeldButton = false;
#endif

  halTiltSensor.deepSleep();
  display.deepSleep();
  Storage.prepareForDeepSleep();
  LOG_DBG("MAIN", "Entering deep sleep");

  powerManager.startDeepSleep(gpio, wakeOnHeldButton);
}

void setupDisplayAndFonts(bool seamless = false) {
#if !FREEINK_MCU_C3
  // C3 resolves its controller in HalGPIO::begin() before SPI claims the
  // display pins. X4 Pro skips that C3-only path, so probe here before
  // display.begin() selects and initializes its panel driver.
  static bool controllerResolved = false;
  if (!controllerResolved) {
    controllerResolved = true;
    if (freeink::applyXteinkDisplayController()) {
      LOG_DBG("MAIN", "Panel controller: UltraChip UC81xx variant detected");
    }
  }
#endif

  display.begin(seamless);
  renderer.begin();
  // S3c-final P0#3: apply the advance-only fast-path kill switch from settings.
  // Default true; set "advanceOnlyLayout":false in settings.json to A/B the
  // original measurement path without rebuilding or touching APK/protocol.
  GfxRenderer::setAdvanceOnlyEnabled(SETTINGS.advanceOnlyLayout);
  LOG_INF("MAIN", "advanceOnlyLayout=%d", SETTINGS.advanceOnlyLayout ? 1 : 0);
  activityManager.begin();
  LOG_DBG("MAIN", "Display initialized");

  // Initialize font decompressor for compressed reader fonts
  if (!fontDecompressor.init()) {
    LOG_ERR("MAIN", "Font decompressor init failed");
  }
  fontCacheManager.setFontDecompressor(&fontDecompressor);
  renderer.setFontCacheManager(&fontCacheManager);
  renderer.insertFont(NOTOSANS_14_FONT_ID, notosans14FontFamily);
#ifndef OMIT_FONTS
  renderer.insertFont(NOTOSANS_12_FONT_ID, notosans12FontFamily);
  renderer.insertFont(NOTOSANS_16_FONT_ID, notosans16FontFamily);
  renderer.insertFont(NOTOSANS_18_FONT_ID, notosans18FontFamily);
#endif  // OMIT_FONTS
  renderer.insertFont(UI_10_FONT_ID, ui10FontFamily);
  renderer.insertFont(UI_12_FONT_ID, ui12FontFamily);
  renderer.insertFont(SMALL_FONT_ID, smallFontFamily);

  // Discover and load SD card fonts
  sdFontSystem.begin(renderer);

  // S3c+: wire the built-in Noto Sans faces' glyph-miss path to the embedded
  // PUSH/FAST face, so a global "English font" renders CJK per glyph via the
  // four-tier chain (builtin.ttf -> PIF1 -> SD -> placeholder). Handlers use a
  // stable holder updated by ensurePushFont(), so no re-wiring on size change.
  pushembedfont::installGlobalFallback(g_noto14reg);
  pushembedfont::installGlobalFallback(g_noto14bold);
  pushembedfont::installGlobalFallback(g_noto14italic);
  pushembedfont::installGlobalFallback(g_noto14bi);
#ifndef OMIT_FONTS
  pushembedfont::installGlobalFallback(g_noto12reg);
  pushembedfont::installGlobalFallback(g_noto12bold);
  pushembedfont::installGlobalFallback(g_noto12italic);
  pushembedfont::installGlobalFallback(g_noto12bi);
  pushembedfont::installGlobalFallback(g_noto16reg);
  pushembedfont::installGlobalFallback(g_noto16bold);
  pushembedfont::installGlobalFallback(g_noto16italic);
  pushembedfont::installGlobalFallback(g_noto16bi);
  pushembedfont::installGlobalFallback(g_noto18reg);
  pushembedfont::installGlobalFallback(g_noto18bold);
  pushembedfont::installGlobalFallback(g_noto18italic);
  pushembedfont::installGlobalFallback(g_noto18bi);
#endif  // OMIT_FONTS

  LOG_DBG("MAIN", "Fonts setup");
}

void setup() {
  BoardConfig::holdPowerRails();

#ifdef ENABLE_SERIAL_LOG
#ifdef CROSSPOINT_WAIT_FOR_USB_SERIAL
  // Development builds preserve reliable early CDC logs; release builds let
  // enumeration proceed asynchronously so users do not pay this startup cost.
  delay(250);
#endif
  Serial.begin(115200);
#if LOG_SERIAL_HAS_TX_TIMEOUT
  logSerial.setTxTimeoutMs(1);  // This is a load-bearing 1. Do not modify.
#endif
#endif

  HalSystem::begin();
  hal::loadPageWave();  // 41c-R1: draft waveform (18/24) from NVS

  // b65-s3c-pf9h (P0, observation): register the FULL WiFi event stream at the
  // earliest safe point — before any WiFi.mode()/begin() and long before
  // CrossPointWebServer::begin() (which used to be the ONLY place a disconnect
  // listener existed, ~6 s too late to see the pf9g field gap).  Print every
  // STA/GOT_IP/LOST_IP/DISCONNECTED event with its Arduino event id and name.
  // Field name is `arduino_evt=<id> <name>` — deliberately NOT `evt=`, because
  // `connectEvent evt=%d` in WifiSelectionActivity is WiFi.status() (wl_status_t,
  // where 3 == WL_CONNECTED == GOT_IP), a different enum.  reason is included
  // for DISCONNECTED (0 means no real reason was reported).
  {
    static const auto pf9hWifiEvent = [](arduino_event_id_t id, arduino_event_info_t info) {
      const char* name = "?";
      switch (id) {
        case ARDUINO_EVENT_WIFI_OFF: name = "WIFI_OFF"; break;
        case ARDUINO_EVENT_WIFI_READY: name = "WIFI_READY"; break;
        case ARDUINO_EVENT_WIFI_SCAN_DONE: name = "SCAN_DONE"; break;
        case ARDUINO_EVENT_WIFI_STA_START: name = "STA_START"; break;
        case ARDUINO_EVENT_WIFI_STA_STOP: name = "STA_STOP"; break;
        case ARDUINO_EVENT_WIFI_STA_CONNECTED: name = "STA_CONNECTED"; break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: name = "STA_DISCONNECTED"; break;
        case ARDUINO_EVENT_WIFI_STA_AUTHMODE_CHANGE: name = "STA_AUTHMODE_CHANGE"; break;
        case ARDUINO_EVENT_WIFI_STA_GOT_IP: name = "STA_GOT_IP"; break;
        case ARDUINO_EVENT_WIFI_STA_GOT_IP6: name = "STA_GOT_IP6"; break;
        case ARDUINO_EVENT_WIFI_STA_LOST_IP: name = "STA_LOST_IP"; break;
        case ARDUINO_EVENT_WIFI_AP_START: name = "AP_START"; break;
        case ARDUINO_EVENT_WIFI_AP_STOP: name = "AP_STOP"; break;
        default: break;
      }
      if (id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        const int reason = static_cast<int>(info.wifi_sta_disconnected.reason);
        // b65-s3c-pf9i (P2, reason name backfill): the pf9h field log printed
        // `reason=36` with no resolvable name.  The Arduino core table already
        // maps 8/36/201, but this event stream logged the bare number only.
        // Spell out the codes seen in the field (IDF esp_wifi_types_generic.h:
        // 8=ASSOC_LEAVE, 36=STA_LEAVING, 201=NO_AP_FOUND); fall back to the
        // core table for everything else.  NOTE: 12303 (0x300F) is
        // ESP_ERR_WIFI_NOT_CONNECT, an ap_info return code, NOT a reason — it
        // never appears in reason= and is reported separately as ap_info_rc.
        const char* reasonName = "none";
        switch (reason) {
          case 0: reasonName = "none"; break;
          case 8: reasonName = "ASSOC_LEAVE"; break;
          case 36: reasonName = "STA_LEAVING"; break;
          case 201: reasonName = "NO_AP_FOUND"; break;
          default: reasonName = WiFi.disconnectReasonName(static_cast<wifi_err_reason_t>(reason)); break;
        }
        logPrintf("INF", "WIFI", "[WIFI] arduino_evt=%d %s reason=%d %s localIP=%s",
                  static_cast<int>(id), name, reason, reasonName, WiFi.localIP().toString().c_str());
      } else {
        logPrintf("INF", "WIFI", "[WIFI] arduino_evt=%d %s localIP=%s",
                  static_cast<int>(id), name, WiFi.localIP().toString().c_str());
      }
    };
    WiFi.onEvent(pf9hWifiEvent);  // no event filter = subscribe to all events
  }

  // b65-s3c-pf9d: consume the one-shot boot mode BEFORE any BLE/font setup.
  // A WIFI request is written immediately before esp_restart(); consuming here
  // resets NVS to NORMAL so a later power cut can never re-enter this mode.
  const bootmode::Mode bootMode = bootmode::consume();
  const esp_reset_reason_t bootResetReason = esp_reset_reason();
  // 34-remoteproto: defer remoteboot::activate() until after SETTINGS.loadFromFile()
  // (R3 needs the button-map lock to land AFTER settings are loaded). Carry the
  // validated decision in a local; the latch itself is set below.
  bool remoteBootRequested = false;
  if (bootMode == bootmode::Mode::WIFI) {
    if (wifitransfer::compiledEnabled() && bootResetReason == ESP_RST_SW) {
      // Normal entry: the Home entry wrote WIFI then called esp_restart().
      wifitransfer::activate();
      LOG_INF("MAIN", "WiFi-transfer boot (SW restart, boot_mode=WIFI)");
    } else {
      // Clause 11: a WIFI flag reached on a non-SW restart (power cut before or
      // during entry), or a build compiled without the feature. consume() has
      // already reset NVS to NORMAL; flag the one-shot Home hint and continue
      // with an ordinary boot.
      wifitransfer::markAbnormalExit();
      LOG_INF("MAIN", "stale WIFI boot_mode on reset_reason=%d; staying NORMAL",
              static_cast<int>(bootResetReason));
    }
  } else if (bootMode == bootmode::Mode::REMOTE) {
    // 34-remoteproto: same SW-restart discipline as WIFI. A REMOTE flag reached
    // on a non-SW restart (power cut before/during entry) is stale — consume()
    // already reset NVS to NORMAL; fall through to an ordinary boot rather than
    // stranding the device in the remote page.
    if (remoteboot::compiledEnabled() && bootResetReason == ESP_RST_SW) {
      remoteBootRequested = true;  // latch + button-map lock applied after SETTINGS.load
      LOG_INF("MAIN", "Remote-control boot (SW restart, boot_mode=REMOTE)");
    } else {
      LOG_INF("MAIN", "stale REMOTE boot_mode on reset_reason=%d; staying NORMAL",
              static_cast<int>(bootResetReason));
    }
  }

  // checkPanic() clears the watchdog capture marker after a successful SD
  // dump, so retain the boot classification for the later activity route.
  const bool rebootedFromPanic = HalSystem::isRebootFromPanic();

  // Read-and-clear so a panic later in setup() doesn't loop into silent reboot.
  // Bound the target range too — RTC_NOINIT memory is uninitialized on cold boot.
  const bool isSilentReboot = (silentRebootMagic == SILENT_REBOOT_MAGIC);
  const uint32_t snapshotTarget =
      (isSilentReboot && silentRebootTarget <= SILENT_REBOOT_TARGET_MAX) ? silentRebootTarget : 0;
  const bool silentRebootLightOn = isSilentReboot && (silentRebootPayload & SILENT_REBOOT_LIGHT_ON) != 0;
  const bool suppressRestartPower = isSilentReboot && (silentRebootPayload & SILENT_REBOOT_SUPPRESS_POWER) != 0;
  silentRebootMagic = 0;
  silentRebootTarget = 0;
  silentRebootPayload = 0;

  gpio.begin();
  powerManager.begin();

  // Board TX-power ceiling. It can only be set once WiFi has started, so it is
  // applied on every STA/AP start rather than at each place that brings WiFi up.
  if (BoardConfig::ACTIVE.wifiMaxTxPower != 0) {
    const auto applyTxCap = [](arduino_event_id_t, arduino_event_info_t) {
      const esp_err_t err = esp_wifi_set_max_tx_power(static_cast<int8_t>(BoardConfig::ACTIVE.wifiMaxTxPower));
      if (err != ESP_OK) LOG_ERR("WIFI", "TX power cap failed: %d", err);
    };
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_STA_START);
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_AP_START);
  }

  const auto wakeupReason = gpio.getWakeupReason();
  // Sample the wake hold now — a click wake is released within milliseconds of
  // boot — but defer the sleep-or-boot decision until SETTINGS is loaded below:
  // click-to-wake is a setting, and an X4 battery power-off cuts all power, so
  // only SD state survives to the next boot.
  // The Metalio boots after the button is released, so it skips the check.
  const bool wakeHoldVerified = wakeupReason != HalGPIO::WakeupReason::PowerButton || BoardConfig::isMetalioEInk4() ||
                                gpio.verifyPowerButtonWakeup();

  // 41d-6: recovery-firmware boot entry removed together with OTA. The old
  // "hold POWER + UP/DOWN at reset to enter SD firmware picker" path existed
  // only to reflash; with OTA/dual-slot gone the SD flasher has nothing to
  // write into, so the whole hatch is gone. Recovery now relies on serial
  // esptool (the only reliable path anyway). boot_mode nvs key stays harmless.

  halTiltSensor.begin();
  halClock.begin();

#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3
  LOG_INF("MAIN", "Hardware detect: %s", gpio.deviceIsX3() ? "X3" : "X4");
#else
  LOG_INF("MAIN", "Device: %s", BoardConfig::ACTIVE.name);
#endif

  // SD Card Initialization
  // We need 6 open files concurrently when parsing a new chapter
  if (!Storage.begin()) {
    LOG_ERR("MAIN", "SD card initialization failed");
    setupDisplayAndFonts(isSilentReboot);
    activityManager.goToFullScreenMessage("SD card error", EpdFontFamily::BOLD);
    return;
  }

  HalSystem::checkPanic();

  APP_STATE.loadFromFile();
  const bool isSleepWake = wakeupReason == HalGPIO::WakeupReason::PowerButton;
  const bool isPersistedSleepWake = isSleepWake && !APP_STATE.showBootScreen;

  // Touch boards default the reader menu to the toolbar overlay instead of the
  // full-screen list. Seeded before the load: fromJson() falls back to the
  // in-memory value only when the file carries no readerMenuStyle key, so a
  // user's saved choice (either style) still wins.
  if (gpio.hasTouch()) {
    SETTINGS.readerMenuStyle = CrossPointSettings::READER_MENU_TOOLBAR;
  }
  SETTINGS.loadFromFile();
  // 34-remoteproto R3 fix: lock front-button remap to factory defaults AFTER
  // settings load (so the user's ButtonRemapActivity mapping cannot survive into
  // the remote boot and desync short/long press on the same physical key), and
  // raise the runtime latch that gates remote routing. BLE stays fully alive:
  // REMOTE never calls wifitransfer::activate(), so both !WIFI_TRANSFER_ACTIVE()
  // gates below pass and all five BLE init calls run.
  if (remoteBootRequested) remoteboot::activate();
  // Push the saved timezone's POSIX rule into the clock (migrating the legacy
  // UTC-offset setting on first boot after the update).
  timezones::applyToClock();
  RECENT_BOOKS.loadFromFile();
  I18N.setLanguage(static_cast<Language>(SETTINGS.language));
  KOREADER_STORE.loadFromFile();
  OPDS_STORE.loadFromFile();
  OPDS_TOKENS.loadFromFile();
  LCP_PASSPHRASES.loadFromFile();
  UITheme::getInstance().reload();
  ButtonNavigator::setMappedInputManager(mappedInputManager);
  pluginevents::refreshSubscriptions();
  // Seed the system clock from the battery-backed RTC: on RTC boards it is the
  // only real clock across power-off, and time() is what plugin event
  // timestamps, TLS and file dates read. Placed before trustedtime::init(),
  // whose floor restore vetoes a lagging RTC and restores the floor instead.
  struct tm rtcLocal;
  if (halClock.localTime(rtcLocal)) {
    // localTime() renders the RTC's UTC epoch under the TZ rule applied above,
    // so mktime() inverts it exactly (tm_isdst included).
    trustedtime::adopt(static_cast<int64_t>(mktime(&rtcLocal)));
    LOG_INF("CLK", "RTC clock read: %04d-%02d-%02d %02d:%02d", rtcLocal.tm_year + 1900, rtcLocal.tm_mon + 1,
            rtcLocal.tm_mday, rtcLocal.tm_hour, rtcLocal.tm_min);
  }
  // Restore the monotonic clock floor before anything reads time() (event
  // timestamps, loan-expiry checks).
  trustedtime::init();
  // b65-s3c-pf9d: WiFi-transfer mode must not touch ANY BLE API (including
  // isInitialized probes). All four BLE subsystems are gated by the single
  // dual-judgment helper; no BLE symbol is reached in WiFi mode.
  if (!WIFI_TRANSFER_ACTIVE()) {
    // B3: bring up the system-level push GATT peripheral from boot so a phone
    // can find "eego-XXXX" on the library home without opening any page.
    // Advertising/link state only ever reaches the UI as ordinary frame content
    // (g_bleConnected is read at the next normal render) — never a repaint here.
    blepushgatt::begin();
    // B6.5 S2: bridge PushTextCore onto the push CTRL/DATA hooks. Registers the
    // sink handler for 0x01–0x05; a BEGIN yields READY — the APK's wait signal.
    // 0x07/0x08 keep their dedicated AI hooks (set below), untouched.
    pushtextsink::init();
    // 000-39b2c: wallpaper receive chain init (ensure /wallpaper/ exists). No bit5,
    // no APK push; RX is exercised via construction-frame commands below.
    wallpaper_rx::initReceiver();
    // B5: arm the 0x07 AI-definition receive hook (double-slot ring + main-loop
    // pump). Persistent like B3 advertising, independent of any reader page.
    aireceivesink::init();
    bleturner::begin(pageturner::host, SETTINGS.ble);
  }

  switch (wakeupReason) {
    case HalGPIO::WakeupReason::PowerButton:
      // With Short Power Button Press = Sleep, a single click wakes on any
      // device; otherwise the button must still be held (ghost-wake debounce).
      // Picco: plugging in USB pulses the wake line; power on, as stock does.
      if (!wakeHoldVerified && SETTINGS.shortPwrBtn != CrossPointSettings::SHORT_PWRBTN::SLEEP &&
          !(FREEINK_DEVICE_PICCO && gpio.isUsbConnected())) {
        LOG_DBG("MAIN", "Power-button wake not held through verification, sleeping");
        Storage.prepareForDeepSleep();
        powerManager.startDeepSleep(gpio);
      }
      break;
    case HalGPIO::WakeupReason::AfterUSBPower:
      // Most devices return to sleep after a USB-powered cold boot.
      LOG_DBG("MAIN", "Wakeup reason: After USB Power");
#if FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || FREEINK_DEVICE_PAPERMONO || FREEINK_DEVICE_EEGO_A4 || \
    FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_PICCO
      // X4 Pro must stay awake so USB Serial/JTAG remains available after leaving
      // USB Drive and reconnecting the cable. Paper Mono has no armable GPIO wake
      // (its button is behind the PMIC). Metalio also needs native USB available
      // after a USB-powered boot, as does the Picco. EEGO A4's post-flash reset reads as
      // POWERON (native-USB), so a flash would otherwise be misclassified as a
      // USB-power cold boot and sleep. Sleeping any of these here would strand
      // the device in a USB-replug boot loop (or sleep right after a flash).
      break;
#else
      Storage.prepareForDeepSleep();
      powerManager.startDeepSleep(gpio);
      break;
#endif
    case HalGPIO::WakeupReason::AfterFlash:
      // After flashing, just proceed to boot
    case HalGPIO::WakeupReason::Other:
    default:
      break;
  }

  // Restore the light only after accepting the wake, so rejected wakes stay dark.
  // Brightness and warmth are always restored. A normal wake starts with the
  // light off unless Restore Light on Wake is enabled; silent maintenance
  // reboots replay the live state captured at restart, so they neither go dark
  // nor light up against the user's wake preference. A slide switch bound to
  // the light decides it from its position instead.
  const bool restoreLightOn = isSilentReboot ? silentRebootLightOn
                              : slideSwitchOwnsLight()
                                  ? gpio.isToggleSwitchOn()
                                  : (SETTINGS.frontlightOn != 0 && SETTINGS.frontlightRestoreOnWake != 0);
  Frontlight.begin(SETTINGS.frontlightBrightness, SETTINGS.frontlightWarmth, restoreLightOn);

  LOG_DBG("MAIN", "Starting CrossPoint version " CROSSPOINT_VERSION);

  // Apply a switch moved during sleep before the first paint, so the wake
  // screen does not draw in the old night mode and then repaint.
  handleSlideSwitch();

  // Resolve the single boot-presentation decision. Skipping the splash also
  // skips the panel-clearing pass and the X3 initial-full-sync arming (see
  // HalDisplay::begin), so the first paint is FAST_REFRESH (~500ms) over the
  // retained frame and input dispatches against a visible UI.
  // Only a verified deep-sleep wake may use the one-shot persisted flag.
  // Otherwise a stale flag could suppress the splash on a cold boot.
  const BootResume resume = isSilentReboot         ? BootResume::Silent
                            : isPersistedSleepWake ? BootResume::SplashlessWake
                                                   : BootResume::Splash;
  bool allowFastInitialReaderRefresh = false;
  bool needsWakeRefresh = false;

  setupDisplayAndFonts(resume != BootResume::Splash);

  switch (resume) {
    case BootResume::Silent:
      // Splash skipped: the routing block below picks the target activity; the
      // panel keeps showing the pre-reboot popup until that first paint lands.
      break;
    case BootResume::SplashlessWake:
      // One-shot flag: re-arm the splash for the next ordinary boot. Save
      // before any painting so a hang in the blocking paint path can't strand
      // us in a splashless-with-no-frame loop on the next boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile();
      if (Storage.exists(SLEEP_FRAME_FILE) && loadSleepFrameBuffer()) {
        if (gpio.deviceIsX3()) {
          // begin() clears the X3 controller RAM, so restore the saved frame as
          // the baseline for the first reader paint without refreshing the panel.
          renderer.cleanupGrayscaleWithFrameBuffer();
          allowFastInitialReaderRefresh = true;
        }
      } else {
        // With the fading fix the X3 wake refresh is not promoted to HALF, and
        // controller RAM is white; clean the retained sleep image on the first Home paint.
        needsWakeRefresh = true;
      }
      break;
    case BootResume::Splash:
      activityManager.goToBoot();
      break;
  }

  // Output polarity is resolved per render by ActivityManager (night mode
  // inverts only the reading surfaces), so nothing to restore here.

  if (REMOTE_BOOT_ACTIVE()) {
    // 34-remoteproto: one-shot remote-control boot — route straight into the
    // remote page. Full BLE stack is up (all five init calls ran above); the
    // reading/WiFi/USB/dictionary activities are never loaded this boot.
    LOG_INF("MAIN", "Remote-control boot: entering RemoteActivity");
    activityManager.goToRemote();
  } else if (WIFI_TRANSFER_ACTIVE()) {
    // b65-s3c-pf9d: one-shot WiFi-transfer boot — route straight into the web
    // server activity (Join Network, skipping mode selection and any second
    // defrag reboot via startInJoinNetwork=true). BLE was never initialized.
    // The SD/font setup above still ran so the WebServer UI can render.
    LOG_INF("MAIN", "WiFi-transfer boot: entering CrossPointWebServer directly");
    activityManager.goToJoinNetwork();
  } else if (rebootedFromPanic) {
    // If we rebooted from a panic, go to crash report screen to show the panic info
    activityManager.goToCrashReport();
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_READER &&
             !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath);
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_JOIN_NETWORK) {
    // Rebooted on the way *into* File Transfer > Join Network for a fresh heap;
    // resume that flow directly instead of landing on home.
    activityManager.goToJoinNetwork();
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_SETTINGS) {
    // Back out of the WiFi rows and the user is where they left off, not on Home.
    activityManager.goToSettings(SettingsSection::Network);
  } else if (resume == BootResume::Silent) {
    // target == home (or reader with no open book): land on home — don't fall
    // through to the sleep-wake "resume reader" logic, which fires on stale
    // openEpubPath + lastSleepFromReader from a prior session.
    activityManager.goHome();
  } else if (APP_STATE.openEpubPath.empty() || !APP_STATE.lastSleepFromReader ||
             mappedInputManager.isPressed(MappedInputManager::Button::Back) || APP_STATE.readerActivityLoadCount > 0) {
    // Boot to home screen if no book is open, last sleep was not from reader, back button is held, or reader activity
    // crashed (indicated by readerActivityLoadCount > 0)
    activityManager.goHome(HomeMenuItem::NONE, needsWakeRefresh);
  } else {
    // Clear app state to avoid getting into a boot loop if the epub doesn't load
    const auto path = APP_STATE.openEpubPath;
    APP_STATE.openEpubPath = "";
    APP_STATE.readerActivityLoadCount++;
    APP_STATE.saveToFile();
    activityManager.goToReader(path, allowFastInitialReaderRefresh);
  }

  if (resume == BootResume::Silent) {
    // Block until the first paint physically completes. refreshDisplay()
    // waits on the panel BUSY pin so when this returns the user can see the
    // new activity. Without the wait, an edge captured by gpio.update()
    // during boot dispatches against an invisible Home and the default
    // selectorIndex=0 opens the most-recent book.
    activityManager.requestUpdateAndWait();
    // Absorb any button held at this point into currentState as a non-edge:
    // two gpio.update() calls separated by > InputManager's 5ms debounce
    // transition the held bit through lastDebounceTime into currentState
    // without setting pressedEvents, so the first loop()'s own gpio.update()
    // sees state == currentState and emits nothing.
    gpio.update();
    delay(10);
    gpio.update();
  }

  mappedInputManager.beginPowerInput(!isSilentReboot || suppressRestartPower, mappedInputManager.isPowerHeld());
  allowSleepAt = millis() + (isSilentReboot ? 0 : 2000);
}

void loop() {
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

  gpio.setSharedConfirmPowerShortPressEmitsPower(SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::SLEEP);
  mappedInputManager.update();

  // b65-s3c-pf9d: in WiFi-transfer mode NO BLE API may be reached, including
  // the loop-side housekeeping/pumps and the page-turner tick. All are gated by
  // the same dual-judgment helper; remoteActed stays false so idle/sleep logic
  // is unaffected.
  bool remoteActed = false;
  if (!WIFI_TRANSFER_ACTIVE()) {
    // B3 push peripheral housekeeping: re-arm advertising after a link drops and
    // clear stale receive flags. No display work — the status icon rides the next
    // normal full-frame render via g_bleConnected.
    blepushgatt::loop();
    // 000-39b3a 改动3: 壁纸接收空闲超时兜底——挂在主循环既有节拍，不新开定时器。
    // 正常传输每片 DATA 会刷新基线；断链/走远/APK 崩溃后 15s 无活动则 rxAbort
    // + 打 timeout 日志，清 busy 使下次 BEGIN 可成功（治缺陷 B 的断链锁死）。
    wallpaper_rx::rxIdleCheck(millis());
    // B5: consume the latest 0x07 definition frame (decode + append/reflow +
    // hex留证). Cheap no-op when no frame pending; never blocks the loop.
    aireceivesink::pump();

    // S3b P3: a completed push raises a one-shot flag on the NimBLE host task.
    // Decide auto-open HERE on the loop task (never from the host task). Policies:
    //  - reading PUSH  -> reopen via goToReader (fresh Activity, page 1, full refresh)
    //  - reading another book -> do NOT switch or interrupt (corner hint is S4)
    //  - home / elsewhere -> auto-open PUSH
    if (pushtextsink::takePushCompleted()) {
      const bool readingPush = activityManager.isForegroundPushReader();
      const bool readingOther = activityManager.isForegroundReader() && !readingPush;
      if (readingOther) {
        LOG_INF("PUSH", "completed while reading another book; staying put");
      } else {
        LOG_INF("PUSH", "completed; auto-opening PUSH (readingPush=%d)", readingPush ? 1 : 0);
        activityManager.goToReader("/PUSH.txt");
      }
    }

    // 000-39b3 改动4: type=5 壁纸落盘成功后，按推送时所在界面决定触发策略。
    //  - Home / 壁纸界面：直接上屏（用户推完抬头就能看到，避免重复推）；
    //  - 阅读页 / 文件浏览：只保留 pending（wallpaper_rx::rxEnd 已置），退出到 Home 时
    //    由下方 isForegroundHomeShown 的上升沿消费，不打断正在读的书。
    // 消费 one-shot 后取 pending：即使即时上屏也走 takePending，保证 pending 不残留。
    if (pushtextsink::takeWallpaperDone()) {
      const bool inReader = activityManager.isReaderActivity();
      const bool inHome = activityManager.isForegroundHomeShown();
      if (!inReader && inHome) {
        uint32_t wpCrc = 0;
        if (wallpaper_rx::takePending(wallpaper_rx::g_rx, &wpCrc)) {
          LOG_INF("WALL", "type=5 landed on home; showing now crc=%08x", wpCrc);
          const uint8_t res = wallpaper::showWallpaper(
              renderer, wallpaper_rx::kWallpaperFinal, nullptr);
          LOG_INF("WALL", "auto show result=%d", static_cast<unsigned>(res));
        }
      } else {
        // 阅读页/文件浏览：保留 pending，等回到 Home 时由下方上升沿消费。
        LOG_INF("WALL", "type=5 landed while in reader/browser; pending kept");
      }
    }
    // 阅读页退出后回到 Home 的上升沿：消费遗留的壁纸 pending（不打断阅读本身）。
    {
      static bool wasHome = true;
      const bool inHomeNow = activityManager.isForegroundHomeShown();
      const bool inReaderNow = activityManager.isReaderActivity();
      if (inHomeNow && !inReaderNow && !wasHome && wallpaper_rx::g_rx.pending) {
        uint32_t wpCrc = 0;
        if (wallpaper_rx::takePending(wallpaper_rx::g_rx, &wpCrc)) {
          LOG_INF("WALL", "reader exited; applying pending wallpaper crc=%08x", wpCrc);
          const uint8_t res = wallpaper::showWallpaper(
              renderer, wallpaper_rx::kWallpaperFinal, nullptr);
          LOG_INF("WALL", "deferred show result=%d", static_cast<unsigned>(res));
        }
      }
      wasHome = inHomeNow;
    }

    // Bluetooth page turner, before the USB drive's early return: a card handed to USB stops the radio
    // before anything else.
    bleturner::Scene scene{};
    // Home counts only for builds whose radio may start there (the S3 profile, RadioPolicy.h).
    const bool homeShown = activityManager.isForegroundHomeShown();
    const bool remoteContext = activityManager.isRemoteReaderContext();
    scene.where = remoteContext ? bleturner::Where::Reader
                  : homeShown   ? bleturner::Where::Home
                                : bleturner::Where::Elsewhere;
    scene.visit = activityManager.visit();
    scene.pageShown = homeShown || remoteContext;
    scene.storageBusy = activityManager.requiresExclusiveStorageLoop();
    scene.wifiOn = WiFi.getMode() != WIFI_MODE_NULL;
    remoteActed = bleturner::tick(scene);
  }
  // diag-pace: emit the remaining 0x1A burst frames, >=40 ms apart. One frame
  // per iteration at most, instant no-op between deadlines — never blocks UI.
  // Not BLE — keep outside the gate (scene push is a local renderer).
  scenepush::loop();

  if (activityManager.requiresExclusiveStorageLoop()) {
    // USB Drive handed the raw SD card to the host. Do not run screenshots,
    // sleep, shortcuts, or normal navigation while its filesystem is detached.
    activityManager.loop();
    idleDisplayWhileAwake();
    if (activityManager.preventAutoSleep()) {
      powerManager.setPowerSaving(false);
      delay(10);
    } else {
      // No host is active, so a slower loop is safe. The activity itself times
      // out the raw-storage handoff rather than entering deep sleep detached.
      powerManager.setPowerSaving(true);
      delay(50);
    }
    return;
  }

  // After the exclusive-storage return: it saves settings to the SD card.
  handleSlideSwitch();
  halTiltSensor.update(SETTINGS.tiltPageTurn, SETTINGS.orientation, activityManager.isReaderActivity());

  // Under the render lock, so a step never overlaps the themes' gauge reads.
  static bool gaugeCapacityPending = true;
  if (gaugeCapacityPending) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) gaugeCapacityPending = BatteryMonitor::loadDesignCapacity();
  }

  renderer.setFadingFix(SETTINGS.fadingFix && CrossPointSettings::fadingFixSupported());

  // The ROM console does not depend on Arduino USB CDC's connection state.
  if ((Serial || FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF) && millis() - lastMemPrint >= 10000) {
    const auto heap = HalMemory::getInternalHeap();
    LOG_INF("MEM", "Free: %zu bytes, Total: %zu bytes, Min Free: %zu bytes, MaxAlloc: %zu bytes", heap.freeBytes,
            heap.totalBytes, heap.minFreeBytes, heap.largestBlockBytes);
#ifdef BOARD_HAS_PSRAM
    const auto psram = HalMemory::getPsramHeap();
    LOG_INF("MEM", "PSRAM: Free: %zu bytes, Total: %zu bytes, Min Free: %zu bytes, MaxAlloc: %zu bytes",
            psram.freeBytes, psram.totalBytes, psram.minFreeBytes, psram.largestBlockBytes);
#endif
    heapwatch::warnIfInternalLow("main-loop");  // 41f: warn only, never intervenes
    lastMemPrint = millis();
  }

  // Handle incoming serial commands,
  // nb: we use logSerial from logging to avoid deprecation warnings
  if (logSerial.available() > 0) {
    String line = logSerial.readStringUntil('\n');
    if (line.startsWith("CMD:")) {
      String cmd = line.substring(4);
      cmd.trim();
      if (cmd == "SCREENSHOT") {
        const uint32_t bufferSize = display.getBufferSize();
        logSerial.printf("SCREENSHOT_START:%d\n", bufferSize);
        uint8_t* buf = display.getFrameBuffer();
        logSerial.write(buf, bufferSize);
        logSerial.printf("SCREENSHOT_END\n");
      }
      // 000-39b2b: 自造件直通测试。Usage: CMD:wallpaper [filename] [expected-idx-crc8]
      // 位序已定死（索引即 MSB），swap 参数已删除；filename 缺省 wallpaper.png，只接受 /wallpaper/ 下文件名；
      // expected 是 IDX_CRC 8 hex（非 sha8），缺省打 '-'。例: CMD:wallpaper pat_a.png 8e840a0e
      else if (cmd == "wallpaper" || cmd.startsWith("wallpaper ")) {
        String args = (cmd.length() > 10) ? cmd.substring(10) : String();
        args.trim();
        const int sp1 = args.indexOf(' ');
        String nameStr = (sp1 < 0) ? args : args.substring(0, sp1);
        String expStr = (sp1 < 0) ? String() : args.substring(sp1 + 1);
        nameStr.trim();
        expStr.trim();
        if (nameStr.length() == 0) nameStr = "wallpaper.png";
        // 000-39b2c: 延后触发的消费点 —— 进壁纸界面时若有接收链待显示的新图，
        // 先取走 pending（记录 CRC），随后正常解码 wallpaper.png 上屏。
        {
          uint32_t pendingCrc = 0;
          if (wallpaper_rx::takePending(wallpaper_rx::g_rx, &pendingCrc)) {
            logSerial.printf("wallpaper_rx_pending=%08x\n", pendingCrc);
          }
        }
        if (!wallpaper::isSafeWallpaperName(nameStr.c_str())) {
          logSerial.printf("wallpaper_result=1 reject_name\n");
        } else {
          const String path = String("/wallpaper/") + nameStr;
          const char* exp = (expStr.length() > 0) ? expStr.c_str() : nullptr;
          const uint8_t res = wallpaper::showWallpaper(renderer, path.c_str(), exp);
          logSerial.printf("wallpaper_result=%d\n", res);
        }
      }
      // 000-39b2c: 壁纸接收链验证（构造帧，不依赖 APK/bit5）。
      // Usage: CMD:wallpaper_rx <filename>  —— 从 /wallpaper/<filename> 读 PNG，
      // 按标准 DATA 分片喂接收链：校验 CRC/长度 + 落盘前纯解码校验 → 原子落盘 → 置 pending。
      // 只接受安全文件名（与 CMD:wallpaper 同源白名单）；不打断当前界面（延后上屏）。
      else if (cmd == "wallpaper_rx" || cmd.startsWith("wallpaper_rx ")) {
        String arg = (cmd.length() > 12) ? cmd.substring(12) : String();
        arg.trim();
        if (arg.length() == 0 || !wallpaper::isSafeWallpaperName(arg.c_str())) {
          logSerial.printf("wallpaper_rx_result=1 reject_name\n");
        } else {
          const uint8_t res = wallpaper_rx::rxFeedFromFile(arg.c_str());
          logSerial.printf("wallpaper_rx_result=%d name=%s\n", res, arg.c_str());
        }
      }
      // 41c-R2: idle-refine switch (persisted in NVS cp_wave/refine). No arg =
      // report. Default is 0: W37F is a FULL GC waveform and flashes black.
      // Usage: CMD:page_refine [0|1]
      else if (cmd == "page_refine" || cmd.startsWith("page_refine ")) {
        String arg = (cmd.length() > 11) ? cmd.substring(11) : String();
        arg.trim();
        if (arg == "1" || arg == "on") {
          hal::setPageRefine(true);
        } else if (arg == "0" || arg == "off") {
          hal::setPageRefine(false);
        }
        logSerial.printf("page_refine=%d\n", hal::pageRefineEnabled() ? 1 : 0);
      }
      // 41c-R2: draft frame budget / kill switch, persisted (cp_wave/page_wave).
      // 18 = half (default), 24 = two thirds, 0 = draft OFF (stock Gray3).
      // Usage: CMD:page_wave [0|18|24]
      else if (cmd == "page_wave" || cmd.startsWith("page_wave ")) {
        String arg = (cmd.length() > 9) ? cmd.substring(9) : String();
        arg.trim();
        if (arg.length() > 0) {
          const int v = arg.toInt();
          if (v == 0 || v == 18 || v == 24) hal::setPageWave(static_cast<uint8_t>(v));
        }
        logSerial.printf("page_wave=%u\n", static_cast<unsigned>(freeink::g_pageWaveDraft));
      }
#ifdef PUSH_TEST_INJECT_WRITE_FAIL
      // 000-39b1a-t: test-only. Usage: CMD:push_test_fail <0|1|2|3>
      // 0 = no injection, 1 = cleanPart read fail, 2 = open fail, 3 = write/rename fail.
      else if (cmd.startsWith("push_test_fail ")) {
        const int point = cmd.substring(15).toInt();
        push_test_set_fail_point(point);
        logSerial.printf("push_test_fail=%d\n", point);
      }
#endif
    }
  }

  // Check for any user activity (button press or release) or active background work
  static unsigned long lastActivityTime = millis();
  const bool userInput = gpio.wasAnyPressed() || gpio.wasAnyReleased() || gpio.wasTouchActivity() ||
                         halTiltSensor.hadActivity() || remoteActed;
  if (userInput) lastInputTime = millis();
  idleDisplayWhileAwake();
  if (userInput || activityManager.preventAutoSleep()) {
    lastActivityTime = millis();         // Reset inactivity timer
    powerManager.setPowerSaving(false);  // Restore normal CPU frequency on user activity
  }

  static bool screenshotButtonsReleased = true;
  static bool screenshotComboActive = false;
  if (gpio.isPressed(HalGPIO::BTN_POWER) && gpio.isPressed(HalGPIO::BTN_DOWN)) {
    mappedInputManager.resetPowerButtonInput();
    screenshotComboActive = true;
    if (screenshotButtonsReleased) {
      screenshotButtonsReleased = false;
      mappedInputManager.consumePowerGesture();
      {
        RenderLock lock;
        ScreenshotUtil::takeScreenshot(renderer);
      }
    }
    return;
  }
  if (screenshotComboActive) {
    mappedInputManager.resetPowerButtonInput();
    if (gpio.isPressed(HalGPIO::BTN_POWER)) return;
    if (gpio.wasReleased(HalGPIO::BTN_POWER)) {
      screenshotButtonsReleased = true;
      screenshotComboActive = false;
      return;
    }
    screenshotButtonsReleased = true;
    screenshotComboActive = false;
  }

  if (mappedInputManager.wasPowerReleaseConsumed()) {
    mappedInputManager.resetPowerButtonInput();
    if (!mappedInputManager.powerSleepRequested()) return;
  }

  if (mappedInputManager.powerSleepClick()) {
    enterDeepSleep();
    return;
  }
  const bool x4ProDoubleClickEnabled = BoardConfig::isX4Pro() && SETTINGS.doublePwrBtn != CrossPointSettings::IGNORE;

  const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
  if (sleepTimeoutMs > 0 && millis() - lastActivityTime >= sleepTimeoutMs) {
    LOG_DBG("SLP", "Auto-sleep triggered after %lu ms of inactivity", sleepTimeoutMs);
    enterDeepSleep(true);
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    return;
  }

  // On X4 Pro with SLEEP, a press still within the click window is a
  // double-click candidate — let it be released and evaluated above instead
  // of sleeping on button-down.
  const bool x4ProAwaitingClickWindow = x4ProDoubleClickEnabled &&
                                        SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::SLEEP &&
                                        gpio.getPowerButtonHeldTime() <= PowerButtonClickInput::MAX_CLICK_HOLD_MS;

  if (!x4ProAwaitingClickWindow && millis() >= allowSleepAt && mappedInputManager.powerSleepRequested()) {
    // If the screenshot combination is potentially being pressed, don't sleep
    if (gpio.isPressed(HalGPIO::BTN_DOWN)) {
      return;
    }
    LOG_DBG("MAIN", "Power button held %lums, sleeping", gpio.getPowerButtonHeldTime());
    enterDeepSleep();
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    return;
  }

  // A completed long hold stays consumed even when sleep is temporarily blocked.
  if (mappedInputManager.wasPowerReleaseConsumed()) return;

#if FREEINK_DEVICE_PAPERMONO
  // Paper Mono reports the PMIC power button as a one-tick click, so the held
  // path above cannot fire. With the default Ignore action, retain the normal
  // power-button meaning and shut down; explicit alternate bindings still win.
  if ((SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::SLEEP ||
       SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::IGNORE) &&
      millis() >= allowSleepAt && mappedInputManager.wasPowerSingleClick()) {
    enterDeepSleep();
    return;
  }
#endif

  // Refresh screen when power button is short-pressed with FORCE_REFRESH setting.
  if (mappedInputManager.homeButtonAction() == HomeButtonAction::ToggleFrontlight) {
    toggleFrontlight();
  }
  if (mappedInputManager.homeButtonAction() == HomeButtonAction::Refresh ||
      (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH &&
       mappedInputManager.wasPowerSingleClick())) {
    LOG_DBG("MAIN", "Manual screen refresh triggered");
    if (!activityManager.handleForcedRefresh()) {
      RenderLock lock;
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    }
  }

  // Refresh the battery icon when USB is plugged or unplugged.
  // Placed after sleep guards so we never queue a render that won't be processed.
  // Not while reading: there a repaint is a full page re-render (visible
  // flash, the AA pass re-running, and a frontlight dip under the refresh
  // load); the reader's status bar picks the charging state up on the next
  // page turn instead.
  if (gpio.wasUsbStateChanged() && !activityManager.isReaderActivity()) {
    activityManager.requestUpdate();
  }

  const unsigned long activityStartTime = millis();
  activityManager.loop();
  const unsigned long activityDuration = millis() - activityStartTime;

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG("LOOP", "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
    }
  }

  bool skipLoopDelay = false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) {
      // Let rendering advance without treating lock contention as idle.
      delay(10);
      return;
    }
    skipLoopDelay = activityManager.skipLoopDelay();
  }

  // Add delay at the end of the loop to prevent tight spinning
  // When an activity requests skip loop delay (e.g., webserver running), use yield() for faster response
  // Otherwise, use longer delay to save power
  if (skipLoopDelay) {
    powerManager.setPowerSaving(false);  // Make sure we're at full performance when skipLoopDelay is requested
    yield();                             // Give FreeRTOS a chance to run tasks, but return immediately
  } else {
    if (millis() - lastActivityTime >= HalPowerManager::IDLE_POWER_SAVING_MS && !pageturner::holdsCpu.load()) {
      // If we've been inactive for a while, increase the delay to save power
      powerManager.setPowerSaving(true);  // Lower CPU frequency after extended inactivity
      // Sleep in short slices and wake the poll as soon as a button contact closes.
      // InputManager commits a press only when two consecutive polls agree, so a
      // press shorter than one 50 ms sleep could land in a single sample and be lost.
      const unsigned long idleStart = millis();
      while (millis() - idleStart < 50) {
        delay(10);
        if (gpio.rawInputActive()) break;
      }
    } else {
      // Short delay to prevent tight loop while still being responsive
      delay(10);
    }
  }
}
