# ST7305 4.2" 反射式单色 TFT

驱动库 + 示例，适用于 **W420HC018MONO-12Z**（4.2 寸、300×400、ST7305、
4 线 SPI、无背光）。

代码命名和排版向 Linux 内核靠拢：用 `struct st7305` / `struct st7305_config`
而不是 typedef，驱动实例指针统一叫 `st7305`，tab 缩进、80 列、`/* */` 注释。

## 目录结构

```text
st7305/
├── lib/
│   ├── include/st7305.h   # 驱动 API
│   └── st7305.c           # 初始化、描点、局部刷新、TE 同步
├── example/
│   └── main.c             # 测试卡、进度条、FPS 基准
├── CMakeLists.txt         # st7305 静态库 + st7305_example 可执行文件
└── README.md
```

## 接线

| 屏幕 FPC | 说明 | Pico 引脚 |
| -------- | ---- | --------- |
| 1 / 5 / 12 | GND | GND |
| 4 | VCI | 3V3 |
| 6 | TE | GPIO12 |
| 7 | DC | GPIO14 |
| 8 | CS | GPIO13 |
| 9 | SCL | GPIO18（SPI0 SCK） |
| 10 | SDA / MOSI | GPIO19（SPI0 TX） |
| 11 | RESET | GPIO15 |

引脚通过 `struct st7305_config` 传入，可以改到别的 SPI / GPIO。

## 编译

```bash
cd st7305
mkdir -p build && cd build
PICO_SDK_PATH=/path/to/pico-sdk cmake .. -DPICO_BOARD=pico2   # RP2040 用 pico
make -j
```

产物：`build/st7305_example.uf2`。

USB CDC 已开启，固件运行期间可以直接自动烧录：

```bash
picotool reboot -f -u && sleep 1 && picotool load -x build/st7305_example.uf2
```

`-f` 是必须的：固件运行时会暴露 USB 串口，picotool 需要强制才会把它复位到
BOOTSEL。只有第一次烧录（板上还没有带 USB CDC 的固件时）需要手动进 BOOTSEL。

### 旋转画面

配置时加 `-DST7305_ROTATION=270` 可让两个示例都以 270° 显示。角度按逆时针
计算，支持 0°（默认）、90°、180°、270°。90° 和 270° 使用 400×300 画布。
从 `st7305` 目录编译 270° 固件：

```bash
cmake -S . -B build-270 -DPICO_BOARD=pico2 -DST7305_ROTATION=270
cmake --build build-270 -j
```

### 抖动画面对照

`build/st7305_dither_demo.uf2` 是独立的对照示例。接线相同，烧录后每 7 秒
在 A（Bayer 16×16）和 B（蓝噪声 32×32）之间切换。两张图使用同一套灰阶
渐变、色块和白底小字，便于观察规则纹和断笔。

图像已用 Linux ST7305 驱动的阈值离线转换，存为 `example/assets/` 下的
1 位图。构建时按角度选择 300×400 或 400×300 版式，每帧 15,000 字节，
位 1 表示黑色。

## 驱动 API

```c
#include "st7305.h"

static struct st7305 st7305;   /* 含 15000 字节 framebuffer，必须 static/global */

static const struct st7305_config config = {
    .spi = spi_default,
    .sck_pin = 18, .mosi_pin = 19,
    .cs_pin = 13, .dc_pin = 14, .res_pin = 15, .te_pin = 12,
    .baudrate = 30000000,
    .rotation = ST7305_ROTATION_0,
};

st7305_init(&st7305, &config);        /* SPI/GPIO/面板初始化，清屏为白色 */

st7305_clear(&st7305, false);         /* 白色背景 */
st7305_draw_pixel(&st7305, 10, 10, true);    /* true = 黑色 */
st7305_fill_rect(&st7305, 20, 20, 100, 40, true);
st7305_draw_line(&st7305, 0, 0, 299, 399, true);
st7305_draw_frame(&st7305, 0, 0, st7305_width(&st7305),
                 st7305_height(&st7305), true);

st7305_flush_dirty(&st7305);          /* 只发脏行，动画用 */
st7305_flush(&st7305);                /* 全帧 15000 字节 */

st7305_wait_te(&st7305, 100000);      /* true = 等到 TE，false = 超时 */
```

其他接口：`st7305_display_on/off()`、`st7305_sleep()`、
`st7305_set_inversion()`、`st7305_te_count()/st7305_te_take_count()/st7305_te_reset()`、
`st7305_framebuffer()`（直接访问原生 300×400 面板内存，绘图 API 会按
`config.rotation` 换算坐标）。

### TE 使用注意

- `st7305_wait_te()` 用 WFE 等待 TE 中断，不忙等；超时返回 `false`。TE 未接时
  主循环会按超时时间退化为低速循环。
- TE 引脚配置为下拉输入，TE 悬空时不会产生噪声边沿。SDK 的
  `gpio_set_irq_enabled_with_callback()` 是全局回调，所以只支持一个使用 TE 的
  驱动实例，也不要和其他使用同一 API 的代码混用。
- 局部刷新（约 433 µs）能落在 V-blank（约 1.2 ms）内；全帧写入约 5.7 ms，
  无法靠 TE 完全避免撕裂。全屏重绘时应**先绘制、再 `wait_te()`、最后 flush**，
  或者用双缓冲。
- 示例把 USB CDC 输出超时设为 2 ms（`PICO_STDIO_USB_STDOUT_TIMEOUT_US=2000`），
  宿主不读串口时不会卡住帧循环。

## 显示 RAM 结构

ST7305 手册（v0.2）§7.2.2 / §7.2.3：

- 1 bit/pixel，窗口的一行对应一对 gate line。
- 一个字节里，偶 gate line 的 4 个像素放在 bit 7/5/3/1，奇 gate line 的
  同样 4 个像素放在 bit 6/4/2/0：

```text
bit:  7   6   5   4   3   2   1   0
      x0  x0  x1  x1  x2  x2  x3  x3
      y0  y1  y0  y1  y0  y1  y0  y1
```

- `300 / 4 = 75` 字节每两行，`400 / 2 = 200` 个行对，全屏 15000 字节。
- 窗口：`CASET 0x12 .. 0x2A`（25 带 × 12 source = 300 source），
  `RASET 0x00 .. 0xC7`（200 行对 × 2 gate line = 400 line）。
- 初始化用 `0x20` 关闭显示反相，此时 RAM 位 1 为黑色、0 为白色。

注意：同尺寸的 YDP420H001-V3 用的是 ST7306，每个逻辑像素由两个 source
电极驱动，需要 30000 字节缓冲（`CASET 0x05 .. 0x36`）。W420 是 ST7305，
不要套用那套布局。

## FPS 与优化

Pico 2（RP2350）实测，SPI 请求 30 MHz、实际 25 MHz（RP2350 的 SPI 分频是偶数，
30 MHz 会落到 25 MHz）：

| 项目 | 结果 |
| ---- | ---- |
| 面板 TE 刷新率 | 34–37 Hz（`B2=0x12`，HPM 32 Hz 标称值） |
| 全帧刷新（15000 B） | 5.73 ms，约 174 fps |
| 局部刷新（15 个行对，1125 B） | 433 µs，pipeline 约 2200 fps |
| 增量描点（进度条） | 16–22 µs |
| TE 同步主循环 | 35–36 fps（等于面板刷新率） |

驱动里已做的优化：

- 描点只在字节内容真正变化时标记脏行，动画只重画变化的像素段。
- 局部刷新只发脏行（CASET 保持整行，RASET 收窄），脏行数据一次连续发送。
- `B2` 用 `0x12`（HPM 32 Hz / LPM 1 Hz）。

结论：当前瓶颈是面板自身的约 35 Hz，软件 pipeline 还有约 60 倍余量。
按 12 像素带做横向局部窗口、DMA 发送全帧可以继续省总线和功耗，但不会提高
可见 fps；`D8=0x80` 的 51 Hz 模式超出面板 HPM 16/32 Hz 规格，不建议使用。

## 初始化参数来源

- 面板初始化表：lingflux 的 `ST7305_RLCD_Demo`（W420 300×400），其中
  C0/C2/C4/C5 电压值与
  [IotaHydrae/st7305-kernel-drivers](https://github.com/IotaHydrae/st7305-kernel-drivers)
  的 `w420hc018mono_12z` 条目一致。
- 驱动 IC 手册：[ST7305 datasheet v0.2](https://files.waveshare.com/wiki/common/ST_7305_V0_2.pdf)。

## 调试提示

- 若整体反色，可把初始化里的 `0x20` 改为 `0x21`，并反转 `black` 语义
  （或调用 `st7305_set_inversion(&display, true)` 后再翻转绘制颜色）。
- 若整屏无反应：先确认 VCI 3.3V、GND、FPC 压紧，再尝试把 SPI 降到 5 MHz。
- 全帧 15000 字节，SPI 25 MHz 下一次刷新约 5.7 ms；`0x2C` 到最后一个数据
  字节之间 CS 必须保持拉低。
