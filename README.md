# i.MX6ULL 板级外设控制与事件采集（C / ARM Linux）

在正点原子 ALPHA 开发板（i.MX6ULL, Cortex-A7）上做的一组 Linux 应用层实验：
通过 sysfs 与设备节点控制外设、采集输入事件，并用交叉编译 + tftp 部署到目标板。

## 环境

- 目标板：i.MX6ULL（Cortex-A7, ARMv7-A, NEON, hard-float）
- 交叉工具链：`arm-linux-gnueabihf-gcc`（Linaro GCC 4.9-2017.01 / 4.9.4）
- 部署：网线直连 + tftpd64，PC 192.168.1.10 ↔ 板子 192.168.1.50
- 调试：gdbserver + GDB 远程调试

## 编译

```sh
make                 # 本地 x86 编译（快速验证语法与逻辑）
make arm             # 交叉编译，带 -static，产物可直接上板
make clean
```

`make arm` 沿用 `-static -march=armv7-a -mfpu=neon -mfloat-abi=hard`，
静态链接是为了避免板端缺少 `/lib/ld-linux-armhf.so.3` 时出现 `not found`。

## 上板

```sh
cp star_tracker <tftpboot>/     # 或对应 demo 的产物
# 板端：
tftp -g -r star_tracker 192.168.1.10
chmod +x star_tracker
./star_tracker
file star_tracker               # 应显示 ARM, EABI5, statically linked
```

## 各 demo 说明

| 文件 | 做什么 | 解决过的具体问题 |
|---|---|---|
| `led.c` | 操作 `/sys/class/leds/sys-led/{trigger,brightness}` 控制 LED | sysfs 属性要写字符串，直接用 `write()` 而非标准 IO |
| `gpio.c` | `/sys/class/gpio/export` → `direction` → `value`，`poll()` 等待边沿事件 | 用 `poll()` 把轮询改成事件驱动，避免忙等占 CPU |
| `input.c` / `input_read.c` | 打开 `/dev/input/eventX`，读 `struct input_event`，打印 `type/code/value` | 阻塞读 vs 非阻塞读、事件结构的解析与对齐 |
| `star_tracker.c` | PGM P5 图像解析、背景估计、8 连通域标记、高斯拟合定位星点 | ~540 行 C99，分阶段计时、静态链接、无外部依赖 |

## 踩坑记录

- 板端 `not found`：动态链接解释器缺失，改为 `-static`。
- `poll()` 超时与 `value` 读取顺序：先 `lseek(fd, 0, SEEK_SET)` 再 `read()`。
- `struct input_event` 含 `timeval`，注意 32 位目标板上的结构体布局。

## 对应能力点

C 语言 / Linux 系统编程（open-read-write、poll）、ARM Linux 板级 sysfs、
input 子系统、交叉编译与远程调试、Makefile 工程化。
