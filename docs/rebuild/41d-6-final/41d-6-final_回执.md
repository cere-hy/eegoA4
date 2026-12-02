# 41d-6-final · 收尾回执

- 日期：2026-12-02
- 基线：`b2b-work` `65371419`（41d-6-d3），本轮提交 `9c7e4ce8`，tag `41d-6-final`
- 目标：只删脚手架日志，零功能改动，保留 `page tiers` 常驻直方图，出正式件关闭 41d 系列
- 结论：**达成**。双冷编四产物 MATCH，app 净减 672 B，脚手架日志二进制零命中，红线全保。

---

## 一 · 摘除清单执行

| 目标 | 原位置 | 结果 |
|---|---|---|
| `cjk init begin src=…` | `CjkFacePool::build()` | 已删 |
| `cjk init done src=… ret/num_glyphs/num_charmaps/fmt/load`（含 alloc-fail 变体） | `CjkFacePool::build()` | 已删（原始 `LOG_ERR cjk face alloc failed` 保留，属既有错误日志） |
| `cjk init reuse=1 src=pool …` | `CjkFacePool::faceFor()` | 已删，配套一次性标志 `reuseLoggedPt_` 一并移除 |
| `miss U+XXXX: t1=… t2=… t3=… cjkLoaded=…` | `PushEmbeddedFont::secondary()` tier④ | 已删，配套 `dbgT1/dbgT2/dbgT3` 三标志移除 |
| tier④ 占位符行为 | 同上 | **未动**（`markMissing` / 计数 / `return false` 全保留） |

> 说明：d3 把三处 begin/done 日志集中到 `CjkFacePool`，`PushEmbeddedFont::installInto()` 与 `SdCardFontSystem::ensurePushFont()` 只传 `src` 标签、自身不打印；本轮把这两处引用已删日志的注释改成中性描述，API 与调用不变。

## 二 · 保留清单核实（二进制 `strings` 取证）

| 日志 | 结果 |
|---|---|
| `[PFNT] cjk evict pt=<n> (faces capped at 2)` | 存在，2 槽 LRU 唯一运行时观测点，低频 |
| `[PFNT] page tiers: t1=… t2=… t3=… miss=… missU=…` | 存在，**正式件唯一新增常驻日志**，每页恰一行 |
| `[PFNT] glyph miss U+%04X (tiers 1-3 all failed; placeholder)` | 存在，F1 起既有 tier④ 兜底行，非脚手架 |
| `[BMC]` / `[ERS]` / `[SCT]` / `[MEM]` | 未动 |

脚手架零命中（`strings` 全片扫描）：`cjk init`、`reuse=1`、`t1=%u t2=%u t3=%u cjkLoaded` → **0 条**。

## 三 · 出件与判据

### 双冷编四产物

| 产物 | SHA-256 | 比对 |
|---|---|---|
| `firmware.app.bin` | `ed2095600f6dca221d0030156454ede890b73e6b3a95ea3d2e0fa1250398eac6` | MATCH |
| `firmware.factory.bin` | `d0ddb4063535ab2da6053771a93d3a02921c524893c581f093a6f1b71b6320a7` | MATCH |
| `firmware.elf` | `58bc8c3934f56340dd08b1f808e97f09c13442bae018eec77224d33dc100e0ab` | MATCH |
| `MANIFEST.json` | `e9a8059aebdd1bb24ca83259b6e28c73497d4bbeca695b0e697a55fef1dfae02` | MATCH |

`SOURCE_DATE_EPOCH=1794813449` 两次一致；`A_LEVEL_CLOSURE=PASS`。

### A/B 体积（净减）

| 件 | d3 | final | 差 |
|---|---|---|---|
| app | 7,139,360 B | **7,138,688 B** | **−672 B** |
| factory | 7,204,896 B | **7,204,224 B** | **−672 B** |

净减量即摘除日志字符串总长，落在 400–800 B 预期区间；无增项、无误加。

### 判据表

| 项 | 期望 | 本轮实测 |
|---|---|---|
| `page tiers` | 每页恰好一行 | 代码层四个 `Page render` 分支各一行；B/W 后快照避灰度双计 ✓（实际值待现场回传） |
| `cjk evict` | 存在但低频 | 二进制存在；池 2 槽，仅第三字号进入时触发 ✓ |
| `cjk init` | 零命中 | 二进制 `strings` 零命中 ✓ |
| `gray_display` | 615–622 | 未动刷新/LUT；现场回传确认 |
| 中文 `turn total` | ≤1200 ms | 未动字形/分页/advance；现场回传确认 |

### 红线

- 资源与 id 零改动：`builtin-cjk.ttf` 1,161,164 B / tag `0x8D24F059`，`builtin.ttf`、`ui-hanzi.bin` 与 HEAD 一致 → **无缓存失效，刷上即用**。
- 分区表与 bootloader：final factory 与 d3 factory 前 64 KiB 逐字节相同（SHA `81758c99…`）；主槽仍 `0xC80000`。
- git diff 仅 6 个文件：5 个日志/注释源码 + `docs/tasks/41d-6.md`；无资源、无分区、无 fontIds。

## 四 · 现场一步验收（真机）

开机读一页中文，日志应见（实际数值由现场回传）：

```
[....] [INF] [PFNT] page tiers: t1=<n1> t2=<n2> t3=<n3> miss=<n4> missU=<n5>
```

判读：**中文页 `t2 ≫ t3`、`miss=0`、`missU=0`**，且中文笔画平滑、无点阵台阶。本轮为纯删日志，视觉表现与 d3 一致；中文截图对照沿用前次验收图，本轮未产生新视觉变化，现场如回传新截图再并入。

## 五 · docs 结案

`docs/tasks/41d-6.md` 已改写为结案态：三阶段（重分区 → OTA 废除 → CJK 矢量兜底）全部完成；修正了早期 CFF/旧 tag 数据；写入字形回退链最终形态（主字体 → `builtin-cjk.ttf` 矢量 3800 汉字 + IPA → `ui-hanzi.bin` 点阵 → SD → tier④ 占位符）、`CjkFacePool` 2 槽 LRU 设计、`page tiers` 五字段判读方法，以及硬构建纪律：改 `builtin-cjk.ttf` 必须跑 `build-builtin-cjk.sh` 并重跑 `build-font-ids.sh`，否则 tag 不变、缓存不失效。

## 六 · 远端（如实）

- 带 token 推送 `b2b-work` 与 tag `41d-6-final`、`41d-4-final`、`f3b`、`41d-4`、`41d-6` → **HTTP 403**（`x-oauth-scopes` 为空，无写权限）。
- 离线 bundle：`/workspace/b2b-work_41d-6-final_20261202.bundle`（**1.6 MB，增量式**，prerequisite `8d632610…`）。
- **bundle 体积异常已查明并修正**：首版 109 MB。`git verify-pack -v` 对象级取证确认大对象均为仓库历史固有：`spiflash_backup.tar.xz` 7.45 MB、`stuck_on_biscuit.jpg` 5.43 MB、`cover.jpg` 2.30 MB、多张 wifi/对比 jpeg、`hyph-de.trie.h` 多版本、`builtin-cjk.ttf` 1.16 MB；引入 commit 是上游老提交（`f39d35d7`、`5ed2fe39`…），**非本轮误入**。f3b（753 KB）/ d3（1.59 MB）bundle 头部都带 `-8d632610…` prerequisite，是增量包；首版 final bundle 误用全量 `git bundle create … <refs>` 才把完整历史打包进去。已按 d3 方式用 `^8d632610` 重建，体积回到 1.6 MB，`git bundle verify` 通过，六个 ref 齐全。
- 恢复演练通过：以含 prerequisite 的仓库为基 fetch bundle，`b2b-work` HEAD=`0446c63d`，五个 tag 齐全（`41d-6-final`、`41d-4-final`、`f3b`、`41d-4`、`41d-6`）。
- 待有效写权限到位后：`git push origin b2b-work 41d-6-final 41d-4-final f3b 41d-4 41d-6` 一次推完；bundle 仅作离线备份，恢复前需目标仓库先有 prerequisite `8d632610`。

## 七 · 回退

只刷 `crosspoint_eegoA4_41d-6-d3-20261202-3017bc04_app.bin` 的 app 段即回 d3（带诊断物版本）；分区表与 bootloader 不需动。

---

**41d 系列整条线关闭。**
