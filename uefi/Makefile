CC      := x86_64-w64-mingw32-gcc
PYTHON  ?= python3
CFLAGS  := -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -mno-red-zone -fno-builtin
LDFLAGS := -nostdlib -shared -Wl,--no-insert-timestamp,--image-base,0x10000000 -e efi_main -s

BUILD   := build
EFI     := $(BUILD)/BOOTX64.EFI
DXE     := $(BUILD)/O4MFanDxe.efi
ESP     := $(BUILD)/esp.img

FONT_H  := $(BUILD)/ui_font.h

.PHONY: all clean test-c test-dxe

all: inline $(EFI) $(DXE) $(BUILD)/native-test/EFI/BOOT/BOOTX64.EFI

$(FONT_H) $(BUILD)/dxe_font.h $(BUILD)/drag_font.h &: ../tools/gen_ui_font.py
	$(PYTHON) ../tools/gen_ui_font.py

$(BUILD)/o4mf_hii.h $(BUILD)/o4mf_preview.h $(BUILD)/o4mf_drag.h $(BUILD)/o4mf_popup.h $(BUILD)/o4mf_launch.h $(BUILD)/o4mf_cooling.h $(BUILD)/o4mf_inline.h &: ../tools/o4mf_hii.py
	$(PYTHON) ../tools/o4mf_hii.py

$(EFI): o4mf_gop_app.c o4mf_protocol.h $(FONT_H)
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,--subsystem,10 -o $@ o4mf_gop_app.c

DXE_DEPS := o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h o4mf_native.h $(BUILD)/dxe_font.h $(BUILD)/o4mf_hii.h
INLINE_FLAGS := -DO4MF_POPUP -DO4MF_DIRECT -DO4MF_INLINE
.PHONY: inline test-inline
inline: $(BUILD)/O4MFInlineDxe.efi
$(BUILD)/O4MFInlineDxe.efi: o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h o4mf_popup.h $(BUILD)/drag_font.h $(BUILD)/o4mf_inline.h
	$(CC) $(CFLAGS) $(LDFLAGS) $(INLINE_FLAGS) -Wl,--subsystem,11 -o $@ o4mf_gop_app.c
test-inline: inline test_o4mf_dxe.c test_o4mf_drag.h test_o4mf_popup.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin $(INLINE_FLAGS) -o $(BUILD)/test_inline.exe test_o4mf_dxe.c
	./$(BUILD)/test_inline.exe

.PHONY: cooling test-cooling
cooling: $(BUILD)/O4MFCoolingDxe.efi
$(BUILD)/O4MFCoolingDxe.efi: o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h $(BUILD)/drag_font.h $(BUILD)/o4mf_cooling.h
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_POPUP -DO4MF_COOLING -Wl,--subsystem,11 -o $@ o4mf_gop_app.c
test-cooling: cooling test_o4mf_dxe.c test_o4mf_drag.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -DO4MF_POPUP -DO4MF_COOLING -o $(BUILD)/test_cooling.exe test_o4mf_dxe.c
	./$(BUILD)/test_cooling.exe

# Private form with automatic launch on FORM_OPEN.
.PHONY: launch test-launch
launch: $(BUILD)/O4MFLaunchDxe.efi
$(BUILD)/O4MFLaunchDxe.efi: o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h $(BUILD)/drag_font.h $(BUILD)/o4mf_launch.h
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_POPUP -Wl,--subsystem,11 -o $@ o4mf_gop_app.c
test-launch: launch test_o4mf_dxe.c test_o4mf_drag.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -DO4MF_POPUP -o $(BUILD)/test_launch.exe test_o4mf_dxe.c
	./$(BUILD)/test_launch.exe

# Exercise notification filtering with a combined subscription.
.PHONY: popup test-popup
popup: $(BUILD)/O4MFPopupDxe.efi
$(BUILD)/O4MFPopupDxe.efi: o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h o4mf_popup.h $(BUILD)/drag_font.h $(BUILD)/o4mf_popup.h
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_POPUP -DO4MF_DIRECT -Wl,--subsystem,11 -o $@ o4mf_gop_app.c
test-popup: popup test_o4mf_dxe.c test_o4mf_drag.h test_o4mf_popup.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -DO4MF_POPUP -DO4MF_DIRECT -o $(BUILD)/test_popup.exe test_o4mf_dxe.c
	./$(BUILD)/test_popup.exe

.PHONY: drag test-drag
drag: $(BUILD)/O4MFDragDxe.efi
test-drag: drag test_o4mf_dxe.c test_o4mf_drag.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -DO4MF_DRAG -o $(BUILD)/test_drag.exe test_o4mf_dxe.c
	./$(BUILD)/test_drag.exe
$(BUILD)/O4MFDragDxe.efi: o4mf_gop_app.c o4mf_protocol.h o4mf_dxe.h o4mf_pane.h $(BUILD)/drag_font.h $(BUILD)/o4mf_drag.h
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_DRAG -Wl,--subsystem,11 -o $@ o4mf_gop_app.c

$(DXE): $(DXE_DEPS)
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_DXE -Wl,--subsystem,11 -o $@ o4mf_gop_app.c

$(BUILD)/native-test/EFI/BOOT/BOOTX64.EFI: $(DXE_DEPS) $(BUILD)/o4mf_preview.h
	$(PYTHON) -c "import pathlib; pathlib.Path('$(BUILD)/native-test/EFI/BOOT').mkdir(parents=True,exist_ok=True)"
	$(CC) $(CFLAGS) $(LDFLAGS) -DO4MF_DXE -DO4MF_PREVIEW -Wl,--subsystem,10 -o $@ o4mf_gop_app.c

test-dxe: test_o4mf_dxe.c test_o4mf_preview.c $(DXE_DEPS) $(BUILD)/o4mf_preview.h
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -o $(BUILD)/test_dxe.exe test_o4mf_dxe.c
	./$(BUILD)/test_dxe.exe
	gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar -fno-builtin -o $(BUILD)/test_preview.exe test_o4mf_preview.c
	./$(BUILD)/test_preview.exe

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
