# 000-51x-probe 回执 · 全量补丁插桩件

**件**：`crosspoint_eegoA4_000-51x-probe-20261201-39215930_factory.bin`
**基线**：`e2842c7a`（tag `000-51x`）｜**提交**：`39215930`（tag `000-51x-probe`）
**性质**：纯插桩探针件。`41g-3′` 那 2.1 秒的调用链取证，**不改任何行为逻辑**。

```
factory.bin  sha256 = e607e09a131b0cd66124f2792e9b447fadea456b6c77ced60908d9ef768f0a85
factory.bin  size   = 6,089,344 B
app.bin      size   = 6,023,808 B      （factory − app = 65,536 B）
对照 51x 基线         6,088,000 B      （本件 +1,344 B，全部是插桩字符串/代码）
```

三轮冷编（两轮独立删 `.pio/build` + `.cache`，第三轮在提交树重编）：
**app / factory / elf / MANIFEST 四产物逐字节 MATCH**；`SHA256SUMS.txt` 两轮的哈希值也一致，唯一差异是绝对路径前缀。
分支与 tag 远端核验：`392159307ae1a30495e75d5bef2b50a3eade60ad`（b2b-work 与 tag 同指）。

---

## 一 · 中央宏 `DebugProbe.h`（新建）

落在 `lib/Logging/include/DebugProbe.h`，全仓 `#include <DebugProbe.h>` 可达（与 `Logging.h` 同一 include 路径）。两个宏：

| 宏 | 输出 |
|---|---|
| `PROBE(fmt,...)` | `[PROBE] <7位ms> \| <内容>` |
| `PROBE_RA(fmt,...)` | `[PROBE] <7位ms> \| ra0=0x…… ra1=0x…… ra2=0x…… \| <内容>` |

`PROBE_NOW()` 默认 `millis()`（本工程是 Arduino framework，非 IDF 裸核；`esp_log_timestamp()` 作为可切换备选保留在注释里）。

**一处必须说明的实现偏离**：令文宏体用 `ESP_LOGI(PROBE_TAG,...)`。实测两个问题——
1. ESP_LOGI 输出形如 `I (1234) PROBE: ...`，**不含 `[PROBE]` 字面串**，令文第五节"过滤 `[PROBE]`"会一条也抓不到；
2. 本工程 `Logging.h` 末尾把 `Serial` 宏重定义成 `MySerialImpl::instance`，其 `printf/instance` 符号在本固件未链接，include 了 `Logging.h` 的 TU 里直接 `Serial.printf` 会链接失败（第一次编译实测报 `undefined reference to MySerialImpl::printf`）。

故改为：宏体调用全局函数 `probePrintf_()`，实现放在 `lib/Logging/DebugProbe.cpp`（include `Logging.h` 拿到真串口 `logSerial`、不用被污染的 `Serial` 宏），用 `vsnprintf` + `logSerial.print` 输出。**输出格式、tag、时间戳、ra 三链与令文完全一致**，只是把 sink 从 ESP_LOG 换成设备实际在吐、抓日志脚本实际在读的那条串口。宏体已用 `strings firmware.elf` 与 `addr2line` 自测：7 组打点字符串全部在 elf 内，`probePrintf_` 符号在 `0x4201c600`，addr2line 能正确还原。

---

## 二 · 7 组打点落点（行号取自回执树，apply 以符号锚为准）

| 组 | 文件 / 符号锚 | 打点内容 |
|---|---|---|
| **A1** | `EpubReaderActivity.h` inline 构造函数体 | `A1 ctor openFramePending=%d` |
| **A2** | `EpubReaderActivity::renderContents` 入口 | `A2 renderContents enter openFrame=%d untilFull=%d` |
| **A3** | `renderContents` 内唯一一处 `openFramePending = false` 后 | `A3 CLEAR openFrame @line=%d` |
| **A4** | A4 分支的 `if (openFramePending)` 之前 | `A4 frame mode openFrame=%d cleanup=%d band=%d` |
| **A5** | 三处 `displayGrayscaleBase(HALF_REFRESH)` 各前后一对 | `A5 gray3 submit ENTER/EXIT (openFrame\|band N\|full)` |
| **B6** | `EpdBus::waitBusy(const char* tag)` 入口 | `PROBE_RA` → `B6 PWR-WAIT <tag>` + 三层 ra |
| **B7** | `_firstRefreshPending` 的 SET / CHECK / 3 处 CLEAR | `B7 firstRefresh SET/CHECK v=%d/CLEAR @line=%d` |
| **B8** | `GfxRenderer::preconditionGrayscale()` 首末 | `B8 precondition ENTER/EXIT` |

---

## 三 · 5 处锚点适配登记（令文描述与回执树源码不符，均按符号锚落地）

| # | 令文描述 | 源码实际 | 处置 |
|---|---|---|---|
| 1 | A1「构造函数里 `openFramePending = true` 之后」 | `openFramePending` 是头文件成员初值 `= true`（`.h:78`），cpp 无构造函数体赋值 | 改在 inline 构造函数体打点，语义等价（一进构造就打） |
| 2 | A2 在 `:2579` | `renderContents` 入口在 `:2426`；`:2579` 恰是 A3 的 `openFramePending = false` | A2 落到真正的函数入口 |
| 3 | A3「grep 全找齐，逐个插」 | 全仓仅 1 处 `openFramePending = false` | 只插 1 处 |
| 4 | A4 报 `nextCleanupMode` / `cleanupBandCursor` | 本树无 `nextCleanupMode` 变量；真实选择器是 `openFramePending` / `periodicCleanupPending` / `cleanupBandCursor` | 报三个真实变量 |
| 5 | B6「统一 wait 封装入口，参数 `name`/`ms`」 | `Wait complete:` 在两个 wait 重载里；uniform 入口 `waitBusy(const char* tag)` 参数是 `tag`、无 ms | 插在 `waitBusy(const char*)` 入口（off/on 的 `bus.waitBusy(" A4 power-off/on")` 正是走它，ra0 即下发那一行） |

另外两处**增强**（不改变判读口径，回执备案）：
- **B8 用 `PROBE` 而非 `PROBE_RA`**：令文 B8 只要求入口/出口打点，未要求 ra；保持 `PROBE` 与令文一致。若开书首帧误见 B8，配合 A4/B6 的 ra 已足够定位。
- **B7 的 CHECK/CLEAR 带 `@line`**：源码有 3 处 `_firstRefreshPending = false`，令文说"clear 各插一行"，全插并带行号才能回答"谁提前清了"。

---

## 四 · 编译 / 抓取 / 反解（桌面端照抄）

```bash
# 本件已编好、已出件，无需重编。若要自行重编：
pio run -e eego_a4

# 抓日志：退书架再进一次（不重启），过滤三样
#   [PROBE]   A4 power   renderContents
# 从 "Exiting activity: Home" 抓到首帧 "Page render"。
# B6 那两行 off/on 的三个 ra 地址必须带全（ra0/ra1/ra2）。

# 反解返回地址（ESP32-C3 flash XIP，无加载偏移，地址直接可用）：
A2L=~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp-elf-addr2line
$A2L -e .pio/build/eego_a4/firmware.elf -f -C \
    0x<ra0> 0x<ra1> 0x<ra2>
```

> 反解要用**与出件同一 commit 的 elf**（`39215930`），elf 已在冷编产物 `/tmp/b51xp_c/firmware.elf`，或用仓库 `.pio/build/eego_a4/firmware.elf`（同源码重编、哈希一致）。

---

## 五 · 判读口径（数据回来对着走）

| 日志事实 | 定性 | 改法 |
|---|---|---|
| B6 的 ra 落在 activity 进入栈 | off/on 是进 activity 时电源复位 | 治屏幕电源管理，进书不再 down/up |
| A3 的 CLEAR 时间戳 < A2 | 标志被提前清，首帧走旧路径 | 治 `openFramePending` 生命周期 |
| A4=Gray3 仍见 B8 precondition | `kNoCleanup` 分支没接上 | 治分支条件 |
| B7 CHECK v=1（退书架再进） | 误置首帧双驱 | 治 `_firstRefreshPending` 置位条件 |

**预期落点**：若 `41g-3′` 真如其设计，开书首帧应见 A1→A2→A4(openFrame=1)→A5，且**无 B6 off/on、无 B8、B7 CHECK v=0**；那 2.1 秒的 off/on 三连若在 B6 的 ra 里现形，即证明它不是开书路径发的，按上表第一条治本。

---

## 六 · 本件明确边界

- **纯插桩**，不改任何刷新/电源/建版逻辑；`41g-3′` 的行为逻辑与 51x 逐字节一致。
- `ui-hanzi.bin`、`builtin.ttf`、LUT 波形表、`Gray3Cleanup.h` 参数、预建门——全部未动。
- 宿主测试：`glyph_size` 20/0 RED、PIF1 37 + MissingCache 14/0 RED、A4 驱动 host PASS（插桩在 host 侧以 no-op stub 编译，不影响原断言）。
- 体积 +1,344 B 全部来自插桩字符串与 `probePrintf_` 实现，属探针件预期；正式修复件应去掉 `DebugProbe.h/.cpp`。
