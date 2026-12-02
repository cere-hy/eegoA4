# 41d-4 候选件刷机说明（R2 阈值 96/128/160，A/B 用）

**件**：`crosspoint_eegoA4_41d-4-candidate-20261202-a404be46_factory.bin`
**基线**：`41d-4` 默认档（tag `41d-4`，commit `d301566e`）
**宏**：`-DCROSSPOINT_41D4_COV_CANDIDATE=1`（编译期注入，编译后 `platformio.ini` 已逐字节恢复）
**用途**：仅真机 A/B 对照；**不出 tag、不改默认交付件**

```
factory.bin  sha256 = a404be46f5252339abaf2f894b574ffc510d837be027ba7686297d55d4dc8499
factory.bin  size   = 6,089,056 B
app.bin      sha256 = 9b9dbccc5dcdf1f22159c0a7b6319e3df381832f144d40c1a7beeb4518d27e30
app.bin      size   = 6,023,520 B   （factory − app = 65,536 B）
firmware.elf sha256 = 9d001eebc435fb10b0c230e4573ebdd9d4a1417080a8e608f4d902e902891233
```

双删冷编，`SOURCE_DATE_EPOCH=1794813449`，MANIFEST selfcheck PASS（4 segments byte-cmp + sha256）。

---

## 一 · 烧录

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash 0x0 \
  crosspoint_eegoA4_41d-4-candidate-20261202-a404be46_factory.bin
```

烧完拔电重插。建议同一台设备先刷默认档拍一组，再刷候选档拍一组。

---

## 二 · 与默认档的差异（仅阈值）

| 档 | kCovTh0 | kCovTh1 | kCovTh2 |
|---|---|---|---|
| 默认（64/128/192） | 64 | 128 | 192 |
| **候选（96/128/160）** | **96** | **128** | **160** |

候选档压窄中间灰带、加深笔画、减轻灰晕；`kCovTh1=128` 不动，BW 50% 阈值不变。除这两个阈值外，app.bin 与默认档逐字节一致（仅两处 32B build SHA 元数据不同），没有碰 LUT/波形/时序/字号/hinting/点阵字库。

---

## 三 · A/B 判据

**同一页、同字号、同角度同光线**各拍一张，看灰晕是否变浅、斜线是否更顺、竖笔是否更匀；三选一或保持默认。

| 指标 | 期望 | 状态 |
|---|---|---|
| `turn total` | ≤ 900 ms | 待真机 |
| `gray_display` | 对齐 615~622 ms 基线 | 待真机 |
| `bw_render` / `prewarm` | 与默认档完全一致；若变了＝误改管线，立即回滚 | 待真机 |

**本说明不含任何实测画质/时间数字，全部待真机回填。**

---

## 四 · 回退

- 刷回默认档：`crosspoint_eegoA4_41d-4-20261201-d301566e_factory.bin`。
- 更早基线：F3 件 `crosspoint_eegoA4_E-41e-2-f3-20261201-66f6b747_factory.bin`，或 51x 正式件 `crosspoint_eegoA4_000-51x-20261201-e2842c7a_factory.bin`。
- 源码树未留任何候选改动；不用恢复 `platformio.ini`。
