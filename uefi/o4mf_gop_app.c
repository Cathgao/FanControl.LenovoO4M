/** @file
  Lenovo Legion T5-26AMR5 (O4MF v1) Two-Page UEFI GOP Fan Curve Editor.

  Visually matched to BOTH real factory BIOS photos from O4MKT2EA / 90RC:
    - Page 1 (Home / Easy Mode): fv_jpg_00 halftone wallpaper, Exit pill,
      right-middle LEGION hero + 2x2 hardware grid, bottom translucent dock
      with real Intelligent Cooling icon, radio boxes, and "More Settings >".
    - Page 2 (Setup / Light-Grey + #0A56A6 Deep Lenovo Blue):
      Exact 7-item Chinese sidebar (主菜单..退出菜单), bottom-left blue LEGION
      logo, vertical & horizontal #0A56A6 dividers, 4-column footer, authentic
      主菜单 summary + native light-mode 高级菜单 自定义风扇曲线 editor!
**/

#include <stdint.h>
#include <stddef.h>
#include "o4mf_protocol.h"
#include "build/oem_assets.h"

#define EFIAPI __attribute__((ms_abi))

typedef uint64_t EFI_STATUS;
typedef uint64_t UINTN;
typedef int64_t  INTN;
typedef uint64_t UINT64;
typedef uint32_t UINT32;
typedef uint16_t UINT16;
typedef uint8_t  UINT8;
typedef uint16_t CHAR16;
typedef uint8_t  BOOLEAN;
typedef void    *EFI_HANDLE;
typedef void    *EFI_EVENT;

#define TRUE  1u
#define FALSE 0u
#define EFI_SUCCESS   0ull
#define EFI_ERROR(s)  (((INTN)(s)) < 0)
#define EfiLoaderData 2

#define EFI_VARIABLE_NON_VOLATILE       0x00000001u
#define EFI_VARIABLE_BOOTSERVICE_ACCESS 0x00000002u

#define SCAN_UP    0x01u
#define SCAN_DOWN  0x02u
#define SCAN_RIGHT 0x03u
#define SCAN_LEFT  0x04u
#define SCAN_ESC   0x17u

typedef struct { UINT32 Data1; UINT16 Data2; UINT16 Data3; UINT8 Data4[8]; } EFI_GUID;
typedef struct { UINT64 Signature; UINT32 Revision; UINT32 HeaderSize; UINT32 CRC32; UINT32 Reserved; } EFI_TABLE_HEADER;
typedef struct { UINT16 ScanCode; CHAR16 UnicodeChar; } EFI_INPUT_KEY;

typedef struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
  void *Reset;
  EFI_STATUS (EFIAPI *ReadKeyStroke)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, EFI_INPUT_KEY *Key);
  EFI_EVENT  WaitForKey;
};

typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
  void *Reset;
  EFI_STATUS (EFIAPI *OutputString)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, const CHAR16 *String);
  void *TestString; void *QueryMode; void *SetMode; void *SetAttribute;
  void *ClearScreen; void *SetCursorPosition;
  EFI_STATUS (EFIAPI *EnableCursor)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This, BOOLEAN Visible);
  void *Mode;
};

typedef struct { UINT8 Blue, Green, Red, Reserved; } EFI_GRAPHICS_OUTPUT_BLT_PIXEL;
typedef enum { EfiBltVideoFill = 0, EfiBltVideoToBltBuffer, EfiBltBufferToVideo, EfiBltVideoToVideo } EFI_GRAPHICS_OUTPUT_BLT_OPERATION;
typedef struct { UINT32 Version, HorizontalResolution, VerticalResolution, PixelFormat, PixelInfo[4], PixelsPerScanLine; } EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;
typedef struct { UINT32 MaxMode, Mode; EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info; UINTN SizeOfInfo; UINT64 FrameBufferBase; UINTN FrameBufferSize; } EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
  void *QueryMode; void *SetMode;
  EFI_STATUS (EFIAPI *Blt)(EFI_GRAPHICS_OUTPUT_PROTOCOL *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *BltBuffer,
    EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op, UINTN SrcX, UINTN SrcY, UINTN DstX, UINTN DstY, UINTN W, UINTN H, UINTN Delta);
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
};

typedef struct {
  EFI_TABLE_HEADER Hdr;
  void *GetTime; void *SetTime; void *GetWakeupTime; void *SetWakeupTime;
  void *SetVirtualAddressMap; void *ConvertPointer;
  EFI_STATUS (EFIAPI *GetVariable)(const CHAR16 *Name, EFI_GUID *Guid, UINT32 *Attrs, UINTN *Size, void *Data);
  void *GetNextVariableName;
  EFI_STATUS (EFIAPI *SetVariable)(const CHAR16 *Name, EFI_GUID *Guid, UINT32 Attrs, UINTN Size, void *Data);
} EFI_RUNTIME_SERVICES;

typedef struct {
  EFI_TABLE_HEADER Hdr;
  void *RaiseTPL; void *RestoreTPL; void *AllocatePages; void *FreePages; void *GetMemoryMap;
  EFI_STATUS (EFIAPI *AllocatePool)(int PoolType, UINTN Size, void **Buffer);
  EFI_STATUS (EFIAPI *FreePool)(void *Buffer);
  void *CreateEvent; void *SetTimer;
  EFI_STATUS (EFIAPI *WaitForEvent)(UINTN N, EFI_EVENT *Event, UINTN *Index);
  void *SignalEvent; void *CloseEvent; void *CheckEvent;
  void *InstallProtocolInterface; void *ReinstallProtocolInterface; void *UninstallProtocolInterface;
  void *HandleProtocol; void *Reserved; void *RegisterProtocolNotify; void *LocateHandle;
  void *LocateDevicePath; void *InstallConfigurationTable; void *LoadImage; void *StartImage;
  void *Exit; void *UnloadImage; void *ExitBootServices; void *GetNextMonotonicCount;
  EFI_STATUS (EFIAPI *Stall)(UINTN Microseconds);
  EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN Timeout, UINT64 Code, UINTN Size, CHAR16 *Data);
  void *ConnectController; void *DisconnectController; void *OpenProtocol; void *CloseProtocol;
  void *OpenProtocolInformation; void *ProtocolsPerHandle; void *LocateHandleBuffer;
  EFI_STATUS (EFIAPI *LocateProtocol)(EFI_GUID *Protocol, void *Registration, void **Interface);
} EFI_BOOT_SERVICES;

typedef struct {
  EFI_TABLE_HEADER Hdr;
  CHAR16 *FirmwareVendor; UINT32 FirmwareRevision;
  EFI_HANDLE ConsoleInHandle; EFI_SIMPLE_TEXT_INPUT_PROTOCOL *ConIn;
  EFI_HANDLE ConsoleOutHandle; EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
  EFI_HANDLE StandardErrorHandle; EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
  EFI_RUNTIME_SERVICES *RuntimeServices;
  EFI_BOOT_SERVICES *BootServices;
} EFI_SYSTEM_TABLE;

static EFI_GUID gEfiGraphicsOutputProtocolGuid = {
  0x9042a9deu, 0x23dcu, 0x4a38u, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a }
};
static EFI_GUID gLenovoO4mFanCurveGuid = LENOVO_O4M_FAN_CURVE_GUID;

void *memset(void *dst, int c, size_t n) { uint8_t *p = dst; while (n--) *p++ = (uint8_t)c; return dst; }
void *memcpy(void *dst, const void *src, size_t n) { uint8_t *d = dst; const uint8_t *s = src; while (n--) *d++ = *s++; return dst; }

static inline void outb(uint16_t port, uint8_t val) { __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port)); }
static inline uint8_t inb(uint16_t port) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }

/* -------------------------------------------------------------------------
 * IT8638E PMC2 discovery & O4MF v1 mailbox client
 * ------------------------------------------------------------------------- */
typedef struct { BOOLEAN Present, PatchedEc; UINT16 DataPort, CmdPort; UINT8 Seq; } EC_CTX;

static uint8_t sio_rd(uint8_t r) { outb(0x2E, r); return inb(0x2F); }
static void    sio_wr(uint8_t r, uint8_t v) { outb(0x2E, r); outb(0x2F, v); }

static BOOLEAN discover_it8638_pmc2(EC_CTX *ctx) {
  memset(ctx, 0, sizeof(*ctx));
  outb(0x2E, 0x87); outb(0x2E, 0x01); outb(0x2E, 0x55); outb(0x2E, 0x55);
  uint16_t cid = (uint16_t)(((uint16_t)sio_rd(0x20) << 8) | sio_rd(0x21));
  if (cid != 0x8638u) { sio_wr(0x02, 0x02); return FALSE; }
  uint8_t orig = sio_rd(0x07); sio_wr(0x07, 0x12);
  uint8_t en = sio_rd(0x30);
  uint16_t b1 = (uint16_t)(((uint16_t)sio_rd(0x60) << 8) | sio_rd(0x61));
  uint16_t b2 = (uint16_t)(((uint16_t)sio_rd(0x62) << 8) | sio_rd(0x63));
  sio_wr(0x07, orig); sio_wr(0x02, 0x02);
  if (!(en & 1u) || !b1 || !b2) return FALSE;
  ctx->Present = TRUE; ctx->DataPort = b1; ctx->CmdPort = b2;
  return TRUE;
}

static BOOLEAN wait_ibf(EFI_BOOT_SERVICES *bs, uint16_t p) { for (int i = 0; i < 10000; i++) { if (!(inb(p) & 2u)) return TRUE; bs->Stall(1); } return FALSE; }
static BOOLEAN wait_obf(EFI_BOOT_SERVICES *bs, uint16_t p) { for (int i = 0; i < 10000; i++) { if (inb(p) & 1u) return TRUE; bs->Stall(1); } return FALSE; }
static BOOLEAN pmc2_rd(EFI_BOOT_SERVICES *bs, EC_CTX *c, uint8_t off, uint8_t *v) {
  if (!wait_ibf(bs, c->CmdPort)) return FALSE;
  outb(c->CmdPort, 0x80);
  if (!wait_ibf(bs, c->CmdPort)) return FALSE;
  outb(c->DataPort, off);
  if (!wait_obf(bs, c->CmdPort)) return FALSE;
  *v = inb(c->DataPort);
  return TRUE;
}
static BOOLEAN pmc2_wr(EFI_BOOT_SERVICES *bs, EC_CTX *c, uint8_t off, uint8_t v) {
  if (!wait_ibf(bs, c->CmdPort)) return FALSE;
  outb(c->CmdPort, 0x81);
  if (!wait_ibf(bs, c->CmdPort)) return FALSE;
  outb(c->DataPort, off);
  if (!wait_ibf(bs, c->CmdPort)) return FALSE;
  outb(c->DataPort, v);
  return TRUE;
}

static BOOLEAN o4mf_cmd(EFI_BOOT_SERVICES *bs, EC_CTX *ctx, uint8_t cmd, uint8_t addr, uint8_t len,
                        const uint8_t in[4], uint8_t out[4], uint8_t *err_out, uint8_t *st_out) {
  uint8_t seq = (ctx->Seq >= 255u) ? 1u : (uint8_t)(ctx->Seq + 1u);
  ctx->Seq = seq;
  if (!pmc2_wr(bs, ctx, O4MF_MB_ADDR, addr) || !pmc2_wr(bs, ctx, O4MF_MB_LEN, len)) return FALSE;
  for (uint8_t i = 0; i < 4; i++) if (!pmc2_wr(bs, ctx, (uint8_t)(O4MF_MB_DATA0 + i), in ? in[i] : 0u)) return FALSE;
  if (!pmc2_wr(bs, ctx, O4MF_MB_SEQ, seq) || !pmc2_wr(bs, ctx, O4MF_MB_CMD, cmd)) return FALSE;
  uint8_t ack = 0, cmd_reg = 0;
  for (int r = 0; r < 50; r++) {
    bs->Stall(1000);
    if (pmc2_rd(bs, ctx, O4MF_MB_ACK_SEQ, &ack) && pmc2_rd(bs, ctx, O4MF_MB_CMD, &cmd_reg) && ack == seq && !cmd_reg) break;
  }
  if (ack != seq || cmd_reg) return FALSE;
  if (out) for (uint8_t i = 0; i < 4; i++) if (!pmc2_rd(bs, ctx, (uint8_t)(O4MF_MB_DATA0 + i), &out[i])) return FALSE;
  if (err_out && !pmc2_rd(bs, ctx, O4MF_MB_ERR, err_out)) return FALSE;
  if (st_out && !pmc2_rd(bs, ctx, O4MF_MB_STATUS, st_out)) return FALSE;
  return TRUE;
}

static BOOLEAN o4mf_ping(EFI_BOOT_SERVICES *bs, EC_CTX *ctx) {
  const uint8_t tok[4] = { 0x5Au, 0xA5u, 0x3Cu, 0xC3u };
  uint8_t resp[4] = {0}, err = 0xFF;
  if (!ctx->Present || !o4mf_cmd(bs, ctx, O4MF_CMD_PING, 0, 0, tok, resp, &err, NULL)) return FALSE;
  for (int i = 0; i < 4; i++) if (resp[i] != (uint8_t)(~tok[i])) return FALSE;
  ctx->PatchedEc = (err == O4MF_ERR_OK);
  return ctx->PatchedEc;
}

static BOOLEAN o4mf_upload_commit(EFI_BOOT_SERVICES *bs, EC_CTX *ctx, const O4MF_CONFIG *cfg) {
  const uint8_t *raw = (const uint8_t *)cfg;
  uint8_t err = 0, st = 0, in[4], out[4];
  if (!ctx->PatchedEc || O4mfValidateConfig(cfg) != O4MF_ERR_OK) return FALSE;
  if (!o4mf_cmd(bs, ctx, O4MF_CMD_BEGIN_WRITE, 0, 0, NULL, NULL, &err, &st) || err != O4MF_ERR_OK) return FALSE;
  for (uint8_t off = 0; off < O4MF_CFG_SIZE; off = (uint8_t)(off + 4u)) {
    memcpy(in, raw + off, 4);
    if (!o4mf_cmd(bs, ctx, O4MF_CMD_WRITE_CHUNK, off, 4, in, NULL, &err, &st) || err != O4MF_ERR_OK) {
      o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL); return FALSE;
    }
  }
  for (uint8_t off = 0; off < O4MF_CFG_SIZE; off = (uint8_t)(off + 4u)) {
    in[0] = 1; in[1] = in[2] = in[3] = 0;
    if (!o4mf_cmd(bs, ctx, O4MF_CMD_READ_CHUNK, off, 4, in, out, &err, &st) || err != O4MF_ERR_OK) {
      o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL); return FALSE;
    }
    for (int i = 0; i < 4; i++) if (out[i] != raw[off + i]) {
      o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL); return FALSE;
    }
  }
  return o4mf_cmd(bs, ctx, O4MF_CMD_COMMIT, 0, 0, NULL, NULL, &err, &st) && err == O4MF_ERR_OK && (st & O4MF_ST_ACTIVE_VALID);
}

/* -------------------------------------------------------------------------
 * Offscreen framebuffer + UTF-8 Microsoft YaHei AA font renderer
 * ------------------------------------------------------------------------- */
typedef struct { EFI_GRAPHICS_OUTPUT_BLT_PIXEL *px; int w, h; } FB;

static inline void blend_px(FB *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  if ((unsigned)x >= (unsigned)fb->w || (unsigned)y >= (unsigned)fb->h || !a) return;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL *d = &fb->px[y * fb->w + x];
  if (a == 255) { d->Red = r; d->Green = g; d->Blue = b; d->Reserved = 0; return; }
  uint32_t ia = 255u - a;
  d->Red   = (uint8_t)((r * a + d->Red   * ia) / 255u);
  d->Green = (uint8_t)((g * a + d->Green * ia) / 255u);
  d->Blue  = (uint8_t)((b * a + d->Blue  * ia) / 255u);
}

static void fb_draw_oem_bg(FB *fb) {
  for (int y = 0; y < fb->h; y++) {
    int sy_fp = (y * (OEM_BG_H - 1) * 256) / (fb->h > 1 ? fb->h - 1 : 1);
    int sy0 = sy_fp >> 8, sy1 = (sy0 + 1 < OEM_BG_H) ? sy0 + 1 : sy0, fy = sy_fp & 0xFF;
    for (int x = 0; x < fb->w; x++) {
      int sx_fp = (x * (OEM_BG_W - 1) * 256) / (fb->w > 1 ? fb->w - 1 : 1);
      int sx0 = sx_fp >> 8, sx1 = (sx0 + 1 < OEM_BG_W) ? sx0 + 1 : sx0, fx = sx_fp & 0xFF;
      uint16_t c00 = OEM_BG_RGB565[sy0 * OEM_BG_W + sx0], c10 = OEM_BG_RGB565[sy0 * OEM_BG_W + sx1];
      uint16_t c01 = OEM_BG_RGB565[sy1 * OEM_BG_W + sx0], c11 = OEM_BG_RGB565[sy1 * OEM_BG_W + sx1];
      int r00 = ((c00 >> 11) & 0x1F) * 255 / 31, g00 = ((c00 >> 5) & 0x3F) * 255 / 63, b00 = (c00 & 0x1F) * 255 / 31;
      int r10 = ((c10 >> 11) & 0x1F) * 255 / 31, g10 = ((c10 >> 5) & 0x3F) * 255 / 63, b10 = (c10 & 0x1F) * 255 / 31;
      int r01 = ((c01 >> 11) & 0x1F) * 255 / 31, g01 = ((c01 >> 5) & 0x3F) * 255 / 63, b01 = (c01 & 0x1F) * 255 / 31;
      int r11 = ((c11 >> 11) & 0x1F) * 255 / 31, g11 = ((c11 >> 5) & 0x3F) * 255 / 63, b11 = (c11 & 0x1F) * 255 / 31;
      int w00 = (256 - fx) * (256 - fy), w10 = fx * (256 - fy), w01 = (256 - fx) * fy, w11 = fx * fy;
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL *d = &fb->px[y * fb->w + x];
      d->Red   = (uint8_t)((r00 * w00 + r10 * w10 + r01 * w01 + r11 * w11) >> 16);
      d->Green = (uint8_t)((g00 * w00 + g10 * w10 + g01 * w01 + g11 * w11) >> 16);
      d->Blue  = (uint8_t)((b00 * w00 + b10 * w10 + b01 * w01 + b11 * w11) >> 16);
      d->Reserved = 0;
    }
  }
}

static void fb_blit(FB *fb, int dx, int dy, const uint32_t *src, int sw, int sh) {
  for (int y = 0; y < sh; y++)
    for (int x = 0; x < sw; x++) {
      uint32_t p = src[y * sw + x];
      uint8_t a = (uint8_t)(p >> 24);
      if (a) blend_px(fb, dx + x, dy + y, (uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p, a);
    }
}

static void fb_fill(FB *fb, int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) blend_px(fb, x + i, y + j, r, g, b, a);
}

static void fb_rect(FB *fb, int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                    uint8_t br, uint8_t bg, uint8_t bb, uint8_t ba) {
  fb_fill(fb, x, y, w, h, r, g, b, a);
  if (ba) {
    fb_fill(fb, x, y, w, 1, br, bg, bb, ba);
    fb_fill(fb, x, y + h - 1, w, 1, br, bg, bb, ba);
    fb_fill(fb, x, y, 1, h, br, bg, bb, ba);
    fb_fill(fb, x + w - 1, y, 1, h, br, bg, bb, ba);
  }
}

static int in_rr(int px, int py, int w, int h, int rad) {
  int cx = (px < rad) ? rad : (px >= w - rad ? w - rad - 1 : px);
  int cy = (py < rad) ? rad : (py >= h - rad ? h - rad - 1 : py);
  int dx = px - cx, dy = py - cy;
  return dx * dx + dy * dy <= rad * rad;
}

static void fb_rr(FB *fb, int x, int y, int w, int h, int rad, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                  uint8_t br, uint8_t bg, uint8_t bb, uint8_t ba) {
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
    if (!in_rr(i, j, w, h, rad)) continue;
    int edge = ba && (!i || !j || i == w - 1 || j == h - 1 ||
      !in_rr(i - 1, j, w, h, rad) || !in_rr(i + 1, j, w, h, rad) ||
      !in_rr(i, j - 1, w, h, rad) || !in_rr(i, j + 1, w, h, rad));
    if (edge) blend_px(fb, x + i, y + j, br, bg, bb, ba);
    else      blend_px(fb, x + i, y + j, r, g, b, a);
  }
}

static void fb_circle(FB *fb, int cx, int cy, int rad, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  for (int dy = -rad; dy <= rad; dy++) for (int dx = -rad; dx <= rad; dx++)
    if (dx * dx + dy * dy <= rad * rad) blend_px(fb, cx + dx, cy + dy, r, g, b, a);
}

static void fb_line(FB *fb, int x0, int y0, int x1, int y1, int thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1), dy = (y1 >= y0) ? (y1 - y0) : (y0 - y1);
  int sx = (x0 < x1) ? 1 : -1, sy = (y0 < y1) ? 1 : -1, err = dx - dy;
  for (;;) {
    fb_circle(fb, x0, y0, thick, r, g, b, a);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 > -dy) { err -= dy; x0 += sx; }
    if (e2 <  dx) { err += dx; y0 += sy; }
  }
}

static uint32_t next_utf8(const char **p) {
  const uint8_t *s = (const uint8_t *)*p;
  if (!*s) return 0;
  if (s[0] < 0x80) { *p += 1; return s[0]; }
  if ((s[0] & 0xE0) == 0xC0 && s[1]) { *p += 2; return ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F); }
  if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
    *p += 3;
    return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
  }
  *p += 1;
  return '?';
}

static const OemGlyph *find_glyph_cp(uint32_t cp, int bold) {
  const OemGlyph *tbl = bold ? OEM_BFONT_GLYPHS : OEM_FONT_GLYPHS;
  int lo = 0, hi = (bold ? OEM_BFONT_COUNT : OEM_FONT_COUNT) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    if (tbl[mid].cp == cp) return &tbl[mid];
    if (tbl[mid].cp < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return &tbl[0];
}

static int fb_text(FB *fb, int x, int y, const char *s, uint8_t r, uint8_t g, uint8_t b, int bold) {
  const uint8_t *atlas = bold ? OEM_BFONT_ALPHA : OEM_FONT_ALPHA;
  const char *p = s;
  int cx = x;
  uint32_t cp;
  while ((cp = next_utf8(&p)) != 0) {
    const OemGlyph *gl = find_glyph_cp(cp, bold);
    if (gl->w > 0) {
      const uint8_t *bmp = atlas + gl->off;
      for (int gy = 0; gy < gl->h; gy++)
        for (int gx = 0; gx < gl->w; gx++) {
          uint8_t a = bmp[gy * gl->w + gx];
          if (a) blend_px(fb, cx + gx, y + gy, r, g, b, a);
        }
    }
    cx += gl->adv;
  }
  return cx - x;
}

static void fmt_u8(char *buf, uint8_t v) {
  int p = 0;
  if (v >= 100) buf[p++] = (char)('0' + v / 100);
  if (v >= 10)  buf[p++] = (char)('0' + (v / 10) % 10);
  buf[p++] = (char)('0' + v % 10);
  buf[p] = '\0';
}

static void fmt_hex8(char *buf, uint8_t v) {
  const char *h = "0123456789ABCDEF";
  buf[0] = h[(v >> 4) & 0xF]; buf[1] = h[v & 0xF]; buf[2] = '\0';
}

/* -------------------------------------------------------------------------
 * Cooling Presets
 * ------------------------------------------------------------------------- */
static void apply_preset(O4MF_CONFIG *cfg, uint8_t mode) {
  static const O4MF_POINT presets[4][5] = {
    { {30, 15}, {50, 25}, {65, 40}, {80, 65}, {92, 100} }, /* Quiet */
    { {30, 25}, {45, 35}, {60, 55}, {75, 80}, {85, 100} }, /* Balance / Performance Mode */
    { {30, 35}, {45, 50}, {60, 70}, {72, 90}, {82, 100} }, /* Performance */
    { {25, 100}, {40, 100}, {60, 100}, {75, 100}, {90, 100} }, /* Full Speed */
  };
  for (int ch = 0; ch < 3; ch++) {
    cfg->PointCount[ch] = 5;
    for (int i = 0; i < 5; i++) cfg->Points[ch][i] = presets[mode][i];
  }
  O4mfFinalizeCrc(cfg);
}

static void load_defaults(O4MF_CONFIG *cfg) {
  memset(cfg, 0, sizeof(*cfg));
  cfg->Magic[0] = 'O'; cfg->Magic[1] = '4'; cfg->Magic[2] = 'M'; cfg->Magic[3] = 'F';
  cfg->Version = O4MF_PROTO_VERSION; cfg->Seq = 1;
  cfg->Flags = O4MF_FLAG_ENABLE | O4MF_FLAG_HOLD_GLITCH | O4MF_FLAG_LINEAR_INTERP;
  cfg->ChEnable = 0x07u; cfg->TempSource = O4MF_TEMP_SRC_TEMP4;
  cfg->EmaShift = 2; cfg->HystDownC = 3; cfg->RampUpPct = 20; cfg->RampDownPct = 5;
  cfg->CritTempC = 90; cfg->CritDutyPct = 100; cfg->MinValidTempC = 10; cfg->MaxValidTempC = 115;
  apply_preset(cfg, 1);
}

/* -------------------------------------------------------------------------
 * PAGE 1: Easy Mode / Home (matches real Photo 1!)
 * ------------------------------------------------------------------------- */
static void render_page1_home(FB *fb, const EC_CTX *ec, uint8_t preset, const char *msg) {
  const char *mode_titles[4] = { "Quiet Mode", "Performance Mode", "Extreme Mode", "Full Speed" };
  const uint32_t *mode_icons[4] = { OEM_IC_QUIET, OEM_IC_BAL, OEM_IC_PERF, OEM_IC_FULL };
  const uint8_t mode_rgb[4][3] = { {72,224,152}, {251,174,72}, {242,102,88}, {30,144,255} };

  fb_draw_oem_bg(fb);

  /* Top-right Exit pill (matches Photo 1 #147CF8) */
  fb_rr(fb, fb->w - 118, 22, 92, 34, 17, 20, 124, 248, 255, 0, 0, 0, 0);
  fb_blit(fb, fb->w - 102, 31, OEM_IC_EXIT, 16, 16);
  fb_text(fb, fb->w - 78, 28, "Exit", 255, 255, 255, 1);

  /* Hero LEGION wordmark + 2x2 hardware info grid (middle-right, exact Photo 1 layout!) */
  int hx = fb->w * 56 / 100;
  int hy = fb->h * 33 / 100;
  fb_blit(fb, hx, hy, OEM_LOGO_HERO, OEM_LOGO_HERO_W, OEM_LOGO_HERO_H);

  int iy = hy + 84;
  fb_blit(fb, hx, iy + 2, OEM_IC_CPU, 20, 20);
  fb_text(fb, hx + 28, iy, "CPU", 130, 180, 245, 1);
  fb_text(fb, hx + 68, iy, "AMD Ryzen 7 5800 8-Core", 232, 240, 252, 0);

  fb_blit(fb, hx + 272, iy + 2, OEM_IC_INFO, 20, 20);
  fb_text(fb, hx + 300, iy, "Bios Version", 130, 220, 180, 1);
  fb_text(fb, hx + 416, iy, "O4MKT2EA", 232, 240, 252, 0);

  fb_blit(fb, hx, iy + 34, OEM_IC_GPU, 20, 20);
  fb_text(fb, hx + 28, iy + 32, "GPU", 242, 130, 118, 1);
  fb_text(fb, hx + 68, iy + 32, "External AMD Graphic", 232, 240, 252, 0);

  fb_blit(fb, hx + 272, iy + 34, OEM_IC_SN, 20, 20);
  fb_text(fb, hx + 300, iy + 32, "EC Version", 200, 212, 232, 1);
  fb_text(fb, hx + 416, iy + 32, ec->PatchedEc ? "O4MF OK" : "O4MCT1DA", ec->PatchedEc ? 72 : 232, ec->PatchedEc ? 224 : 240, ec->PatchedEc ? 152 : 252, 0);

  /* Bottom dark dock (matches Photo 1 translucent navy bar!) */
  int dock_y = fb->h - 210;
  fb_rr(fb, 180, dock_y, fb->w - 220, 192, 28, 14, 28, 62, 195, 62, 108, 182, 85);

  /* Left key hints (outside dock, exact Photo 1!) */
  fb_text(fb, 34, dock_y + 24,  "Arrows",      72, 162, 255, 1);
  fb_text(fb, 34, dock_y + 46,  "Select Item", 215, 226, 245, 0);
  fb_text(fb, 34, dock_y + 82,  "Enter",       72, 162, 255, 1);
  fb_text(fb, 34, dock_y + 104, "More Settings", 215, 226, 245, 0);
  fb_text(fb, 34, dock_y + 140, "Esc",         72, 162, 255, 1);
  fb_text(fb, 34, dock_y + 162, "Leave Bios",  215, 226, 245, 0);

  /* Performance Mode column */
  int mx = 236;
  fb_text(fb, mx, dock_y + 18, "Performance Mode", 242, 246, 255, 1);
  fb_blit(fb, mx + 44, dock_y + 52, mode_icons[preset], 54, 54);
  fb_text(fb, mx + 8, dock_y + 116, mode_titles[preset], mode_rgb[preset][0], mode_rgb[preset][1], mode_rgb[preset][2], 1);
  fb_text(fb, mx + 6, dock_y + 140, "Press Q to Switch", 190, 206, 232, 0);

  /* Boot Device boxes */
  int bx = 456;
  fb_text(fb, bx, dock_y + 18, "Boot Device", 242, 246, 255, 1);
  const char *boots[3] = { "M.2 Drive 1: SAMSUNG", "USB HDD:", "M.2 Drive 2: SAMSUNG" };
  for (int i = 0; i < 3; i++) {
    int ry = dock_y + 48 + i * 36;
    fb_rect(fb, bx, ry, 238, 28, 18, 36, 76, 190, 128, 162, 218, 185);
    fb_text(fb, bx + 8, ry + 3, boots[i], 232, 240, 252, 0);
    fb_blit(fb, bx + 216, ry + 6, OEM_IC_CHEV, 16, 16);
  }
  fb_text(fb, bx, dock_y + 158, "LEGACY >", 88, 168, 255, 0);

  /* CPU / RAM / LED radio boxes */
  int rx = 740;
  fb_text(fb, rx, dock_y + 18, "CPU", 242, 246, 255, 1);
  fb_rect(fb, rx, dock_y + 48, 128, 30, 18, 36, 76, 190, 128, 162, 218, 185);
  fb_blit(fb, rx + 8, dock_y + 55, OEM_IC_RON, 16, 16);
  fb_text(fb, rx + 30, dock_y + 52, "Default", 238, 244, 255, 0);
  fb_rect(fb, rx, dock_y + 86, 128, 30, 18, 36, 76, 190, 128, 162, 218, 185);
  fb_blit(fb, rx + 8, dock_y + 93, OEM_IC_ROFF, 16, 16);
  fb_text(fb, rx + 30, dock_y + 90, "Boost", 205, 218, 240, 0);

  fb_text(fb, rx + 154, dock_y + 18, "RAM", 242, 246, 255, 1);
  fb_rect(fb, rx + 154, dock_y + 48, 128, 30, 18, 36, 76, 190, 128, 162, 218, 185);
  fb_blit(fb, rx + 162, dock_y + 55, OEM_IC_RON, 16, 16);
  fb_text(fb, rx + 184, dock_y + 52, "Default", 238, 244, 255, 0);

  fb_text(fb, rx + 308, dock_y + 18, "LED", 242, 246, 255, 1);
  fb_rect(fb, rx + 308, dock_y + 48, 128, 30, 18, 36, 76, 190, 128, 162, 218, 185);
  fb_blit(fb, rx + 316, dock_y + 55, OEM_IC_RON, 16, 16);
  fb_text(fb, rx + 338, dock_y + 52, "OFF", 238, 244, 255, 0);
  fb_rect(fb, rx + 308, dock_y + 86, 128, 30, 18, 36, 76, 190, 128, 162, 218, 185);
  fb_blit(fb, rx + 316, dock_y + 93, OEM_IC_ROFF, 16, 16);
  fb_text(fb, rx + 338, dock_y + 90, "ON", 205, 218, 240, 0);

  /* More Settings > bright blue pill (switches to Page 2!) */
  fb_rr(fb, fb->w - 236, dock_y + 138, 168, 34, 17, 20, 124, 248, 255, 0, 0, 0, 0);
  fb_text(fb, fb->w - 216, dock_y + 144, "More Settings >", 255, 255, 255, 1);

  (void)msg;
}

/* -------------------------------------------------------------------------
 * PAGE 2: Setup Light-Grey/White + #0A56A6 Deep Lenovo Blue (matches Photo 2!)
 * ------------------------------------------------------------------------- */
static void render_page2_setup(FB *fb, const O4MF_CONFIG *cfg, const EC_CTX *ec,
                               uint8_t sb_idx, uint8_t ch, uint8_t sel, const char *msg) {
  const char *sb_names[7] = { "主菜单", "设备", "高级菜单", "电源菜单", "安全菜单", "启动菜单", "退出菜单" };
  const char *ch_names[3] = { "FAN1 - CPU 散热器", "FAN2 - 后置风扇", "FAN3 - 顶部+前置 (x4)" };

  int sb_w = 248;
  int foot_y = fb->h - 92;

  /* Background matching Photo 2 / fv_png_00: light grey sidebar + clean white/pale-grey content */
  fb_fill(fb, 0, 0, sb_w, fb->h, 232, 234, 237, 255);
  fb_fill(fb, sb_w, 0, fb->w - sb_w, fb->h, 246, 247, 249, 255);

  /* Top-left <- BACK */
  fb_text(fb, 20, 18, "← BACK", 45, 52, 62, 1);

  /* Exact 7 sidebar items (solid #0A56A6 active bar!) */
  for (int i = 0; i < 7; i++) {
    int ry = 66 + i * 48;
    int act = (i == sb_idx);
    if (act) {
      fb_fill(fb, 16, ry, sb_w - 28, 42, 10, 86, 166, 255);
      fb_blit(fb, 30, ry + 10, OEM_SB_ON[i], 22, 22);
      fb_text(fb, 66, ry + 9, sb_names[i], 255, 255, 255, 1);
    } else {
      fb_blit(fb, 30, ry + 10, OEM_SB_OFF[i], 22, 22);
      fb_text(fb, 66, ry + 9, sb_names[i], 42, 48, 56, 0);
    }
  }

  /* Bottom-left blue LEGION logo (exact Photo 2 position!) */
  fb_blit(fb, 38, foot_y - 34, OEM_LOGO_BLUE, OEM_LOGO_BLUE_W, OEM_LOGO_BLUE_H);

  /* Crisp #0A56A6 vertical & horizontal divider lines (exact Photo 2!) */
  fb_fill(fb, sb_w, 66, 2, foot_y - 66, 10, 86, 166, 255);
  fb_fill(fb, 0, foot_y, fb->w, 2, 10, 86, 166, 255);

  /* Content area */
  int cx = sb_w + 48;
  int cw = fb->w - cx - 44;

  if (sb_idx == 0) {
    /* Authentic 主菜单 (Main) matching Photo 2! */
    fb_text(fb, cx, 76, "> 系统概述", 40, 108, 176, 1);
    fb_text(fb, cx, 114, "> 系统时间和日期", 40, 108, 176, 1);

    const char *keys[] = {
      "主机型号和编码", "主机商标标识", "主机编号", "嵌入式控制程序版本", "BIOS版本信息",
      "Bootblock信息", "BIOS生成日期", "预装系统授权", "语言", "菜单显示模式"
    };
    const char *vals[] = {
      "90RC00BLCP", "LEGION REN7000P-26AMR", "SN-REDACTED", "O4MCT1DA", "O4MKT2EA",
      "1.2E", "03/01/2023", "WIN", "中文（简体）", "图形"
    };
    for (int i = 0; i < 10; i++) {
      int ry = 176 + i * 38;
      fb_text(fb, cx, ry, keys[i], 45, 52, 62, 0);
      if (i >= 8) {
        fb_rect(fb, cx + 320, ry - 4, 240, 30, 246, 247, 249, 255, 110, 118, 130, 255);
        fb_text(fb, cx + 332, ry, vals[i], 35, 42, 52, 0);
        fb_blit(fb, cx + 536, ry + 3, OEM_IC_CHEV, 16, 16);
      } else {
        fb_text(fb, cx + 320, ry, vals[i], 35, 42, 52, 0);
      }
    }
  } else {
    /* 高级菜单 -> 自定义风扇曲线 (native Photo 2 light-grey/white + #0A56A6 style!) */
    fb_text(fb, cx, 66, "> 高级菜单 / 自定义风扇曲线", 10, 86, 166, 1);
    fb_text(fb, fb->w - 220, 68, ec->PatchedEc ? "EC状态: O4MF 已运行" : "OVMF 预览模式",
            ec->PatchedEc ? 22 : 10, ec->PatchedEc ? 138 : 86, ec->PatchedEc ? 74 : 166, 0);

    /* Thin-bordered channel selector matching Photo 2 dropdown boxes */
    fb_text(fb, cx, 108, "风扇通道", 45, 52, 62, 0);
    fb_rect(fb, cx + 110, 102, 280, 32, 255, 255, 255, 255, 110, 118, 130, 255);
    fb_text(fb, cx + 122, 107, ch_names[ch], 25, 32, 42, 1);
    fb_blit(fb, cx + 366, 110, OEM_IC_CHEV, 16, 16);

    /* Compact 3-tab pills next to dropdown */
    for (uint8_t i = 0; i < 3; i++) {
      int tx = cx + 412 + i * 74;
      int act = (i == ch);
      fb_rect(fb, tx, 102, 66, 32, act ? 10 : 255, act ? 86 : 255, act ? 166 : 255, 255,
              act ? 10 : 170, act ? 86 : 178, act ? 166 : 190, 255);
      char tb[8] = { 'F','A','N',(char)('1'+i),'\0' };
      fb_text(fb, tx + 14, 107, tb, act ? 255 : 55, act ? 255 : 62, act ? 255 : 72, act);
    }

    /* Clean light-mode fan curve chart */
    int gx = cx + 48, gy = 152, gw = cw - 62, gh = 290;
    const int tmin = 20, tmax = 100;
    uint8_t linear = (cfg->Flags & O4MF_FLAG_LINEAR_INTERP) ? 1u : 0u;
    char tmp[16];

    fb_rect(fb, gx, gy, gw, gh, 255, 255, 255, 255, 165, 174, 188, 255);

    for (int d = 0; d <= 100; d += 20) {
      int y = gy + gh - (d * gh) / 100;
      if (d > 0 && d < 100) fb_fill(fb, gx + 1, y, gw - 2, 1, 218, 224, 232, 255);
      fmt_u8(tmp, (uint8_t)d);
      fb_text(fb, gx - 42, y - 10, tmp, 70, 78, 90, 0);
    }
    for (int t = tmin; t <= tmax; t += 10) {
      int x = gx + ((t - tmin) * gw) / (tmax - tmin);
      if (t > tmin && t < tmax) fb_fill(fb, x, gy + 1, 1, gh - 2, 218, 224, 232, 255);
      fmt_u8(tmp, (uint8_t)t);
      fb_text(fb, x - 10, gy + gh + 6, tmp, 70, 78, 90, 0);
    }

    /* Soft translucent Legion-blue area fill */
    for (int px_x = gx + 1; px_x < gx + gw - 1; px_x++) {
      int t = tmin + ((px_x - gx) * (tmax - tmin)) / gw;
      uint8_t d = O4mfEvalCurve(cfg->Points[ch], cfg->PointCount[ch], (uint8_t)t, linear);
      int cy = gy + gh - (d * gh) / 100;
      for (int py = cy; py < gy + gh - 1; py++) {
        blend_px(fb, px_x, py, 62, 142, 222, 42);
      }
    }

    /* Critical limit line */
    if (cfg->CritTempC >= tmin && cfg->CritTempC <= tmax) {
      int rx = gx + ((cfg->CritTempC - tmin) * gw) / (tmax - tmin);
      fb_fill(fb, rx, gy + 2, 2, gh - 4, 214, 69, 65, 220);
      fb_text(fb, rx + 6, gy + gh - 24, "CRIT", 214, 69, 65, 1);
    }

    /* Deep Lenovo blue curve line */
    int prev_x = -1, prev_y = -1;
    for (int t = tmin; t <= tmax; t++) {
      uint8_t d = O4mfEvalCurve(cfg->Points[ch], cfg->PointCount[ch], (uint8_t)t, linear);
      int px_x = gx + ((t - tmin) * gw) / (tmax - tmin);
      int px_y = gy + gh - (d * gh) / 100;
      if (prev_x >= 0) fb_line(fb, prev_x, prev_y, px_x, px_y, 2, 10, 86, 166, 255);
      prev_x = px_x; prev_y = px_y;
    }

    /* Nodes */
    for (uint8_t i = 0; i < cfg->PointCount[ch]; i++) {
      int t = cfg->Points[ch][i].TempC, d = cfg->Points[ch][i].DutyPct;
      if (t < tmin) t = tmin;
      if (t > tmax) t = tmax;
      int nx = gx + ((t - tmin) * gw) / (tmax - tmin);
      int ny = gy + gh - (d * gh) / 100;
      if (i == sel) {
        fb_circle(fb, nx, ny, 11, 62, 142, 222, 95);
        fb_circle(fb, nx, ny, 7, 10, 86, 166, 255);
        fb_circle(fb, nx, ny, 3, 255, 255, 255, 255);
      } else {
        fb_circle(fb, nx, ny, 5, 10, 86, 166, 255);
        fb_circle(fb, nx, ny, 2, 255, 255, 255, 255);
      }
    }

    /* Horizontal control-point strip */
    int sy = gy + gh + 34;
    int np = cfg->PointCount[ch];
    int card_w = (gw - (np - 1) * 10) / np;
    for (uint8_t i = 0; i < np; i++) {
      int tx = gx + i * (card_w + 10);
      int act = (i == sel);
      fb_rect(fb, tx, sy, card_w, 46, act ? 10 : 255, act ? 86 : 255, act ? 166 : 255, 255,
              act ? 10 : 175, act ? 86 : 182, act ? 166 : 194, 255);
      char pl[4] = { 'P', (char)('1' + i), '\0' };
      fb_text(fb, tx + 10, sy + 12, pl, act ? 220 : 95, act ? 236 : 104, act ? 255 : 118, 1);
      fmt_u8(tmp, cfg->Points[ch][i].TempC);
      fb_text(fb, tx + 42, sy + 12, tmp, act ? 255 : 35, act ? 255 : 42, act ? 255 : 52, act);
      fb_text(fb, tx + 64, sy + 12, "°", act ? 220 : 100, act ? 236 : 108, act ? 255 : 120, 0);
      fmt_u8(tmp, cfg->Points[ch][i].DutyPct);
      fb_text(fb, tx + card_w - 46, sy + 12, tmp, act ? 255 : 10, act ? 236 : 86, act ? 140 : 166, 1);
      fb_text(fb, tx + card_w - 18, sy + 12, "%", act ? 220 : 95, act ? 236 : 104, act ? 255 : 118, 0);
    }

    /* Clean Photo-2 style parameter row below points */
    int py = sy + 64;
    fb_text(fb, gx, py, "插值模式:", 55, 62, 72, 0);
    fb_text(fb, gx + 80, py, linear ? "线性 [E]" : "阶梯 [E]", 10, 86, 166, 1);
    fb_text(fb, gx + 185, py, "降温滞后:", 55, 62, 72, 0);
    fmt_u8(tmp, cfg->HystDownC);
    fb_text(fb, gx + 265, py, tmp, 35, 42, 52, 1);
    fb_text(fb, gx + 286, py, "°C [H]", 95, 104, 118, 0);
    fb_text(fb, gx + 375, py, "EMA滤波:", 55, 62, 72, 0);
    fmt_u8(tmp, cfg->EmaShift);
    fb_text(fb, gx + 455, py, tmp, 35, 42, 52, 1);
    fb_text(fb, gx + 520, py, "高温保护:", 55, 62, 72, 0);
    fmt_u8(tmp, cfg->CritTempC);
    fb_text(fb, gx + 600, py, tmp, 214, 69, 65, 1);
    fb_text(fb, gx + 625, py, "°C", 214, 69, 65, 0);
    fb_text(fb, gx + 685, py, "CRC-8:", 55, 62, 72, 0);
    fmt_hex8(tmp, cfg->Crc8);
    fb_text(fb, gx + 742, py, tmp, 22, 138, 74, 1);

    fb_text(fb, gx, py + 30, msg, 22, 138, 74, 0);
  }

  /* Bottom 4-column footer matching Photo 2! */
  int fy = foot_y + 12;
  fb_text(fb, 46,  fy,      "M", 10, 86, 166, 1); fb_text(fb, 92, fy,      "主菜单/高级", 45, 52, 62, 0);
  fb_text(fb, 46,  fy + 26, "ESC", 10, 86, 166, 1); fb_text(fb, 92, fy + 26, "返回主页", 45, 52, 62, 0);

  fb_text(fb, 310, fy,      "↑↓", 10, 86, 166, 1); fb_text(fb, 354, fy,      "占空比", 45, 52, 62, 0);
  fb_text(fb, 310, fy + 26, "←→", 10, 86, 166, 1); fb_text(fb, 354, fy + 26, "选择控制点", 45, 52, 62, 0);

  fb_text(fb, 590, fy,      "+/-", 10, 86, 166, 1); fb_text(fb, 646, fy,      "温度", 45, 52, 62, 0);
  fb_text(fb, 590, fy + 26, "1-3", 10, 86, 166, 1); fb_text(fb, 646, fy + 26, "切换通道", 45, 52, 62, 0);

  fb_text(fb, 890, fy,      "S", 10, 86, 166, 1); fb_text(fb, 926, fy,      "保存曲线", 45, 52, 62, 0);
  fb_text(fb, 890, fy + 26, "R", 10, 86, 166, 1); fb_text(fb, 926, fy + 26, "恢复默认", 45, 52, 62, 0);

  const char *ver = "Version 2.21.0052. Copyright (C) 2023 AMI  |  O4MF v1 Prototype";
  fb_text(fb, (fb->w - 430) / 2, fb->h - 26, ver, 95, 102, 112, 0);
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
  (void)ImageHandle;
  EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
  EFI_RUNTIME_SERVICES *rt = SystemTable->RuntimeServices;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;

  bs->SetWatchdogTimer(0, 0, 0, NULL);
  SystemTable->ConOut->EnableCursor(SystemTable->ConOut, FALSE);

  EFI_STATUS st = bs->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (void **)&gop);
  if (EFI_ERROR(st) || !gop) return st;

  FB fb;
  fb.w = (int)gop->Mode->Info->HorizontalResolution;
  fb.h = (int)gop->Mode->Info->VerticalResolution;
  void *buf = NULL;
  st = bs->AllocatePool(EfiLoaderData, (UINTN)fb.w * (UINTN)fb.h * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL), &buf);
  if (EFI_ERROR(st) || !buf) return st;
  fb.px = (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)buf;

  O4MF_CONFIG cfg;
  UINTN var_sz = sizeof(cfg);
  st = rt->GetVariable(LENOVO_O4M_FAN_CURVE_VAR_NAME, &gLenovoO4mFanCurveGuid, NULL, &var_sz, &cfg);
  if (EFI_ERROR(st) || var_sz != sizeof(cfg) || O4mfValidateConfig(&cfg) != O4MF_ERR_OK) load_defaults(&cfg);

  EC_CTX ec;
  if (discover_it8638_pmc2(&ec)) o4mf_ping(bs, &ec);

  uint8_t page = 0;   /* 0 = Home (Photo 1), 1 = Setup (Photo 2) */
  uint8_t sb_idx = 2; /* 0 = 主菜单, 2 = 高级菜单 */
  uint8_t ch = 0, sel = 1, preset = 1;
  const char *msg = "状态: 预览模式（未检测到 O4MF EC 补丁）";
  BOOLEAN running = TRUE;

  while (running) {
    O4mfFinalizeCrc(&cfg);
    if (page == 0) render_page1_home(&fb, &ec, preset, msg);
    else           render_page2_setup(&fb, &cfg, &ec, sb_idx, ch, sel, msg);
    gop->Blt(gop, fb.px, EfiBltBufferToVideo, 0, 0, 0, 0, (UINTN)fb.w, (UINTN)fb.h, 0);

    UINTN idx = 0; EFI_INPUT_KEY key;
    bs->WaitForEvent(1, &SystemTable->ConIn->WaitForKey, &idx);
    if (EFI_ERROR(SystemTable->ConIn->ReadKeyStroke(SystemTable->ConIn, &key))) continue;

    if (page == 0) {
      if (key.ScanCode == SCAN_ESC) running = FALSE;
      else if (key.UnicodeChar == '\r' || key.UnicodeChar == 'm' || key.UnicodeChar == 'M') { page = 1; sb_idx = 2; }
      else if (key.UnicodeChar == '0') { page = 1; sb_idx = 0; }
      else if (key.UnicodeChar == 'q' || key.UnicodeChar == 'Q') { preset = (uint8_t)((preset + 1u) % 4u); apply_preset(&cfg, preset); }
    } else {
      if (key.ScanCode == SCAN_ESC) page = 0;
      else if (key.UnicodeChar == 'm' || key.UnicodeChar == 'M') sb_idx = (sb_idx == 0) ? 2 : 0;
      else if (key.UnicodeChar >= '1' && key.UnicodeChar <= '3') { ch = (uint8_t)(key.UnicodeChar - '1'); sel = 0; sb_idx = 2; }
      else if (key.UnicodeChar == 'q' || key.UnicodeChar == 'Q') { preset = (uint8_t)((preset + 1u) % 4u); apply_preset(&cfg, preset); }
      else if (key.ScanCode == SCAN_LEFT && sel > 0) sel--;
      else if (key.ScanCode == SCAN_RIGHT && sel + 1 < cfg.PointCount[ch]) sel++;
      else if (key.ScanCode == SCAN_UP && cfg.Points[ch][sel].DutyPct < 100) {
        uint8_t nd = (uint8_t)((cfg.Points[ch][sel].DutyPct + 5 <= 100) ? cfg.Points[ch][sel].DutyPct + 5 : 100);
        if (sel + 1 == cfg.PointCount[ch] || nd <= cfg.Points[ch][sel + 1].DutyPct) cfg.Points[ch][sel].DutyPct = nd;
      } else if (key.ScanCode == SCAN_DOWN && cfg.Points[ch][sel].DutyPct > 0) {
        uint8_t nd = (uint8_t)((cfg.Points[ch][sel].DutyPct >= 5) ? cfg.Points[ch][sel].DutyPct - 5 : 0);
        if (sel == 0 || nd >= cfg.Points[ch][sel - 1].DutyPct) cfg.Points[ch][sel].DutyPct = nd;
      } else if (key.UnicodeChar == '+' || key.UnicodeChar == '=') {
        uint8_t nt = (uint8_t)(cfg.Points[ch][sel].TempC + 1);
        if (nt <= 100 && (sel + 1 == cfg.PointCount[ch] || nt < cfg.Points[ch][sel + 1].TempC)) cfg.Points[ch][sel].TempC = nt;
      } else if (key.UnicodeChar == '-') {
        uint8_t nt = (uint8_t)(cfg.Points[ch][sel].TempC - 1);
        if (nt >= 20 && (sel == 0 || nt > cfg.Points[ch][sel - 1].TempC)) cfg.Points[ch][sel].TempC = nt;
      } else if (key.UnicodeChar == 'e' || key.UnicodeChar == 'E') cfg.Flags ^= O4MF_FLAG_LINEAR_INTERP;
      else if (key.UnicodeChar == 'h' || key.UnicodeChar == 'H') cfg.HystDownC = (uint8_t)((cfg.HystDownC + 1u) % 11u);
      else if (key.UnicodeChar == 'r' || key.UnicodeChar == 'R') { load_defaults(&cfg); msg = "状态: 已恢复默认曲线"; }
      else if (key.UnicodeChar == 's' || key.UnicodeChar == 'S') {
        cfg.Seq++; O4mfFinalizeCrc(&cfg);
        if (O4mfValidateConfig(&cfg) == O4MF_ERR_OK) {
          EFI_STATUS vst = rt->SetVariable(LENOVO_O4M_FAN_CURVE_VAR_NAME, &gLenovoO4mFanCurveGuid,
            EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS, sizeof(cfg), &cfg);
          if (ec.PatchedEc) msg = o4mf_upload_commit(bs, &ec, &cfg) ? "状态: 已保存至 NVRAM 并写入 EC" : "状态: NVRAM 已保存（EC 校验失败）";
          else msg = EFI_ERROR(vst) ? "状态: NVRAM 保存失败" : "状态: 已保存至 NVRAM（校验码有效）";
        }
      }
    }
  }

  bs->FreePool(buf);
  return EFI_SUCCESS;
}
