**Oriel turns your CYD into a little information window for your desk**, available in 7 languages: English, Chinese, German, French, Japanese, Korean and Spanish.

No modifications needed: flash a stock CYD right from Chrome, and you get:

- **World clock**: up to 12 time zones, with custom colours and display styles
- **Weather and air quality** for up to 3 cities
- **Bitcoin prices** and customizable **stock tickers** across 8 global markets
- **Calendar** with Chinese lunar dates and solar terms, plus up to 3 online calendar subscriptions
- **Alarms** and a **Pomodoro timer**
- **Internet radio** (connect a small speaker for sound)
- **SD card extras**: play your music, browse your photos and read your e-books
- **TOTP authenticator** for two-factor codes, encrypted with your PIN

Switch off any module you don't need with one tap. Oriel works in landscape or portrait.

Everyday settings can be changed right on the screen, and the web console on your phone or computer offers even more options. All data comes from public sources, so you won't need any API keys. Once it's online, Oriel sets your time zone and city automatically from your IP. Just plug it in and go.    

[Oriel website](https://caoshijun.github.io/oriel/)  
[web flash](https://caoshijun.github.io/oriel/install/index.html)

<img width="1280" height="960" alt="oriel-menu-20261128-172403@4x" src="https://github.com/user-attachments/assets/0a49b986-8535-4932-8d0a-7cff745fadeb" />
<img width="1280" height="960" alt="oriel-page-0-20261128-172333@4x" src="https://github.com/user-attachments/assets/cbf10fb1-7f70-4a5e-8845-08cb0857775b" />
<img width="1280" height="960" alt="oriel-page-6-20261128-173053@4x" src="https://github.com/user-attachments/assets/f4bbe137-e33a-47f6-a773-174976381d21" />
<img width="1050" height="912" alt="system_eng" src="https://github.com/user-attachments/assets/203525d9-5445-483f-a795-7ecd481fd6ed" />






# Oriel Arduino 显示与配置系统

## 固件与构建（v3.1.0 起）

四个固件，按开发板和屏幕区分，功能完全相同：

| 固件 | 开发板 | 屏幕 | 差异 |
|---|---|---|---|
| `cyd_ili9341` | CYD | ILI9341 | RGB 红 GPIO4，ADC34 光敏电阻 |
| `cyd_st7789` | CYD | ST7789 | 同上 |
| `e32r28t_ili9341` | E32R28T | ILI9341 | RGB 红 GPIO22，GPIO4 低电平开功放，ADC34 为电池电压 |
| `e32r28t_st7789` | E32R28T | ST7789 | 同上 |

板型在 `src/board_preset.h`（编译宏 `ORIEL_BOARD_E32R28T`），屏幕在 `src/hardware_profile.h` /
`src/display_board.h`（`ORIEL_PANEL_ST7789`），由 `main/CMakeLists.txt` 按 `ORIEL_BOARD` 设置。

构建使用 ESP-IDF v4.4.7 + Arduino-ESP32 2.0.17（作为组件）：

```sh
tools/idf_setup.sh                 # 一次：IDF 到 ~/esp/esp-idf-v4.4.7，组件到 ~/esp/oriel-components
tools/flash.sh e32r28t_st7789      # 编译、烧录、抓 120 秒启动日志（boot.log）；加 build 只编译
tools/monitor.sh                   # 再抓一段串口日志
tools/release.sh                   # 编译四个固件并生成发布包与网站目录
```

`sdkconfig.defaults` 前半是 Arduino 预编译库的原设置，后半是本项目的改动（关蓝牙/PSRAM、
FATFS 512 字节扇区、关堆毒化等）；改了它，脚本会重新生成 sdkconfig。`tools/idf_setup.sh`
还会给 Arduino 2.0.17 打两个补丁（SD 库的扇区大小读取、未插卡时的释放顺序）。
网页烧录页模板在 `tools/installer/`，由 `tools/build_public_site.py` 填入版本与四个固件。

## 当前版本：2026-11-03

Arduino ESP32 + LovyanGFX，ESP32-2432S028R（CYD）320×240 LCD。
固件及校验在 `dist/`；MicroPython 原工程在 `../mpy_lvgl/`。

- 七语言：英文（出厂默认）、中文、德语、法语、日语、韩语、西班牙语。
  447 个时区及国家/城市名称共用 CLDR/IANA 2026f 数据。
- 模块：时钟、天气、BTC、股票、MFA。System → 功能模块中立即开关，至少保留一个。
  关闭后菜单、BOOT 和左右导航跳过该模块，后台停止新的数据请求；已有请求可以完成。
  配置和加密 MFA 密钥库保留，关闭 MFA 会锁定其明文账户。
- 菜单按启用数量布局：一个居中、两个并列、三个上一个、下两个、四宫格、五个中央 MFA。
  点击图标的可视区域进入内容，空白处不动作；菜单空闲五秒返回。
- 一个时区使用全屏大时钟，两个时区上下大时钟，三个及以上每页三个。
  颜色、时分秒动画、分隔符及底栏仍统一生效，时区最多 12 个。
- 展示页（时钟、天气、BTC、股票、空气质量）点左 / 中 / 右三分之一翻页 / 打开菜单 / 翻页，
  竖屏为上 / 中 / 下；操作页（日历、闹钟、MFA、计算器）轻点只给页面元素。所有页面都可滑动翻页、
  长按打开菜单，并可点状态栏左段（◀，竖屏 ▲）上一页、中段菜单、右段（▶，竖屏 ▼）下一页；
  外观定制 → 状态栏可按横竖屏分别关闭这组按钮。
- 单屏模式四格内容可选（时钟、天气、日历、闹钟、空气质量、日期、计时器、比特币、股票），横屏 2×2、竖屏四行；
  点按某一格以完整页面显示，最后一次触摸 5 秒后回到单屏。全局轮播按页勾选并单独设定每页时长（3–300 秒）。
  闹钟数字可单独设置字体、颜色与动画；日历长列表按设定间隔自动翻页，长条目左右滚动。BOOT 单击轮转启用应用，双击旋转，
  长按五秒后松开清除 Wi-Fi。休眠时首次触摸只唤醒一分钟。
- System → 当前屏幕为同一渲染器输出的 320×240 RGB565 无损 RLE 预览。
  `/api/screen.bin` 分块返回游程编码像素，网页解码到 Canvas；`/api/screen.bmp` 保留导出。
  点击 `/api/touch` 进入与实机相同的处理函数，携带画面 token，旧画面点击返回 409 并刷新。
  仅面板可见时更新，不刷新空闲计时。
  MFA 整个内容区替换为遮蔽图，PIN 输入仅限实体屏幕，网页不能提交 PIN 键盘点击。
- 网络现在是一级菜单。空闲内存、最低空闲、最大连续块、运行时间、CPU 双核近似使用率
  放在 System → 设备维护。CPU 基于 FreeRTOS tick 的空闲任务采样，每两秒统计，
  图表保存最近一分钟，不安装监控任务或忙等校准。
- AP 配网热点为 `Oriel-setup`，屏幕触摸或 BOOT 单击切换 Wi-Fi 与网页二维码。
  Wi-Fi URI 与配网页 URL 二维码均有完整静区；网页地址采用实际 AP 地址。
  DNSServer 通配解析及 Android/iOS/Windows 常见 HTTP 检测路径重定向实现 Captive Portal。
  自动弹出由手机系统决定；不能保证每台手机弹出，二维码和手动地址为备用入口。
- 天气最多三城市，每城市一页；搜索国家增加西班牙、墨西哥、阿根廷等西语国家/地区。
  国家名随界面语言显示，西班牙语默认 ES，已保存城市不自动改动。
- BTC 最多三计价货币；股票最多八只、每页五只。模块关闭保留缓存，重开恢复正常刷新计划。
- 升级保留已保存的模块、语言、朝向、时区、天气、币种、股票、系统设置和 MFA。
  新设备全部模块开启；USB 默认在左侧、光敏在右上。上一版本的 layoutVersion:2 不再反转。

出厂默认时区/天气：Vancouver、Beijing、New York；BTC USD/CAD/CNY；
股票 TSLA/NIO/BABA/DIDIY/XPEV。系统出厂参数见 `assets/factory_defaults.json`。
当前设备原有自定义配置与这些出厂值可以不同。

### 构建与验证

生成资源：`tools/build_dynamic_icons.py`、`build_zones.py`、`build_ui_fonts.py`、
`build_web_assets.py`。当前菜单使用小型 Lucide 位图掩码；旧 `menu_pixels.h` 已不参与固件。
字体为获 OFL 授权的 Noto 子集，图标及 JS 许可证随项目保存。
构建与烧录见上方「固件与构建」。
渲染仍使用 320×74 RGB565 行缓冲；预览仅另外使用四行像素及 2 KB 编码栈缓冲，无全屏帧缓存。

`tests/modules_test.cpp` 穷举 31 种启用组合，检查导航、分页、布局和点击命中；
`clock_large_test.cpp` 检查大时钟动画与分块裁剪；`check_locales_fonts.py` 检查七语言覆盖；
`setup_qr_test.cpp` 使用同一 QR 编码器生成测试图，`setup_qr_decode_test.js` 独立解码。
`device_modules_preview_check.py` 在设备上检查菜单、预览、触摸、配置保留及停止刷新，
结束时仅恢复仍与测试写入一致的配置，不清 Wi-Fi 或 MFA。
手机自动弹窗和实体触摸/配网扫码仍须连接热点进行现场验证。

MFA 仍采用六位 PIN、PBKDF2-SHA256 20,000 次及 AES-256-GCM 加密保存，
管理挑战认证和五分钟会话。代码仅适合可信局域网；没有新增 Flash 加密、安全启动
或安全芯片防护。丢失风险与原安全模型保持不变，预览不会扩大验证码暴露。

---

## 早期开发记录（以下旧版行为以当前版本说明为准）

# CYD Arduino 天气与行情看板

当前为 Arduino ESP32 + LovyanGFX 原生绘制版本。原 MicroPython 工程完整保存在
`../mpy_lvgl/`，原 75 文件 SHA-256 清单不随 Arduino 改动更新。

## 屏幕与操作

- 五页：多时区时钟、BTC/USDT、美股、天气、图标四宫格菜单。
- 内容页整个屏幕含底栏等分左中右：上一页、菜单、下一页；菜单仍为四宫格。
- 左右按时钟各页、天气各城市、BTC 各币种、股票各页循环；菜单空闲 5 秒返回原页面。
- BOOT 单击依次切换时钟、天气、BTC、股票，双击旋转 180°并保存。
- BOOT 长按 5 秒后松开清除 Wi-Fi 并重启配网；提前松开取消，其他设置保留。
- 时区最多 12 个，每屏 3 个，时钟和股票均可独立配置翻页间隔。
- 天气最多 3 个城市，每城一页，可配置自动翻页间隔。手动切页重置翻页计时。
- 底部 18 像素统一显示 Wi-Fi、IP、NTP、当前应用及 n/m 页码，内容区不再单独显示页码。
- Wi-Fi 连接为绿色图标，断开为红叉；NTP 根据实际校时回调及最近 6 小时有效期着色。
- BTC 最多 3 种计价货币，每币种一页；四类内容分别设置 3–120 秒自动翻页。
- 每个时区独立选择数字颜色；时、分、秒的特效和时长由全部时区共用。
  支持无特效、淡入淡出、上滚、翻页、短暂区域反色、分段点亮、随机；时长 100–2000 ms。
  普通动画只作用于变化的数字，反色限于时间区域。分段模式保留共用段，依次点亮新段。
  分隔符可常亮、每秒闪烁或呼吸。高于一秒的秒动画由新更新接管，不排队。
- 系统设置支持手动亮度预览、平滑自动亮度、每日开关屏和背部 RGB 灯。
  定时采用第一个时区，支持跨午夜；熄屏仅关闭背光，后台及网络任务继续运行。
  熄屏触摸只唤醒一分钟，不执行导航。未取得有效时间时保持亮屏。
- 背灯支持固定、呼吸、蓝紫青极光和独立亮度，可随屏幕关闭，默认保持关闭。
- Web 后台开机常驻。时钟与触摸持续运行；网络请求在独立任务中依次执行。
- 使用 320×74 RGB565 行缓冲，普通更新不清屏，避免闪烁。
- 数字使用轻量七段几何绘制，无逐帧图片；中文使用 LovyanGFX efont。

## 数据与默认设置

| 项目 | 默认值 | 来源 | 刷新 |
|---|---|---|---|
| 天气 | White Rock, BC；49.02049, -122.79507；摄氏 | Open-Meteo | 15 分钟 |
| BTC | BTC/USDT；价格、24h 涨跌幅、高低价 | Binance Market Data Only | 30 秒 |
| USDT/USD | Kraken 公共市场报价 | Kraken | 10 分钟 |
| 法币汇率 | USD 到 CNY/JPY/EUR/GBP/CAD/AUD/HKD/CHF | Frankfurter v2 / ECB | 6 小时查询，数据按工作日更新 |
| 股票 | TSLA、NIO、BABA、DIDIY | 腾讯公开报价 | 常规交易时段 120 秒，其他时段至少 15 分钟 |

无需 API Key。行情仅作信息展示，界面显示报价来源和源时间，不承诺实时数据。
腾讯接口为未公开承诺稳定性的报价入口，缺失代码显示不可用；失败保留旧报价。
Open-Meteo 免费服务适用于个人非商业使用。每日高低温为所选地点当地当天预报。
天气搜索支持加拿大、美国、中国及全球。北京/Beijing/Peking 自动切换中国并优先首都结果；另有北京快捷选择。满三项时可编辑地点替换，或删除后添加。

股票每屏 5 只，超过 5 只时默认每 8 秒翻页。后台支持最多 8 只，添加、删除、编辑、
上下排序、空列表与重复代码校验。天气地点、C/F 单位及三个刷新间隔均可保存。
设置在 NVS `tracker/config` 中持久化，不改动已有 Wi-Fi、语言和时区配置。
BTC 可从 USDT/USD/CNY/JPY/EUR/GBP/CAD/AUD/HKD/CHF 中最多选择三项。
法币价格 = BTC/USDT × Kraken USDT/USD × 对应 USD 参考汇率，USD 与 USDT 分开处理。
法币页标记换算价及汇率日期；24h 涨跌幅仍为 BTC/USDT，高低价按当前汇率换算。
FX 请求失败保留旧汇率并标记旧数据；首次未取得汇率时不显示错误换算价格。

股票常规交易时段按纽约时区的工作日 09:30–16:00 估算，不含交易所节假日日历。

HTTP 后台：设备底栏 IP，例如 `http://192.168.23.161/`。
`GET /api/data` 返回缓存、更新时间、错误信息与当前跟踪设置，便于诊断。
网络超时、错误状态和 JSON/报价解析失败采用退避重试；429 至少等待 5 分钟。
HTTPS 校验主机证书，使用嵌入的 Mozilla CA bundle，不使用 `setInsecure()`。

两个 GTS 证书站点使用同一 Mozilla/certifi 信任来源的完整根证书 PEM，以兼容旧
ESP32 bundle 验证回调；可通过 tools/build_fx_roots.py 重新生成。
网络任务以后台优先级运行，TLS/响应读取让出 CPU，保留看门狗保护。

## 光敏与背灯接线

本工程按 ESP32-2432S028R 的参考接线适配：光敏电阻 GPIO34（ADC1），板载 RGB
灯红/绿/蓝分别为 GPIO4/16/17，低电平点亮，并非 WS2812B 数据串行驱动。
背灯 PWM 通道 0/1/2；背光继续使用通道 7，避免频率互相影响。
参考：[CYD 维护者引脚表](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/PINS.md)。

自动亮度默认关闭，提供暗/亮两次原始 ADC 采样，允许两种变化方向，差值至少 100；
原始值不是 lux。环境光做低通滤波，输出渐变并严格限制在用户设定上下限。
手动预览 30 秒，不写 NVS；点击保存后持久化。实际遮挡感应测试待用户方便时完成。
系统控制存于 cyd/ui2 的 system 对象，共用动画存于 animation 对象；旧逐时区特效
以第一个时区迁移，原颜色保留。旧列表超过三项会保留前三项并在后台提示。

## 工程结构与构建

后台分为系统、时钟、天气、比特币、股票五个区域。中英文选择立即预览网页，
保存后同步屏幕；旋转开关立即保存。446 个 IANA 时区及北京别名支持搜索、地区筛选和排序，
显示当前缩写及 UTC 偏移。翻译字典位于 `web/locales/`，生成工具供网页与固件共用。
旧版三个时区及行情配置自动迁移；新时区列表以 IANA ID 存储。
北京显示别名为 `Asia/Beijing`，底层采用官方 `Asia/Shanghai` 规则；
目录的 `ianaId` 字段指向实际规则，不影响已有上海设置。
天气设置支持城市显示名称、搜索替换、增删、排序与统一 C/F 单位；旧单城设置自动迁移。
每个城市独立缓存、重试，排序按经纬度保留缓存，网络请求依次执行。

- `src/main.cpp`：屏幕、触摸、BOOT、时区与后台路由。
- `src/tracker.cpp` / `.h`：配置、线程安全缓存、网络任务及 JSON 状态。
- `src/tracker_ui.h`：天气/BTC/股票绘制。
- `src/quote_parser.h`：独立的美股报价解析与股票代码校验。
- `web/`：响应式后台、翻译字典与 Lucide 图标。
- `src/zones.h`：IANA 2026f 转换数据与 CLDR 名称。
- `src/controls.h`：按键手势与菜单导航，可在主机上测试。
- `certs/x509_crt_bundle`：用 Espressif 官方工具、Python certifi CA 集生成的信任包。

```sh
python3 tools/build_zones.py
python3 tools/build_web_assets.py
python3 tools/build_menu.py
tools/flash.sh cyd_ili9341 build
```

ESP-IDF 与库版本固定在 `tools/idf_setup.sh`。证书包如需更新，在 `certs/` 中执行：

已提交生成后的头文件，普通编译无需重新生成。时区生成工具需要 Babel 和
`/tmp/cyd-tz-2026f/` 下的官方 zone.tab 与编译后的 zoneinfo；菜单生成需要 Pillow、resvg_py。
Lucide 图标许可证位于 `assets/LICENSE-Lucide`。

```sh
python ../tools/gen_crt_bundle.py --input /path/to/certifi/cacert.pem --quiet
```

生成工具来自 Espressif ESP-IDF v4.4.7，文件保留上游许可证；CA 集来源于 certifi/Mozilla。
该工程是 ESP-IDF + Arduino 组件工程，并非单一 Arduino IDE ino 文件。
发布包由 `tools/release.sh` 生成在 `build/`。

报价解析测试（在项目根目录执行）：

```sh
c++ -std=c++17 -Wall -Wextra -pedantic arduino/tests/quote_parser_test.cpp -o /tmp/cyd_quote_parser_test
/tmp/cyd_quote_parser_test
```

样本 `tests/fixtures/tencent_quotes.bin` 是 2026-11-02 获取的四只默认股票 GBK 原始响应；
解析只使用 ASCII 代码、价格和时间，不把 GBK 公司名作为 UTF-8 显示。

## 配网与回退

无已保存网络或连接失败时，设备开放 `CYD-Setup`，访问 `http://192.168.4.1/` 配网。
长按 BOOT 满 5 秒后松开清除已存 Wi-Fi。热点暂不提供 DNS captive portal。
后台密码认证、OTA、CPU/FPS 统计和完整历史走势图未实现。
时间范围受 Arduino 核心 time_t 限制，不能据时区文件推断 2038 年以后可用。

首次 Arduino 烧录前完整 Flash：`../mpy_lvgl/before_arduino_flash_20261102.bin`，
4 MB，SHA-256 记录位于同名 `.bin.json`。回退会覆盖整个 Flash：

```sh
python -m esptool --chip esp32 --port /dev/cu.usbserial-3140 --baud 230400 write-flash 0x0 ../mpy_lvgl/before_arduino_flash_20261102.bin
```

本次新增数据功能前的源代码、固件位于 `../backups/arduino_before_trackers_20261102/`。

来源文档：[Open-Meteo](https://open-meteo.com/en/docs)、
[地点搜索](https://open-meteo.com/en/docs/geocoding-api)、
[Binance 公共行情](https://github.com/binance/binance-spot-api-docs/blob/master/faqs/market_data_only.md)、
[腾讯报价入口](https://qt.gtimg.cn/q=usTSLA,usNIO,usBABA,usDIDIY)。

## Oriel revision — 2026-11-02

Oriel (小窗): a small window on your desk. (Formerly CWBSM = Clock, Weather, Bitcoin, Stock, Multi-Factor Authentication; renamed in v3.2.0.)
The local control panel supports English (factory default), Chinese, German,
French, Japanese and Korean. System contains General, Display & power,
Schedule, Rear lighting, Wi-Fi and Maintenance tabs. System controls save
immediately (sliders are debounced); other forms retain explicit Save actions.
Weather search defaults to the language's country and offers CA/CN/US/DE/FR/JP/KR/all.

The default orientation has USB on the left and the light sensor upper right.
The old saved rotation flag is inverted on migration (`layoutVersion: 2`) to
preserve the screen's physical orientation. Existing cities, currencies, stock
symbols and system preferences remain intact. Factory profiles use Vancouver,
Beijing and New York; BTC USD/CAD/CNY. `assets/factory_defaults.json` captures
this release's approved system baseline. New AP name: `Oriel-setup`.

Touch left/right thirds to navigate all application pages; center opens the menu.
The purple shield at the menu center opens MFA. BOOT single-click cycles five
apps, double-click rotates, hold 5 seconds clears only Wi-Fi. Menu timeout is
5 seconds. Sleep consumes the first touch to wake. Inactivity sleep is disabled
or 30–3600 seconds; explicit Wake temporarily overrides sleep for one minute.
MFA accounts do not auto-page.

### MFA

TOTP supports up to 10 accounts, SHA1/SHA256/SHA512, 6/8 digits and 30/60 seconds.
A six-digit PIN protects screen display and browser management. Screen locks on
leaving MFA, screen-off or 2 minutes of inactivity. The locked keypad has its own
top-right Menu button. Codes require recent successful NTP synchronization.

Browser manual Base32, otpauth TOTP links and locally decoded QR images are
supported. PIN derives AES-256 key with PBKDF2-HMAC-SHA256, random 128-bit salt,
20,000 iterations. SJCL AES-GCM encrypts account JSON in the browser; ESP32 stores
ciphertext, a separate HMAC verifier and random IV/tag. Physical PIN entry uses
mbedTLS to decrypt locally. Authentication uses a one-use 60-second challenge,
HMAC proof and 5-minute session; repeated failures are delayed. Plaintext secrets
and PINs are not sent through the APIs or returned in status. Browser memory is
cleared on lock; recovery codes must be kept separately.

Use the HTTP control panel on a trusted network. This design does not provide
secure-element protection, flash encryption, TLS for the control panel, or a
strong password's resistance to offline PIN guessing. QR decoding stays local.
Reboot preserves settings/vault; factory Reset requires confirmation text ORIEL
and an MFA management session when configured. Reset is destructive and is not
invoked by automated device tests.

Build fonts with `tools/build_ui_fonts.py` using official Noto CJK JP/KR regular
OTF files in `/tmp`. Embedded subsets cover display UI, localized time-zone names
and standard Korean syllables; uncommon custom characters may be unavailable.
OFL, Lucide, SJCL and jsQR licenses are included in assets/web/vendor.

Validation: `tests/totp_test.cpp` contains public RFC 6238 vectors.
`tests/device_oriel_check.py` exercises only a public synthetic vault when MFA
is initially unconfigured, checks encrypted persistence across reboot and removes
its test vault. Existing user vaults are never overwritten by that test.
