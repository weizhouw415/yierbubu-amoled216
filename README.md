# 一二布布 AMOLED 桌面伙伴

在 [Waveshare ESP32-S3-Touch-AMOLED-2.16](https://www.waveshare.com/esp32-s3-touch-amoled-2.16.htm) 上运行的一二布布桌面应用。板子可以独立播放角色动画和响应触摸，也可以通过低功耗蓝牙（BLE）接收 Mac 的键鼠活动，让桌面角色一起工作。

> **公开仓库使用前须知：**本仓库包含固件、Mac 桥接脚本和资源生成工具，但不包含角色素材、`assets/assets.bin`、原始动画捕获帧或已编译固件。完整构建需要自行准备与本项目匹配、且有权使用的素材。仅克隆仓库不能生成完整可用的固件；仓库目前也没有可直接下载的 Mac 安装包。

## 效果与操作

![角色键盘互动的模拟渲染动画](docs/images/typing-preview.gif)

上图由项目的主机侧绘制代码生成，展示角色与键盘的互动；它是模拟预览，并非开发板实拍。实际固件使用捕获帧资源，角色细节、动作和流畅度可能不同。[查看静态预览](docs/images/render-preview.png)。

| 场景 | 看到的效果 | 如何使用 |
| --- | --- | --- |
| 桌面互动 | 一二或布布坐在桌前，空闲时播放不同动作 | 打开板子上的 `Yier Bubu` 应用 |
| 触摸互动 | 键盘按下时角色作出反应；拖动头部可以揉头 | 点击画面中的键盘，或拖动角色头部 |
| 切换角色 | 一二和布布之间播放切换动画 | 快速双击画面空白处 |
| Mac 联动 | 电脑键盘活动驱动角色动作；逐键模式还可同步按键位置和鼠标动作 | 在 Mac 上运行下方的桥接脚本 |
| 待机时钟 | 连续 20 分钟没有活动后显示低亮度黑底时钟，操作后唤醒 | 保持应用打开；时间由 Mac 桥接脚本同步 |
| 自动旋转 | 画面根据板子方向调整 | 首次打开应用时，将板子以正常观看方向竖直放稳数秒，作为保存的基准 |

动画使用预先生成的 480 × 480 压缩帧。实际流畅度受捕获帧率和屏幕刷新速度影响。自动旋转的四个方向、触摸与待机画面仍需进一步实机验证。

本项目使用微雪 `03_esp-brookesia` 示例桌面，包含 `Yier Bubu` 和示例自带的 `Squareline`。它**不是微雪完整出厂固件**，刷入后出厂桌面的其他应用不会保留。

## Mac 蓝牙连接

板子使用 BLE，首次打开 `Yier Bubu` 后广播 `YierBubu-xxxx`，服务持续到板子重启；角色动作只在应用打开时处理。新 Mac 仅连接或配对蓝牙并不会自动安装程序或传递键鼠活动，需要在 Mac 上运行桥接脚本。目前仅提供 macOS 桥接脚本，不支持 Windows 或 Linux 联动。

1. 在 Mac 上准备 Python 3 和本项目文件，在终端进入项目根目录。
2. 打开 Mac 蓝牙，并在板子上打开 `Yier Bubu` 应用。
3. 安装依赖，然后选择一种模式运行：

   ```sh
   python3 -m pip install -r mac/requirements.txt

   # 默认模式：发送键盘活动计数和空闲时间
   python3 mac/pet_bridge.py

   # 或：发送具体按键和鼠标事件，驱动对应位置的动作
   python3 mac/pet_bridge.py --tap
   ```

4. 脚本会扫描并连接板子；首次连接时如 macOS 提示配对，请按提示操作。`--tap` 模式需要在 macOS 系统设置中为运行脚本的终端授予**输入监控**权限。

脚本运行期间会在断开后尝试重新扫描连接，并定期同步 Mac 本地时间。如果附近有多块板子，可用 `python3 mac/pet_bridge.py --name YierBubu-xxxx` 指定设备名称。脚本不会随 Mac 登录自动启动；关闭终端或按 `Ctrl+C` 会停止传输。脚本未运行时，板端触摸和本地动画仍可使用，但不会接收电脑活动或同步时间。

默认模式不发送具体按键；`--tap` 模式会读取并通过蓝牙发送物理按键与鼠标事件，脚本不记录按键内容，板端不把按键写入持久存储。BLE 写入要求配对加密，但当前使用 Just Works 配对，没有抵御主动中间人攻击的身份验证。

## 从源码构建固件

以下命令以 macOS / Linux 终端为例。Mac 桥接部分仅支持 macOS。

### 1. 准备环境

- Waveshare ESP32-S3-Touch-AMOLED-2.16 开发板、支持数据传输的 USB 线，以及 16 MB Flash。
- [ESP-IDF v5.5.4](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/get-started/index.html)：按照官方说明安装 ESP32-S3 工具链。项目使用此版本测试。
- Git、Python 3、C++17 编译器和 zlib 开发库；资源生成脚本还需要 Pillow 和 NumPy。
- [微雪示例仓库](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16)，测试使用提交 `4608af93877ae11e9609d49efce1d3500a3f4788`。项目通过环境变量引用其中 `03_esp-brookesia` 的两个组件；板级支持包 BSP `2.0.1` 已包含在本仓库中。

```sh
git clone https://github.com/weizhouw415/yierbubu-amoled216.git
cd yierbubu-amoled216

git clone https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16.git ../waveshare-amoled216
git -C ../waveshare-amoled216 checkout 4608af93877ae11e9609d49efce1d3500a3f4788
export WAVESHARE_BROOKESIA_EXAMPLE="$(cd ../waveshare-amoled216/examples/esp-idf/03_esp-brookesia && pwd)"

# 按你的实际安装路径修改；每次打开新终端后需要重新加载
. /path/to/esp-idf/export.sh
python3 -m pip install Pillow NumPy
```

### 2. 准备并生成资源

需要自行提供以下与项目匹配的素材，仓库中没有可自动下载的来源：

- `assets/assets.bin`：精灵素材二进制文件，其大小和帧偏移必须与 `components/yierbubu/sprites_manifest.h` 匹配。仓库不提供从任意图片生成该文件的方法。
- 原始动画捕获帧目录：包含 `0/` 和 `1/` 角色目录及其动画子目录、`manifest.json` 和图片帧；待机头像生成还需要 `0/phone/f000.png` 和 `1/phone/f000.png`。各动画的目录与帧格式可参考 `tools/pack_capture_frames.py`。

仅使用自己有权使用的素材。将匹配的 `assets.bin` 放入项目的 `assets/` 目录，然后把下方路径替换成自己的捕获帧目录：

```sh
mkdir -p assets
# 将自备且匹配的 assets.bin 放到 assets/assets.bin
export YIERBUBU_CAPTURE_DIR=/path/to/captured/idle
export YIER_SOURCE_ASSETS="$YIERBUBU_CAPTURE_DIR"
python3 tools/build_aod_portraits.py
sh tools/build-fast-frames.sh
```

这会生成不纳入 Git 的 `components/yierbubu/aod_portraits.h` 和 `assets/fast_frames_hd.bin`。原始素材更新后应重新生成。动画资源分区容量为 `0xbf0000` 字节，打包脚本会检查生成文件是否超出容量。

### 3. 编译和检查

```sh
idf.py build
sh tests/run-host.sh
```

主机测试需要上述 `assets/assets.bin`；存在高清帧文件时还会检查高清资源包。固件输出包括 `build/bootloader/bootloader.bin`、`build/partition_table/partition-table.bin` 和 `build/yierbubu_brookesia.bin`。

### 4. 烧录

**首次安装或从其他固件切换：**本项目使用自定义分区表。烧录前备份板上需要保留的数据；更换分区表会改变原有数据的解释方式，旧 NVS 可能不兼容。以下端口是示例，请替换为实际 USB 串口。

```sh
# 烧录本项目的 bootloader、分区表和应用
idf.py -p /dev/cu.usbmodem1101 flash

# 单独烧录动画资源到 assets 分区
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x410000 assets/fast_frames_hd.bin
```

**更新已安装且使用相同分区表的本项目固件：**

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x10000 build/yierbubu_brookesia.bin 0x410000 assets/fast_frames_hd.bin
```

连接不上时，检查 USB 线和端口；也可关机后按住 BOOT 再接入 USB，进入下载模式。完成后重启板子并打开 `Yier Bubu`。Mac 端若已运行旧桥接脚本，重启脚本以启用当前版本的时间同步。

## 恢复出厂固件

可从[微雪官方页面](https://hub.waveshare.net/projects/WS-QJXX276D?device=ESP32-S3-Touch-AMOLED-2.16)获取适合该板卡的完整恢复镜像，具体烧录方式以微雪说明为准。完整恢复会覆盖本项目固件和板上配置，请先备份需要的数据。

如果使用此前验证过的完整镜像，其 SHA-256 为 `9cde9793955cb26dcc1d92c83b3090afc5f15f75ee8dcd077e2d0ecd481cd5ac`，可将其放在 `assets/waveshare-factory-recovery.bin` 并执行以下命令。**`--erase-all` 会清除整片 Flash。**

```sh
python3 -m esptool --chip esp32s3 --port /dev/cu.usbmodem1101 \
  --baud 921600 write_flash --erase-all 0x0 assets/waveshare-factory-recovery.bin
```

## 项目结构与来源

- `components/yierbubu/`：角色渲染、动画、触摸、待机与 BLE 固件。
- `components/waveshare__esp32_s3_touch_amoled_2_16/`：项目使用的微雪 BSP 副本；调整了显示缓冲，以减少 BLE 启动后的 DMA 内存压力。
- `mac/`：Mac 桥接脚本及 Python 依赖。
- `tools/`：本地素材生成和打包工具；`tests/`：主机侧检查。
- 角色和设备绘制及动作状态机基于 [RedIce007/YIERBUBU](https://github.com/RedIce007/YIERBUBU)，其 MIT 许可证见 [LICENSE.YIERBUBU](LICENSE.YIERBUBU)。微雪 BSP 许可证见其[组件目录](components/waveshare__esp32_s3_touch_amoled_2_16/LICENSE)。

一二布布角色及素材的权利归其各自权利人所有；素材不随本仓库分发。各部分代码的权利和许可证以对应文件及上游项目为准。

## 许可证

本项目自身的代码采用 MIT 许可证，全文见 [LICENSE](LICENSE)。

第三方部分另有各自的许可证，不因本项目整体授权而改变：

- `LICENSE.YIERBUBU`：角色绘制与动作状态机来自 [RedIce007/YIERBUBU](https://github.com/RedIce007/YIERBUBU)，遵循其 MIT 许可证。
- `components/waveshare__esp32_s3_touch_amoled_2_16/LICENSE`：微雪 BSP 副本的许可证。
- 一二布布角色及素材不包含在本仓库中，其权利归各自权利人所有，需自行取得授权。

[私密报告安全问题](.github/SECURITY.md)
