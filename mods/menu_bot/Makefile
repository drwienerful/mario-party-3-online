# Builds build/mod.elf, then RecompModTool packs build/mp3_costume_swap.nrm.
# Needs clang with a MIPS backend, ld.lld, and RecompModTool from the N64Recomp commit the game pins.
BUILD_DIR := build
CC := clang
LD := ld.lld
RECOMP_MOD_TOOL ?= RecompModTool

CFLAGS := -target mips -mips2 -mabi=32 -O2 -G0 -mno-abicalls -mno-odd-spreg -mno-check-zero-division \
          -fomit-frame-pointer -ffast-math -fno-unsafe-math-optimizations -fno-builtin-memset \
          -Wall -Wextra -Wno-unused-parameter -Wno-unsupported-floating-point-opt -nostdinc -ffunction-sections -D_LANGUAGE_C -I include
LDFLAGS := -nostdlib -T mod.ld -Map $(BUILD_DIR)/mod.map --unresolved-symbols=ignore-all --emit-relocs -e 0 --no-nmagic -gc-sections

SRCS := $(wildcard src/*.c)
OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRCS))

all: $(BUILD_DIR)/mp3_costume_swap.nrm

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/mod.elf: $(OBJS) mod.ld
	$(LD) $(OBJS) $(LDFLAGS) -o $@

$(BUILD_DIR)/mp3_costume_swap.nrm: $(BUILD_DIR)/mod.elf mod.toml
	$(RECOMP_MOD_TOOL) mod.toml $(BUILD_DIR)

$(BUILD_DIR):
	mkdir -p $@

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all clean
