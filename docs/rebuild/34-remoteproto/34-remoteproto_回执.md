# 34 批 · EEGO 遥控器模式 · 代码令回执

**基准**：`crosspoint-reader.pf9c-standalone` / `a159dc4e`（`b2b-work` / `41d-6-final` 同提交）
**规格**：设计稿 v2 + 令文第二节 R3 修正（锁回出厂映射、全走逻辑键）为唯一规格
**纪律**：单一 commit、不 push、不建 tag、不合 main；46 批阅读页施工面零接触

## 一 · 双冷编四产物（A 级 MATCH）

| 产物 | SHA256（cold1 = cold2） |
|---|---|
| `firmware.app.bin` | `7b29dd4536331e536cd2987d49388fc798d310fe20f4bdc47e00be7f3593e2f7` |
| `firmware.factory.bin` | `378ac016e1311e575a4fa0b5e95c279421317ac39fd47dd096b7b56b20acb30a` |
| `firmware.elf` | `0ead2e895ab476a5684f7b3e1d2f874c05608f961a4866693aeae68fb7fb3dae` |
| `MANIFEST.json` | `5f703f1f72497975ca7382f88a0de5abc0b10cb3c9deb7e102a6b595950a3ca3` |

- 两轮独立冷编四产物逐字节 `cmp -s` MATCH，`A_LEVEL_CLOSURE=PASS`
- `SOURCE_DATE_EPOCH=1794813449` 两轮一致
- app 7,143,056 B / factory 7,208,592 B（差 65,536 恒等）；比 final（7,138,688 B）增 4,368 B = 本批新增编码器 + Activity + notify + i18n + boot 态代码
- 交付：`/workspace/crosspoint_eegoA4_34-remoteproto-20261207-7b29dd45_app.bin` / `...-378ac016_factory.bin` / `...-elf.elf`

## 二 · file:line 落点

**件一 · boot 态**
- `src/BootMode.h:10-13` — `Mode` 加 `REMOTE=2`
- `src/BootMode.cpp:38-53` — `consume()` 接受 WIFI/REMOTE 双分支、破坏性读、`observed != NORMAL` 即写回 NORMAL + commit
- `src/activities/settings/SettingsActivity.h:44` — `SettingAction::RemoteMode` 末尾追加（不重排）
- `src/activities/settings/SettingsActivity.cpp:206-210` — Network 第三条目 `STR_MODE_REMOTE_TITLE`
- `src/activities/settings/SettingsActivity.cpp:453-469` — RemoteMode case：过渡帧（clear + drawCenteredText + FULL_REFRESH + delay600）→ save×2 → set(REMOTE) → restart
- `src/main.cpp:686-719` — 分发加 REMOTE 分支、照抄 WIFI 的 `ESP_RST_SW` 检查、validated decision 存 `remoteBootRequested`
- `src/main.cpp:781-790` — `SETTINGS.loadFromFile()` 之后 `remoteboot::activate()`（R3 锁映射在此刻生效）
- `src/main.cpp:938-945` — 路由 `REMOTE_BOOT_ACTIVE()` → `goToRemote()`（在 WIFI/panic/home 之前）
- `src/RemoteBootMode.h/.cpp` — 新建：latch、`lockFactoryButtonMap()`（四个 frontButton 锁回 `FRONT_HW_*=0/1/2/3`）
- `lib/I18n/translations/{english,chinese}.yaml` — 加 `STR_MODE_REMOTE_TITLE` / `STR_MODE_REMOTE_ENTERING`（构建时 `pre:scripts/gen_i18n.py` 自动重生成，生成物不入 git）

**件二 · 输入层（R1/R3/R4）**
- `src/activities/remote/RemoteActivity.cpp:85-95` — R1：`wasLongPressed(Back,600)` 满阈值 `esp_restart()`，内部吞 ev8
- `:97-121` — 物理键：Up/Down → ev5/6 param 恒 0；Back 短按 → ev8；Left/Right → ev10/11
- `:66-80` — R4：`sendRemoteEvent()` 单一汇入口，一帧一事件仲裁 + 30ms 同源防抖
- `:182-195` — loop 顺序：`handleBackLongPress()` 先判，再 pill 触屏长按调步长，再网格/物理键
- `:123-160` — 网格 3×3 tap（热区外扩 4px）+ 双 pill 切态（纯本地）+ 页头 `<` 退出

**件三 · 编码器/发送**
- `lib/RemoteEvt/remote_evt.h/.c` — 新建：24B 纯 C 编码器；`50 52`/`1F`/`1`；`ts` 低 4B millis、高 4B 0；`param` u32LE；`seq` u32LE；`reserved=0`
- `lib/BlePushGatt/include/BlePushGatt.h:97-105` + `src/BlePushGatt.cpp:608-626` — `sendRemoteFrame()` 独立 notify（同款独立 mbuf，**不调** sendStatusFrame/sendSceneFrame/push_status_encode 本体、不写 s_last_status、不重投、不等队列）；stub 分支同步
- 对账日志 `REMOTE_EVT seq=%u event=%u len=%u param=%u notify=<queued|err>` + 未连接 `not_ready` 行

**件四 · UI**
- `src/activities/remote/RemoteActivity.cpp:206-270` — 480×800、九宫格 140×140 边距18 间距12 行y=104/256/408、双 pill 当前态反色+粗框、信息区 134px 四行、页头返回箭头
- `src/activities/ActivityManager.h/.cpp` — `goToRemote()` 路由

## 三 · 单测向量（编码器，host 实编实跑）

`python3.11 test/remote_evt/test_remote_evt.py`：**9/9 vectors pass**，且 oracle 锚定 handoff §1.5 三条原文逐字节一致。

| 向量 | 结果 |
|---|---|
| handoff §1.5 baseline（event=1 ts=100 param=0） | PASS |
| handoff §1.5 中档 param=5 / 小档 param=9（event=3） | PASS ×2 |
| 34 批追加 ev5/ev6 param=0、ev10 param=0、ev11 param=5、ev8 param=0 | PASS ×5 |
| 回绕边界（ts=0xFFFFFFFF、seq=0xFFFFFFFF、高 4B 丢弃） | PASS |

时序断言（静态源码核对）：R1 `handleBackLongPress()` 在 `handlePhysicalKeys()` 之前轮询；满 600ms `wasLongPressed` 内置 `suppressNextRelease` 由 `ActivityManager::loop():114` 消费，ev8 不发。

## 四 · 红线自查

| 项 | 结果 |
|---|---|
| `builtin.ttf` / `ui-hanzi.bin` / `builtin-cjk.ttf` / `partitions.csv` | 与 HEAD 逐字节 UNCHANGED |
| tag | `BUILTIN_TTF=0xD0122636`、`BUILTIN_CJK=0x8D24F059` 未动 → 无缓存失效 |
| 分区 / bootloader | factory 前 64KiB 与 `41d-6-final` 逐字节 IDENTICAL（SHA `81758c99…`） |
| BLE 既有帧路径 | `BlePushGatt.cpp` diff 纯新增 `sendRemoteFrame()`，`sendStatusFrame`/`sendSceneFrame`/`push_status_encode` 零改 |
| LUT / `gray_display` | 无刷新/LUT 文件改动，615–622 基线不变 |
| 事件集 / GATT | 仅 1..11、无 HID、不新增 GATT 服务 |
| 构建 | 双冷编四产物 MATCH，单一 commit |

## 五 · 远端状态

**403 未解**：OAuth token 的 `x-oauth-scopes` 为空，无写权限。本轮按令不 push、不建 tag、不合 main。代码落地在本地分支 `diag-41d-6-d1` 的单一 commit 上，待写权限到位后由代码侧统一推送。

## 六 · handoff-01 升对齐版（令文末句截断，按前文补全）

四处改"10/11 由屏下物理键发出"：§1.3 注、§1.4 ev10/11 行、§6 验收第 2 条、§3.4 表首行；§3 补"体感功能由屏下物理键延续，传感器实现不适用"。此升版属文档侧，待对端确认后执行，不在本批固件件内。
