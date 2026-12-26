CROSS ?=
CC = $(CROSS)gcc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra
LDLIBS = -lm

TARGETS = led gpio input input_read star_tracker serial_port server client

.PHONY: all arm clean

all: $(TARGETS)

%: %.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

# 板端交叉编译：先 clean 避免 x86 产物被 make 当作已最新
# 用法：make arm   （等价于 build_arm.sh 的 -static 策略）
arm: clean
	$(MAKE) CROSS=arm-linux-gnueabihf- \
	        CFLAGS="-O2 -std=c99 -Wall -Wextra -static -march=armv7-a -mfpu=neon -mfloat-abi=hard"

clean:
	rm -f $(TARGETS)
