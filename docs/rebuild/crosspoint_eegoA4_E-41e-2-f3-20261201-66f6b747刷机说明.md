# E-41e-2 F3 刷机说明（fontId 掺 builtin.ttf 内容 + 宿主测试修复）

**件**：`crosspoint_eegoA4_E-41e-2-f3-20261201-66f6b747_factory.bin`
**基线**：`41a27bda`（= F1 日志件 + docs）｜**提交**：`66f6b747`（tag `E-41e-2-f3`）

```
factory.bin  sha256 = bf386087e38acd44d5036d1bf11c5f8c8fead892fd8405f234527356d2b50469
factory.bin  size   = 6,090,384 B
app.bin      size   = 6,024,848 B      （factory − app = 65,536 B）
对照 F1 件            6,090,384 B      （字节数相同，内容不同；冷编体积 +12 B）
```

两轮独立双删冷编（`SOURCE_DATE_EPOCH=1794813449`）：app / factory / elf / MANIFEST 逐字节 MATCH。

> 件内仍是 F1 的 `[BMC]` 日志与 probe 的 `[PROBE]` 打点（线性继承，未回退）。不影响本批判据。

---

## 一 · 烧录

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash 0x0 \
  crosspoint_eegoA4_E-41e-2-f3-20261201-66f6b747_factory.bin
```

烧完拔电重插。

---

## 二 · 这一版干了两件事

| 编号 | 改动 | 你能看到什么 |
|---|---|---|
| **F3** | `computeTtfFontId()` 掺入 `builtin.ttf` 的内容 tag（`0xD0122636`，构建期常量，无运行时 IO） | 首次进书该章重建一次，`Parameters do not match` 出现；再进不再出现 |
| **宿主测试** | 删掉 `test/CMakeLists.txt` 里 4 处指向 B2 已删物的引用 | `cmake -S test -B build && ctest` 能跑起来（918 项，916 过） |

`Parameters do not match` 这一行**没有改级别**：它本来就是 `LOG_ERR`，比令文要求的 `INF` 更可见。

---

## 三 · 上机验收（三条）

| # | 怎么做 | 期望 | 状态 |
|---|---|---|---|
| 1 | 刷上后**首次**进一本内置字体的书，翻一章 | 串口出现 `[ERR] [SCT] Deserialization failed: Parameters do not match`，该章 3 秒级重建；**退出再进同一章** → 不再出现 | 待真机 |
| 2 | 同一次进书 | `reader font: ... fontId=` 的值与 `736165987`、`-292555953` 都不同 | 待真机 |
| 3 | 若有 SD 矢量字体的书，同样进一次 | 也一次性重建——tag 在函数体内，SD 矢量族 id 同样变（见回执 2-4） | 待真机 |

### 预期后果（不是回归）

**所有矢量字体的 section 缓存一次性全失效**。盘上这些 section 是按 51x 之前的 `●` 字形排的页，本来就该清。首次进书重建当前章，之后恢复正常；cpfont 位图字体的书不受影响。

### 回退

`#define BUILTIN_TTF_CONTENT_TAG 0u` → 公式退化回旧样，fontId 复原、缓存重新可复用。若只是不想用这版，刷回 51x 正式件 `crosspoint_eegoA4_000-51x-20261201-e2842c7a_factory.bin` 即可。
