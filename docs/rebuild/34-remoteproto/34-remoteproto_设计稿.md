# 34 批 · EEGO 遥控器模式 · 设计稿（本阶段零代码）

**文档号**：`34-remoteproto-design` ｜ **签发**：2026-12-07 ｜ **基线**：`crosspoint-reader.pf9c-standalone` / `b2b-work`（HEAD `a159dc4e`）
**上游契约**：`eego-handoff-01`（R1 定稿，2026-12-06）；本稿只落规格，不含任何代码改动、不出件、不 push。

---

## 0 · 设计第一原则与面板事实（取证原文）

**第一原则**：设备端只发帧，全部处理在 APK。这与 handoff「EEGO = 发送端」逐字一致。设备侧做任何事只有两个目的：把键面操作编码成 24 B 帧发出、把链路状态显示在屏幕上。**不做动作判断、不做游标计算、不维护对端状态。**

面板事实（源码实测）：

| 项 | 值 | 出处 |
|---|---|---|
| 面板分辨率 | **480 × 800**（竖屏，`DISPLAY_WIDTH_BYTES=60`） | `lib/Xtc/Xtc/XtcTypes.h:31-32` |
| 显示缓冲 | `BUFFER_SIZE = 60 × 800 = 48000 B` | `lib/hal/HalDisplay.h:58-61` |
| 选中态设施 | 固件已有 `nav.selected` + 选中行反色绘制 | `src/activities/settings/SettingsActivity.cpp:288,311` |
| 九宫格参考 | 触控热区四边外扩 4 px，间距 22 > 8 | handoff §2.5（`app_remote.c:274-300`） |

> 注：手绘稿 30643 的「斜线框标当前态」是 PicoPlus 画法。EEGO 用固件现有反色/粗框设施表达选中态（见 §2.4），不新画斜线——这是用户明确要求的「用固件现有图标和框架」。

---

## 1 · 页面流图（含 boot_mode 置位/清除时点）

```mermaid
flowchart TD
    A["连接目录<br/>SettingsSection::Network<br/>WiFi 传书 / USB 驱动器 / 遥控器模式"] -->|点遥控器模式| B["过渡帧<br/>正在进入遥控器模式…"]
    B --> C["SETTINGS.saveToFile()<br/>APP_STATE.saveToFile()<br/>bootmode::set(REMOTE)"]
    C --> D["esp_restart()<br/>软件复位 → ESP_RST_SW"]
    D --> E["setup(): bootmode::consume()<br/>读到 REMOTE，立即写回 NORMAL<br/>（破坏性读，清除时点在此）"]
    E --> F[" remoteboot::activate()<br/>仅 BLE 通道 + 遥控页存活<br/>阅读/WiFi/USB/字典全不加载"]
    F --> G["遥控页 480x800<br/>九宫格 + 双 pill + 状态区"]
    G -->|点返回箭头| H["退出确认"]
    H --> I["APP_STATE.saveToFile()<br/>BLE 保活由系统收尾<br/>esp_restart()"]
    I --> J["setup(): consume() 读到 NORMAL<br/>进入常态 Home"]
```

**boot_mode 时序（这是全架构最大的翻车点，按源码定死）**：

- **置位**：进遥控模式时 `bootmode::set(REMOTE)` + `esp_restart()`。现状基线见 `SettingsActivity.cpp:436-445`（WIFI 模式的同款四行：save→save→set→restart）。
- **清除**：由 `bootmode::consume()` 的**破坏性读**完成——`BootMode.cpp:40-53` 读到请求值后立即 `nvs_set_u8(NORMAL)` + `nvs_commit`。**遥控模式沿用这套**：`consume()` 读到 REMOTE 时写回 NORMAL，`boot_mode` 在**进入时即已清除**，不存在"退出时忘了清"的窗口。
- **退出**：返回箭头 = 再次 `esp_restart()` 回常态。因为进入时 NVS 已是 NORMAL，退出路径**无需再碰 boot_mode**，天然不会重启死循环回遥控态。
- **防串扰**：`consume()` 还有 reset_reason 判定（WIFI 分支要求 `ESP_RST_SW`，`main.cpp:688-701`），REMOTE 分支照抄——非软件重启（如断电）时 flag 已陈旧的，按 NORMAL 走，不误入遥控态。

---

## 2 · 遥控页版面（480 × 800 像素重算）

按 30643 手绘比例映射到 480×800，不照抄 Pico 实拍的 184/22/190。全部用固件现有 GUI 绘制原语 + 内嵌字体。

### 2.1 纵向分区

| 区 | y 范围 | 高度 | 内容 |
|---|---|---|---|
| 状态栏 | 0–44 | 44 | 时间 / 电量（固件现有 status bar 设施） |
| 页头 | 44–92 | 48 | 返回箭头 + 「遥控器 Remote」标题 |
| 九宫格 | 92–560 | 468 | 3×3 按钮，每键约 148×140，间隙 12 |
| 双 pill 模式区 | 574–626 | 52 | 「模式：视频」「模式：鼠标」两个 pill 并列 |
| 信息行 | 630–690 | 60 | 链路态 / 「当前步长：中」/ 退出提示 |
| 底部留白 | 690–800 | 110 | — |

### 2.2 九宫格坐标（每格热区四边外扩 4 px）

| 列 \ 行 | 第 1 行 (y≈100) | 第 2 行 (y≈252) | 第 3 行 (y≈404) |
|---|---|---|---|
| 左 (x≈16) | 键 1 | 键 4 | 键 7 |
| 中 (x≈166) | 键 2 | 键 5 | 键 8 |
| 右 (x≈316) | 键 3 | 键 6 | 键 9 |

视觉框 148×140，热区 156×148（外扩 4 px）；横向间隙 166−(16+148)=2… 实际布局按 `pageWidth=480` 三等分细化：键宽 148、左右边距 16、列间距 12（16×3 + 148×3 + 12×2 = 480）。

### 2.3 键面文案（两态逐格，事件号不变）

| 格 | 视频态 | 鼠标态 | event |
|---|---|---|---|
| 1 | 上一 PREV | 上移 UP | 3 |
| 2 | 播放 PLAY | 播放暂停 PLAY/PAUSE | 1 |
| 3 | 下一 NEXT | 下移 DOWN | 4 |
| 4 | 音量+ VOL+ | 左移 LEFT | 5 |
| 5 | 主页 HOME | 主页 HOME | 9 |
| 6 | 音量− VOL− | 右移 RIGHT | 6 |
| 7 | 翻页 PAGE | 轻点 TAP | 7 |
| 8 | 返回 BACK | 返回 BACK | 8 |
| 9 | 暂停 PAUSE | 翻页 PAGE | 2 |

### 2.4 选中态 / 当前态表达（斜线框 → 固件设施）

- **九宫格键**：常态细框，按压瞬间用固件现有反色/粗框（等同 `nav.selected` 选中行反色）表达，抬起即恢复——**不画 Pico 的斜线框**。
- **双 pill 当前态**：当前态 pill 用反色填充 + 粗框（固件已有绘制原语），另一 pill 细框。文档与 Pico 稿统一提示行：「长按模式钮=调步长」。
- **刷新纪律**（照 handoff §2.5 全收）：状态区先 fill 再画；单行文案测量先行（按字模量宽、超长截断补省略号）；键面只走单一重画路径；热区外扩 4 px。

---

## 3 · 键 → 事件 → param 全表（与 handoff §1.2/§1.4 逐字节一致）

步长：大=1、中=5、小=9（`param = 1 | (step << 2)`，判定一律 `& 0x3 == 1`，全树禁 `==1` 全值比对）。

| 键（视频 / 鼠标） | event | 视频态 param | 鼠标态 param |
|---|---|---|---|
| 上一 / 上移 | 3 | 0 | 1（大）/ 5（中）/ 9（小） |
| 播放 / 播放暂停 | 1 | 0 | 1 |
| 下一 / 下移 | 4 | 0 | 1 / 5 / 9 |
| 音量+ / 左移 | 5 | 0 | 1 / 5 / 9 |
| 主页 / 主页 | 9 | 0 | 0 |
| 音量− / 右移 | 6 | 0 | 1 / 5 / 9 |
| 翻页 / 轻点 | 7 | 0 | 1 / 5 / 9 |
| 返回 / 返回 | 8 | 0 | 0 |
| 暂停 / 翻页 | 2 | 0 | 1 |

- `ev1/2`（播放、暂停）鼠标态带 1、不带步长；其余 `ev3..7` 带「模式 1 + 步长」。
- `10/11`（体感）本代**不发**；对端按「已定义但未触发」处理，不断链。
- 逐字节样例（中档 param=5，event=3）：
  `50 52 1F 01 03 00 64 00 00 00 00 00 00 00 05 00 00 00 00 00 00 00 00 00`（24 B，offset 14 = 05）

---

## 4 · 状态机图

```mermaid
stateDiagram-v2
    [*] --> 未连接: 进入遥控模式/重启完成
    未连接 --> 已连接: STATUS CCCD sub=1 / APK 重连
    已连接 --> 已连接: 九宫格按键 → 发 24B 帧
    已连接 --> 切态: 轻点另一 pill（纯本地换字，不发帧）
    切态 --> 已连接: 换字完成
    已连接 --> 调步长: 长按当前 pill（纯本地，不发帧）
    调步长 --> 已连接: 步长更新（大/中/小）
    已连接 --> 断链: CCCD sub=0 / 链路断开
    断链 --> 未连接: 重连中（显示「未连接」）
    未连接 --> 退出确认: 点返回箭头
    已连接 --> 退出确认: 点返回箭头
    退出确认 --> [*]: boot_mode 已是 NORMAL → esp_restart 回常态
```

各态屏上表现 / 是否发帧：

| 态 | 屏上表现 | 发帧 |
|---|---|---|
| 未连接 | 信息行「未连接 · 等待 APK」 | 按键落 `not_ready`（打日志不静默） |
| 已连接 | 「已连接 · 可直接按键」+ 当前步长 | 九宫格一按一帧 |
| 切态 | 另一个 pill 反色、九宫格换字 | 否（纯本地） |
| 调步长 | 信息行「当前步长：中」 | 否（纯本地） |
| 断链 | 「连接断开 · 等待重连」 | 按键落 `not_ready` |
| 退出确认 | 弹「退出遥控器模式？」 | 否 |

---

## 5 · 发送时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant K as 遥控页
    participant E as 独立编码器(远端 evt)
    participant N as 独立 notify 入口
    participant A as APK(接收端)

    U->>K: 点九宫格键(event, param)
    K->>E: 组装 24B（magic 50 52 / op 1F / ver 1 / event / ts=millis低4B / param / seq / reserved=0）
    E-->>K: 24B 帧
    K->>N: sendRemoteFrame(frame,24) 独立 notify
    N->>N: 判 CCCD sub；未订阅→返回 err
    N-->>K: notify=<queued|err>
    K->>K: 日志 REMOTE_EVT seq=%u event=%u len=%u param=%u（含 notify 返回值）
    N->>A: STATUS(f13) 裸 notify（首字节 50 原样到手机）
    A->>A: onRemoteFrame → 分派 → 手机动作
```

**关键落码口径（写进代码令，本轮不落码）**：

- 独立编码器 + 独立 notify 入口，**不调** `sendSceneFrame`/`sendStatusFrame`/`push_status_encode` 本体。
  - 硬证据：`sendStatusFrame` 有 `len > PAS_ST_MAX(16)` 闸（`BlePushGatt.cpp:596`、`push_ai_seg.h:52`），24 B 必被拒。
  - 复用的是 `ble_gatts_notify_custom` + 独立 mbuf 这套做法（`BlePushGatt.cpp:592-605` 同款），不是那两个函数本体。
- 一按一帧，无长按、无连发；长按语义只留模式钮。
- `ts` = `millis()` 低 4 B、高 4 B 0；`seq` 上电从 0、不写 NVS、32 位回绕；`reserved=0`。
- 链路未就绪打 `not_ready` 日志，不静默吞帧。
- 现场对账日志：`REMOTE_EVT seq=%u event=%u len=%u param=%u`（handoff §1.6 定稿，沿用）。

---

## 6 · 与 30549（Pico 实拍）/ 30643（EEGO 手绘）差异对照

| # | 项 | 30549 PicoPlus | 30643 EEGO 手绘 | EEGO 定稿 | 依据 |
|---|---|---|---|---|---|
| 1 | 模式切换 | 单键 toggle / 体感开关并列 | 两个 pill 并列（视频/鼠标），斜线框标当前态 | **两个 pill 并列**，当前态用反色+粗框（不用斜线） | 用户定案 + 固件反色设施 |
| 2 | 步长显示 | 1.6 s 瞬态提示 | 信息行「当前步长：中」常显 | **常显** | 用户定案 |
| 3 | 页头 | 快捷条入口 | 返回箭头（设置层导航） | **返回箭头 = 退出模式** | 用户定案 |
| 4 | 提示行文案 | 「长按模式键」/「长按鼠标键」混用 | — | 统一「长按模式钮=调步长」 | 用户定案 |
| 5 | 键面九宫格 | 同 §2.3 | 同 §2.3 | **逐格一致，事件号不变** | handoff §2.3 |
| 6 | 像素 | 184/22/190（Pico 面板） | 手绘比例 | **按 480×800 重算**（§2） | `XtcTypes.h:31-32` |

> 本表即回传 APK 升「对齐版」的附件。三处有意偏差（1/2/3）已在此登记。

---

## 7 · 界面骨架落地映射（用固件现有设施，不造新轮子）

| 界面元素 | 固件现有设施 | 出处 |
|---|---|---|
| 入口第三条目 | `SettingsSection::Network` 追加一行（现 WiFi/USB 两行后） | `SettingsActivity.cpp:205,209` |
| 入口 action | `SettingAction` enum **末尾追加**（不 reordering）+ switch case | `SettingsActivity.h:24-42`、`SettingsActivity.cpp:436` |
| 重启置位 | `bootmode::set()` + `esp_restart()` 同款 | `SettingsActivity.cpp:441-444` |
| 页头/九宫格绘制 | 现有 GUI 原语 + 反色选中态（`nav.selected` 同款） | `SettingsActivity.cpp:288` |
| 九宫格文字 | 内嵌 `NOTOSANS_14` + 全局 CJK fallback | `main.cpp:571-605` |
| 状态栏 | 固件现有 status bar | 现有 Activities 通用 |
| 过渡帧 | 现有全屏消息/`goToBoot` 同款 paint | `main.cpp:923` |

---

## 8 · 待定项（EEGO 决定 / APK 回传，本稿不代签）

| 项 | 归属 | 状态 |
|---|---|---|
| §8-1 状态区切换（无体感是否只留模式键、剩余空间重排） | EEGO | 本稿按「双 pill、无体感开关」定稿，待 EEGO 追认 |
| §8-2 视频态翻页路径（是否收敛单 ev7） | EEGO | 本稿九宫格已单 ev7，待 EEGO 追认 |
| APK 重连=新会话、seq 状态重置 | APK | 回传确认项，EEGO 只登记 |
| 进入时阅读进度落盘 | EEGO 自检 | `EpubReaderActivity::onExit` 有 save（`main.cpp` 入口 save→restart 同款），重启路径须单独验证 |
| 重启到 BLE 就绪时长（UX 文案） | 现场实测 | 拿 WiFi 态重启当代理测，本轮无实机不填数 |
