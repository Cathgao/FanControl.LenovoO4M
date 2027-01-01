#!/usr/bin/env python3
"""
Extracts authentic Lenovo Legion T5-26AMR5 OEM UEFI UI assets from O4MKT2EA.ROM
(strictly READ-ONLY) and builds uefi/build/oem_assets.h matching BOTH real BIOS
photos:
  - Page 1: Easy Mode / Home (fv_jpg_00_1920x1080.jpg dark halftone + LEGION hero)
  - Page 2: Advanced Setup (cool light-grey #F1F1F2 sidebar + #FFFFFF panel +
            #0A56A6 deep Lenovo blue + real 7 sidebar icons + blue LEGION logo)

Includes an anti-aliased Microsoft YaHei (msyh.ttc) ASCII + subset CJK font.
"""

from __future__ import annotations

import io
import lzma
import pathlib
import re
import struct
import uuid
from typing import Dict, List, Tuple

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
ROM_PATH = ROOT / "O4MJY2EUSA" / "O4MKT2EA.ROM"
OUT_H = ROOT / "uefi" / "build" / "oem_assets.h"

CJK_CHARS = (
    "主菜单设备高级电源安全启动退出"
    "自定义风扇曲线系统概述时间和日期"
    "返回主页帮助切换通道选择控制点"
    "占空比温度保存恢复默认已禁用"
    "线性阶梯插值降温滞后滤波高温保护"
    "前置后置顶部散热器模式安静平衡性能全速"
    "确定改变退出至有效无效校验码"
    "中文简体图形语言菜单显示模式"
    "状态运行预览未检测原厂补丁"
    "版本嵌入控制程序机箱传感器"
    "型号和编码商标识别信息生成装授权"
    "下与交到参发失并应拖拽持接提支数盘调败过连键鼠"
    "：·（），。→←↑↓°！"
)


def extract_fv_dec(rom_path: pathlib.Path) -> bytes:
    rom = rom_path.read_bytes()
    fv_main = rom[0xA51000:0xEF0000]
    g9e = uuid.UUID("9e21fd93-9c72-4c15-8c4b-e77f1db2d792").bytes_le
    idx = fv_main.find(g9e)
    doff = struct.unpack_from("<H", fv_main, idx + 24 + 20)[0]
    return lzma.decompress(fv_main[idx + 24 + doff :])


def extract_jpgs(dec: bytes) -> List[bytes]:
    out = []
    pos = 0
    while True:
        i = dec.find(b"\xff\xd8\xff", pos)
        if i == -1:
            break
        if i + 4 < len(dec) and dec[i + 3] in (0xE0, 0xE1, 0xDB, 0xEE):
            end = dec.find(b"\xff\xd9", i + 4, i + 2_000_000)
            if end != -1 and end - i > 2000:
                blob = dec[i : end + 2]
                m = re.search(rb"\xff[\xc0\xc2]\x00\x11\x08(..)(..)", blob)
                if m:
                    h, w = struct.unpack(">HH", m.group(1) + m.group(2))
                    if 32 <= w <= 3840 and 32 <= h <= 2160:
                        out.append(blob)
        pos = i + 4
    return out


def extract_pngs(dec: bytes) -> List[bytes]:
    out = []
    pos = 0
    while True:
        i = dec.find(b"\x89PNG\r\n\x1a\n", pos)
        if i == -1:
            break
        end = dec.find(b"IEND\xaeB`\x82", i)
        if end != -1 and end - i < 2_000_000:
            blob = dec[i : end + 8]
            if len(blob) >= 24 and blob[12:16] == b"IHDR":
                w, h = struct.unpack(">II", blob[16:24])
                if 16 <= w <= 3840 and 16 <= h <= 2160:
                    out.append(blob)
        pos = i + 8
    return out


def img_to_rgb565(im: Image.Image) -> List[int]:
    return [((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3) for (r, g, b) in im.convert("RGB").getdata()]


def img_to_argb_u32(im: Image.Image) -> List[str]:
    return [f"0x{(a<<24)|(r<<16)|(g<<8)|b:08X}u" for (r, g, b, a) in im.convert("RGBA").getdata()]


def fmt_c_array(name: str, ctype: str, vals: List[int], per_line: int = 16) -> str:
    lines = [f"static const {ctype} {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), per_line):
        chunk = ", ".join(f"0x{v:02X}" if ctype == "uint8_t" else str(v) for v in vals[i : i + per_line])
        lines.append(f"  {chunk},")
    lines.append("};")
    return "\n".join(lines)


def fmt_u32_array(name: str, vals: List[str], per_line: int = 8) -> str:
    lines = [f"static const uint32_t {name}[{len(vals)}] = {{"]
    for i in range(0, len(vals), per_line):
        lines.append("  " + ", ".join(vals[i : i + per_line]) + ",")
    lines.append("};")
    return "\n".join(lines)


def find_cjk_font(size: int) -> ImageFont.FreeTypeFont:
    candidates = [
        "/mnt/c/Windows/Fonts/msyh.ttc",
        r"C:\Windows\Fonts\msyh.ttc",
        "/mnt/c/Windows/Fonts/simhei.ttf",
        r"C:\Windows\Fonts\simhei.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    ]
    for p in candidates:
        if pathlib.Path(p).exists():
            return ImageFont.truetype(p, size)
    raise FileNotFoundError("No usable TTF/TTC font found")


def find_cjk_bold_font(size: int) -> ImageFont.FreeTypeFont:
    candidates = [
        "/mnt/c/Windows/Fonts/msyhbd.ttc",
        r"C:\Windows\Fonts\msyhbd.ttc",
        "/mnt/c/Windows/Fonts/msyh.ttc",
        r"C:\Windows\Fonts\msyh.ttc",
    ]
    for p in candidates:
        if pathlib.Path(p).exists():
            return ImageFont.truetype(p, size)
    return find_cjk_font(size)


def build_subset_font(name: str, chars: List[str], font: ImageFont.FreeTypeFont, h: int) -> Tuple[str, str]:
    """Packs tight variable-width 8-bit alpha glyphs for ASCII + CJK subset."""
    atlas: List[int] = []
    entries: List[str] = []
    for ch in chars:
        cp = ord(ch)
        if ch == " ":
            adv = max(4, h // 4)
            entries.append(f"  {{ 0x{cp:04X}u, {len(atlas)}u, 0, {h}, {adv} }},")
            continue
        tmp = Image.new("L", (h * 2, h + 6), 0)
        dr = ImageDraw.Draw(tmp)
        dr.text((1, 0), ch, fill=255, font=font)
        # Measure width via textlength
        adv = max(4, int(round(dr.textlength(ch, font=font))))
        gw = min(h * 2, adv + 2)
        crop = tmp.crop((0, 0, gw, h))
        off = len(atlas)
        atlas.extend(list(crop.getdata()))
        entries.append(f"  {{ 0x{cp:04X}u, {off}u, {gw}, {h}, {adv} }},")
    # Sort by codepoint for binary search in C
    pairs = sorted(zip([ord(c) for c in chars], entries), key=lambda x: x[0])
    tbl = [f"static const OemGlyph {name}_GLYPHS[{len(pairs)}] = {{"]
    tbl.extend(e for _, e in pairs)
    tbl.append("};")
    tbl.append(f"#define {name}_COUNT {len(pairs)}")
    tbl.append(f"#define {name}_H {h}")
    return "\n".join(tbl), fmt_c_array(f"{name}_ALPHA", "uint8_t", atlas, 24)


def main() -> None:
    dec = extract_fv_dec(ROM_PATH)
    jpgs = extract_jpgs(dec)
    pngs = extract_pngs(dec)

    def load_png(idx: int, size: Tuple[int, int] | None = None) -> Image.Image:
        im = Image.open(io.BytesIO(pngs[idx])).convert("RGBA")
        if size is not None:
            im = im.resize(size, Image.Resampling.LANCZOS)
        return im

    # 1. Page 1 wallpaper: fv_jpg_00_1920x1080.jpg -> 640x400 RGB565 (16:10 crop fits OVMF 1280x800 cleanly)
    bg_full = Image.open(io.BytesIO(jpgs[0])).convert("RGB")
    tw = int(bg_full.height * 16 / 10)
    x0 = (bg_full.width - tw) // 2
    bg_crop = bg_full.crop((x0, 0, x0 + tw, bg_full.height)).resize((640, 400), Image.Resampling.LANCZOS)

    # 2. Logos & Icons (exact indices verified from sheet_adv_00_59 + sheet_misc_60_134!)
    logo_hero = load_png(135, (280, 56))   # White+blue LEGION hero wordmark (Photo 1)
    logo_blue = load_png(151, (86, 17))    # Blue LEGION sidebar wordmark (Photo 2)

    ic_quiet = load_png(141, (54, 54))
    ic_bal   = load_png(139, (54, 54))
    ic_perf  = load_png(143, (54, 54))
    ic_full  = load_png(137, (54, 54))

    ic_cpu   = load_png(129, (20, 20))
    ic_gpu   = load_png(130, (20, 20))
    ic_info  = load_png(131, (20, 20))
    ic_sn    = load_png(132, (20, 20))
    ic_exit  = load_png(133, (16, 16))
    ic_chev  = load_png(102, (16, 16))
    ic_ro    = load_png(147, (16, 16))
    ic_ri    = load_png(149, (16, 16))

    # 7 sidebar icons in Photo 2's EXACT order:
    # 主菜单(71/73), 设备(79/81), 高级菜单(75/77), 电源菜单(95/97), 安全菜单(83/85), 启动菜单(87/89), 退出菜单(91/93)
    sb_pairs = [(71, 73), (79, 81), (75, 77), (95, 97), (83, 85), (87, 89), (91, 93)]
    sb_off = [img_to_argb_u32(load_png(a, (22, 22))) for a, _ in sb_pairs]
    sb_on  = [img_to_argb_u32(load_png(b, (22, 22))) for _, b in sb_pairs]

    # 3. Subset ASCII + CJK anti-aliased Microsoft YaHei fonts
    uniq_chars = sorted(set([chr(c) for c in range(32, 127)] + list(CJK_CHARS)))
    f_body_tbl, f_body_alpha = build_subset_font("OEM_FONT", uniq_chars, find_cjk_font(15), 20)
    f_bold_tbl, f_bold_alpha = build_subset_font("OEM_BFONT", uniq_chars, find_cjk_bold_font(16), 22)

    OUT_H.parent.mkdir(parents=True, exist_ok=True)
    parts = [
        "/* Auto-generated from O4MKT2EA.ROM by tools/gen_oem_theme.py — DO NOT COMMIT */",
        "#ifndef _OEM_ASSETS_H_",
        "#define _OEM_ASSETS_H_",
        "#include <stdint.h>",
        "typedef struct { uint32_t cp; uint32_t off; uint8_t w; uint8_t h; uint8_t adv; } OemGlyph;",
        "#define OEM_BG_W 640",
        "#define OEM_BG_H 400",
        "#define OEM_LOGO_HERO_W 280",
        "#define OEM_LOGO_HERO_H 56",
        "#define OEM_LOGO_BLUE_W 86",
        "#define OEM_LOGO_BLUE_H 17",
        "#define OEM_MODE_IC_SZ 54",
        "#define OEM_SM_IC_SZ 20",
        "#define OEM_XS_IC_SZ 16",
        "#define OEM_SB_IC_SZ 22",
        fmt_c_array("OEM_BG_RGB565", "uint16_t", img_to_rgb565(bg_crop), 16),
        fmt_u32_array("OEM_LOGO_HERO", img_to_argb_u32(logo_hero), 8),
        fmt_u32_array("OEM_LOGO_BLUE", img_to_argb_u32(logo_blue), 8),
        fmt_u32_array("OEM_IC_QUIET", img_to_argb_u32(ic_quiet), 8),
        fmt_u32_array("OEM_IC_BAL",   img_to_argb_u32(ic_bal), 8),
        fmt_u32_array("OEM_IC_PERF",  img_to_argb_u32(ic_perf), 8),
        fmt_u32_array("OEM_IC_FULL",  img_to_argb_u32(ic_full), 8),
        fmt_u32_array("OEM_IC_CPU",   img_to_argb_u32(ic_cpu), 8),
        fmt_u32_array("OEM_IC_GPU",   img_to_argb_u32(ic_gpu), 8),
        fmt_u32_array("OEM_IC_INFO",  img_to_argb_u32(ic_info), 8),
        fmt_u32_array("OEM_IC_SN",    img_to_argb_u32(ic_sn), 8),
        fmt_u32_array("OEM_IC_EXIT",  img_to_argb_u32(ic_exit), 8),
        fmt_u32_array("OEM_IC_CHEV",  img_to_argb_u32(ic_chev), 8),
        fmt_u32_array("OEM_IC_ROFF",  img_to_argb_u32(ic_ro), 8),
        fmt_u32_array("OEM_IC_RON",   img_to_argb_u32(ic_ri), 8),
    ]
    for i in range(7):
        parts.append(fmt_u32_array(f"OEM_SB_OFF_{i}", sb_off[i], 8))
        parts.append(fmt_u32_array(f"OEM_SB_ON_{i}",  sb_on[i], 8))
    parts += [
        "static const uint32_t *const OEM_SB_OFF[7] = { OEM_SB_OFF_0, OEM_SB_OFF_1, OEM_SB_OFF_2, OEM_SB_OFF_3, OEM_SB_OFF_4, OEM_SB_OFF_5, OEM_SB_OFF_6 };",
        "static const uint32_t *const OEM_SB_ON[7]  = { OEM_SB_ON_0,  OEM_SB_ON_1,  OEM_SB_ON_2,  OEM_SB_ON_3,  OEM_SB_ON_4,  OEM_SB_ON_5,  OEM_SB_ON_6 };",
        f_body_tbl,
        f_body_alpha,
        f_bold_tbl,
        f_bold_alpha,
        "#endif",
        "",
    ]
    OUT_H.write_text("\n".join(parts))
    print(f"Generated {OUT_H} ({OUT_H.stat().st_size:,} bytes) | glyphs={len(uniq_chars)}")


if __name__ == "__main__":
    main()
