# 41d-4 候选件回执 · R2 候选阈值档（96/128/160）

- 卡号：`docs/tasks/41d-4.md`
- 基线：`41d-4` 默认档（commit `d301566e`，factory `a3cb6f5c…4b643f`）
- 候选宏：`-DCROSSPOINT_41D4_COV_CANDIDATE=1`
- 编译环境：`eego_a4`，`SOURCE_DATE_EPOCH=1794813449`，双删冷编
- 出件：`crosspoint_eegoA4_41d-4-candidate-20261202-a404be46_factory.bin`
- 性质：**A/B 对照候选件，不出 tag，不改默认交付件**

## 一 · 完整 64 位 sha256

| 产物 | 完整 SHA-256 | 大小 |
|---|---|---|
| factory.bin | `a404be46f5252339abaf2f894b574ffc510d837be027ba7686297d55d4dc8499` | 6,089,056 B |
| app.bin | `9b9dbccc5dcdf1f22159c0a7b6319e3df381832f144d40c1a7beeb4518d27e30` | 6,023,520 B |
| firmware.elf | `9d001eebc435fb10b0c230e4573ebdd9d4a1417080a8e608f4d902e902891233` | — |

factory − app = 65,536 B。MANIFEST selfcheck PASS（byte-cmp + sha256，4 segments）。

## 二 · 这一件的唯一变化

`lib/EpdFont/TtfEpdFont.cpp` 的 4 灰阶量化三阈值：

| 档 | kCovTh0 | kCovTh1 | kCovTh2 |
|---|---|---|---|
| 默认 | 64 | 128 | 192 |
| **候选** | **96** | **128** | **160** |

`kCovTh1` 两档同为 128，BW 1-bit 路径的 50% 阈值不动；候选档压窄中间灰带、加深笔画。其余一律不动：ui-hanzi.bin 点阵、advance/断行、LUT/波形/时序、hinting、字号、getTextWidth 均未改。

## 三 · 候选宏确实生效的硬证据

**1. 临时注入、编译后零残留**：`platformio.ini` 的 `[env:eego_a4]` 临时加 `-DCROSSPOINT_41D4_COV_CANDIDATE=1`，编译完成后已删除。恢复前后 sha256 均为 `7cf40b3acc862686c5066e5808d8be50da9b59d2309e53f8378f2b26c478b690`，`git diff -- platformio.ini` 为空，宏残留计数 0。

**2. ELF 代码节变化、数据节不变**：

| 节 | 默认档 | 候选档 | 结论 |
|---|---|---|---|
| `.flash.text` | `f541739649765fea…` | `06a646777eeebd97…` | 代码变了 |
| `.flash.rodata` | `3a17e483b7bf0218…` | `3a17e483b7bf0218…` | 数据未变（阈值是 constexpr 立即数，符合预期） |

**3. 与默认档 app.bin 逐字节比对：共 66 字节不同**

- 64 字节集中在两处 build 元数据：`0xb0–0xcf`（app header 32B SHA）和 `0x5be93f–0x5be95f`（镜像尾部 32B SHA）。
- **真正代码差异只有 2 字节**：`0x3a5e2e` `0x3c → 0x5c`（+32）和 `0x3a5e52` `0xbf → 0x9f`（−32），正好对应 `kCovTh0 64→96`、`kCovTh2 192→160`；`kCovTh1=128` 无差异。
- 两字节之外的所有代码与默认档逐字节一致 ⇒ **没有误改管线**，分页/缓存/时序结果必然与默认档相同。

## 四 · 真机 A/B 判据（照片已收，读数待回填）

用户已上传三张照片：中文页、英文放大、整机。请按同一页/同字号/同角度同光线对照默认档与候选档：

- 灰晕是否变浅、斜线是否更顺、竖笔是否更匀。
- `turn total` ≤ 900 ms；`gray_display` 对齐 615~622 ms 基线。
- `bw_render` / `prewarm` 应与默认档完全一致；若变了即误改管线，立即回滚。

三选一（默认 / 候选 / 中性对照）或保持默认。本回执不含任何实测画质或时间数字。

## 五 · 回退与后续

- 回退默认档：刷 `crosspoint_eegoA4_41d-4-20261201-d301566e_factory.bin`（完整 sha 见其刷机说明）。
- 候选件不进 tag、不改默认交付；真机裁定后如需固化，再决定是把 96/128/160 提为默认还是维持 64/128/192。
- 队列不变：`f3b` → `E-SD-font-perf` → `41d-5`。R1 超采样仍缓做。
