CROSS ?= mipsel-linux-gnu-
CC := $(shell command -v $(CROSS)gcc 2>/dev/null || command -v $(CROSS)gcc-14 2>/dev/null || command -v $(CROSS)gcc-12 2>/dev/null || echo $(CROSS)gcc)
OBJCOPY := $(CROSS)objcopy
PYTHON := python3

CFLAGS := -march=r3000 -mabi=32 -mfp32 -mno-abicalls -fno-pic -fno-pie -G0 \
          -ffreestanding -nostdlib -O2 -Wall -Wextra -Werror

SRCS := crt0.S main.c cdrom.c mdec_hw.c spu.c
TARGET := PLAYER.EXE

all: $(TARGET)

player.elf: $(SRCS) psx.ld psx_hw.h
	$(CC) $(CFLAGS) -Wl,-no-pie -Wl,-T,psx.ld $(SRCS) -o $@

player.bin: player.elf
	$(OBJCOPY) -O binary $< $@

$(TARGET): player.elf player.bin elf2psexe.py
	$(PYTHON) elf2psexe.py player.elf player.bin $@

clean:
	rm -f player.elf player.bin $(TARGET)

.PHONY: all clean
