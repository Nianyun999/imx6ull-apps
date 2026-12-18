# i.MX6ULL 板级外设控制与事件采集（C / ARM Linux）

在正点原子 I.MX6U-MINI 开发板（i.MX6ULL, Cortex-A7）上做的一组 Linux 应用层实验：
通过 sysfs、设备节点与 termios 控制外设、采集输入事件、收发串口数据，
并用交叉编译 + tftp 部署到目标板。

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
| `serial_port.c` | termios 串口收发（115200/8N1 可配），write 模式周期发送、read 模式 `SIGRTMIN` 异步 IO 接收 | 详见下方「串口实验」 |

## 串口实验（UART3 回环）

硬件：正点原子 I.MX6U-MINI，UART3 的 TTL 引脚在 RS485/TTL 连接跳线区（JP3）。
拔掉跳线帽断开 485 收发器，用杜邦线把 `U3_T ↔ U3_R` 短接做回环（自发自收），
`printf` 结果走调试串口 `ttymxc0` 观察，实验串口与 shell 终端互不干扰。

```sh
# 板端（实验串口 /dev/ttymxc2 = UART3）
./serial_port --dev=/dev/ttymxc2 --type=write --brate=115200 --dbit=8 --parity=N --sbit=1 &
./serial_port --dev=/dev/ttymxc2 --type=read --brate=115200 --dbit=8 --parity=N --sbit=1
# 预期：read 每秒打印 [0x11 0x22 0x33 0x44 0x55 0x66 0x77 0x88 ]
```

### 踩过的坑：8N1 被静默降级成 7N1

回环收到 `0x88` 变 `0x08`（只有 bit7=1 的字节受伤）。排查链：
`stty -a` 锁定设备实为 7N1 → md5 对比排除二进制与源码不对应 →
`cat > 文件` 绕开 hexdump 管道缓冲的假阴性（SIGTERM 下 stdio 缓冲不 flush）→
确认 cs8 下硬件传输正常 → 程序内 `tcgetattr` 回读 `c_cflag` 定位。

根因：parity 分支把 `INPCK` 写到了 `c_cflag` 上（应在 `c_iflag`）。
老式 termbits 中 `INPCK = 0000020`（bit4）恰好落在 `CSIZE` 位段（bits 4-5）内，
`&= ~INPCK` 把 CS8（0x30）削成了 CS7（0x20）。一个 flag 写错所属结构体 +
一个位值巧合重叠，配置被静默改变——用 `tcgetattr` 回读对比才定位到。

## 踩坑记录

- 板端 `not found`：动态链接解释器缺失，改为 `-static`。
- `poll()` 超时与 `value` 读取顺序：先 `lseek(fd, 0, SEEK_SET)` 再 `read()`。
- `struct input_event` 含 `timeval`，注意 32 位目标板上的结构体布局。

## 对应能力点

C 语言 / Linux 系统编程（open-read-write、poll）、ARM Linux 板级 sysfs、
input 子系统、termios 串口编程与异步 IO（SIGRTMIN）、
交叉编译与远程调试、Makefile 工程化。
