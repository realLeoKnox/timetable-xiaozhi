# 课序 · ESP32 桌面课表与小智语音助手

把正点原子 DNESP32S3 放在桌上，待机时看今天的课、下一节课和教室。说 **“你好小智”** 或短按 **BOOT**，就能问「明天第一节课几点开始？在哪间教室？」。对话结束后回到课表。

固件基于 ESP-IDF 5.2，使用板载麦克风、扬声器和红外接收器。课表由你自己的 HTTPS 接口提供。**公开版使用无效占位地址，首次编译前需要配置课表接口。** 仓库仅包含设备端工程。

| 功能 | 当前行为 |
|---|---|
| 课表 | 按上海时间计算教学周，显示时钟、当日课程和下一节课。支持周视图、课程详情、按周变更教室 |
| 同步 | 联网后通过 NTP 校时，默认每 30 分钟拉取一次课表，失败后 2 分钟重试 |
| 语音 | WakeNet 本地唤醒，小智官方云处理对话。播报期间暂停上传麦克风音频，每次最多 6 轮或 120 秒 |
| 查课 | 小智通过 MCP 调用 `timetable.get_schedule`，读取板上已同步的单日或整周课表 |
| 日常操作 | 红外遥控、实体键、自动调光、靠近亮屏。换 WiFi 时用手机重新配网 |

**实机进度**　DNESP32S3 + ATK-MD0240 上已验证课表显示、离线唤醒、云端对话和次日查课。最近一次串口记录包含两次唤醒、四轮识别与回复播放、两次次日查询。整周语音查询已实现，尚未单独完成实机验证。

## 快速开始

### 1. 准备硬件和环境

- 正点原子 DNESP32S3 AI 开发板（ESP32-S3R8，16 MB Flash，8 MB PSRAM）和 ATK-MD0240 2.4 英寸 ST7789 SPI 屏（横屏 320 × 240）。
- 断电后把屏幕插到 WIRELESS 接口，**P5 跳线帽连接 IO_SET 与 LCD_DC**，再用 USB 数据线连接电脑。
- 准备 ESP-IDF 5.2、Python 3 和 curl。在已加载 ESP-IDF 环境的终端执行以下命令。脚本会下载并适配指定版本的乐鑫语音、音频及 DSP 组件。

```sh
git clone https://github.com/realLeoKnox/timetable-xiaozhi.git
cd timetable-xiaozhi
export IDF_COMPONENT_MANAGER=0
python3 tools/get_voice.py
idf.py -B voicebuild set-target esp32s3
idf.py -B voicebuild menuconfig
```

### 2. 设置课表地址

在 **Timetable display → Timetable API URL** 中，将 `https://example.invalid/api/timetable` 换成自己的 HTTPS 地址，保存退出。同一菜单可以调整同步间隔和屏幕方向。接口格式见下方示例。

设置保存在 Git 忽略的 `sdkconfig`。已有配置的工程可跳过 `set-target`，重新设置目标会重建配置。可将 `CONFIG_TIMETABLE_URL` 这一行单独保存在忽略的 `sdkconfig.local`，重建时用以下命令代替上面的 `set-target`。

```sh
idf.py -B voicebuild -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.local' set-target esp32s3
```

### 3. 构建与烧录

```sh
export IDF_COMPONENT_MANAGER=0
idf.py -B voicebuild build
# 将端口换成实际串口，Linux 下可能是 /dev/ttyUSB0
idf.py -B voicebuild -p /dev/cu.usbserial-140 flash monitor
```

首次烧录请使用完整的 `flash`，写入引导程序、分区表、应用和唤醒模型。只写应用会漏掉模型。分区布局见 [partitions.csv](partitions.csv)。

### 4. 首次开机

1. 用手机连接屏幕上的 `Timetable-xxxx` 热点，打开 <http://192.168.4.1>，选择 2.4 GHz WiFi 并保存。
2. 等待校时和课表同步，检查主页上的最近更新时间。换网络时长按遥控器 **0**。
3. 如果屏幕提示激活，请在[小智控制台](https://xiaozhi.me/console)添加设备，输入屏幕上的验证码。
4. 说「你好小智」，等屏幕提示说话后再提问。短按 BOOT 或遥控器返回键可结束对话。更多细节见[语音与 MCP 说明](XIAOZHI.md)。

## 课表接口

固件向配置的 URL 发起 GET 请求，期望 HTTP 200 和小于 64 KiB 的 JSON 响应。当前客户端没有登录流程。下面是虚构的示例数据，第 3 周教室从 A101 调整到 B202。

```json
{
  "ok": true,
  "data": {
    "settings": { "semester_start_date": "2026-09-07", "total_weeks": 18 },
    "context": {
      "effective_scope": { "major": "示例专业", "grade": "2026级", "class_name": "1班" }
    },
    "courses": [
      {
        "course_name": "高等数学",
        "teacher": "张老师",
        "weekday": 1,
        "start_time": "08:30",
        "end_time": "09:50",
        "location": "A101",
        "weeks": [1, 2, 3, 4],
        "changes": [{ "week": 3, "location": "B202" }]
      }
    ]
  }
}
```

- `semester_start_date` 为第 1 教学周首日，每 7 天进入下一周。`weekday` 从周一的 1 到周日的 7，时间用 24 小时制 `HH:MM`。
- `courses` 需要 1–64 条记录。某天没课时仍返回学期课程列表，由设备按星期和周次筛选。支持第 1–31 周，最多记录 128 条教室变更。
- 解析与日期计算见 [main/main.c](main/main.c)，云端工具调用见 [main/dialogue.inc](main/dialogue.inc)。

## 数据与隐私

- 如需使用小智，设备会向官方云发送设备标识以注册和连接。待机唤醒词在本地识别，唤醒后语音发送至云端。云端调用查课工具时可获得班级、课程、时间、教师和教室等信息。
- WiFi 凭据保存在本机 NVS，查课工具不返回配网凭据。当前未启用 Flash 加密。课表 URL 会编入固件，请勿在其中放置长期密钥，也不要公开含私人配置的固件、日志或构建目录。

## 用手机换 WiFi

1. 亮屏后长按遥控器 0 约一秒。也可以按右上角 Logo，在菜单选择 WiFi 配网，按中间播放键确认。首次无配置或开机连续 30 秒未取得 IP，设备会自动打开一次热点。
2. 连接屏幕显示的 Timetable-xxxx。每次开启都会生成 12 位新密码，只允许一台设备连接。手机提示无互联网时选择保持连接。
3. 在浏览器地址栏输入 http://192.168.4.1 。若页面未打开，检查手机仍在该热点上，使用 HTTP 并暂时暂停会接管本地地址的 VPN。
4. 从列表选择 2.4 GHz 个人网络，或手动输入名称。支持 WPA2/WPA3，名称 1–32 字节，密码 8–63 字节。点击“连接并保存”。不支持开放网络、企业认证或网页认证。
5. 热点关闭后观察课表屏幕。设备在 25 秒内关联目标网络并取得 IP 后才保存。若失败，恢复旧配置。首次配网没有旧配置时可长按 0 重试。取得 IP 不保证公网可用，检查主页最近同步时间确认课表已刷新。

在配网页按右下返回键可取消。5 分钟未提交会自动退出，恢复原网络。热点期间课表同步暂停。正常使用时配网页关闭。网页使用热点内的 HTTP，热点由 WPA2 保护。新网络存于设备本地 NVS，没有启用 Flash 加密。旧固件存下的 WiFi 参数可能仍留在驱动存储中。转让设备前清理个人数据。

## 遥控操作

板载 GPIO2 接收 NEC，地址 FF00。长按约 0.7 秒，支持长按的键在松开后执行短按操作。

|按键|操作|
|---|---|
|电源|熄屏或唤醒，后台继续同步。熄屏时其他键也可唤醒|
|左、右|前后一天，长按前后一周。周课表下直接翻周|
|上、下|在单日、周课表、详情、菜单中选择，长按连续移动|
|中间播放键|主页查看当前或下一节详情，周课表进入单日，单日进入详情，菜单确认。长按回主页|
|右下返回|返回，长按回主页|
|右上 Logo|菜单，长按立即同步|
|VOL−、VOL+|调整画面亮度，五档，长按连调|
|1–7|本周一至周日|
|8、9|本周、下周概览|
|0|短按回到今天，长按开启热点配网|

60 秒无操作回主页，熄屏时不会自动点亮。周课表的圆点表示课程数，右边是节数和第一节开始时间。详情页的条形格从第一周开始，绿色为有课周，橙色下划线为所选周。底部时间为最近同步成功的时间。亮度为 RGB565 软件调光，电源键直接切换背光。重启恢复默认亮度。首次连接需要联网校时和下载课表。同步失败会在两分钟后重试。

## 实体键与感应

| 按键 | 短按 | 长按约 0.7 秒 |
|---|---|---|
| KEY0 / KEY1 | 主页及单日页切换前后一天，周课表、课程详情和菜单中上下选择 | 课表浏览时前后翻周 |
| KEY2 | 确认、详情 | 打开或关闭菜单 |
| KEY3 | 返回 | 熄屏或唤醒 |

熄屏后，任一实体键可唤醒。短按 **BOOT 键（GPIO0）** 可直接唤醒小智语音对话，对话中再按 BOOT 键可随时打断并回到课表。配网期间 KEY3 短按可取消。

- 开机默认自动调光。画面亮度为五档软件调光，背光通过 XL9555 开关。遥控器 VOL± 可转手动，进入菜单选“画面亮度”按确认切回自动。设置仅本次运行有效。
- 在 ALS&PS 上方几厘米停留约半秒后移开手。挥手点亮后 30 秒无操作再次熄屏，再挥手可续时，按键可结束临时查看。手动熄屏后有约 1.2 秒保护期。
- 自动模式下，课表已加载且环境持续很暗、无操作均满一分钟后熄屏。自然光恢复并稳定后重新亮屏。手动熄屏不因环境变亮而自动打开。传感器不可用时保留手动操作。
- main/board_input.c 负责 AP3216C 和按键输入，main/sense.h 处理原始读数、迟滞和消抖。主机测试命令为 `cc -Imain tests/test_sense.c -o /tmp/timetable-sense && /tmp/timetable-sense`。
- 小智离线唤醒（“你好小智”）、半双工语音对话及课表 MCP 查询（`timetable.get_schedule`）已集成启用，详见 `XIAOZHI.md`。

## 硬件连接 / 引脚

屏幕模块插在开发板 WIRELESS 接口上即可，无需飞线。
**注意：P5 端口要用跳线帽把 IO_SET 与 LCD_DC 相连**，否则 DC 信号不通、屏幕无显示。

| 信号 | 连接 |
|---|---|
| LCD MOSI (SDA) | IO11 |
| LCD SCK | IO12 |
| LCD MISO | IO13（本固件不用，仅占位） |
| LCD CS | IO21 |
| LCD DC | IO40（经 P5 跳线帽 IO_SET↔LCD_DC） |
| LCD RST | XL9555 P1_2 |
| LCD PWR（背光） | XL9555 P1_3 |
| XL9555 I2C | SDA=IO41，SCL=IO42，地址 0x20 |

来源（2026-12-21 查证，两处一致）：
- 正点原子官方仓库 openedv/ATK-DNESP32S3-Board 例程说明：
  https://github.com/openedv/atk-dnesp32s3-board/blob/HEAD/2_examples/2_Arduino/basic_routines/12_rtc/README.md
  （SPI_LCD: CS-IO21 / SCK-IO12 / SDA-IO11 / DC-IO40 跳线帽 / PWR-XL9555_P13 / RST-XL9555_P12；
  XL9555: IIC_SCL-IO42 / IIC_SDA-IO41）
- 《ESP32-S3使用指南—IDF版 V1.6》多章硬件资源表（博客园转载正点原子原文），
  如第二十二章 SPI_LCD 实验 https://www.cnblogs.com/zdyz/p/18893313
  （SPI_MOSI=GPIO11 / SPI_CLK=GPIO12 / SPI_MISO=GPIO13；ATK-MD0240 为
  320×240、ST7789V、SPI 接口；PWR 拉高才亮背光，RST 复位后需延时 120ms）
- XL9555 地址 0x20、寄存器表（0x02/0x03 输出、0x06/0x07 配置）：
  《ESP32-S3使用指南—IDF版》第十九章 IIC_EXIO 实验 https://juejin.cn/post/7502608144289906703

### 显示设置与排查

- ESP32-S3 的 RGB565 帧缓冲按小端存储。ST7789 配置为 LCD_RGB_DATA_ENDIAN_LITTLE，直接发送帧缓冲，无需再次交换字节。
- 本机横屏使用 swap_xy、MIRROR_X 关闭、MIRROR_Y 开启。
- 颜色反转：ST7789 通常需要 invert，本固件默认开启
  （`menuconfig → Timetable display → Invert LCD colors`），颜色不对就关掉。
- 方向/镜像：横屏用 swap_xy；画面镜像或上下颠倒时改
  `LCD_MIRROR_X / LCD_MIRROR_Y` 两个开关。
- SPI 时钟 40MHz：花屏就降到 20MHz（main.c 里 `pclk_hz`）。



## 开发与测试

在仓库根目录用本机 C 编译器运行按键、感应和配网输入测试。

```sh
cc -Imain tests/test_sense.c -o /tmp/timetable-sense && /tmp/timetable-sense
cc -Imain tests/testjoin.c -o /tmp/timetable-join && /tmp/timetable-join
```

[main/font16.h](main/font16.h) 内置 16 像素 Noto Sans CJK SC 字库子集，字体许可见 [OFL.txt](OFL.txt)。新课程或教师姓名缺字时，安装 Pillow，并用本地字体文件和课表接口响应重新生成字库后再编译。

```sh
python3 tools/gen_font.py NotoSansCJKsc-Regular.otf timetable.json
```
