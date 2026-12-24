# ios-hid-bci

[English](README.md) | [简体中文](README.zh-CN.md)

**[USB 有线版](#usb-有线版)** · [独立固件](firmware/ios_usb_hid_bci/ios_usb_hid_bci.ino) 使用原生 USB HID 和独立 UART0。以下真机数据来自 BLE 测试，USB 版待真机验证。

> **隶属于 `iHIDCore` 技术体系** — *Open-source HID capabilities for Apple devices.*

**基于普通 ESP32-S3 与标准 BLE HID（`Usage Page 0x60`）实现苹果脑机接口（BCI）双向 HID 协议 —— 免 MFi、免越狱，0–4 ms 实时接收 iPhone 回传的 UI 扫描状态（`selectedItem`、`numberOfItems`、`seed`、`itemControlType`），支持按编号直选 UI 控件以及 1D/2D/3D 指针控制。**

> 已在免越狱 **iPhone 17 Pro（iOS 27）** + **ESP32-S3-PICO-1**（`NimBLE-Arduino 2.5.1`，`esp32:esp32 3.3.12`）真机双向跑通实测。

---

## 真机实测验证（零 MFi！）

当 ESP32-S3 通过标准加密 BLE HOGP 广播苹果官方 107 字节 **BCI HID 描述符（`Usage Page 0x60`）** 时：
1. 在 iPhone 蓝牙设置配对后，系统会直接弹出原生确认窗，点击确认即可自动激活 iOS BCI 切换控制模式，无需手动翻找辅助功能开关。
2. iOS 会自动订阅全部 4 个 BCI Input Report（`subs=[1,1,1,1]`），并在焦点移动或界面状态切换时，以 **0–4 ms** 延迟持续向 ESP32 推送 **6 字节 `Output Report ID 4`（`BCIOutputScanInfoReport`）**（实测连续接收 `outRx=73` 条零丢包）。

<p align="center">
  <img src="assets/bci-scan-verified.png" alt="iPhone 17 Pro 连接 ESP32-BCI-PoC 实拍：切换控制菜单第 1 项 Recipes 高亮选中" width="320" />
</p>

### 屏幕画面与串口原始字节 1:1 精确对齐
上图中高亮的切换控制菜单底行共有 **5 个可扫描项**：`0: Shortcuts`、**`1: Recipes`（白色焦点框选中）**、`2: Apple Watch Mirroring`、`3: Escape`、`4: 分页圆点`。

同一瞬间 ESP32 收到的 iPhone 原始 BLE Output Report 字节流：
```text
[BCI<-iOS] OUT ID4 len=6 hex=01 05 A4 00 00 00 | sel=1 num=5 seed=164 ctrlType=0 lat=0.000s
```
- `sel=1` → 精确对应当前白框选中的 `1: Recipes`
- `num=5` → 精确对应当前扫描行的 5 个元素
- `seed=164` → 每次分组/界面切换即变化（天然的 4 ms 级 UI 状态变化探针）
- `ctrlType=0` → 离散控件（`1` 代表滚动列表/滑块等连续控件）

随后发送 `i 3`（`Report ID 4 Input`, `itemIndex=3`）直接触发 `3: Escape` 关闭了该菜单，紧接着 `OUT ID4` 立刻切回底层蓝牙设置页扫描环（`sel=0, num=3, seed=5`）；发送 `p 40 40`（`Report ID 3` 2D 指针，`z=-128`）则立即切出离散扫描并回传 `num=0`。

---

## 双向 HID `0x60` 通信架构

```mermaid
sequenceDiagram
    participant ESP as ESP32-S3 (BLE HID 0x60)
    participant iOS as iPhone / iPad (iOS 切换控制)
    ESP->>iOS: Input ID 2 (32 键位掩码: Select / Next / Prev / Menu)
    ESP->>iOS: Input ID 4 (按编号直选: itemIndex 0..255)
    ESP->>iOS: Input ID 3 (1D 滑动 / 2D 指针 / 3D 空间指针, -128=缺省轴)
    ESP->>iOS: Input ID 1 (信号质量: button_id, strength 0..255)
    iOS-->>ESP: Output ID 4 (6 字节: selectedItem, numberOfItems, seed, ctrlType, latency)
```

### 报告汇总（苹果官方 107 字节描述符）

| Report ID | 方向 | 长度 | 功能说明 | 真机实测状态 |
| :---: | :--- | :---: | :--- | :---: |
| **1** | ESP32 → iOS | 2 B | 信号质量（`button_id`, `strength 0..255`） | 已订阅，`rc=0` |
| **2** | ESP32 → iOS | 4 B | 32 个 BCI 按钮（默认绑定：`0=Select`, `1=Next`, `2=Prev`, `3=Menu`） | 已验证（`b 1` 步进焦点） |
| **3** | ESP32 → iOS | 3 B | 指针 `x, y, z`（`-127..127`；`-128` 标记轴缺省以切换 1D/2D/3D） | 已验证（`p 40 40` 触发 `num=0` 指针模式） |
| **4 (In)** | ESP32 → iOS | 1 B | 按编号直选元素（`itemIndex 0..255`） | 已验证（`i 0..3` 下钻菜单并精准点 `Escape`） |
| **4 (Out)** | **iOS → ESP32** | **6 B** | `BCIOutputScanInfoReport`（`sel`, `num`, `seed`, `ctrlType`, `lat`） | **已验证（73 条回包，0–4 ms）** |

---

## USB 有线版

使用 ESP32-S3 和 Arduino ESP32 3.3.12。选择 USB-OTG（TinyUSB），关闭 CDC On Boot。先在电脑上编译、刷写，再把板子的原生 USB 口通过数据线接到作为主机的目标设备。视接口需要使用主机转接器。电脑通过板载 USB 转串口桥或独立 3.3 V UART 模块发命令（UART0，115200 8N1，TX/RX 交叉，共地，外接模块 VCC 留空）。先核对板子原理图，避免双路供电倒灌。无需 BLE 配对。

```sh
arduino-cli compile -b esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=default,FlashSize=4M,PSRAM=disabled,PartitionScheme=huge_app firmware/ios_usb_hid_bci
```

每行最多 255 字节，以 CR 或 LF 结束。先发 `s` 确认 `usb=1 pending=0`，每次等回复再发下一条。`OK` 只表示 USB 报告发送成功。释放失败时固件只重试释放，在此期间拒绝新命令。

`q 0 85` 发送信号质量（ID 1，按钮 0–255，百分比 0–100），`b 0` 点击编号 0–31 的按钮（ID 2），`p1 5` 或 `p 5 -2` 发送 −127…127 的相对位移（ID 3），`i 1` 发送 0–255 的项目编号（ID 4）。配置切换控制后，在串口观察 6 字节 `OUT ID4` 扫描反馈，包括选中项、项目数、种子、控件类型和两个延迟字节。队列容量 16，溢出计入 `scanDropped`。保留 BLE 参考描述符的输出标志，USB 主机是否回传、字段含义和延迟仍待验证。

离线协议测试（仓库根目录）: `c++ -std=c++17 tools/test-usb.cpp -o test-usb && ./test-usb`.

## 快速复现（ESP32-S3）

以下步骤仅适用于 BLE 固件。

### 环境要求
- ESP32-S3 开发板（实测：ESP32-S3-PICO-1，8 MB Flash / 8 MB OPI PSRAM）
- `arduino-cli` + `esp32:esp32`（`3.3.12`）+ `NimBLE-Arduino`（`2.5.1`）

### 编译与烧录

```bash
FQBN="esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=cdc,FlashSize=8M,PSRAM=opi,PartitionScheme=default_8MB"
arduino-cli compile -b "$FQBN" firmware/ios_ble_hid_bci
arduino-cli upload  -b "$FQBN" -p <PORT> firmware/ios_ble_hid_bci
```

### 使用方法
1. 在 iPhone **设置 › 蓝牙** 中配对 **`iHIDCore-BCI`** 并点击弹窗确认。
2. 打开 USB CDC 串口（`115200` 波特率），当屏幕焦点变化时串口会自动打印 iPhone 主动推送的 `OUT ID4` 解析结果。
3. 常用串口命令：
   - `s` — 查看 BLE 连接、加密、4 路 Input 订阅状态与 `outRx` 累计回包数
   - `b <0..31>` — 点击 BCI 按钮（默认 `0=选择`、`1=下一项`、`2=上一项`、`3=菜单`；更多系统动作可在「设置 › 辅助功能 › 切换控制 › 切换」中映射）
   - `i <0..255>` — 直接按编号选中元素（`Report ID 4 Input`）
   - `p <dx> <dy>` — 2D 相对指针（`z=-128`）
   - `p1 <dx>` — 1D 滑动光标（`y=z=-128`）
   - `q [id] [pct]` — 发送信号质量报告（`0..100%`）

---

## 客观边界与合规说明
- **并非完整控件树（Accessibility Tree）**：`BCIOutputScanInfoReport` 仅回传序号 `selectedItem`、总数 `numberOfItems`、周期哈希 `seed`、控件类型与延迟，**不提供控件文本和像素坐标**；且位于软键盘上时 iOS 出于隐私保护会将焦点字段清零。
- **适用场景**：4 ms 级免费 UI 变更探针（`seed` / `num`）、免 MFi 脑机接口原型开发、以及无障碍外设研究。如需无蓝框干扰的精准坐标多指触控，请使用同家族 [`ios-hid-multitouch`](https://github.com/chenshaorong0118/ios-hid-multitouch)。
- **硬件标识与认证**：示例固件使用 `pid.codes` 预留的本地测试专用 PnP ID（`0x1209:0x0001`），仅限研发测试。商业产品上市分发前须申请独立合法 VID/PID，并按法规完成 Bluetooth SIG Qualification 与无线电认证。

---

## iHIDCore 技术矩阵

| 仓库 | 核心能力 | HID Usage Page / 传输 | 状态 |
| :--- | :--- | :--- | :--- |
| **[ios-hid-bci](https://github.com/chenshaorong0118/ios-hid-bci)** | 苹果脑机接口双向 UI 扫描反馈与编号选控 | `0x60` BCI（BLE / 实验版 USB HID） | 已发布 |
| **[ios-hid-multitouch](https://github.com/chenshaorong0118/ios-hid-multitouch)** | 绝对多点触控与四方向映射 | BLE（5/12 指）· USB HID（实验版 5 指） | 已发布 |
| **[ios-hid-unicode](https://github.com/chenshaorong0118/ios-hid-unicode)** | 原生 UTF-16LE Unicode & Emoji 输入（~184 字/秒） | `0x10` Unicode（BLE / 实验版 USB HID） | 已发布 |
| **[ios-ble-ancs](https://github.com/chenshaorong0118/ios-ble-ancs)** | ANCS 通知/验证码/来电客户端 + HID `0x10` 共存 | BLE ANCS + `0x10` Unicode | 已发布 |
| `ios-ble-hid-braille` | VoiceOver 盲文显示器输出解析 *(规划中)* | `0x41` Braille | 规划中 |
| **[ios-hid-telephony](https://github.com/chenshaorong0118/ios-hid-telephony)** | 电话与 Consumer 系统快捷键实测矩阵 | `0x0B` Telephony + `0x0C` Consumer（BLE / 实验版 USB HID） | 已发布 |

---

采用 [GPL-3.0](LICENSE) 许可。
