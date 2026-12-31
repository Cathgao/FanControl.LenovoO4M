CC      := x86_64-w64-mingw32-gcc
CFLAGS  := -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -mno-red-zone -fno-builtin
LDFLAGS := -nostdlib -Wl,-dll -shared -Wl,--subsystem,10 -e efi_main -s

BUILD   := build
EFI     := $(BUILD)/BOOTX64.EFI
ESP     := $(BUILD)/esp.img

ASSETS  := $(BUILD)/oem_assets.h

.PHONY: all clean test-c

all: $(EFI)

$(ASSETS): ../tools/gen_oem_theme.py
	mkdir -p $(BUILD)
	python3 ../tools/gen_oem_theme.py

$(EFI): o4mf_gop_app.c o4mf_protocol.h $(ASSETS)
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ o4mf_gop_app.c

test-c: test_o4mf_c.c o4mf_protocol.h
	mkdir -p $(BUILD)
	gcc -std=c11 -Wall -Wextra -Werror -o $(BUILD)/test_o4mf_gcc test_o4mf_c.c && ./$(BUILD)/test_o4mf_gcc
	clang -std=c11 -Wall -Wextra -Werror -o $(BUILD)/test_o4mf_clang test_o4mf_c.c && ./$(BUILD)/test_o4mf_clang

$(ESP): $(EFI)
	mkdir -p $(BUILD)
	dd if=/dev/zero of=$@ bs=1M count=40 status=none
	mkfs.vfat -F 32 -n O4MFESP $@ >/dev/null
	mmd -i $@ ::/EFI ::/EFI/BOOT
	mcopy -i $@ $(EFI) ::/EFI/BOOT/BOOTX64.EFI

clean:
	rm -rf $(BUILD)
