# 34 批 · 设计基稿 v2 · 代码侧复核回报（只查不改）

**文档号**：`34-remoteproto-review` ｜ **签发**：2026-12-07
**取证树**：`crosspoint-reader.pf9c-standalone`，分支 `diag-41d-6-d1`，HEAD `a159dc4e`（`b2b-work` 同提交）。
**回报格式**：每项「文件:行 + 原文」，不写「确认无误」。拿不到的一律标「需现场」。
**红线**：零代码、零出件、不 push、不建 tag；46 批阅读页与 BLE 既有帧路径零接触。

---

## 结论先行

**R1 与 R2 两个决定性问题都通过，且有现成设施直接支撑，不需要新写机制：**

- **R1（长按吞帧）**：固件已有一套完整的「长按 one-shot + 吞掉随后 release」设施，`wasLongPressed(button, thresholdMs)` 阈值是**参数传入**（非硬编码），600ms 可直接用；短按帧统一放 `wasReleased` 分支、长按帧放 `wasLongPressed` 分支，release 被自动抑制——**满 600ms 吞 ev8 是这套设施的原生语义**，不是要打补丁的难点。项目已有三处实际用法可抄。
- **R2（音量键可读性）**：侧边音量键 = `BTN_UP`/`BTN_DOWN`（`Button::Up/Down`），`gpio.begin()` 在所有 boot 路径都执行、不受 `WIFI_TRANSFER_ACTIVE()` 门控——遥控 boot 态下**可读**，点 3 不白做。

R3/R4/R5 均有源码答案；R6/R7/R8 是继承项与现场补数，按令登记不代签。

---

## R1 · 返回键短按 ev8 / 长按 600ms 退出的分界 + 满 600ms 吞 ev8 —— **通过（现成设施，无需新机制）**

### 设施一：长按 one-shot 判定，阈值参数化

`src/MappedInputManager.cpp:486-495`：
```
bool MappedInputManager::wasLongPressed(const Button button, const unsigned long thresholdMs) const {
  if (!isPressed(button)) return false;
  const uint16_t bit = 1u << static_cast<uint8_t>(button);
  if ((longPressFiredButtons & bit) != 0 || getHeldTime() < thresholdMs) return false;
  longPressFiredButtons |= bit;
  suppressNextRelease(button);          // ← 满阈值即抑制随后的 release
  ...
  return true;
}
```
- `thresholdMs` 是入参（`.h:87` `bool wasLongPressed(Button button, unsigned long thresholdMs) const`）——**600ms 直接传 600，与模式钮共用同一设施可行**（令文要求"可共用一套计时设施"成立）。
- one-shot 由 `longPressFiredButtons` 位图保证，松开后自动清位：`MappedInputManager.cpp:126-128`：
  ```
  for (uint8_t value = 0; value <= static_cast<uint8_t>(Button::ScreenDown); ++value) {
    if (!isPressed(static_cast<Button>(value))) longPressFiredButtons &= ~(1u << value);
  }
  ```

### 设施二：吞 release 的完整链路（这是"吞 ev8"的实证）

- `suppressNextRelease()` `MappedInputManager.cpp:498-500`：置 `suppressedReleaseButtons` 位。
- `consumeSuppressedRelease()` `MappedInputManager.cpp:502-511`：在下一次 `wasReleased` 前把被抑制的 release 吃掉。
- **全局消费点** `src/activities/ActivityManager.cpp:114`：
  ```
  void ActivityManager::loop() {
    if (mappedInput.consumeSuppressedRelease()) return;   // ← 被抑制的这一帧直接不分发
  ```
- **项目现成实证** `src/activities/reader/EpubReaderActivity.cpp:1252-1257`：
  ```
  const unsigned long confirmHoldMs = confirmLongPressThreshold();
  // wasLongPressed() suppresses the release that follows it, so leave it unpolled while
  // the end-of-book menu owns Confirm -- otherwise the menu never sees that release.
  const bool confirmLongPressed = ... mappedInput.wasLongPressed(Button::Confirm, confirmHoldMs);
  const bool confirmReleased = mappedInput.wasReleased(Button::Confirm);
  ```
  源码注释白纸黑字：`wasLongPressed() suppresses the release that follows it`。这就是"长按满阈值后，松手那一下不会再触发短按动作"的既有语义。

### 设施三：短按/长按同键分界的现成范式

`src/activities/home/FileBrowserActivity.cpp:515-549` 是"同一 BACK 键短按/长按分流"的完整样板：
- 长按分支 `:517-518`：`mappedInput.wasReleased(Button::Back) && getHeldTime() >= GO_HOME_MS`（`GO_HOME_MS=1000`，`:27`）→ 去根目录。
- 短按分支 `:547-549`：`if (mappedInput.wasReleased(Button::Back)) { if (getHeldTime() < GO_HOME_MS) { ... } }` → 退一级。

### 落到 R1 的实现口径（代码令照此写，本轮不落码）

```
每帧 dispatch():
  if (mappedInput.wasLongPressed(Button::Back, 600)) {
      // 满 600ms：强制退出，吞 ev8 —— 不发任何帧
      APP_STATE.saveToFile();
      bootmode 已是 NORMAL（进入时 consume 已清）→ esp_restart();
      return;
  }
  if (mappedInput.wasReleased(Button::Back)) {
      sendRemoteEvent(EV_BACK, param=0);   // 短按才发 ev8，长按的 release 已被上面 suppress
      return;
  }
```
**关键顺序**：`wasLongPressed` 必须先判且在 `wasReleased` 之前——满 600ms 那一帧它置位 `suppressedReleaseButtons`，随后的 release 被 `ActivityManager.cpp:114` 吃掉，ev8 自然不会发出。这正好满足令文"满 600ms 立即退出且吞掉 ev8、退出前不再发一帧"的要求。**判定：R1 通过，无难点残留。**

---

## R2 · 侧边音量键在遥控 boot 态下 GPIO/按键可读性 —— **通过（可读）**

- 物理键枚举 `src/lib/hal/HalGPIO.h:152-158`：
  ```
  BTN_BACK=0, BTN_CONFIRM=1, BTN_LEFT=2, BTN_RIGHT=3, BTN_UP=4, BTN_DOWN=5, BTN_POWER=6
  ```
  **没有独立的"音量键"实体**；侧边音量+/− 在 EEGO 固件里对应 `BTN_UP`/`BTN_DOWN`（侧边翻页键）。
- 逻辑映射 `src/MappedInputManager.cpp:198-203`：
  ```
  case Button::Up:    return (gpio.*fn)(HalGPIO::BTN_UP);     // 侧边键固定
  case Button::Down:  return (gpio.*fn)(HalGPIO::BTN_DOWN);
  ```
- 可读性关键：`gpio.begin()` 在 `src/main.cpp:719`，**不被 `WIFI_TRANSFER_ACTIVE()` 门控**（对比 BLE 在 `:810` 被门控），在任何 boot 路径都执行；`isPressed()` 直接读 `inputMgr.isPressed()`（`HalGPIO.cpp:135`），无 BLE/WiFi 依赖。

**判定**：遥控 boot 态下侧边音量键（→ `Button::Up/Down` → `BTN_UP/DOWN`）可被正常读取。设计稿"侧边左=ev5、侧边右=ev6、恒 param=0"的实体键方案前提成立，点 3 不白做。需代码令注意：`Button::Up/Down` 在现有映射里还受 `areSidePageButtonsSwapped()`（`:137-144`，随屏幕方向翻转）影响——遥控态是固定竖屏，应显式取物理 `BTN_UP/DOWN` 走 ev5/6，或确认方向未翻转，避免音量+变成音量−。

## R3 · 屏下左/中/右三键 GPIO 映射与 Button::Back/Confirm 折叠 —— **通过，附映射**

- 屏下三键物理位：`BTN_LEFT=2`、`BTN_CONFIRM=1`、`BTN_RIGHT=3`（`HalGPIO.h:152-155`）。
- 逻辑折叠 `src/MappedInputManager.cpp:186-197`：`Button::Back` → `SETTINGS.frontButtonBack`、`Button::Confirm` → `SETTINGS.frontButtonConfirm`、`Button::Left/Right` → `SETTINGS.frontButtonLeft/Right`（**用户可配置映射**，非硬编码 GPIO）。
- 与现有折叠关系：`wasPressed`/`wasReleased` 把 `Button::Back`/`Confirm` 同时用于触摸手势与物理键（`MappedInputManager.cpp:459-483`，如 `wasBackGesture()`、`remoteInput.button == Back`）。

**判定**：屏下左/中/右有明确物理位（2/1/3）且经 `SETTINGS.frontButton*` 可配置映射。R1 的"屏下中=返回键"走 `Button::Back` 即 `SETTINGS.frontButtonBack` 指向的物理键。代码令需读取 `SETTINGS.frontButtonBack/Confirm/Left/Right` 的当前值确认实际指向，不能假设固定。10/11 由屏下左/右发出属 mode 无关叠加，与现有 `Button::Back/Confirm` 折叠不冲突（10/11 走新发送路径，不改折叠逻辑）。

## R4 · 五物理键防抖与九宫格触摸互斥 —— **通过（设施存在，互斥靠dispatch顺序）**

- 防抖：InputManager 内置 **5ms debounce**（`src/main.cpp:977-978` 注释：`two gpio.update() calls separated by > InputManager's 5ms debounce`）。设计稿要的 20~50ms 需代码令在发送层另加（或在 wasReleased 后用时间窗过滤），现有 5ms 只防抖不防连发。
- 触摸/物理互斥：`consumeSuppressedRelease()` 在 `ActivityManager::loop()` 每帧最前消费（`ActivityManager.cpp:114`），长按吞 release 是全局生效、触摸与物理键共用；`wasPressed/wasReleased` 把触摸手势与物理键折叠到同一 `Button`（`MappedInputManager.cpp:455-483`）。

**判定**：同时按屏+物理键理论上会在同一帧各产生一个 `wasReleased`——现有设施没有"全局一帧只发一帧"的仲裁，这是**代码令要新增的规则**（建议：遥控页 dispatch 内一帧只取一个事件，物理键优先或先到先得，避免双帧）。防抖 5ms 是现成的，20~50ms 窗口需按令在发送层补。

## R5 · 强制退出是否需显式 flush BLE —— **通过（不需要，fire-and-forget）**

- `BlePushGatt.h:87` 原文：`The caller owns the frame buffer; notify is fire-and-forget.`
- notify 是逐帧独立 mbuf 入队（`BlePushGatt.cpp:567-585` ROOT-CAUSE FIX 注释：`ble_hs_mbuf_from_flat() per frame → ble_gattc_notify_custom(): a *separate* mbuf queued per frame, no shared buffer, no coalescing`），返回即 `"queued"`（`:602-605` 日志）。
- **没有 flush/drain API**（`BlePushGatt.h` 无 flush 符号，仅有 `sendSceneFrame`/`sendStatusFrame`/`canNotifyScene`）。

**判定**：`esp_restart` 自然断链即可，**无需显式 flush**——但要注意语义：notify 是"入队即返回"，长按退出那帧本身不发（R1 已吞），此前若队列里还有未上射频的帧，`esp_restart` 会让它们随芯片复位丢失；这与令文"退出前最后一帧是否发出"相关——**结论是由 fire-and-forget 语义决定：不保证发出，也不该保证**（长按本就不发 ev8，无最后一帧需保）。

## R6 · Q3 Min Free / Q6 重启秒数（现场补数）—— 登记，不阻塞

继承项。`[MEM]` 日志每 10s 打印（`main.cpp:1121-1127`），现场读 `Min Free`；重启到 BLE 就绪秒数拿 WiFi 态重启代理测。两项只影响 UX 文案与验收阈值，不改变架构。

## R7 · APK 重连=新会话、seq 状态重置 —— 登记，回传 APK

继承项。设备侧 seq 上电 0、不写 NVS、32 位回绕；重进遥控模式（经重启）seq 归零。APK 须按新会话重置去重状态。EEGO 只登记，不代答。

## R8 · 两处数字修正的 480×800 真机观感 —— 登记，需现场

九宫格 140×140 / 页边距 18 / 间距 12（`18+140+12+140+12+140+18=480` ✓）、信息区 134px 四行，规格自洽；真机观感（字是否挤、热区是否误触）须上屏实测，本轮无实机不填。

---

## 复核结论与下一步

| 项 | 结论 | 是否需代码令新增 |
|---|---|---|
| R1 长按吞帧 | **通过，现成设施**（600ms 参数化 + suppress release + 三处实证） | 否（照 `EpubReaderActivity.cpp:1252` 范式写） |
| R2 音量键可读 | **通过**，`gpio.begin()` 无门控 | 需显式取 `BTN_UP/DOWN`，防方向翻转 |
| R3 屏下三键 | **通过**，物理位 2/1/3 + `SETTINGS.frontButton*` 映射 | 代码令读实际映射值 |
| R4 防抖互斥 | 部分：5ms 防抖现成 | **需新增** 20~50ms 窗 + 一帧一事件仲裁 |
| R5 flush | **通过**，fire-and-forget，无需 flush | 否 |
| R6/R7/R8 | 登记 / 现场补数 | R8 需真机观感 |

**设计稿可升"对齐版"**，随即可出代码令。代码令要点已明确：编码器单测向量（param=5/9 逐字节 + ev5/6 param=0 + ev10 param=0 + ev11 param=5）、返回键短按/长按两种时序日志断言、R1 的 `wasLongPressed` 先于 `wasReleased` 顺序、R2 的显式 BTN_UP/DOWN、R4 的一帧一事件仲裁。

复核回报完毕，等你逐项对表——R1 的吞帧逻辑已由项目三处实证与源码注释双重确认，R2 音量键可读性由 `gpio.begin()` 无门控确认。
