# 一二布布：ESP32-S3 AMOLED 2.16 桌面应用

这是为 **Waveshare ESP32-S3-Touch-AMOLED-2.16** 制作的可修改固件。桌面基于微雪公开的
`03_esp-brookesia` 示例，包含 `Yier Bubu` 和示例自带的 `Squareline` 两个应用。它不是
微雪的完整出厂固件，出厂桌面中的其他应用不会随此固件保留。

一二布布的角色、键盘与鼠标绘制及动作状态机复用本机已有的板端移植代码；动画素材来自
本机安装的 YIERBUBU 桌面应用。点画面中的键盘可触发动作；拖动角色头部可揉头；快速双击
画面空白处可切换角色；通过底部导航返回桌面。角色空闲时会播放动作。

首次打开应用时，设备启动 `YierBubu-xxxx` BLE 服务，服务会保持到设备重启，动作只在应用打开时处理。
运行 `mac/pet_bridge.py` 可把 Mac 的键盘活动计数传给板子；默认模式只使用系统活动计数。
`--tap` 模式会读取并发送具体的物理按键和鼠标事件，以驱动对应位置的动作，需要 macOS
输入监控权限；脚本不记录按键内容。BLE 写入需要配对加密，使用无显示/输入的 Just Works
配对方式，没有抵御主动中间人攻击的身份验证。

## 本机使用

```sh
python3 -m pip install -r mac/requirements.txt
python3 mac/pet_bridge.py
# 逐键与鼠标联动（需要输入监控权限）：
python3 mac/pet_bridge.py --tap
```

蓝牙发送的数据仅用于角色动作，板端不把按键写入持久存储。停止脚本即可停止传输。

## 构建

测试使用 ESP-IDF **v5.5.4**，微雪仓库提交
`4608af93877ae11e9609d49efce1d3500a3f4788` 中的
`examples/esp-idf/03_esp-brookesia`；其两个本地组件通过环境变量引用。微雪 BSP 固定为
`2.0.1`，副本位于 `components/waveshare__esp32_s3_touch_amoled_2_16`。该副本将屏幕的
两块刷新缓冲改为每块 20 行的内部 RAM，避免蓝牙启动后因临时 DMA 缓冲分配失败而卡屏。
87 个键位、鼠标的九个位置、揉头以及本地已有的空闲和切换动画在 Mac 上预先渲染为
480×480 的压缩帧，板端解压后以原生分辨率显示。切换和空闲动画采用本地捕获的更多帧；
受原始捕获帧率和屏幕刷新速度限制，仍可能低于电脑端。
克隆仓库后还需要本机自备的 `assets/assets.bin` 和原始捕获帧目录。它们不在 GitHub 仓库中，单独克隆本仓库不能生成完整资源。请仅使用自己有权使用的素材。

例如先解压微雪源码并准备上述素材，然后：

```sh
export WAVESHARE_BROOKESIA_EXAMPLE=/path/to/ESP32-S3-Touch-AMOLED-2.16/examples/esp-idf/03_esp-brookesia
. /path/to/esp-idf/export.sh
export YIERBUBU_CAPTURE_DIR=/path/to/board_apps/assets/idle
export YIER_SOURCE_ASSETS="$YIERBUBU_CAPTURE_DIR"
python3 -m pip install Pillow NumPy
python3 tools/build_aod_portraits.py
sh tools/build-fast-frames.sh
idf.py build
sh tests/run-host.sh
```

生成的固件使用 `partitions.csv`；动画资源文件 `assets/assets.bin` 在本机单独保存，
不会随 Git 提交。它的大小和帧偏移由 `tests/assets_check.cpp` 校验。编译产物为
`build/bootloader/bootloader.bin`、`build/partition_table/partition-table.bin` 和
`build/yierbubu_brookesia.bin`。本机生成的高清动画资源 `assets/fast_frames_hd.bin`
写入资源分区 `0x410000`，覆盖板上的旧资源，但不修改电脑上的 `assets/assets.bin` 和旧版
`assets/fast_frames.bin`。高清资源从本地素材生成，不随 Git 提交；生成工具需要 Python 的
Pillow 和 NumPy。只更新现有桌面固件时，可用：

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x10000 build/yierbubu_brookesia.bin 0x410000 assets/fast_frames_hd.bin
```

首次从其他固件安装时，需要写入匹配的 bootloader、分区表、应用和资源。`idf.py -p /dev/cu.usbmodem1101 flash` 写入当前工程的 bootloader、分区表和应用，然后用以下命令写入资源分区：

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x410000 assets/fast_frames_hd.bin
```

端口名按实际设备修改。更换分区表会改变板上已有数据的解释方式，旧 NVS 可能不兼容；保留需要的数据并在必要时单独处理 NVS，不要混用不同版本的分区表。

## 恢复微雪出厂固件

本机 `assets/waveshare-factory-recovery.bin` 是微雪官方 2026-10-30 完整恢复镜像，
SHA-256：`9cde9793955cb26dcc1d92c83b3090afc5f15f75ee8dcd077e2d0ecd481cd5ac`。
该文件被忽略于 Git；也可从[微雪官方页面](https://hub.waveshare.net/projects/WS-QJXX276D?device=ESP32-S3-Touch-AMOLED-2.16)获取。
恢复它会覆盖本固件和板上的配置：

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --erase-all 0x0 assets/waveshare-factory-recovery.bin
```

若无法自动连接，请关机后按住 BOOT 再接入 USB，进入下载模式。恢复镜像不包含更换固件前
的个人配置备份。

## 来源

- [RedIce007/YIERBUBU](https://github.com/RedIce007/YIERBUBU)，MIT 许可证见 `LICENSE.YIERBUBU`。
- [微雪 2.16 板卡示例](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16)，
  Brookesia 核心与示例来自对应仓库。
- 一二布布角色素材归原权利人所有，本地素材仅供个人使用，不应作为 MIT 代码再分发。

待机时钟：键盘、鼠标和屏幕触摸连续 20 分钟没有活动后，屏幕转为低亮度黑底时钟；再次操作会唤醒。Mac 桥接程序会定期同步本地时间，更新固件后需要重启桥接服务才能启用时间同步。首次构建或原始角色素材更新后，请先运行 `python3 tools/build_aod_portraits.py` 生成本地头像；默认从同级 `board-projects/board_apps/assets/idle` 读取原始素材，也可通过 `YIER_SOURCE_ASSETS` 指定目录。生成的头像文件不加入版本库。

自动旋转依赖板载 QMI8658。首次打开应用时，将设备按原来画面正向的方向竖直放稳数秒，作为保存的基准；平放或晃动时保持原方向。最近一次方向映射修正已编译并写入，但四个方向、触摸与待机画面的完整实机验证仍待完成。
