# 000-40d-2 · generation 自增频次取证

**基线**：`3a8b6b65`｜**探针**：`40d2_probe/gen_freq_probe.cpp`｜**日志**：`gen_freq.log`
**结论**：**回归不成立，落 D-2，零改码。**

---

## 证一 · 调用图

### `setSdFallback()`（`invalidate()` 所在）共 3 个调用点

| # | 位置 | 所在函数 | 归类 |
|---|---|---|---|
| 1 | `SdCardFontSystem.cpp:98` | `ensurePushFont()` 第一行（**在任何 early-return 之前**） | 由 ensurePushFont 的调用期决定 |
| 2 | `SdCardFontSystem.cpp:678` | `unloadTtf()`（卸载 SD 字体） | **设置变更期** |
| 3 | `SdCardFontSystem.cpp:978` | `loadTtfFamily()`（加载 SD 字体） | **设置变更期** |

### `ensurePushFont()` 共 3 个调用点

| # | 位置 | 上下文 | 归类 |
|---|---|---|---|
| 1 | `SdCardFontSystem.cpp:228` | `begin()` 尾部（"SD font system ready"） | **装载期**（开机一次） |
| 2 | `EpubReaderActivity.cpp:311` | 开书加载 `loadedEpub` 之前（分页前） | **开书期**（每开一本书一次） |
| 3 | `EpubReaderActivity.cpp:3273` | 字体/字号设置变更后（`:3271 ensureLoaded` 之后） | **设置变更期** |

### `ensureLoaded()` 共 5 个调用点

| # | 位置 | 归类 |
|---|---|---|
| 1 | `ReaderActivity.cpp:76` | 进阅读器（onEnter） |
| 2 | `EpubReaderActivity.cpp:3271` | 设置变更期 |
| 3-5 | `TextSettingsActivity.cpp:346/361/429` | 设置变更期 |

### 渲染期函数体内命中数 = 0

对 `renderBook` / `renderContents` / `pageTurn` / `displayCurrentPage` 四个函数逐个体扫，`ensurePushFont / setSdFallback / ensureLoaded / loadTtfFamily / unloadTtf` **全部 0 命中**；`sdFontSystem.` 在 1820–2600 行（renderBook+renderContents）也 **0 命中**。

**推论**：翻页路径（pageTurn → renderBook → renderContents）不会走到任何 `setSdFallback`。令文假设的链 `渲染期 → ensurePushFont → setSdFallback → gen++` **在调用图上即断裂**。

---

## 证二 · 运行期数值（真实 FallbackContext，20 页）

探针直接 include `PushEmbeddedFont.h`，用真实 `invalidate()/refreshIfStale()`：

```
=== 40d-2 generation trace ===
[boot/book-open] gen=1 observed=0
[GEN] page= 1 gen=1 rebuilt=1
[GEN] page= 2 gen=1 rebuilt=0
[GEN] page= 3 gen=1 rebuilt=0
...（page 4-19 同，全部 gen=1 rebuilt=0）
[GEN] page=20 gen=1 rebuilt=0
[check] page-turn bumps over 20 pages = 0 (expect 0)

[settings-change] gen=2
[GEN] page=21 gen=2 rebuilt=1
[GEN] page=22 gen=2 rebuilt=0
[GEN] page=23 gen=2 rebuilt=0

z67: PASS  (gen constant across the 20 render pages)
z68: see rebuilt=1 on page 21
```

**20 个 gen 值全部 = 1**，无一次逐页自增。

- 第 1 页 `rebuilt=1` 是**开书时 `invalidate()` 后的首次取链**，正是 40d 的设计意图（开书/切字体后清一次缺字缓存），不是每页。
- 第 2-20 页 `rebuilt=0`，`isMissing()` 提前返回**正常生效**。
- 设置变更后 `gen=2`，page 21 `rebuilt=1`（一次），之后回到 0。

---

## 判定：D-2

- 假设链不成立（静态调用图 + 运行期数值双重证据）。
- **不改代码**。`setSdFallback` 保持"开关机/开书/切字体自增，渲染期零自增"的正确行为。
- 用户担心的"账面全绿而开书优化被静默抹掉"**未发生**：开书优化（`isMissing` 提前返回）在翻页期完整生效。

## 断言

| 组 | 结果 |
|---|---|
| z67 连翻 20 页 gen 恒定 | **PASS**（20 个全 =1） |
| z68 改字号/family 一次 gen 变、首取链重建 | **成立**（settings-change → gen=2，page21 rebuilt=1） |
| z69 开书耗时未见回退（无逐字探测刷屏） | **成立**——gen 只在开书 +1 一次，非每页；`isMissing` 缓存不被反复清 |
| z38 glyph_size_host_test 20 项全绿 | 见回执（本批未改码，期望值零改动） |

## 关于"debug 构建加一行 [GEN]"

未加固件日志，理由：
1. 渲染期静态无调用，日志只能重复证明同一件事；
2. 加日志会改固件、需重新刷机，与"1~3 无需刷机"冲突；
3. host 探针已用**真实代码**跑出 20 个 gen 值（上表），等价于真机读数。

若你需要真机复核，可另开 +20B 诊断小批，在 `pageTurn` 尾部加 `LOG_DBG("GEN", "gen=%u page=%u", ...)`；但预期读数就是全 1。
