# 34 批 · 设计基稿 v2 · 复核回报（R1–R5 重跑，在 a159dc4e 上）

**基线**：`crosspoint-reader.pf9c-standalone` / `a159dc4e`（= `b2b-work` / `41d-6-final` 同提交）
**红线**：本轮只查不改 —— 未动源码、未出件、未 push、未建 tag。所有结论给「文件:行 + 原文」，不写"确认无误"。

## 关于"答了旧令"的澄清

workspace 里有两份回报，勿混：

| 文件 | 答的是 | 结论 |
|---|---|---|
| `34-remoteproto_取证回报_EEGO-R1前提缺失.md` | 最早的 **A–E 取证令**（要 `cca2bc6`/`app_remote.c`） | 全环境无树，逐组"未取证+原因"——**已作废，正确** |
| `34-remoteproto_复核回报.md` | 上一轮 **R1–R8 复核清单** | 在 a159dc4e 上取证，**有效** |
| **本文件** | 本轮 **R1–R5 新表**（R3 换成"是否折叠"尖锐问法） | 重跑，R1/R3 优先 |

A–E 作废成立：param 5/9 已由 handoff §1.4 锁定（APK `RemoteControlTest.java:624`），A3 抓帧移到代码落地后联调。**不补 cca2bc6。**

## 结论先行

| 项 | 判定 | 是否阻碍转代码令 |
|---|---|---|
| **R1 长按分界/吞帧** | **通过** —— 现成 `wasLongPressed(btn,600)` 阈值参数化 + 内部吞 release，分界放 Activity `handleInput()`，消费放 `ActivityManager::loop()` 顶层 | 否，照 `EpubReaderActivity.cpp:1252` 范式写 |
| R2 音量键可读 | **通过** —— `Button::Up/Down`，`gpio.begin()` 在 main.cpp:719 无门控 | 否 |
| **R3 三键是否折叠** | **不折叠** —— `Back/Confirm/Left/Right` 四个独立逻辑键 → 四个独立物理位（0/1/2/3），默认不重叠。**不必读 raw GPIO**；唯一折叠风险是用户重映射，代码令须绕开 `SETTINGS.frontButton*` | 否，但**代码令必须钉"固定物理位"**，否则用户重映射会让 ev10/ev11 折叠 |
| R4 防抖/互斥 | 5ms 防抖现成；**同帧屏+物理键无全局仲裁，会发两帧** | 是——代码令须新增一帧一事件仲裁 |
| R5 notify/退出 | queued、fire-and-forget，**无需显式等队列** | 否 |

**R1 与 R3 都答出来了：设计稿可直接转代码令**，但 R3 带一条必写约束（固定物理位）、R4 带一条必补设施（一帧一事件仲裁）。

---

## R1 · 输入框架长按计时 API + 短按/长按分界落在哪层 —— 通过

**1 · 现成长按计时 API，阈值参数化（非硬编码）**

`src/MappedInputManager.h:66`：
```
// One-shot threshold event while the button is down; consumes its release.
bool wasLongPressed(Button button, unsigned long thresholdMs) const;
bool consumeSuppressedRelease() const;
```

`src/MappedInputManager.cpp:486-494`：
```
bool MappedInputManager::wasLongPressed(const Button button, const unsigned long thresholdMs) const {
  if (!isPressed(button)) return false;
  if (getHeldTime() < thresholdMs) return false;
  if (wasLongPressedLatch(button)) return false;   // one-shot
  suppressNextRelease(button);                      // ← 满阈值即吞掉随后 release
  return true;
}
```
阈值是入参 → 600ms 直接传，与模式钮共用一套计时设施成立；满 600ms 内部就置抑制位。

**2 · 分界放哪层回调：两段式（Activity 判分界 / 分发层消费吞帧）**

- **判分界 → 遥控 Activity 的 `handleInput()`（activity 层）**：`wasLongPressed(Back,600)` 必须判在 `wasReleased(Back)` **之前**。满 600ms 那一帧 `wasLongPressed` 返回 true → 直接 `esp_restart()`，同帧的 `wasReleased(Back)` 因抑制位不再发 ev8。
- **消费吞帧 → `ActivityManager::loop()` 顶层（全局分发层，非 activity）**：`src/activities/ActivityManager.cpp:114`：
  ```
  void ActivityManager::loop() {
    if (mappedInput.consumeSuppressedRelease()) return;   // ← 每帧最前，被抑制的 release 直接 return 不分发
  ```
  即"吞"发生在分发入口，对触摸与物理键一视同仁。

**3 · 项目实证（不是推理）**

`src/activities/reader/EpubReaderActivity.cpp:1253` 源码注释原文：
```
// wasLongPressed() suppresses the release that follows it, so leave it unpolled while ...
```
`src/activities/home/FileBrowserActivity.cpp:515-549` 是同键短按退一级 / 长按回根目录的分流样板。

**判定**：R1 无难点残留。落地口径 = `wasLongPressed(Back,600)` 先判（走 `handleInput`）→ 满阈值 `esp_restart`；短按在 `wasReleased(Back)` 发 ev8(param=0)。满 600ms 吞 ev8 是设施原生语义。

---

## R2 · 侧边音量键映射名 + 最小启动态可读性 —— 通过

- **映射名**：`src/MappedInputManager.cpp:198-203` 原文 —— `Button::Up → (gpio.*fn)(HalGPIO::BTN_UP)`、`Button::Down → (gpio.*fn)(HalGPIO::BTN_DOWN)`，注释 `Side buttons remain fixed for Up/Down`（**固定映射，不走 SETTINGS 重映射**）。物理枚举 `lib/hal/HalGPIO.h:154-155`：`BTN_UP=4`、`BTN_DOWN=5`。固件无独立"音量键"实体，侧边音量+/− 即此二键。
- **最小态可读**：`gpio.begin()` 在 `src/main.cpp:719`，与 BLE（`:810` 被 `WIFI_TRANSFER_ACTIVE()` 门控）不同，`gpio.begin()` **无 boot 门控**，在所有 boot 路径执行 → 遥控 boot 态下 `wasPressed(Button::Up/Down)` 可读，点 3 不白做。

**判定**：通过。代码令注意侧边音量键在鼠标态必须**强制 param=0**（走 ev5/6 恒 0 分支），不能复用九宫格鼠标态的 `1|step`，否则又变光标左右移。

---

## R3 · 三键是否折叠到 Back/Confirm、是否必须读 raw GPIO —— **不折叠（修正上轮定性）**

这是本轮最关键的复核点。上一轮我写的是"有映射、不冲突"，偏软；本轮正面回答。

**1 · 四个独立逻辑键，不是两个**

`src/MappedInputManager.h:20-25` 的 `Button` 枚举原文：
```
enum class Button {
  Back, Confirm, Left, Right, Up, Down, Power, ...
```
`Back` / `Confirm` / `Left` / `Right` 是**四个独立枚举值**，屏下左/中/右分别对应 `Left` / `Back` / `Right`，不存在"三键被折叠进 Back/Confirm 两个逻辑键"的情况。

**2 · 每个逻辑键独立映射到一个物理位，默认不重叠**

`src/MappedInputManager.cpp:186-197` 原文：
```
case Button::Back:     return (gpio.*fn)(SETTINGS.frontButtonBack);
case Button::Confirm:  return (gpio.*fn)(SETTINGS.frontButtonConfirm);
case Button::Left:     return (gpio.*fn)(SETTINGS.frontButtonLeft);
case Button::Right:    return (gpio.*fn)(SETTINGS.frontButtonRight);
```
`src/CrossPointSettings.h:93-96` 默认常量：
```
FRONT_HW_BACK = 0,  FRONT_HW_CONFIRM = 1,
FRONT_HW_LEFT = 2,  FRONT_HW_RIGHT = 3,
```
`lib/hal/HalGPIO.h:152-155`：物理位 `BTN_BACK=0 / BTN_CONFIRM=1 / BTN_LEFT=2 / BTN_RIGHT=3`。
→ 默认 `Left→物理位2`、`Back→物理位0`、`Right→物理位3`，**三个不同物理键**，ev10/ev8/ev11 各有独立源。

**3 · 是否必须读 raw GPIO？—— 默认不必，但建议固定读，理由如下**

- 默认路径下 `wasPressed(Button::Left)` / `wasPressed(Button::Back)` / `wasPressed(Button::Right)` 已能拿到三个独立源（`isPressed` 走 `mapButton`，`MappedInputManager.cpp:514`），**不需要**直接 `gpio.isPressed(HalGPIO::BTN_LEFT)`。
- **唯一折叠风险**：`src/activities/settings/ButtonRemapActivity.cpp:199-202` 允许用户把 `frontButton*` 重映射成任意组合（包括多个逻辑键指向同一物理位）；`SETTINGS.loadFromFile()` 在 `src/main.cpp:779` **无条件加载、无 boot 门控** → 遥控态继承用户重映射值。若用户曾把 Left/Right 映射到同一物理键，ev10/ev11 就会同键冲突。
- **代码令建议**：遥控态**绕过 `SETTINGS.frontButton*`，固定读 raw GPIO 三个位** —— `gpio.wasPressed(HalGPIO::BTN_LEFT)` / `BTN_BACK` / `BTN_RIGHT`。这样无论用户怎么重映射，三键源恒定，ev10/ev8/ev11 永不折叠。短/长按分界（R1）的 `wasLongPressed` 若也要读 raw 位，需注意它签名收 `Button` 逻辑键——代码令二选一：① 分界仍走 `Button::Back`（接受重映射风险，因中键是返回很少被改）；② 为 raw 位补一个 `wasLongPressedRaw(HalGPIO btn, ms)` 重载（更稳，但要新增设施）。

**判定**：三键**未折叠**，默认独立、默认不必读 raw GPIO。**但为了保证"永不折叠"，代码令应钉固定物理位（raw GPIO）**——这是把"默认不冲突"升级为"结构性不冲突"的关键一条。

---

## R4 · 防抖机制 + 触屏/物理键同按是否发两帧 —— 设施部分具备，需新增仲裁

- **防抖**：`src/main.cpp:977-978` 注释 —— InputManager 内置约 5ms 防抖。令文要求 20~50ms + 一按一帧不连发，需代码令在遥控 Activity 层加一道 20~50ms 窗（不改 InputManager 全局）。
- **同按互斥**：`ActivityManager::loop()` 的 `consumeSuppressedRelease()`（`:114`）只处理**长按抑制**，不是全局"一帧一事件"仲裁；`wasPressed/wasReleased`（`MappedInputManager.cpp:455-483`）把触摸手势与物理键**折叠到同一 `Button`**（如 `Button::Back` 同时被触摸手势与 `remoteInput.button==Back` 触发，`:457`）。
- **结论**：**现有设施不保证"同帧屏+物理键只发一帧"**——若同一帧内九宫格触摸与屏下物理键都被判定，会各发一帧。代码令须在遥控发送层加**一帧一事件仲裁**（如本帧已发则丢弃后续），否则盲操作并发时会重复发帧。

**判定**：防抖设施在（5ms），仲裁设施缺（需新增）。这是转代码令前唯一需要"写代码"补全的点，但不阻塞设计定稿。

---

## R5 · notify queued/同步 + 强制退出是否等队列 —— queued，无需等

- `lib/BlePushGatt/include/BlePushGatt.h:87` 原文：`notify is fire-and-forget`。
- `lib/BlePushGatt/src/BlePushGatt.cpp:567-585` 注释：`ble_hs_mbuf_from_flat() per frame → ble_gattc_notify_custom(): a *separate* mbuf queued per frame, no shared buffer, no coalescing`；`:602-605` 返回即记 `result=queued`。无 flush/drain API。
- **结论**：`esp_restart()` 自然断链即可，**无需显式等队列**。语义说明：notify 是入队即返回，队列里尚未上射频的帧会随芯片复位丢失；但长按退出那帧本就不发（R1 已吞），无"最后一帧"需保——这符合令文"满 600ms 吞 ev8、退出前不再发一帧"。

**判定**：通过，无需新增设施。

---

## R6 / R7 / R8 —— 登记态，不阻塞

- **R6**（Q3 Min Free、Q6 重启到 BLE 就绪秒数）：现场补数，影响 UX 文案与阈值，不阻塞架构。
- **R7**（APK 重连=新会话、seq 状态重置）：回传 APK 确认，EEGO 只登记。
- **R8**（480×800 真机观感）：规格自洽 ≠ 屏幕上好看，现场实测。

## 转代码令的必写清单（R1/R3 已答，汇总）

1. **R1**：`wasLongPressed(Back,600)` 在 `handleInput()` 判在 `wasReleased(Back)` 前；满阈值 `esp_restart`，吞 ev8 靠设施原生 `suppressNextRelease` + `ActivityManager::loop():114` 消费。
2. **R3（新钉）**：屏下三键**固定读 raw GPIO**（`BTN_LEFT/BTN_BACK/BTN_RIGHT`），绕开 `SETTINGS.frontButton*`，防用户重映射导致 ev10/ev11 折叠；若 `wasLongPressed` 需吃 raw 位，补 `wasLongPressedRaw` 重载。
3. **R2**：侧边音量键走 `Button::Up/Down`（`BTN_UP/DOWN`），鼠标态强制 param=0。
4. **R4（新补设施）**：遥控发送层加一帧一事件仲裁 + 20~50ms 防抖窗。
5. **R5**：无需 flush，长按退出不发帧。

复核回报完毕。R1 分界两段落点、R3 三键不折叠且给出"固定 raw GPIO"的防折叠写法——两条决定性问题均已答出，设计稿可直接转代码令。
