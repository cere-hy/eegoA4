# E-41e-2 F1 刷机说明（只加日志，零行为改动）

**件**：`crosspoint_eegoA4_E-41e-2-f1-20261201-719d9e24_factory.bin`
**基线**：`40ae5dce`（= probe 件 `39215930` + docs）｜**提交**：`719d9e24`（tag `E-41e-2-f1`）

```
factory.bin  sha256 = 8e313e3094d8b0af81533fe7d173437898c7b11c43ac6e76fb91d15270e02e2a
factory.bin  size   = 6,090,384 B
app.bin      size   = 6,024,848 B      （factory − app = 65,536 B）
对照 probe 件        6,089,344 B      （本件 +1,040 B）
对照 51x 正式件      6,088,000 B      （本件 +2,384 B，其中 1,344 B 属 probe 插桩）
```

两轮独立双删冷编（固定 `SOURCE_DATE_EPOCH=1794813449`）：app / factory / elf / MANIFEST **逐字节 MATCH**。

> **这一版还能当日常固件用吗**：能。它没有改任何行为，只是多了几行日志；但件内含 probe 批次的 `[PROBE]` 打点（每次开书几条串口输出），介意噪声就刷回 51x 正式件。

---

## 一 · 烧录

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash 0x0 \
  crosspoint_eegoA4_E-41e-2-f1-20261201-719d9e24_factory.bin
```

烧完拔电重插。

---

## 二 · 这次只干一件事：把「整本静默清章」变成可数的日志

| 编号 | 改动 | 在哪看 |
|---|---|---|
| 1 | 两处 `removeDir(sections)` 加计数与原因 | `[BMC] wipe(sections) start/done … chapters=N` |
| 2 | `book.bin` 版本失配升级为可见并带书号 | `[BMC] Cache version mismatch: expected 10, got N book=…` |
| 3 | 两处 `Cache cleared` 加作用域 | `scope=section file=…` / `scope=book book=…` |

行为、缓存格式、fontId、版本判定、失效策略：**全未改**。

---

## 三 · 上机取数（这是本件唯一目的）

### 3-1 动作序列（顺序不能乱）

1. 进一本**此前翻过、页数稳定**的 EPUB，退到书架；
2. 设置里**改字体**（改字号或换族——按你最初复现「整本重排」的那一下）；
3. 退出设置，**先别进书**，记下该书 `sections/` 目录里 `.bin` 的个数（想更准可以拔卡在电脑上数）；
4. **首次进书**，串口抓全量日志；
5. 翻 3 页，退书架；
6. 日志里挑出所有 `[BMC]`、`[SCT]`、`[EPB]`、`[ERS] PUSH` 行发我。

### 3-2 关键行与判读

| 看到什么 | 说明 |
|---|---|
| `[BMC] wipe(sections) start reason=load:css-cache-changed book=… chapters=137` | **整本被清，137 章**（reason 另有 `index-build:css-reparsed`） |
| `[BMC] wipe(sections) done … ok=1` | 清成功；`ok=0` 说明没删掉，缓存还在 |
| `[ERR] [SCT] Deserialization failed: Parameters do not match` | 单章参数失配（换字体最可能走这条），**每章一条，数条数=重建章数** |
| `[ERR] [SCT] Deserialization failed: Unknown version 77` | 单章格式版本失效（旧的，与字体无关） |
| `[DBG] [SCT] Cache cleared successfully: scope=section file=…/sections/12.bin` | 上面两种失配的结果：这一章被删了 |
| `[DBG] [EPB] Cache cleared successfully: scope=book book=…` | 整本被主动清（菜单「删除缓存」/ WebDAV 覆盖） |
| `[INF] [ERS] PUSH dirty marker found; invalidating cache (keeping cover)` | 这本是 PUSH.txt，清缓存不算索引层的账 |

### 3-3 三种结果的含义

- **有 `wipe` 且 `chapters` ≈ 书的总章数** → 整本作废就是那个静默 `removeDir`，F2 打在正确位置；
- **没有 `wipe`，但 `Parameters do not match` 一串** → 逐章重建，`removeDir` 无罪，F2 要换方向；
- **两者都没有、页数却变了** → 还有第三种机制，把日志发我。

> 提醒：这两处清章只在 **CSS 缓存状态变化** 时触发。换字体不改 CSS，所以「一条 `[BMC]` 都没有」是**完全可能且有意义**的结果，不是日志没生效。

---

## 四 · 回滚

刷回 `crosspoint_eegoA4_000-51x-20261201-e2842c7a_factory.bin`（51x 正式件）即可，缓存兼容、不需要清缓存。
