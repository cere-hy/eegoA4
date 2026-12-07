# 34 批 · EEGO 遥控器模式 · 可行性问询回报（只查不改）

**文档号**：`34-remoteproto-feasibility` ｜ **签发**：2026-12-07
**取证树**：`crosspoint-reader.pf9c-standalone`，分支 `diag-41d-6-d1`，HEAD `a159dc4e`（`b2b-work` 同提交，即 41d-6-final 交付态）。
**回报格式**：每项给「文件:行 + 原文」或实测数；拿不到实机的一律标「需现场」，不写「确认无误」。
**红线**：本轮零代码、零出件、零 push、不建 tag；46 批施工面零接触。

---

## 两个硬前置（先 answer，其余随之）

### 硬前置 A · 重启态里 BLE 栈怎么活 —— 结论：**不裁栈，整套 `begin()` 照常跑；只把"跳过 BLE"的 WiFi 门控不套用到遥控态**

关键发现（与令文假设相反）：设备侧现有「精简模式」= WiFi 传书态，它的定义恰恰是 ** completely 不初始化 BLE**，不是「精简但保 BLE」。原文：

- `src/main.cpp:807-810`
  ```
  // b65-s3c-pf9d: WiFi-transfer mode must not touch ANY BLE API (including
  // isInitialized probes). All four BLE subsystems are gated by the single
  // dual-judgment helper; no BLE symbol is reached in WiFi mode.
  if (!WIFI_TRANSFER_ACTIVE()) {
  ```
- `src/main.cpp:811-826`（门控内的四个 BLE 子系统初始化）：
  ```
  blepushgatt::begin();       // 系统级 push GATT 外设
  pushtextsink::init();       // PushTextCore → CTRL/DATA hooks
  wallpaper_rx::initReceiver();
  aireceivesink::init();      // 0x07 AI 释义接收
  bleturner::begin(pageturner::host, SETTINGS.ble);
  ```
- loop 侧同样门控 `src/main.cpp:998-1003`：
  ```
  // in WiFi-transfer mode NO BLE API may be reached, including
  // the loop-side housekeeping/pumps and the page-turner tick.
  if (!WIFI_TRANSFER_ACTIVE()) { blepushgatt::loop(); ... }
  ```

**所以遥控态的可行路径是**：新增一个和 `WIFI_TRANSFER_ACTIVE()` 平行的分支（REMOTE boot 路由），但**不进 WiFi 的 skip 门**——即让 `blepushgatt::begin()`（`:815`）照常执行。BLE 栈本体无需任何裁剪：

- `lib/BlePushGatt/src/BlePushGatt.cpp:243-284` `begin()` 一次完成最小集：`NimBLEDevice::init("CrossPoint-Push")` → `setSecurityAuth(false,false,false)` → `setMTU(kPreferredMtu)` → `createServer()` → 一个 service 下建 3 个 characteristic（DATA=WRITE、CTRL=WRITE、STATUS=READ|NOTIFY，CCCD 自动创建 `:268-270`）→ `startAdvertising()`。
- STATUS(f13) notify 就在这个 `s_statusChr` 上，遥控帧首字节 `0x50` 原样到手机。

**判定**：遥控态保 BLE 通道 + STATUS(f13) notify 所需的最小初始化集 = **`blepushgatt::begin()` 一次调用**（含 NimBLE host + 三特征 + CCCD + 广播），**无需新增 GATT 服务、无需改 BLE 栈**。这是现有代码原样复用，不是新写。Q10（沿用完整 GATT）因此成立。

### 硬前置 B · 退出后 boot_mode 谁清 —— 结论：**进入时由 `consume()` 破坏性读即清除，退出路径根本不碰 boot_mode，不存在死循环窗口**

- `src/BootMode.cpp:30-55` `consume()`：
  ```
  const Mode observed = (read == ESP_OK && raw == WIFI) ? Mode::WIFI : Mode::NORMAL;   // :40
  if (observed == Mode::WIFI) {
    nvs_set_u8(handle, kKey, static_cast<uint8_t>(Mode::NORMAL)) ... nvs_commit(handle);  // :45-47
    LOG_INF("BOOTM", "boot_mode=WIFI consumed; reset to NORMAL");                       // :49
  }
  ```
  读即写回 NORMAL——一次性 flag，读过的 boot 里 NVS 已是 NORMAL。
- `src/main.cpp:683-702` 分发点：consume 在任何 BLE/font setup **之前**（`:683` 注释明写 `BEFORE any BLE/font setup`）；WIFI 分支还要求 `ESP_RST_SW`（`:689`）。
- 置位侧 `src/activities/settings/SettingsActivity.cpp:436-445`：
  ```
  SETTINGS.saveToFile();
  APP_STATE.saveToFile();
  bootmode::set(bootmode::Mode::WIFI);
  LOG_INF("SETTINGS", "WiFi Transfer entry: boot_mode=WIFI armed; restarting");
  esp_restart();
  ```

**判定**：遥控模式沿用同款——进时 `set(REMOTE)`+`esp_restart()`；`consume()` 读到 REMOTE 时**立即写回 NORMAL**。于是退出（返回箭头 → `esp_restart()`）时 NVS 已是 NORMAL，回常态 Home。**"谁清"的答案是 consume() 在进入时清，不是退出时清**——这一条把"重启死循环回遥控态"从架构上消除了。

---

## Q1 · nvs boot_mode 取值 / WiFi 置位清除重启分发 / 新增 REMOTE 是否碰冻结锚 —— 阻塞项：**已取证，可定**

| 项 | 文件:行 + 原文 |
|---|---|
| 枚举值 | `src/BootMode.h:10-13` `enum class Mode : uint8_t { NORMAL = 0, WIFI = 1 };` |
| NVS namespace/key | `src/BootMode.h:17-18` `kNamespace="crosspoint"` / `kKey="boot_mode"` |
| set 立即提交 | `src/BootMode.cpp:16-20` `nvs_set_u8(...)` + 紧接 `nvs_commit(handle)` |
| consume 破坏性读 | `src/BootMode.cpp:40-53`（见硬前置 B） |
| 分发点 | `src/main.cpp:686` `const bootmode::Mode bootMode = bootmode::consume();`；`:688` `if (bootMode == WIFI)` |
| 置位+重启 | `src/activities/settings/SettingsActivity.cpp:441-444`（见硬前置 B） |
| 清除（退出） | `src/activities/network/CrossPointWebServerActivity.cpp:175` `LOG_INF("WIFI", "wifi-transfer done: ... boot_mode=NORMAL; restarting ...")` — WiFi 态退出时**又显式 set(NORMAL)** 作为双保险 |

**新增 REMOTE 是否触碰冻结锚**：文档检索未找到独立的「13 冻结件名单」（`grep 冻结件/冻结清单` 零命中）。锚的权威定义是 41d-6 红线：`builtin.ttf` 1700 字形、`ui-hanzi.bin`、分区表、刷新时序/LUT（`docs/tasks/41d-6.md:106-112`）。`BootMode.h/.cpp`、`SettingsActivity.cpp`、`main.cpp` **均不在冻结资源清单内**——新增 `Mode::REMOTE = 2` 属正常功能扩展。唯一需守住：`SettingAction` enum 追加新值必须放末尾（`SettingsActivity.h:41` 有 `UsbDrive appended at END (no reorder)` 的纪律）。

> 注意：`consume()` 目前只认 WIFI，其它值一律当 NORMAL（`:40`）。新增 REMOTE 时这里必须加一个 `raw == REMOTE` 分支，否则 REMOTE 会被 consume 当 NORMAL 吞掉、遥控 boot 不成立。这是代码令要写的第一处。

## Q2 · 最小启动态 BLE 栈存活 —— 阻塞项：**已取证，见硬前置 A**

结论：遥控态不进 WiFi 的 `!WIFI_TRANSFER_ACTIVE()` skip 门 → `blepushgatt::begin()` 照跑 → STATUS(f13) notify 可用。最小集 = begin() 一次。无需裁栈。

## Q3 · 最小态内存预算 —— 阻塞项：**部分取证，实测水位需现场**

源码事实：

- 内部 RAM 水位日志 `src/main.cpp:1123`：
  `LOG_INF("MEM", "Free: %zu bytes, Total: %zu bytes, Min Free: %zu bytes, MaxAlloc: %zu bytes", ...)`，每 10 s 打一次（`:1121` `millis() - lastMemPrint >= 10000`）。
- PSRAM 水位日志 `src/main.cpp:1127`：`LOG_INF("MEM", "PSRAM: Free: ... Min Free: ...")`。

**判断**：BLE 栈（NimBLE host + controller）是常驻开销，在常态 Home 就已存在（`:815` 开机即 begin），遥控态**没有新增 BLE 内存**；九宫格用内嵌字体 + 现有 GUI，不加载 EPUB 解析/PIF1/SD 字体 → 内存只会比常态 Home 更低。`Min Free` 具体数值需现场打印确认（本轮无实机，不填数）。

## Q4 · 最小态 UI/字体可用性 —— 阻塞项：**已取证，可定**

- 字体初始化在 `setupDisplayAndFonts()` `src/main.cpp:541-608`，其中 `renderer.insertFont(NOTOSANS_14_FONT_ID, ...)`（`:571`）、内嵌 Noto Sans 12/16/18 + UI 字体（`:573-579`）。
- 全局 CJK fallback `src/main.cpp:588-605`：把 builtin 字体的 glyph-miss 路径挂到内嵌 PUSH/FAST face（41d-6 的 `builtin-cjk.ttf`，矢量 3800 汉字 + IPA）。
- `sdFontSystem.begin(renderer)`（`:582`）在 WiFi 精简态也照跑（`main.cpp:934` 注释：「The SD/font setup above still ran so the WebServer UI can render」）。

**判定**：遥控态只要有 display/font setup 阶段，中文键面（含「遥控器」「模式」「当前步长」等）即可用内嵌字体 + 内置 CJK 渲染，**不依赖 SD 字体**。

## Q5 · 电源：遥控态自动息屏 —— 阻塞项：**已取证，令文前提需更正**

- 令文说「60 秒无操作深睡会杀掉 BLE」。源码实际 `src/main.cpp:172-177`：
  ```
  constexpr unsigned long kIdleAfterMs = 30000;                       // 30 s，非 60 s
  if (!activityManager.preventAutoSleep() || millis() - lastInputTime < kIdleAfterMs) return;
  RenderLock lock(...);
  if (lock.ownsLock()) display.controllerIdle();
  ```
  这是 **只关面板控制器（`display.controllerIdle()`），不是深睡、不杀 BLE**。
- 保活钩子：`Activity::preventAutoSleep()` 默认 false（`src/activities/Activity.h:47`），各 Activity override（如 `CrossPointWebServerActivity.h:138` `return webServer && webServer->isRunning()`）。

**判定**：遥控页 override `preventAutoSleep() = true` 即可在停留期间完全不触发 idleDisplay（BLE 全程在）。e-ink 静态画面零功耗，代价仅 MCU+BLE 常开。**推荐**这一档（沿用固件现有钩子），无需新写 light-sleep 策略。

## Q6 · 退出 boot_mode 清除 / 重启回常态时长 —— 阻塞项：**清除已取证；时长需现场代理测**

- 清除：见硬前置 B（consume 进入时即清，退出只 `esp_restart()`）。
- 重启代理：固件已有 silent restart 工具 `src/SilentRestart.h`（`silentRestart()` / `silentRestartToReader()` / `silentRestartToSettings()` 等），注释说明用 RTC_NOINIT flag 跳过 splash 直达目标；WiFi 态重启分发见 `main.cpp:930-936`。**重启到 BLE 就绪的秒数需现场拿 WiFi 态重启当代理实测**，本轮无实机不填。

## Q7 · APK 重连=新会话、seq 状态重置 —— 记录项：**回传 APK 确认，EEGO 只登记**

设备侧事实：seq 上电从 0、不写 NVS（现有约定）。重进遥控模式（经重启）seq 必归零。APK 须按「重连=新会话」重置去重状态，否则首帧 seq=0 撞旧记录。**登记为 APK 侧确认项，本轮不代答。**

## Q8 · 进入时阅读进度保全 —— 记录项：**源码有 save 路径，重启路径需现场验证**

- `EpubReaderActivity::onExit()` `src/activities/reader/EpubReaderActivity.cpp:249-252` 调 `ReaderActivity::onExit()` 并有防御性保存注释（`:256`）。
- 入口置位时 `SETTINGS.saveToFile()` + `APP_STATE.saveToFile()`（`SettingsActivity.cpp:439-440`）。

**判定**：保存设施齐备；但「连通目录→点遥控器模式→重启」这条特定路径不丢进度须现场验证一次（本轮无实机）。

## Q9 · 最小态物理键存活（触控失效兜底）—— 记录项：**已取证**

- `MappedInputManager.cpp:256` `hasTouch()` 来自 `gpio.hasTouch()`；`:186` `Button::Back` 等逻辑键；`:443-479` 物理键与触摸手势统一折叠到 `Button::Back`/`Confirm`。
- 退出兜底：返回箭头是触控；物理侧 `Button::Back`/电源键仍在（`MappedInputManager.cpp:457,462`）。EEGO A4 是触摸板，具体哪个物理键可兜底退出需现场确认映射。

## Q10 · 遥控态沿用完整 GATT —— 记录项：**已取证，建议采纳**

见硬前置 A：`blepushgatt::begin()` 一次建全 DATA/CTRL/STATUS 三特征 + CCCD，遥控帧走既有 STATUS(f13) notify。沿用完整 GATT = APK 零改动。无需新增服务、无需裁特征。

---

## 结论：六个阻塞项 Q1–Q6 的定稿状态

| 项 | 状态 | 是否需现场 |
|---|---|---|
| Q1 boot_mode 取值/清除/冻结锚 | **定稿**（源码逐行取证） | 否 |
| Q2 重启态 BLE 栈存活 | **定稿**（不进 WiFi skip 门，begin 照跑） | 否 |
| Q3 内存预算 | 结构已定（不新增 BLE 内存） | 是（Min Free 实测） |
| Q4 字体可用性 | **定稿**（内嵌字体 + CJK fallback） | 否 |
| Q5 电源/息屏 | **定稿**（preventAutoSleep 保活，前提已更正） | 否 |
| Q6 退出清除/重启时长 | 清除了定稿 | 是（重启秒数代理测） |

**设计稿可定稿。** 两个硬前置均已由源码给出确定答案（BLE 不裁栈、boot_mode 进入时清）。仅 Q3 的 `Min Free` 数值与 Q6 的重启秒数两项为现场实测补数——它们不阻塞设计稿定稿，也不改变架构结论，只影响 UX 文案与验收阈值。

四个待定项（§8-1/§8-2 的 EEGO 追认、Q7 的 APK 回传、Q8 的现场验证）按令「不代签」，保持登记态。
