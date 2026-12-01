# 000-50x 刷机说明（图片页走灰阶 + ● 补字）

**件**：`crosspoint_eegoA4_000-50x-20261201-1fbb3ec2_factory.bin`
**基线**：`4c18f195`（49x）｜**提交**：`1fbb3ec2`（tag `000-50x`）

```
factory.bin  sha256 = 98d76f611f89ed38d4dadc4474d0e5df8c2bf9eafb03b3bbf04566f8f3dbc795
factory.bin  size   = 6,087,392 B
app.bin      size   = 6,021,856 B      （factory − app = 65,536 B）
对照 49x 基线         6,087,328 B      （本件 +64 B）
```

三轮冷编（两轮独立删 `.pio/build` + `.cache`，固定 `SOURCE_DATE_EPOCH=1794813449`，第三轮在提交树重编）：
**app / factory / elf / MANIFEST 四产物逐字节 MATCH**，三轮 `pio run real exit code = 0`。

---

## 一 · 烧录

```bash
esptool.py --chip esp32s3 -p /dev/ttyACM0 -b 921600 write_flash 0x0 \
  crosspoint_eegoA4_000-50x-20261201-1fbb3ec2_factory.bin
```

烧完拔电重插。

---

## 二 · 本件改了什么（三项，第四项只答没改）

| 编号 | 改动 | 期望 | 状态 |
|---|---|---|---|
| **41d-3** | A4 图片页从 BW 渲染改为 Gray3 灰阶提交；跳过图片占位刷屏；不再给下一页留 `=1` | 图页 `total` 降、下一页 `gray_display` 回到 617 级 | 待真机 |
| **41d-2** | `builtin.ttf` 补 `U+25CF`（●），`ui-hanzi.bin` 零改动 | `● Risk:` 不再出 ▯，日志不再出现 `glyph miss U+25CF` | 已静态验证 |
| **41b-8** | 15 页周期不再做 BW `HALF` 往返，改由 Gray3 清理对完成（基帧延后） | 边界页不再整屏黑白翻转；灰阶历史保持，下一页不重铺基帧 | 待真机 |
| 41g-3 | **没有代码可改**——`loadBook` / `Partial cache found` 入口从未抬 `pagesUntilFullRefresh = 1` | 见回执第一节 | 只答 |

---

## 三 · 上机验收

**必采四组，缺一组视为未验收。**

| 项 | 怎么取 | 期望 |
|---|---|---|
| 15 页周期 | 连翻 45 页，看第 15/30/45 页 | 该页无整屏黑白翻转；**下一页** `gray_display` 610~625 |
| 图片页 | 翻到含图页，再翻下一页 | 图页 `turn total` ≤2600；下页 `gray_display` ≤700；图不变形、不发糊 |
| 开书 | **退到书架再进**（不要重启） | 无 `power-off` 三连；`total` ≤1300 |
| 跨界预建 | Battlefield Earth，停到 spine 20 **末页**，再翻一页 | `seg=build` ≤20ms（`[PREBUILD]` 命中） |

**两条口径提醒（这次会直接影响判定）**：

1. **开书那组必须"退到书架再进"，不能重启后再进。** 重启后第一次刷新必然有
   `refresh 827 → power-off 50 → power-on 40 → refresh 514`，那是 A4 驱动 `_firstRefreshPending` 的上电首帧双驱
   （`Uc8279cA4Driver.cpp:197/234-254`），与开书路径无关，删不得。
2. **15 页那组请报两页**：边界页本身 + 它后面那一页。边界页是"两次 Gray3 清理"，不是 617ms；
   真正的收益落在下一页（不再重铺基帧）。

`●` 补字验证：找一本有项目符号的转换书（`● Risk:` / `● Reward:` 那种），目视无 ▯；
串口里**不应**再出现 `[PFNT] glyph miss U+25CF`。

---

## 四 · 出问题怎么退

三项互不调用，可单独回退：

| 现象 | 回退项 | 回退方式 |
|---|---|---|
| 图片发灰、发平、对比度下降 | 41d-3 | 恢复三处 `!BoardConfig::isEegoA4()` 守卫：`needsAnyGrayscale`、`pageHasImagesNeedingDecode`、`else if (pageHasImages)` |
| 图片页变慢（`total` 反增） | 41d-3 | 同上（令文风险隔离，只退这一项） |
| 周期页残影加重 | 41b-8 | 恢复 `displayBuffer(HALF); preconditionGrayscale();` 两行 |
| `●` 显示成方框或宽度异常 | 41d-2 | `git checkout 4c18f195 -- assets/fonts/builtin.ttf` 重编 |

---

## 五 · 本件明确不碰

- `ui-hanzi.bin`（5650 字，一字未动）、`1.448`、`24/30/36/48`
- LUT 波形表、`displayWithRefreshCycle` 本体、`preconditionGrayscale` 的 X3 分支
- `:519` 建版 >1s 的残影兜底、`:2968` 菜单返回的 A4 `=1`（41g-2，另立）
- 41e-1 预建代码（本批只验收，不改）
- 41f-1 章内补排异步化、41e-2 缓存失效粒度（另立）
