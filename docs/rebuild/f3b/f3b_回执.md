# f3b 回执 · build-font-ids.sh 全量去 ruby 化 + font id 追认漂移

- 前置：F3（`E-41e-2-f3`，commit `66f6b747`）引入 builtin.ttf content tag；本机无 ruby，生成器无法安全重跑
- 改动：`lib/EpdFont/scripts/build-font-ids.sh` 前 7 个 id 的 ruby 全量换 python3；`src/fontIds.h` 6 个 id 更新
- 出件：`crosspoint_eegoA4_f3b-20261202-81daf8c0_factory.bin`

## 一 · 完整 64 位 sha256

| 产物 | 完整 SHA-256 | 大小 |
|---|---|---|
| factory.bin | `81daf8c05649d3d37a0495160af70a38118465621979ad6c734b3b65cff4be0e` | 6,089,056 B |
| app.bin | `883d23b71fb206adf847cf9a0f9c0017be29ffe8a82560ca1cc9a43fd56cbeb4` | 6,023,520 B |
| firmware.elf | `9d0e21f212f9638786578858adffa4ba9efa405f224e1d263bc48030c71d9c46` | — |

双删冷编两轮，四产物逐字节 MATCH：`883d23b7…`/`81daf8c0…`/`9d0e21f2…`/`548da1b2…`。selfcheck PASS。

## 二 · 脚本改造

原脚本 7 处 `ruby -rdigest -e 'Digest::SHA256.hexdigest(File.read(f)).to_i(16)…sum % 2**32 - 2**31'`
换成一个 python3 `font_id()` helper，公式逐字节等价：`sum(int(sha256(file_bytes).hexdigest(),16)) % 2**32 - 2**31`。
`grep ruby` 仅剩 2 行**注释**（说明为何替换），无可执行 ruby 调用。builtin.ttf content tag 段原本就是 python3，未动。

脚本幂等：重跑 `build-font-ids.sh` 输出与已覆盖的 `fontIds.h` 逐字节 MATCH。

## 三 · 交叉验证（覆盖 fontIds.h 的硬门槛）

按令三已知值交叉验证**全部通过**后才覆盖：

| 验证点 | 取值来源 | 结果 |
|---|---|---|
| `NOTOSANS_12=1597191560` | `40b313a3^` 版字体头，python3 复刻算法 | ✓ 精确命中 |
| `UI_12=1831230762` | `40b313a3^` 版字体头，python3 复刻算法 | ✓ 精确命中 |
| `SMALL_FONT_ID` = 现值 `-1769521860` | 当前 `ubuntu_8_regular.h` | ✓ 相等 |

**为何当前头算出 6 个新 id**：commit `40b313a3`（2026-10-09 加 Ə/ə 字形）改了 Noto/UI 字体头，
但 `fontIds.h` 一直停在旧值，F3 阶段已发现 6 个 id 漂移。本件用正确算法重算，追认 10-09 就该发生的失效。

## 四 · font id 变更表

| 宏 | 旧值 | 新值 |
|---|---|---|
| NOTOSANS_12 | 1597191560 | 1025676456 |
| NOTOSANS_14 | -1413326613 | 426758334 |
| NOTOSANS_16 | 116566294 | -990248785 |
| NOTOSANS_18 | -348426591 | -1956015870 |
| UI_10 | 1322569422 | 1891812278 |
| UI_12 | 1831230762 | 2082104125 |
| SMALL | -1769521860 | -1769521860（不变） |

`BUILTIN_TTF_CONTENT_TAG 0xD0122636u` 不变。

## 五 · 行为证据

f3b app.bin vs 41d-4 固化件 app.bin：173 字节差异 = 65 元数据 + 108 代码字节；
6 个新 id 的 little-endian 4 字节模式**全部出现在 f3b app、全部不在固化件 app**，
确认差异纯来自 font id 常量替换，无其他逻辑改动。

后果：六个内置 Noto/UI id 变化 → section spec 中的 fontId 失配 → 内置 Noto 字体书一次性重建（首进 mismatch、复进命中），
即 F3 验收口径，追认 10-09 失效，正当。

## 六 · 回退与队列

- 回退：脚本取 `/root/.codebuddy/artifact/.../build-font-ids.sh.f3b.bak`（原 ruby 版）；fontIds.h 取上一版 6 个旧值；或刷回固化件 `f22b70ef…`。
- 队列：41d-4-final（已出）→ f3b（本件）→ 41d-6（阶段零 Q1 余量 517.7 KiB < 2 MB，待裁定方案 B）。
