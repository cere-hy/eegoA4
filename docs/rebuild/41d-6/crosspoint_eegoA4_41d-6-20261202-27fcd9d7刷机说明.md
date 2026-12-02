# crosspoint_eegoA4_41d-6-20261202-27fcd9d7 刷机说明

> **破坏性操作**：本件改写了分区表（首次），废除 OTA 双槽。请先读完「刷前须知」。

## 文件清单

| 文件 | 用途 |
|---|---|
| `crosspoint_eegoA4_41d-6-20261202-27fcd9d7_factory.bin` | 整片刷（含 bootloader+分区表+app），最简单 |
| `crosspoint_eegoA4_41d-6-20261202-27fcd9d7_bootloader.bin` | 分段刷用（写 0x0） |
| `crosspoint_eegoA4_41d-6-20261202-27fcd9d7_partitions.bin` | 分段刷用（写 0x8000，新分区表） |
| `crosspoint_eegoA4_41d-6-20261202-27fcd9d7_app.bin` | 分段刷用（写 0x10000） |

SHA-256：
- factory `27fcd9d7a24417b6e2cad84c300c4f1905d2d93e81b87619f5ed89a58567c67a`
- app `1c263e29d680f0931f46ec26a85e930000a17f953210000ca03bd41eed7b7b83`

## 刷前须知（必读）

这是本工程**首次改分区表**：app 主槽从 6.25 MiB 扩到 **12.5 MiB**，删除了 `otadata` 和 OTA 副槽 `app1`。bootloader 改为直接从 **factory** 槽启动。

**数据保留 / 丢失：**

| 数据 | 位置 | 整片刷 | 分段刷 |
|---|---|---|---|
| 书籍、字体、阅读进度 | SD 卡 | **全部保留** | **全部保留** |
| 用户设置 `settings.json` 等 | SD 卡 `/.crosspoint/` | **全部保留** | **全部保留** |
| `boot_mode`（启动模式） | nvs | 重置为 NORMAL（无害） | **保留** |
| BLE 翻转器配对密钥 | nvs | **丢失，需重新配对** | **保留** |

> 说明：整片 `write_flash 0x0 factory.bin` 会把 0x9000 的 nvs 区写成 0xFF（擦空）。SD 卡不受任何影响。想保住 nvs（含 BLE 配对）请用**分段刷**。

## 刷机方法 A · 分段刷（推荐，保 nvs）

跳过 0x9000 的 nvs 区，nvs + SD 设置全部保留：

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash \
  0x0     crosspoint_eegoA4_41d-6-20261202-27fcd9d7_bootloader.bin \
  0x8000  crosspoint_eegoA4_41d-6-20261202-27fcd9d7_partitions.bin \
  0x10000 crosspoint_eegoA4_41d-6-20261202-27fcd9d7_app.bin
```

## 刷机方法 B · 整片刷（简单，重置 nvs）

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash 0x0 \
  crosspoint_eegoA4_41d-6-20261202-27fcd9d7_factory.bin
```

## 首次启动行为

1. 新分区表无 otadata，bootloader 直接从 factory 槽启动。
2. CJK 内容标签掺入字体 id → **首次进书会做一次全量缓存重建**（正常，与内核字体更新同款）；之后复进命中，不再重建。
3. 中文正文优先走内置矢量 CJK（平滑灰阶），生僻字再回落 `ui-hanzi.bin` 点阵。
4. SD 卡中原有书籍、字体、设置不受影响。

## 回退到双 OTA 布局

用旧 `partitions.csv` + `f3b` 件 `crosspoint_eegoA4_f3b-20261202-81daf8c0_factory.bin` **整片重刷**即可恢复（注意：回退是旧分区表，同样整片写，nvs 会被重置；SD 设置仍保留）。
