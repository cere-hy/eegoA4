# E-SD-font-perf · 中文矢量光栅 I/O 定性打点（纯只读诊断件）

- 状态：已关闭（2026-12-02，41d-6 内置 CJK 矢量兜底落地后，中文阅读默认不再走 24MB SD 字体；冷字形 2~3.5s 慢只在用户主动选 noto/LXGW 时触发，退为可选路径，不再诊断）
- 建立：2026-12-01
- 前置：建在 41d-4 摘桩后的干净树上；独立 tag、验完即弃，不并入正式件。
- 性质：只加打点，不改任何光栅 / 缓存 / I/O 逻辑。

## 背景
noto-serif-sc（24 MB）/ LXGW（24.5 MB）下，中文书 prewarm 504~2519 ms、
turn total 1992~2426 ms；bw_render 与 gray_display 均不变，膨胀全在字形光栅化。
fontmap（FMAP hit, cps=43491）已缓存 cmap，慢的是字形轮廓数据在 1 MB 前缀缓存之外的
SD 读取。目标是把中文翻页压回 1 s 内、prewarm ≤100 ms；本件先定性再出修复令。

## 打点（三处，按页清零）
- P1 · prewarm 入/出口：
  [SDPF] page prewarm: glyphs=N unique=U raster_ms=T
  N = 本页光栅调用次数；U = 本页不同 glyph index 数（小块 hash 集合，页末清零）。
  N≫U → H1 重复光栅；N≈U → H2 真 I/O 下限。
- P2 · SD 字体轮廓读取封装入口（SDFS tag 附近，区分 cmap 命中与 glyf 读取）：
  [SDPF] glyph-read: calls=C bytes=B
  C≈N → 每字形一次读；C 小但 T 大 → H3 单次读慢。
- P3 · face 加载处（Reader TTF face loaded 旁）：
  [SDPF] face: path=<路径> size=<bytes> prefixCached=<KB>
  并在 P1 出口附加光栅中 PSRAM 水位（esp_psram_get_free_size()），
  现有日志只在 activity 进出时打，看不到光栅峰值；此值决定修复方案能否整表入 PSRAM。

## 判读
- H1 重复光栅 → 轮廓数据缓存（工作量小）
- H2 真下限（一页数百不同汉字，每个必须读一次）→ 按字形 ID 排序批量连续读，
  或按书预建紧凑字形表进 PSRAM（PSRAM 余量 5~6 MB，够）
- H3 单次读慢 → 治读取方式：扩前缀缓存覆盖 loca+glyf 常用区

## 验收
打点日志来自中文书（十日终焉 / 中国哲学简史）连续翻 20 页，含全局字体为 noto-serif-sc
与 LXGW 各一段。每一段给出 N/U/C/T 四值与 PSRAM 水位，据表当场定性。
本件不做 host 画质测试，不改 host 套件。
