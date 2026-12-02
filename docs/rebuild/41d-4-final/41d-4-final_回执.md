# 41d-4 固化回执 · R2 阈值写死 96/128/160，R1 结案

- 卡号：`docs/tasks/41d-4.md`（状态改「已结案」）
- 基线：默认档 `d301566e`（tag `41d-4`）→ 候选档 `a404be46…` 真机确认 → 本固化件
- 改动：`lib/EpdFont/TtfEpdFont.cpp` 删 `CROSSPOINT_41D4_COV_CANDIDATE` 宏与默认 64/192 分支，`kCovTh0/1/2` 写死 96/128/160
- 出件：`crosspoint_eegoA4_41d-4-final-20261202-f22b70ef_factory.bin`

## 一 · 完整 64 位 sha256

| 产物 | 完整 SHA-256 | 大小 |
|---|---|---|
| factory.bin | `f22b70efb84e1122fbb867871be277a15d30d85d570b209232049a2818f404c3` | 6,089,056 B |
| app.bin | `eddb73aeb604465a7ed337bb1c80af08ca18eaf824f754835e97ca11d7211a6f` | 6,023,520 B |
| firmware.elf | `eefc80c199afa4f0883739e250547686ad312296e13cdbe35878d682b7a096bc` | — |

双删冷编两轮，四产物（app/factory/elf/MANIFEST）逐字节 MATCH：
`eddb73ae…`/`f22b70ef…`/`eefc80c1…`/`23f1de5e…`。selfcheck PASS（4 segments byte-cmp + sha256）。

## 二 · 改动内容

固化前（宏双分支）：
```
#if defined(CROSSPOINT_41D4_COV_CANDIDATE)  → 96/128/160
#else                                       → 64/128/192
#endif
```
固化后：仅保留 `constexpr uint8_t kCovTh0=96; kCovTh1=128; kCovTh2=160;`，宏全树清零（src/lib/test/platformio.ini grep 为 0）。kCovTh1=128 不变，BW 50% 阈值不动。

## 三 · 行为等价与零缓存失效的逐字节证明

固化件 app.bin vs 默认档 `d301566e` app.bin：**67 字节差异 = 65 元数据 + 2 代码字节**：
- 代码仅 2 字节：`0x3a5e2e` `0x3c→0x5c`（64→96）、`0x3a5e52` `0xbf→0x9f`（192→160）。
- 与候选档 `a404be46…` 的代码字节**完全相同**——固化就是真机已确认的候选档行为。
- 阈值不进 Section spec、不影响分页、不改 advance/断行、getTextWidth 未动 ⇒ 无缓存失效，F3 fontId 机制不受影响。

## 四 · R1 结案（写回卡一）

卡一 R1「2× 超采样」不做，理由入 `docs/tasks/41d-4.md` 结案段：
1. 锚点不符——卡一写 `stbtt_MakeGlyphBitmap`，SD 西文矢量 Literata 实际走 FreeType `FtFont::rasterizeGlyph26_6`；
2. 2× 渲染再缩非等价变换，破坏 7pt 已调好的 hinting/stem-darkening 网格；
3. 4 级灰阶量化下收益被吃掉，R2 三阈值已拿走大半观感收益。

## 五 · 真机免验

候选档即当前在用件，观感已由真机 A/B 照片确认（中文微距灰晕变浅、英文放大笔画更实）。本固化件行为与候选档逐字节一致，故免复验。`gray_display` 615~622 ms 时序、`bw_render`/`prewarm` 基线均未触碰。

## 六 · 回退与队列

- 回退：刷 `d301566e` 默认档件 `crosspoint_eegoA4_41d-4-20261201-d301566e_factory.bin`。
- 队列：本件 → `f3b`（独立，见其回执）→ 阶段零已取证（Q1 余量 517.7 KiB < 2 MB，41d-6 主体待裁定方案 B）。`E-SD-font-perf` 暂缓、`41d-5` 降级可选，按整合令执行。
