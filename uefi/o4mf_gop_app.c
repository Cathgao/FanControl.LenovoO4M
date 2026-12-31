/** @file
  Lenovo Legion T5-26AMR5 (O4MF) Transparent UEFI GOP Fan Curve Editor.

  Design goals:
    - Zero OEM image imitation: no extracted wallpapers, logos, sidebars, or icons.
    - True transparent RGBA overlay (0xAARRGGBB, alpha=0 outside UI widgets)
      ready to be embedded directly inside the official UEFI setup screen.
    - Auto-adapts text/grid contrast to captured underlying framebuffer luminance
      (light-on-dark or dark-on-light), and restores the original screen on exit.
    - Linear interpolation only (option hidden, always forced ON).
    - CRC-8 hidden (still computed and validated internally on save/load/commit).
    - Adjustable HystDownC (0..15 C), EmaShift (0..4), CritTempC (60..ec_max C).
    - Restore Defaults resets per-channel default curves, clears NVRAM, AND sends
      O4MF_CMD_DISABLE to return the EC to stock closed-loop control logic.
**/

#include <stdint.h>
#include <stddef.h>
#include "o4mf_protocol.h"
#include "build/ui_font.h"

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
#define ByProtocol    2

#define EFI_VARIABLE_NON_VOLATILE       0x00000001u
#define EFI_VARIABLE_BOOTSERVICE_ACCESS 0x00000002u

#define SCAN_UP    0x01u
#define SCAN_DOWN  0x02u
#define SCAN_RIGHT 0x03u
#define SCAN_LEFT  0x04u
#define SCAN_ESC   0x17u

/* Logical overlay dimensions (centered cleanly with transparent margins) */
#define PANEL_W    960
#define PANEL_H    580
#define TEMP_MIN_C 20
#define TEMP_MAX_C 100

/* Layout coordinates inside PANEL_W x PANEL_H */
#define HDR_Y      14
#define HDR_H      34
#define BADGE_X    654
#define BADGE_W    180
#define EXIT_X     846
#define EXIT_W     90

#define TAB_Y      60
#define TAB_H      34

#define GX         68
#define GY         112
#define GW         868
#define GH         264

#define CARDS_Y    408
#define CARDS_H    40

#define PARAMS_Y   466
#define PARAM_H    30

#define HYST_LBL_X 68
#define HYST_MIN_X 140
#define HYST_VAL_X 170
#define HYST_VAL_W 54
#define HYST_PLS_X 226

#define EMA_LBL_X  326
#define EMA_MIN_X  398
#define EMA_VAL_X  428
#define EMA_VAL_W  68
#define EMA_PLS_X  498

#define CRIT_LBL_X 602
#define CRIT_MIN_X 674
#define CRIT_VAL_X 704
#define CRIT_VAL_W 58
#define CRIT_PLS_X 764

#define STEP_BTN_W 28

#define ACT_Y      514
#define ACT_H      32
#define SAVE_X     694
#define SAVE_W     116
#define RST_X      820
#define RST_W      116

#define HINT_Y     556

/* -------------------------------------------------------------------------
 * Minimal UEFI protocol definitions
 * ------------------------------------------------------------------------- */
typedef struct { UINT32 Data1; UINT16 Data2; UINT16 Data3; UINT8 Data4[8]; } EFI_GUID;
typedef struct { UINT64 Signature; UINT32 Revision; UINT32 HeaderSize; UINT32 CRC32; UINT32 Reserved; } EFI_TABLE_HEADER;
typedef struct { UINT16 ScanCode; CHAR16 UnicodeChar; } EFI_INPUT_KEY;

typedef struct {
  int32_t RelativeMovementX;
  int32_t RelativeMovementY;
  int32_t RelativeMovementZ;
  BOOLEAN LeftButton;
  BOOLEAN RightButton;
} EFI_SIMPLE_POINTER_STATE;

typedef struct {
  UINT64  ResolutionX;
  UINT64  ResolutionY;
  UINT64  ResolutionZ;
  BOOLEAN LeftButton;
  BOOLEAN RightButton;
} EFI_SIMPLE_POINTER_MODE;

typedef struct _EFI_SIMPLE_POINTER_PROTOCOL EFI_SIMPLE_POINTER_PROTOCOL;
struct _EFI_SIMPLE_POINTER_PROTOCOL {
  EFI_STATUS (EFIAPI *Reset)(EFI_SIMPLE_POINTER_PROTOCOL *This, BOOLEAN ExtendedVerification);
  EFI_STATUS (EFIAPI *GetState)(EFI_SIMPLE_POINTER_PROTOCOL *This, EFI_SIMPLE_POINTER_STATE *State);
  EFI_EVENT  WaitForInput;
  EFI_SIMPLE_POINTER_MODE *Mode;
};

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
typedef enum {
  EfiBltVideoFill = 0,
  EfiBltVideoToBltBuffer,
  EfiBltBufferToVideo,
  EfiBltVideoToVideo
} EFI_GRAPHICS_OUTPUT_BLT_OPERATION;
typedef struct {
  UINT32 Version, HorizontalResolution, VerticalResolution, PixelFormat, PixelInfo[4], PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;
typedef struct {
  UINT32 MaxMode, Mode;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
  UINTN SizeOfInfo;
  UINT64 FrameBufferBase;
  UINTN FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
  EFI_STATUS (EFIAPI *QueryMode)(EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 ModeNumber,
                                 UINTN *SizeOfInfo, EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info);
  EFI_STATUS (EFIAPI *SetMode)(EFI_GRAPHICS_OUTPUT_PROTOCOL *This, UINT32 ModeNumber);
  EFI_STATUS (EFIAPI *Blt)(EFI_GRAPHICS_OUTPUT_PROTOCOL *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *BltBuffer,
                           EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op,
                           UINTN SrcX, UINTN SrcY, UINTN DstX, UINTN DstY,
                           UINTN W, UINTN H, UINTN Delta);
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
};

typedef enum {
  EfiResetCold = 0,
  EfiResetWarm,
  EfiResetShutdown,
  EfiResetPlatformSpecific
} EFI_RESET_TYPE;

typedef struct {
  EFI_TABLE_HEADER Hdr;
  void *GetTime; void *SetTime; void *GetWakeupTime; void *SetWakeupTime;
  void *SetVirtualAddressMap; void *ConvertPointer;
  EFI_STATUS (EFIAPI *GetVariable)(const CHAR16 *Name, EFI_GUID *Guid, UINT32 *Attrs, UINTN *Size, void *Data);
  void *GetNextVariableName;
  EFI_STATUS (EFIAPI *SetVariable)(const CHAR16 *Name, EFI_GUID *Guid, UINT32 Attrs, UINTN Size, void *Data);
  void *GetNextHighMonotonicCount;
  void (EFIAPI *ResetSystem)(EFI_RESET_TYPE ResetType, EFI_STATUS ResetStatus, UINTN DataSize, void *ResetData);
} EFI_RUNTIME_SERVICES;

typedef struct {
  EFI_TABLE_HEADER Hdr;
  void *RaiseTPL; void *RestoreTPL; void *AllocatePages; void *FreePages; void *GetMemoryMap;
  EFI_STATUS (EFIAPI *AllocatePool)(int PoolType, UINTN Size, void **Buffer);
  EFI_STATUS (EFIAPI *FreePool)(void *Buffer);
  void *CreateEvent; void *SetTimer;
  EFI_STATUS (EFIAPI *WaitForEvent)(UINTN N, EFI_EVENT *Event, UINTN *Index);
  void *SignalEvent; void *CloseEvent;
  EFI_STATUS (EFIAPI *CheckEvent)(EFI_EVENT Event);
  void *InstallProtocolInterface; void *ReinstallProtocolInterface; void *UninstallProtocolInterface;
  EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE Handle, EFI_GUID *Protocol, void **Interface);
  void *Reserved; void *RegisterProtocolNotify; void *LocateHandle;
  void *LocateDevicePath; void *InstallConfigurationTable; void *LoadImage; void *StartImage;
  void *Exit; void *UnloadImage; void *ExitBootServices; void *GetNextMonotonicCount;
  EFI_STATUS (EFIAPI *Stall)(UINTN Microseconds);
  EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN Timeout, UINT64 Code, UINTN Size, CHAR16 *Data);
  void *ConnectController; void *DisconnectController; void *OpenProtocol; void *CloseProtocol;
  void *OpenProtocolInformation; void *ProtocolsPerHandle;
  EFI_STATUS (EFIAPI *LocateHandleBuffer)(int SearchType, EFI_GUID *Protocol, void *SearchKey,
                                          UINTN *NoHandles, EFI_HANDLE **Buffer);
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
static EFI_GUID gEfiSimplePointerProtocolGuid = {
  0x31878c87u, 0x0b75u, 0x11d5u, { 0x9a, 0x4f, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d }
};
static EFI_GUID gLenovoO4mFanCurveGuid = LENOVO_O4M_FAN_CURVE_GUID;

void *memset(void *dst, int c, size_t n) {
  uint8_t *p = (uint8_t *)dst;
  while (n--) *p++ = (uint8_t)c;
  return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  while (n--) *d++ = *s++;
  return dst;
}

static inline void outb(uint16_t port, uint8_t val) {
  __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
  uint8_t v;
  __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
  return v;
}

/* -------------------------------------------------------------------------
 * IT8638E PMC2 discovery & O4MF mailbox client (2000ms timeout for v1/v2)
 * ------------------------------------------------------------------------- */
typedef struct {
  BOOLEAN Present;
  BOOLEAN PatchedEc;
  UINT16  DataPort;
  UINT16  CmdPort;
  UINT8   Seq;
} EC_CTX;

static uint8_t sio_rd(uint8_t r) { outb(0x2E, r); return inb(0x2F); }
static void    sio_wr(uint8_t r, uint8_t v) { outb(0x2E, r); outb(0x2F, v); }

static BOOLEAN discover_it8638_pmc2(EC_CTX *ctx) {
  memset(ctx, 0, sizeof(*ctx));
  outb(0x2E, 0x87); outb(0x2E, 0x01); outb(0x2E, 0x55); outb(0x2E, 0x55);
  uint16_t cid = (uint16_t)(((uint16_t)sio_rd(0x20) << 8) | sio_rd(0x21));
  if (cid != 0x8638u) { sio_wr(0x02, 0x02); return FALSE; }
  uint8_t orig = sio_rd(0x07);
  sio_wr(0x07, 0x12);
  uint8_t en = sio_rd(0x30);
  uint16_t b1 = (uint16_t)(((uint16_t)sio_rd(0x60) << 8) | sio_rd(0x61));
  uint16_t b2 = (uint16_t)(((uint16_t)sio_rd(0x62) << 8) | sio_rd(0x63));
  sio_wr(0x07, orig);
  sio_wr(0x02, 0x02);
  if (!(en & 1u) || !b1 || !b2) return FALSE;
  ctx->Present = TRUE;
  ctx->DataPort = b1;
  ctx->CmdPort = b2;
  return TRUE;
}

static BOOLEAN wait_ibf(EFI_BOOT_SERVICES *bs, uint16_t p) {
  for (int i = 0; i < 10000; i++) { if (!(inb(p) & 2u)) return TRUE; bs->Stall(1); }
  return FALSE;
}
static BOOLEAN wait_obf(EFI_BOOT_SERVICES *bs, uint16_t p) {
  for (int i = 0; i < 10000; i++) { if (inb(p) & 1u) return TRUE; bs->Stall(1); }
  return FALSE;
}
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
  for (uint8_t i = 0; i < 4; i++) {
    if (!pmc2_wr(bs, ctx, (uint8_t)(O4MF_MB_DATA0 + i), in ? in[i] : 0u)) return FALSE;
  }
  if (!pmc2_wr(bs, ctx, O4MF_MB_SEQ, seq) || !pmc2_wr(bs, ctx, O4MF_MB_CMD, cmd)) return FALSE;

  uint8_t ack = 0, cmd_reg = 0;
  /* Up to 2000 ms timeout (EC v2 typically replies in ~14 ms, v1 in ~520 ms) */
  for (int r = 0; r < 2000; r++) {
    bs->Stall(1000);
    if (pmc2_rd(bs, ctx, O4MF_MB_ACK_SEQ, &ack) &&
        pmc2_rd(bs, ctx, O4MF_MB_CMD, &cmd_reg) &&
        ack == seq && !cmd_reg) {
      break;
    }
  }
  if (ack != seq || cmd_reg) return FALSE;
  if (out) {
    for (uint8_t i = 0; i < 4; i++) {
      if (!pmc2_rd(bs, ctx, (uint8_t)(O4MF_MB_DATA0 + i), &out[i])) return FALSE;
    }
  }
  if (err_out && !pmc2_rd(bs, ctx, O4MF_MB_ERR, err_out)) return FALSE;
  if (st_out && !pmc2_rd(bs, ctx, O4MF_MB_STATUS, st_out)) return FALSE;
  return TRUE;
}

static BOOLEAN o4mf_ping(EFI_BOOT_SERVICES *bs, EC_CTX *ctx) {
  const uint8_t tok[4] = { 0x5Au, 0xA5u, 0x3Cu, 0xC3u };
  uint8_t resp[4] = {0}, err = 0xFF;
  if (!ctx->Present || !o4mf_cmd(bs, ctx, O4MF_CMD_PING, 0, 0, tok, resp, &err, NULL)) return FALSE;
  for (int i = 0; i < 4; i++) {
    if ((uint8_t)(resp[i] ^ tok[i]) != 0xFFu) return FALSE;
  }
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
      o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL);
      return FALSE;
    }
  }
  for (uint8_t off = 0; off < O4MF_CFG_SIZE; off = (uint8_t)(off + 4u)) {
    in[0] = 1; in[1] = in[2] = in[3] = 0;
    if (!o4mf_cmd(bs, ctx, O4MF_CMD_READ_CHUNK, off, 4, in, out, &err, &st) || err != O4MF_ERR_OK) {
      o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL);
      return FALSE;
    }
    for (int i = 0; i < 4; i++) {
      if (out[i] != raw[off + i]) {
        o4mf_cmd(bs, ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL);
        return FALSE;
      }
    }
  }
  return o4mf_cmd(bs, ctx, O4MF_CMD_COMMIT, 0, 0, NULL, NULL, &err, &st) &&
         err == O4MF_ERR_OK && (st & O4MF_ST_ACTIVE_VALID);
}

/* -------------------------------------------------------------------------
 * UI State & Theme (auto-adapts contrast to underlying screen luminance)
 * ------------------------------------------------------------------------- */
enum {
  STATUS_INFO = 0,
  STATUS_OK   = 1,
  STATUS_ERR  = 2,
};

typedef struct {
  uint8_t ch;
  uint8_t sel;
  BOOLEAN ec_connected;
  BOOLEAN ec_active;
  BOOLEAN ec_crit_active;
  BOOLEAN have_telemetry;
  uint8_t ec_duty[O4MF_MAX_CHANNELS];
  uint8_t ec_raw_temp;
  uint8_t ec_filt_temp;
  uint8_t ec_crit_limit; /* raw PMC2[0x00], 0 if unknown */
  uint16_t scr_w;
  uint16_t scr_h;
  uint8_t status_kind;
  const char *msg;
} UI_STATE;

typedef struct { uint8_t r, g, b, a; } COL;

typedef struct {
  BOOLEAN light_bg;
  COL text;
  COL text_muted;
  COL accent;
  COL accent_fill;
  COL accent_soft;
  COL accent_text;
  COL border;
  COL border_subtle;
  COL grid;
  COL widget_tint;
  COL danger;
  COL ok;
  COL warn;
  COL dot_inner;
} UI_THEME;

static void make_theme(UI_THEME *th, BOOLEAN light_bg) {
  th->light_bg = light_bg;
  if (light_bg) {
    /* High-contrast palette over light official UEFI setup screens */
    th->text          = (COL){  24,  34,  48, 255 };
    th->text_muted    = (COL){  86,  98, 116, 255 };
    th->accent        = (COL){  10,  86, 166, 255 };
    th->accent_fill   = (COL){  10,  86, 166, 240 };
    th->accent_soft   = (COL){  10,  86, 166,  38 };
    th->accent_text   = (COL){ 255, 255, 255, 255 };
    th->border        = (COL){  30,  48,  72,  95 };
    th->border_subtle = (COL){  30,  48,  72,  52 };
    th->grid          = (COL){  30,  48,  72,  36 };
    th->widget_tint   = (COL){  15,  23,  42,  14 };
    th->danger        = (COL){ 210,  52,  48, 240 };
    th->ok            = (COL){  22, 138,  74, 255 };
    th->warn          = (COL){ 176, 108,  12, 255 };
    th->dot_inner     = (COL){ 255, 255, 255, 255 };
  } else {
    /* High-contrast palette over dark UEFI boot / shell screens */
    th->text          = (COL){ 234, 240, 248, 255 };
    th->text_muted    = (COL){ 156, 170, 190, 255 };
    th->accent        = (COL){  66, 153, 255, 255 };
    th->accent_fill   = (COL){  37, 112, 212, 240 };
    th->accent_soft   = (COL){  66, 153, 255,  44 };
    th->accent_text   = (COL){ 255, 255, 255, 255 };
    th->border        = (COL){ 214, 226, 242,  95 };
    th->border_subtle = (COL){ 214, 226, 242,  48 };
    th->grid          = (COL){ 214, 226, 242,  34 };
    th->widget_tint   = (COL){ 255, 255, 255,  18 };
    th->danger        = (COL){ 248,  96,  90, 240 };
    th->ok            = (COL){  64, 208, 132, 255 };
    th->warn          = (COL){ 248, 188,  68, 255 };
    th->dot_inner     = (COL){ 255, 255, 255, 255 };
  }
}

static uint8_t effective_crit_max(const UI_STATE *ui) {
  if (ui->ec_connected && ui->ec_crit_limit >= 60 && ui->ec_crit_limit <= 105) {
    return ui->ec_crit_limit;
  }
  return 105u;
}

static uint8_t effective_crit_temp(const O4MF_CONFIG *cfg, const UI_STATE *ui) {
  uint8_t c = cfg->CritTempC;
  if (ui->ec_connected && ui->ec_crit_limit >= 40 && ui->ec_crit_limit <= 115 &&
      ui->ec_crit_limit < c) {
    c = ui->ec_crit_limit;
  }
  return c;
}

/* -------------------------------------------------------------------------
 * Transparent RGBA overlay renderer (0xAARRGGBB, straight alpha)
 * ------------------------------------------------------------------------- */
typedef struct {
  uint32_t *px;
  int w;
  int h;
} O4MF_RGBA_FB;

static inline void rgba_clear(O4MF_RGBA_FB *fb) {
  memset(fb->px, 0, (size_t)fb->w * (size_t)fb->h * sizeof(uint32_t));
}

static inline void rgba_blend(O4MF_RGBA_FB *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t sa) {
  if ((unsigned)x >= (unsigned)fb->w || (unsigned)y >= (unsigned)fb->h || !sa) return;
  uint32_t *p = &fb->px[y * fb->w + x];
  if (sa == 255u) {
    *p = (255u << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    return;
  }
  uint32_t dst = *p;
  uint32_t da  = (dst >> 24) & 0xFFu;
  if (da == 0u) {
    *p = ((uint32_t)sa << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    return;
  }
  uint32_t dr = (dst >> 16) & 0xFFu;
  uint32_t dg = (dst >> 8)  & 0xFFu;
  uint32_t db =  dst        & 0xFFu;
  uint32_t inv_sa = 255u - sa;
  uint32_t oa = sa + (da * inv_sa + 127u) / 255u;
  if (oa == 0u) { *p = 0; return; }
  uint32_t or_ = (r * sa + (dr * da * inv_sa + 127u) / 255u + oa / 2u) / oa;
  uint32_t og_ = (g * sa + (dg * da * inv_sa + 127u) / 255u + oa / 2u) / oa;
  uint32_t ob_ = (b * sa + (db * da * inv_sa + 127u) / 255u + oa / 2u) / oa;
  if (or_ > 255u) or_ = 255u;
  if (og_ > 255u) og_ = 255u;
  if (ob_ > 255u) ob_ = 255u;
  *p = (oa << 24) | (or_ << 16) | (og_ << 8) | ob_;
}

static inline void rgba_blend_c(O4MF_RGBA_FB *fb, int x, int y, COL c) {
  rgba_blend(fb, x, y, c.r, c.g, c.b, c.a);
}

static void fb_fill(O4MF_RGBA_FB *fb, int x, int y, int w, int h, COL c) {
  if (!c.a || w <= 0 || h <= 0) return;
  for (int j = 0; j < h; j++) {
    for (int i = 0; i < w; i++) rgba_blend_c(fb, x + i, y + j, c);
  }
}

static void fb_rect(O4MF_RGBA_FB *fb, int x, int y, int w, int h, COL fill, COL brd) {
  if (fill.a) fb_fill(fb, x + 1, y + 1, w - 2, h - 2, fill);
  if (brd.a) {
    fb_fill(fb, x, y, w, 1, brd);
    fb_fill(fb, x, y + h - 1, w, 1, brd);
    fb_fill(fb, x, y + 1, 1, h - 2, brd);
    fb_fill(fb, x + w - 1, y + 1, 1, h - 2, brd);
  }
}

static int in_rr(int px, int py, int w, int h, int rad) {
  int cx = (px < rad) ? rad : (px >= w - rad ? w - rad - 1 : px);
  int cy = (py < rad) ? rad : (py >= h - rad ? h - rad - 1 : py);
  int dx = px - cx, dy = py - cy;
  return dx * dx + dy * dy <= rad * rad;
}

static void fb_rr(O4MF_RGBA_FB *fb, int x, int y, int w, int h, int rad, COL fill, COL brd) {
  for (int j = 0; j < h; j++) {
    for (int i = 0; i < w; i++) {
      if (!in_rr(i, j, w, h, rad)) continue;
      int edge = brd.a && (!i || !j || i == w - 1 || j == h - 1 ||
        !in_rr(i - 1, j, w, h, rad) || !in_rr(i + 1, j, w, h, rad) ||
        !in_rr(i, j - 1, w, h, rad) || !in_rr(i, j + 1, w, h, rad));
      if (edge) rgba_blend_c(fb, x + i, y + j, brd);
      else if (fill.a) rgba_blend_c(fb, x + i, y + j, fill);
    }
  }
}

/* Integer anti-aliased circle (smooth node edges) */
static void fb_circle_aa(O4MF_RGBA_FB *fb, int cx, int cy, int rad, COL c) {
  int r1 = rad + 1;
  int r_out_sq = rad * rad * 16;
  int r_aa_sq  = (rad + 1) * (rad + 1) * 16;
  for (int dy = -r1; dy <= r1; dy++) {
    for (int dx = -r1; dx <= r1; dx++) {
      int d2 = (dx * dx + dy * dy) * 16;
      if (d2 <= r_out_sq) {
        rgba_blend_c(fb, cx + dx, cy + dy, c);
      } else if (d2 < r_aa_sq) {
        uint32_t span = (uint32_t)(r_aa_sq - r_out_sq);
        uint32_t rem  = (uint32_t)(r_aa_sq - d2);
        uint8_t a = (uint8_t)((c.a * rem) / (span ? span : 1u));
        rgba_blend(fb, cx + dx, cy + dy, c.r, c.g, c.b, a);
      }
    }
  }
}

/* Integer anti-aliased segment (smooth fan curve line, zero floating point) */
static void fb_line_aa(O4MF_RGBA_FB *fb, int x0, int y0, int x1, int y1, int half_w_q4, COL c) {
  int minx = (x0 < x1 ? x0 : x1) - 3;
  int maxx = (x0 > x1 ? x0 : x1) + 3;
  int miny = (y0 < y1 ? y0 : y1) - 3;
  int maxy = (y0 > y1 ? y0 : y1) + 3;
  int64_t vx = x1 - x0;
  int64_t vy = y1 - y0;
  int64_t len2 = vx * vx + vy * vy;
  if (len2 == 0) {
    fb_circle_aa(fb, x0, y0, 2, c);
    return;
  }
  /* Compute integer square root of len2 scaled by 16 for sub-pixel distance */
  uint64_t n = (uint64_t)len2 * 256u;
  uint64_t root = 0;
  uint64_t bit = 1ull << 62;
  while (bit > n) bit >>= 2;
  while (bit != 0) {
    if (n >= root + bit) { n -= root + bit; root = (root >> 1) + bit; }
    else root >>= 1;
    bit >>= 2;
  }
  if (root == 0) return;

  int64_t feather_q4 = 16; /* 1px AA feather */
  for (int y = miny; y <= maxy; y++) {
    for (int x = minx; x <= maxx; x++) {
      int64_t wx = x - x0;
      int64_t wy = y - y0;
      int64_t proj = wx * vx + wy * vy;
      int64_t dx, dy;
      if (proj <= 0) {
        dx = wx; dy = wy;
      } else if (proj >= len2) {
        dx = x - x1; dy = y - y1;
      } else {
        /* Perpendicular distance using cross product */
        int64_t cross = wx * vy - wy * vx;
        if (cross < 0) cross = -cross;
        int64_t dist_q4 = (cross * 256) / (int64_t)root;
        if (dist_q4 <= half_w_q4) {
          rgba_blend_c(fb, x, y, c);
        } else if (dist_q4 < half_w_q4 + feather_q4) {
          uint8_t a = (uint8_t)((c.a * (half_w_q4 + feather_q4 - dist_q4)) / feather_q4);
          rgba_blend(fb, x, y, c.r, c.g, c.b, a);
        }
        continue;
      }
      int64_t ed2 = (dx * dx + dy * dy) * 256;
      int64_t lim = half_w_q4 + feather_q4;
      if (ed2 <= half_w_q4 * half_w_q4) {
        rgba_blend_c(fb, x, y, c);
      } else if (ed2 < lim * lim) {
        uint64_t en = (uint64_t)ed2, er = 0, eb = 1ull << 30;
        while (eb > en) eb >>= 2;
        while (eb != 0) {
          if (en >= er + eb) { en -= er + eb; er = (er >> 1) + eb; }
          else er >>= 1;
          eb >>= 2;
        }
        if ((int64_t)er < lim) {
          uint8_t a = (uint8_t)((c.a * (lim - (int64_t)er)) / feather_q4);
          rgba_blend(fb, x, y, c.r, c.g, c.b, a);
        }
      }
    }
  }
}

static void fb_vdashed(O4MF_RGBA_FB *fb, int x, int y0, int y1, int dash, int gap, COL c) {
  int period = dash + gap;
  for (int y = y0; y <= y1; y++) {
    if (((y - y0) % period) < dash) {
      rgba_blend_c(fb, x, y, c);
      rgba_blend_c(fb, x + 1, y, c);
    }
  }
}

static uint32_t next_utf8(const char **p) {
  const uint8_t *s = (const uint8_t *)*p;
  if (!*s) return 0;
  if (s[0] < 0x80) { *p += 1; return s[0]; }
  if ((s[0] & 0xE0) == 0xC0 && s[1]) {
    *p += 2;
    return ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
  }
  if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
    *p += 3;
    return ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
  }
  *p += 1;
  return '?';
}

static const UiGlyph *find_glyph_cp(uint32_t cp, int bold) {
  const UiGlyph *tbl = bold ? UI_BFONT_GLYPHS : UI_FONT_GLYPHS;
  int lo = 0, hi = (bold ? UI_BFONT_COUNT : UI_FONT_COUNT) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    if (tbl[mid].cp == cp) return &tbl[mid];
    if (tbl[mid].cp < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return &tbl[0];
}

static int measure_text(const char *s, int bold) {
  const char *p = s;
  int w = 0;
  uint32_t cp;
  while ((cp = next_utf8(&p)) != 0) w += find_glyph_cp(cp, bold)->adv;
  return w;
}

static int fb_text(O4MF_RGBA_FB *fb, int x, int y, const char *s, COL c, int bold) {
  const uint8_t *atlas = bold ? UI_BFONT_ALPHA : UI_FONT_ALPHA;
  const char *p = s;
  int cx = x;
  uint32_t cp;
  while ((cp = next_utf8(&p)) != 0) {
    const UiGlyph *gl = find_glyph_cp(cp, bold);
    if (gl->w > 0) {
      const uint8_t *bmp = atlas + gl->off;
      for (int gy = 0; gy < gl->h; gy++) {
        for (int gx = 0; gx < gl->w; gx++) {
          uint8_t ga = bmp[gy * gl->w + gx];
          if (ga) rgba_blend(fb, cx + gx, y + gy, c.r, c.g, c.b, (uint8_t)((ga * c.a) / 255u));
        }
      }
    }
    cx += gl->adv;
  }
  return cx - x;
}

static void fb_text_center(O4MF_RGBA_FB *fb, int rx, int ry, int rw, int rh,
                           const char *s, COL c, int bold) {
  int tw = measure_text(s, bold);
  int fh = bold ? UI_BFONT_H : UI_FONT_H;
  fb_text(fb, rx + (rw - tw) / 2, ry + (rh - fh) / 2, s, c, bold);
}

static void draw_stepper_btn(O4MF_RGBA_FB *fb, int x, int y, int w, int h,
                             int is_plus, int enabled, const UI_THEME *th) {
  COL brd = enabled ? th->border : th->border_subtle;
  COL fill = enabled ? th->widget_tint : (COL){ 0, 0, 0, 0 };
  COL fg = enabled ? th->text : th->text_muted;
  if (!enabled) fg.a = 110;
  fb_rr(fb, x, y, w, h, 4, fill, brd);
  int cx = x + w / 2;
  int cy = y + h / 2;
  fb_fill(fb, cx - 5, cy - 1, 10, 2, fg);
  if (is_plus) fb_fill(fb, cx - 1, cy - 5, 2, 10, fg);
}

static char *append_str(char *dst, const char *s) {
  while (*s) *dst++ = *s++;
  *dst = '\0';
  return dst;
}

static char *append_u8(char *dst, uint8_t v) {
  if (v >= 100) *dst++ = (char)('0' + v / 100);
  if (v >= 10)  *dst++ = (char)('0' + (v / 10) % 10);
  *dst++ = (char)('0' + v % 10);
  *dst = '\0';
  return dst;
}

static char *append_u32(char *dst, uint32_t v) {
  char tmp[12];
  int n = 0;
  if (v == 0u) { *dst++ = '0'; *dst = '\0'; return dst; }
  while (v > 0u) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
  while (n > 0) *dst++ = tmp[--n];
  *dst = '\0';
  return dst;
}

static void fmt_u8(char *buf, uint8_t v) { append_u8(buf, v); }

/* -------------------------------------------------------------------------
 * Per-channel factory-style defaults (matches fan_curve_proto.py)
 * ------------------------------------------------------------------------- */
static void load_defaults(O4MF_CONFIG *cfg) {
  memset(cfg, 0, sizeof(*cfg));
  cfg->Magic[0]      = O4MF_MAGIC_0;
  cfg->Magic[1]      = O4MF_MAGIC_1;
  cfg->Magic[2]      = O4MF_MAGIC_2;
  cfg->Magic[3]      = O4MF_MAGIC_3;
  cfg->Version       = O4MF_PROTO_VERSION;
  cfg->Seq           = 1;
  cfg->Flags         = O4MF_FLAG_ENABLE | O4MF_FLAG_HOLD_GLITCH | O4MF_FLAG_LINEAR_INTERP;
  cfg->ChEnable      = 0x07u;
  cfg->TempSource    = O4MF_TEMP_SRC_TEMP4;
  cfg->EmaShift      = 2;
  cfg->HystDownC     = 3;
  cfg->RampUpPct     = 20;
  cfg->RampDownPct   = 5;
  cfg->CritTempC     = 90;
  cfg->CritDutyPct   = 100;
  cfg->MinValidTempC = 10;
  cfg->MaxValidTempC = 115;

  cfg->PointCount[0] = 5;
  cfg->Points[0][0]  = (O4MF_POINT){ 30, 25 };
  cfg->Points[0][1]  = (O4MF_POINT){ 45, 35 };
  cfg->Points[0][2]  = (O4MF_POINT){ 60, 55 };
  cfg->Points[0][3]  = (O4MF_POINT){ 75, 80 };
  cfg->Points[0][4]  = (O4MF_POINT){ 85, 100 };

  cfg->PointCount[1] = 5;
  cfg->Points[1][0]  = (O4MF_POINT){ 30, 20 };
  cfg->Points[1][1]  = (O4MF_POINT){ 50, 35 };
  cfg->Points[1][2]  = (O4MF_POINT){ 65, 55 };
  cfg->Points[1][3]  = (O4MF_POINT){ 80, 85 };
  cfg->Points[1][4]  = (O4MF_POINT){ 90, 100 };

  cfg->PointCount[2] = 5;
  cfg->Points[2][0]  = (O4MF_POINT){ 30, 25 };
  cfg->Points[2][1]  = (O4MF_POINT){ 50, 40 };
  cfg->Points[2][2]  = (O4MF_POINT){ 65, 60 };
  cfg->Points[2][3]  = (O4MF_POINT){ 80, 85 };
  cfg->Points[2][4]  = (O4MF_POINT){ 90, 100 };

  O4mfFinalizeCrc(cfg);
}

/* -------------------------------------------------------------------------
 * Reusable transparent fan curve overlay renderer
 * (Zero opaque backdrop — drops directly over any UEFI screen buffer)
 * ------------------------------------------------------------------------- */
static void o4mf_render_overlay(O4MF_RGBA_FB *fb, const O4MF_CONFIG *cfg,
                                const UI_STATE *ui, const UI_THEME *th) {
  static const char *ch_labels[3] = { "FAN1 散热器", "FAN2 后置", "FAN3 顶/前" };
  static const int   ch_x[3]      = { 24, 166, 298 };
  static const int   ch_w[3]      = { 132, 122, 132 };
  static const char *ema_lvl[5]   = { "0 (关)", "1 (快)", "2 (中)", "3 (稳)", "4 (慢)" };

  char buf[64];
  char *q;

  rgba_clear(fb);

  /* --- Header bar --- */
  fb_text(fb, 24, HDR_Y + 6, "自定义风扇曲线", th->text, 1);

  /* EC mode badge */
  COL badge_dot = th->warn;
  const char *badge_txt = "离线预览";
  if (ui->ec_connected) {
    if (ui->ec_crit_active) {
      badge_dot = th->danger;
      badge_txt = "高温保护中";
    } else if (ui->ec_active) {
      badge_dot = th->accent;
      badge_txt = "自定义曲线运行中";
    } else {
      badge_dot = th->ok;
      badge_txt = "原厂控制逻辑";
    }
  }
  fb_rr(fb, BADGE_X, HDR_Y + 2, BADGE_W, 30, 15, th->widget_tint, th->border_subtle);
  fb_circle_aa(fb, BADGE_X + 16, HDR_Y + 17, 4, badge_dot);
  fb_text(fb, BADGE_X + 28, HDR_Y + 7, badge_txt, th->text, 0);

  /* Reboot button */
  fb_rr(fb, EXIT_X, HDR_Y + 2, EXIT_W, 30, 5, th->widget_tint, th->border);
  fb_text_center(fb, EXIT_X, HDR_Y + 2, EXIT_W, 30, "重启 [ESC]", th->text, 0);

  /* Subtle header hairline */
  fb_fill(fb, 24, HDR_Y + HDR_H + 4, PANEL_W - 48, 1, th->border_subtle);

  /* --- Channel tabs & live telemetry --- */
  for (uint8_t i = 0; i < 3; i++) {
    int act = (i == ui->ch);
    fb_rr(fb, ch_x[i], TAB_Y, ch_w[i], TAB_H, 5,
          act ? th->accent_fill : th->widget_tint,
          act ? th->accent_fill : th->border_subtle);
    fb_text_center(fb, ch_x[i], TAB_Y, ch_w[i], TAB_H,
                   ch_labels[i], act ? th->accent_text : th->text, act);
  }

  if (ui->have_telemetry) {
    uint8_t disp_t = (ui->ec_active && ui->ec_filt_temp != 0xFFu)
      ? ui->ec_filt_temp
      : ui->ec_raw_temp;
    q = append_str(buf, "当前: ");
    q = append_u8(q, disp_t);
    q = append_str(q, "°C   FAN");
    q = append_u8(q, (uint8_t)(ui->ch + 1u));
    q = append_str(q, ": ");
    q = append_u8(q, ui->ec_duty[ui->ch]);
    append_str(q, "%");
    int tw = measure_text(buf, 0);
    fb_text(fb, GX + GW - tw, TAB_Y + 7, buf, th->text_muted, 0);
  }

  /* --- Fan curve plot (transparent interior!) --- */
  fb_rect(fb, GX, GY, GW, GH, (COL){ 0, 0, 0, 0 }, th->border);

  for (int d = 0; d <= 100; d += 20) {
    int y = GY + GH - (d * GH) / 100;
    if (d > 0 && d < 100) fb_fill(fb, GX + 1, y, GW - 2, 1, th->grid);
    fmt_u8(buf, (uint8_t)d);
    int tw = measure_text(buf, 0);
    fb_text(fb, GX - tw - 10, y - 10, buf, th->text_muted, 0);
  }
  for (int t = TEMP_MIN_C; t <= TEMP_MAX_C; t += 10) {
    int x = GX + ((t - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
    if (t > TEMP_MIN_C && t < TEMP_MAX_C) fb_fill(fb, x, GY + 1, 1, GH - 2, th->grid);
    q = append_u8(buf, (uint8_t)t);
    if (t == TEMP_MAX_C) append_str(q, "°C");
    int tw = measure_text(buf, 0);
    fb_text(fb, x - tw / 2, GY + GH + 8, buf, th->text_muted, 0);
  }

  /* Soft translucent fill beneath curve (linear interpolation only) */
  uint8_t ch = ui->ch;
  uint8_t np = cfg->PointCount[ch];
  for (int px_x = GX + 1; px_x < GX + GW - 1; px_x++) {
    int t = TEMP_MIN_C + ((px_x - GX) * (TEMP_MAX_C - TEMP_MIN_C)) / GW;
    uint8_t d = O4mfEvalCurve(cfg->Points[ch], np, (uint8_t)t, 1u);
    int cy = GY + GH - (d * GH) / 100;
    if (cy < GY + 1) cy = GY + 1;
    for (int py = cy; py < GY + GH - 1; py++) {
      rgba_blend_c(fb, px_x, py, th->accent_soft);
    }
  }

  /* Critical over-temp vertical dashed line */
  uint8_t eff_crit = effective_crit_temp(cfg, ui);
  if (eff_crit >= TEMP_MIN_C && eff_crit <= TEMP_MAX_C) {
    int rx = GX + ((eff_crit - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
    fb_vdashed(fb, rx, GY + 2, GY + GH - 2, 6, 4, th->danger);
    q = append_str(buf, "保护 ");
    q = append_u8(q, eff_crit);
    append_str(q, "°");
    int tw = measure_text(buf, 1);
    int lx = (rx + 8 + tw < GX + GW - 4) ? (rx + 8) : (rx - tw - 8);
    fb_text(fb, lx, GY + GH - 26, buf, th->danger, 1);
  }

  /* Smooth anti-aliased linear curve segments (drawn directly between points) */
  if (np >= 2) {
    int t_first = cfg->Points[ch][0].TempC;
    int d_first = cfg->Points[ch][0].DutyPct;
    int x_first = GX + ((t_first - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
    int y_first = GY + GH - (d_first * GH) / 100;
    if (x_first > GX) {
      fb_line_aa(fb, GX, y_first, x_first, y_first, 20, th->accent);
    }
    for (uint8_t i = 0; i < (uint8_t)(np - 1u); i++) {
      int t0 = cfg->Points[ch][i].TempC, d0 = cfg->Points[ch][i].DutyPct;
      int t1 = cfg->Points[ch][i + 1u].TempC, d1 = cfg->Points[ch][i + 1u].DutyPct;
      int x0 = GX + ((t0 - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
      int y0 = GY + GH - (d0 * GH) / 100;
      int x1 = GX + ((t1 - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
      int y1 = GY + GH - (d1 * GH) / 100;
      fb_line_aa(fb, x0, y0, x1, y1, 20, th->accent);
    }
    int t_last = cfg->Points[ch][np - 1u].TempC;
    int d_last = cfg->Points[ch][np - 1u].DutyPct;
    int x_last = GX + ((t_last - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
    int y_last = GY + GH - (d_last * GH) / 100;
    if (x_last < GX + GW) {
      fb_line_aa(fb, x_last, y_last, GX + GW, y_last, 20, th->accent);
    }
  }

  /* Optional live temperature dot on curve */
  if (ui->have_telemetry) {
    int lt = (ui->ec_active && ui->ec_filt_temp != 0xFFu)
      ? ui->ec_filt_temp
      : ui->ec_raw_temp;
    if (lt >= TEMP_MIN_C && lt <= TEMP_MAX_C) {
      int lx = GX + ((lt - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
      int ld = ui->ec_duty[ch];
      int ly = GY + GH - (ld * GH) / 100;
      COL live_col = th->ok;
      live_col.a = 150;
      fb_vdashed(fb, lx, GY + 2, GY + GH - 2, 3, 5, live_col);
      fb_circle_aa(fb, lx, ly, 4, th->ok);
    }
  }

  /* Control point nodes */
  for (uint8_t i = 0; i < np; i++) {
    int t = cfg->Points[ch][i].TempC;
    int d = cfg->Points[ch][i].DutyPct;
    if (t < TEMP_MIN_C) t = TEMP_MIN_C;
    if (t > TEMP_MAX_C) t = TEMP_MAX_C;
    int nx = GX + ((t - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
    int ny = GY + GH - (d * GH) / 100;
    if (i == ui->sel) {
      COL halo = th->accent; halo.a = 80;
      fb_circle_aa(fb, nx, ny, 12, halo);
      fb_circle_aa(fb, nx, ny, 7, th->accent);
      fb_circle_aa(fb, nx, ny, 3, th->dot_inner);
    } else {
      fb_circle_aa(fb, nx, ny, 6, th->accent);
      fb_circle_aa(fb, nx, ny, 2, th->dot_inner);
    }
  }

  /* --- Control point cards (P1..P5) --- */
  int card_gap = 10;
  int card_w = (GW - (np - 1) * card_gap) / np;
  for (uint8_t i = 0; i < np; i++) {
    int tx = GX + i * (card_w + card_gap);
    int act = (i == ui->sel);
    fb_rr(fb, tx, CARDS_Y, card_w, CARDS_H, 5,
          act ? th->accent_fill : th->widget_tint,
          act ? th->accent_fill : th->border_subtle);
    char pl[4] = { 'P', (char)('1' + i), '\0' };
    COL c_lbl  = act ? th->accent_text : th->text_muted;
    COL c_val  = act ? th->accent_text : th->text;
    COL c_duty = act ? th->accent_text : th->accent;
    fb_text(fb, tx + 12, CARDS_Y + 9, pl, c_lbl, 1);

    q = append_u8(buf, cfg->Points[ch][i].TempC);
    append_str(q, "°C");
    fb_text(fb, tx + 52, CARDS_Y + 10, buf, c_val, act);

    q = append_u8(buf, cfg->Points[ch][i].DutyPct);
    append_str(q, "%");
    int dw = measure_text(buf, 1);
    fb_text(fb, tx + card_w - dw - 12, CARDS_Y + 9, buf, c_duty, 1);
  }

  /* --- Adjustable parameter row (NO Interpolation, NO CRC-8) --- */
  /* 1. 降温滞后: 0..15 C */
  fb_text(fb, HYST_LBL_X, PARAMS_Y + 5, "降温滞后", th->text_muted, 0);
  draw_stepper_btn(fb, HYST_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 0, cfg->HystDownC > 0, th);
  q = append_u8(buf, cfg->HystDownC);
  append_str(q, "°C");
  fb_text_center(fb, HYST_VAL_X, PARAMS_Y, HYST_VAL_W, PARAM_H, buf, th->text, 1);
  draw_stepper_btn(fb, HYST_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 1, cfg->HystDownC < 15, th);

  /* 2. EMA滤波: 0..4 */
  fb_text(fb, EMA_LBL_X, PARAMS_Y + 5, "EMA滤波", th->text_muted, 0);
  draw_stepper_btn(fb, EMA_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 0, cfg->EmaShift > 0, th);
  uint8_t ek = (cfg->EmaShift <= 4) ? cfg->EmaShift : 4;
  fb_text_center(fb, EMA_VAL_X, PARAMS_Y, EMA_VAL_W, PARAM_H, ema_lvl[ek], th->text, 1);
  draw_stepper_btn(fb, EMA_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 1, cfg->EmaShift < 4, th);

  /* 3. 高温保护: 60..ec_max C */
  uint8_t crit_max = effective_crit_max(ui);
  fb_text(fb, CRIT_LBL_X, PARAMS_Y + 5, "高温保护", th->text_muted, 0);
  draw_stepper_btn(fb, CRIT_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 0, eff_crit > 60, th);
  q = append_u8(buf, eff_crit);
  append_str(q, "°C");
  fb_text_center(fb, CRIT_VAL_X, PARAMS_Y, CRIT_VAL_W, PARAM_H, buf, th->danger, 1);
  draw_stepper_btn(fb, CRIT_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H, 1, eff_crit < crit_max, th);
  if (ui->ec_connected && ui->ec_crit_limit >= 60 && ui->ec_crit_limit <= 105) {
    q = append_str(buf, "上限");
    append_u8(q, ui->ec_crit_limit);
    fb_text(fb, CRIT_PLS_X + STEP_BTN_W + 10, PARAMS_Y + 5, buf, th->text_muted, 0);
  }

  /* --- Status & action buttons --- */
  COL msg_col = (ui->status_kind == STATUS_OK)
    ? th->ok
    : (ui->status_kind == STATUS_ERR ? th->danger : th->text_muted);
  fb_text(fb, GX, ACT_Y + 6, ui->msg, msg_col, 0);

  fb_rr(fb, SAVE_X, ACT_Y, SAVE_W, ACT_H, 5, th->accent_fill, th->accent_fill);
  fb_text_center(fb, SAVE_X, ACT_Y, SAVE_W, ACT_H, "保存应用 [S]", th->accent_text, 1);

  fb_rr(fb, RST_X, ACT_Y, RST_W, ACT_H, 5, th->widget_tint, th->border);
  fb_text_center(fb, RST_X, ACT_Y, RST_W, ACT_H, "恢复默认 [R]", th->text, 0);

  /* --- Compact hotkey hint line + active GOP resolution tag --- */
  fb_text(fb, GX, HINT_Y,
          "1-3 切换通道   ←→ 选点   ↑↓ 占空比(±5%)   +/- 温度(±1°)   S 保存应用   R 恢复原厂   ESC 重启",
          th->text_muted, 0);
  if (ui->scr_w && ui->scr_h) {
    q = append_u32(buf, ui->scr_w);
    q = append_str(q, "x");
    append_u32(q, ui->scr_h);
    int rw = measure_text(buf, 0);
    fb_text(fb, GX + GW - rw, HINT_Y, buf, th->text_muted, 0);
  }
}

/* -------------------------------------------------------------------------
 * Compositing onto captured screen buffer (preserves transparent regions)
 * ------------------------------------------------------------------------- */
static void draw_cursor_comp(EFI_GRAPHICS_OUTPUT_BLT_PIXEL *out, int sw, int sh, int mx, int my) {
  static const uint8_t mask[14] = {
    0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF, 0xF8, 0xD8, 0x8C, 0x0C, 0x06, 0x06
  };
  for (int y = 0; y < 14; y++) {
    for (int x = 0; x < 8; x++) {
      if (!(mask[y] & (0x80u >> x))) continue;
      for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
          int px = mx + x + dx, py = my + y + dy;
          if ((unsigned)px >= (unsigned)sw || (unsigned)py >= (unsigned)sh) continue;
          EFI_GRAPHICS_OUTPUT_BLT_PIXEL *p = &out[py * sw + px];
          if (dx == 0 && dy == 0) {
            p->Red = 255; p->Green = 255; p->Blue = 255; p->Reserved = 0;
          } else if (!(x + dx >= 0 && x + dx < 8 && y + dy >= 0 && y + dy < 14 &&
                       (mask[y + dy] & (0x80u >> (x + dx))))) {
            p->Red = 15; p->Green = 23; p->Blue = 42; p->Reserved = 0;
          }
        }
      }
    }
  }
}

static uint8_t calc_bg_luma(const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *bg, int sw, int sh,
                            int ox, int oy, int dw, int dh) {
  uint64_t sum = 0;
  uint64_t cnt = 0;
  int step = 8;
  for (int y = oy; y < oy + dh && y < sh; y += step) {
    if (y < 0) continue;
    for (int x = ox; x < ox + dw && x < sw; x += step) {
      if (x < 0) continue;
      const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *p = &bg[y * sw + x];
      sum += (uint64_t)(p->Red * 30u + p->Green * 59u + p->Blue * 11u) / 100u;
      cnt++;
    }
  }
  return cnt ? (uint8_t)(sum / cnt) : 0u;
}

/* Prefer native 16:9 / high-res GOP mode when firmware left us in low-res 4:3
   (e.g. 800x600 or 1024x768). Never touch mode if caller is already >= 1280x720
   so embedded official UEFI screens remain completely untouched behind us. */
static int score_gop_mode(int w, int h) {
  if (w == 1920 && h == 1080) return 1000;
  if (w == 1280 && h == 720)  return 950;
  if (w == 1600 && h == 900)  return 920;
  if (w == 2560 && h == 1440) return 900;
  if (w == 1280 && h == 800)  return 880;
  if (w == 1440 && h == 900)  return 860;
  if (w == 1680 && h == 1050) return 840;
  if (w >= 1280 && h >= 720 && w <= 2560) return 750 + (w / 200);
  if (w == 1280 && h == 1024) return 700;
  if (w == 1024 && h == 768)  return 500;
  if (w >= 800  && h >= 600)  return 300;
  return -1;
}

static void select_best_gop_mode(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop) {
  if (!gop || !gop->QueryMode || !gop->SetMode || !gop->Mode || !gop->Mode->Info) return;
  int cur_w = (int)gop->Mode->Info->HorizontalResolution;
  int cur_h = (int)gop->Mode->Info->VerticalResolution;
  /* Already high-res widescreen: preserve caller's framebuffer untouched */
  if (cur_w >= 1280 && cur_h >= 720) return;

  UINT32 best = gop->Mode->Mode;
  int best_score = score_gop_mode(cur_w, cur_h);
  for (UINT32 m = 0; m < gop->Mode->MaxMode; m++) {
    UINTN sz = 0;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = NULL;
    if (EFI_ERROR(gop->QueryMode(gop, m, &sz, &info)) || !info) continue;
    int score = score_gop_mode((int)info->HorizontalResolution, (int)info->VerticalResolution);
    if (score > best_score) {
      best_score = score;
      best = m;
    }
  }
  if (best != gop->Mode->Mode && best_score >= 500) {
    gop->SetMode(gop, best);
  }
}

/* Premultiplied-alpha bilinear sample from straight-alpha 0xAARRGGBB overlay */
static uint32_t sample_overlay_bilinear(const O4MF_RGBA_FB *ov, int x_q8, int y_q8) {
  int max_x = (ov->w - 1) << 8;
  int max_y = (ov->h - 1) << 8;
  if (x_q8 < 0) x_q8 = 0;
  if (x_q8 > max_x) x_q8 = max_x;
  if (y_q8 < 0) y_q8 = 0;
  if (y_q8 > max_y) y_q8 = max_y;

  int x0 = x_q8 >> 8, y0 = y_q8 >> 8;
  int x1 = (x0 + 1 < ov->w) ? x0 + 1 : x0;
  int y1 = (y0 + 1 < ov->h) ? y0 + 1 : y0;
  uint32_t fx = (uint32_t)(x_q8 & 0xFF);
  uint32_t fy = (uint32_t)(y_q8 & 0xFF);
  uint32_t w00 = (256u - fx) * (256u - fy);
  uint32_t w10 = fx * (256u - fy);
  uint32_t w01 = (256u - fx) * fy;
  uint32_t w11 = fx * fy;

  uint32_t c00 = ov->px[y0 * ov->w + x0];
  uint32_t c10 = ov->px[y0 * ov->w + x1];
  uint32_t c01 = ov->px[y1 * ov->w + x0];
  uint32_t c11 = ov->px[y1 * ov->w + x1];

  uint32_t a00 = (c00 >> 24) & 0xFFu, a10 = (c10 >> 24) & 0xFFu;
  uint32_t a01 = (c01 >> 24) & 0xFFu, a11 = (c11 >> 24) & 0xFFu;
  uint32_t a_sum = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;
  uint32_t oa = (a_sum + 32768u) >> 16;
  if (oa == 0u) return 0u;
  if (oa > 255u) oa = 255u;

  uint64_t r_pre = (uint64_t)((c00 >> 16) & 0xFFu) * a00 * w00 +
                   (uint64_t)((c10 >> 16) & 0xFFu) * a10 * w10 +
                   (uint64_t)((c01 >> 16) & 0xFFu) * a01 * w01 +
                   (uint64_t)((c11 >> 16) & 0xFFu) * a11 * w11;
  uint64_t g_pre = (uint64_t)((c00 >> 8)  & 0xFFu) * a00 * w00 +
                   (uint64_t)((c10 >> 8)  & 0xFFu) * a10 * w10 +
                   (uint64_t)((c01 >> 8)  & 0xFFu) * a01 * w01 +
                   (uint64_t)((c11 >> 8)  & 0xFFu) * a11 * w11;
  uint64_t b_pre = (uint64_t)( c00        & 0xFFu) * a00 * w00 +
                   (uint64_t)( c10        & 0xFFu) * a10 * w10 +
                   (uint64_t)( c01        & 0xFFu) * a01 * w01 +
                   (uint64_t)( c11        & 0xFFu) * a11 * w11;

  uint32_t or_ = (uint32_t)((r_pre + (uint64_t)a_sum / 2u) / (uint64_t)a_sum);
  uint32_t og_ = (uint32_t)((g_pre + (uint64_t)a_sum / 2u) / (uint64_t)a_sum);
  uint32_t ob_ = (uint32_t)((b_pre + (uint64_t)a_sum / 2u) / (uint64_t)a_sum);
  if (or_ > 255u) or_ = 255u;
  if (og_ > 255u) og_ = 255u;
  if (ob_ > 255u) ob_ = 255u;
  return (oa << 24) | (or_ << 16) | (og_ << 8) | ob_;
}

static void present_overlay(EFI_GRAPHICS_OUTPUT_PROTOCOL *gop,
                            const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *bg,
                            EFI_GRAPHICS_OUTPUT_BLT_PIXEL *comp,
                            const O4MF_RGBA_FB *ov,
                            int sw, int sh, int ox, int oy, int dw, int dh,
                            int has_mouse, int mx, int my) {
  memcpy(comp, bg, (size_t)sw * (size_t)sh * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
  int is_1to1 = (dw == ov->w && dh == ov->h);
  int step_x_q8 = (dw > 1) ? (((ov->w - 1) << 8) / (dw - 1)) : 0;
  int step_y_q8 = (dh > 1) ? (((ov->h - 1) << 8) / (dh - 1)) : 0;
  for (int dy = 0; dy < dh; dy++) {
    int sy_screen = oy + dy;
    if ((unsigned)sy_screen >= (unsigned)sh) continue;
    const uint32_t *srow = is_1to1 ? &ov->px[dy * ov->w] : NULL;
    int sy_q8 = dy * step_y_q8;
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *drow = &comp[sy_screen * sw];
    for (int dx = 0; dx < dw; dx++) {
      int sx_screen = ox + dx;
      if ((unsigned)sx_screen >= (unsigned)sw) continue;
      uint32_t fg = is_1to1 ? srow[dx] : sample_overlay_bilinear(ov, dx * step_x_q8, sy_q8);
      uint32_t a = (fg >> 24) & 0xFFu;
      if (!a) continue;
      uint32_t r = (fg >> 16) & 0xFFu;
      uint32_t g = (fg >> 8)  & 0xFFu;
      uint32_t b =  fg        & 0xFFu;
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL *dst = &drow[sx_screen];
      if (a == 255u) {
        dst->Red = (uint8_t)r; dst->Green = (uint8_t)g; dst->Blue = (uint8_t)b; dst->Reserved = 0;
      } else {
        uint32_t ia = 255u - a;
        dst->Red   = (uint8_t)((r * a + dst->Red   * ia + 127u) / 255u);
        dst->Green = (uint8_t)((g * a + dst->Green * ia + 127u) / 255u);
        dst->Blue  = (uint8_t)((b * a + dst->Blue  * ia + 127u) / 255u);
        dst->Reserved = 0;
      }
    }
  }
  if (has_mouse) draw_cursor_comp(comp, sw, sh, mx, my);
  gop->Blt(gop, comp, EfiBltBufferToVideo, 0, 0, 0, 0, (UINTN)sw, (UINTN)sh, 0);
}

/* -------------------------------------------------------------------------
 * Actions & EC telemetry sync
 * ------------------------------------------------------------------------- */
static void ec_poll_status(EFI_BOOT_SERVICES *bs, EC_CTX *ec, UI_STATE *ui) {
  if (!ec->PatchedEc) return;
  uint8_t crit = 0;
  if (pmc2_rd(bs, ec, O4MF_PMC2_CRIT_LIMIT, &crit)) {
    ui->ec_crit_limit = crit;
  }
  uint8_t info2[4] = {0}, err = 0xFF, st = 0;
  if (o4mf_cmd(bs, ec, O4MF_CMD_GET_INFO, 2, 0, NULL, info2, &err, &st) && err == O4MF_ERR_OK) {
    ui->ec_active = (st & O4MF_ST_ACTIVE_VALID) != 0;
    ui->ec_crit_active = (st & O4MF_ST_CRIT_ACTIVE) != 0;
    ui->ec_duty[0] = info2[0];
    ui->ec_duty[1] = info2[1];
    ui->ec_duty[2] = info2[2];
    ui->ec_raw_temp = info2[3];
    uint8_t ft = 0xFF;
    if (pmc2_rd(bs, ec, O4MF_MB_FILT_TEMP, &ft)) ui->ec_filt_temp = ft;
    ui->have_telemetry = TRUE;
  }
}

static const char *save_and_apply(EFI_BOOT_SERVICES *bs, EFI_RUNTIME_SERVICES *rt,
                                  EC_CTX *ec, O4MF_CONFIG *cfg, UI_STATE *ui) {
  cfg->Flags |= (O4MF_FLAG_ENABLE | O4MF_FLAG_LINEAR_INTERP);
  cfg->Seq = (uint8_t)(cfg->Seq + 1u);
  O4mfFinalizeCrc(cfg);
  if (O4mfValidateConfig(cfg) != O4MF_ERR_OK) {
    ui->status_kind = STATUS_ERR;
    return "曲线参数校验未通过";
  }
  EFI_STATUS vst = rt->SetVariable(
    LENOVO_O4M_FAN_CURVE_VAR_NAME, &gLenovoO4mFanCurveGuid,
    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
    sizeof(*cfg), cfg
  );
  if (ec->PatchedEc) {
    if (o4mf_upload_commit(bs, ec, cfg)) {
      ui->ec_active = TRUE;
      ui->status_kind = STATUS_OK;
      return "已保存并下发 EC 生效";
    }
    ui->status_kind = STATUS_ERR;
    return "已保存至 NVRAM（EC 提交失败）";
  }
  if (EFI_ERROR(vst)) {
    ui->status_kind = STATUS_ERR;
    return "NVRAM 保存失败";
  }
  ui->status_kind = STATUS_INFO;
  return "已保存至 NVRAM（离线预览）";
}

static const char *restore_factory(EFI_BOOT_SERVICES *bs, EFI_RUNTIME_SERVICES *rt,
                                   EC_CTX *ec, O4MF_CONFIG *cfg, UI_STATE *ui) {
  /* Restore per-channel default curves AND clear ENABLE flag (keep LINEAR_INTERP) */
  load_defaults(cfg);
  cfg->Flags = O4MF_FLAG_HOLD_GLITCH | O4MF_FLAG_LINEAR_INTERP;
  O4mfFinalizeCrc(cfg);

  /* Clear persisted NVRAM variable so reboot keeps stock EC control logic */
  rt->SetVariable(LENOVO_O4M_FAN_CURVE_VAR_NAME, &gLenovoO4mFanCurveGuid, 0, 0, NULL);

  if (ec->PatchedEc) {
    uint8_t err = 0xFF, st = 0;
    BOOLEAN ok = o4mf_cmd(bs, ec, O4MF_CMD_DISABLE, 0, 0, NULL, NULL, &err, &st) &&
                 err == O4MF_ERR_OK;
    if (ok) {
      ui->ec_active = FALSE;
      ui->ec_crit_active = FALSE;
      ui->status_kind = STATUS_OK;
      return "已恢复默认曲线与原厂控制逻辑";
    }
    ui->status_kind = STATUS_ERR;
    return "已重置默认曲线并清除 NVRAM（EC 停用失败）";
  }
  ui->ec_active = FALSE;
  ui->ec_crit_active = FALSE;
  ui->status_kind = STATUS_INFO;
  return "已重置默认曲线并清除 NVRAM（离线预览）";
}

static int in_rect(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void adjust_crit(O4MF_CONFIG *cfg, const UI_STATE *ui, int delta) {
  int max_c = (int)effective_crit_max(ui);
  int cur = (int)effective_crit_temp(cfg, ui);
  int next = cur + delta;
  if (next < 60) next = 60;
  if (next > max_c) next = max_c;
  cfg->CritTempC = (uint8_t)next;
}

/* -------------------------------------------------------------------------
 * UEFI entry point
 * ------------------------------------------------------------------------- */
EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
  (void)ImageHandle;
  EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
  EFI_RUNTIME_SERVICES *rt = SystemTable->RuntimeServices;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;

  bs->SetWatchdogTimer(0, 0, 0, NULL);
  SystemTable->ConOut->EnableCursor(SystemTable->ConOut, FALSE);

  EFI_STATUS st = bs->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (void **)&gop);
  if (EFI_ERROR(st) || !gop || !gop->Mode || !gop->Mode->Info) return st;

  /* Switch out of low-res 4:3 firmware modes (e.g. 800x600 / 1024x768) for crisp
     1:1 native rendering; leave already-high-res official UEFI modes untouched. */
  select_best_gop_mode(gop);

  int sw = (int)gop->Mode->Info->HorizontalResolution;
  int sh = (int)gop->Mode->Info->VerticalResolution;
  if (sw <= 0 || sh <= 0) return EFI_ERROR(st) ? st : (EFI_STATUS)0x8000000000000003ull;

  /* Compute centered overlay placement (scale down only if screen < PANEL_W x PANEL_H) */
  int dw = PANEL_W, dh = PANEL_H;
  if (sw < dw || sh < dh) {
    int dw_by_h = (sh * PANEL_W) / PANEL_H;
    if (dw_by_h <= sw) { dw = dw_by_h; dh = sh; }
    else               { dw = sw; dh = (sw * PANEL_H) / PANEL_W; }
  }
  int ox = (sw - dw) / 2;
  int oy = (sh - dh) / 2;

  size_t scr_bytes = (size_t)sw * (size_t)sh * sizeof(EFI_GRAPHICS_OUTPUT_BLT_PIXEL);
  size_t ov_bytes  = (size_t)PANEL_W * (size_t)PANEL_H * sizeof(uint32_t);
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL *bg_buf = NULL, *comp_buf = NULL;
  uint32_t *ov_buf = NULL;

  if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, scr_bytes, (void **)&bg_buf)) || !bg_buf) return EFI_SUCCESS;
  if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, scr_bytes, (void **)&comp_buf)) || !comp_buf) {
    bs->FreePool(bg_buf); return EFI_SUCCESS;
  }
  if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, ov_bytes, (void **)&ov_buf)) || !ov_buf) {
    bs->FreePool(comp_buf); bs->FreePool(bg_buf); return EFI_SUCCESS;
  }

  /* Capture underlying screen for true transparency + clean restore on exit */
  memset(bg_buf, 0, scr_bytes);
  gop->Blt(gop, bg_buf, EfiBltVideoToBltBuffer, 0, 0, 0, 0, (UINTN)sw, (UINTN)sh, 0);

  uint8_t bg_luma = calc_bg_luma(bg_buf, sw, sh, ox, oy, dw, dh);
  UI_THEME theme;
  make_theme(&theme, (bg_luma >= 128) ? TRUE : FALSE);

  O4MF_RGBA_FB ov = { ov_buf, PANEL_W, PANEL_H };

  /* Discover USB/HID SimplePointer mice */
  EFI_SIMPLE_POINTER_PROTOCOL *ptrs[8];
  UINTN n_ptrs = 0;
  EFI_HANDLE *hbuf = NULL;
  UINTN hcnt = 0;
  if (!EFI_ERROR(bs->LocateHandleBuffer(ByProtocol, &gEfiSimplePointerProtocolGuid, NULL, &hcnt, &hbuf)) && hbuf) {
    for (UINTN i = 0; i < hcnt && n_ptrs < 8; i++) {
      EFI_SIMPLE_POINTER_PROTOCOL *p = NULL;
      if (!EFI_ERROR(bs->HandleProtocol(hbuf[i], &gEfiSimplePointerProtocolGuid, (void **)&p)) && p) {
        if (p->Reset) p->Reset(p, FALSE);
        ptrs[n_ptrs++] = p;
      }
    }
    bs->FreePool(hbuf);
  }

  /* Load persisted curve (always enforce linear interpolation) */
  O4MF_CONFIG cfg;
  UINTN var_sz = sizeof(cfg);
  st = rt->GetVariable(LENOVO_O4M_FAN_CURVE_VAR_NAME, &gLenovoO4mFanCurveGuid, NULL, &var_sz, &cfg);
  if (EFI_ERROR(st) || var_sz != sizeof(cfg) || O4mfValidateConfig(&cfg) != O4MF_ERR_OK) {
    load_defaults(&cfg);
  }
  cfg.Flags |= O4MF_FLAG_LINEAR_INTERP;
  O4mfFinalizeCrc(&cfg);

  /* Probe EC mailbox */
  EC_CTX ec;
  UI_STATE ui;
  memset(&ui, 0, sizeof(ui));
  ui.sel = 1;
  ui.ec_filt_temp = 0xFFu;
  ui.scr_w = (uint16_t)sw;
  ui.scr_h = (uint16_t)sh;

  if (discover_it8638_pmc2(&ec)) {
    uint8_t ack = 0;
    if (pmc2_rd(bs, &ec, O4MF_MB_ACK_SEQ, &ack)) ec.Seq = ack;
    o4mf_ping(bs, &ec);
  }
  ui.ec_connected = ec.PatchedEc;
  if (ec.PatchedEc) {
    ec_poll_status(bs, &ec, &ui);
    ui.status_kind = STATUS_OK;
    ui.msg = "已连接 O4MF EC（支持键盘与鼠标拖拽）";
  } else {
    ui.status_kind = STATUS_INFO;
    ui.msg = "预览模式（未检测到 O4MF EC 补丁）";
  }

  int mx = sw / 2, my = sh / 2;
  int has_mouse = (n_ptrs > 0);
  BOOLEAN prev_lb = FALSE, dragging = FALSE;
  BOOLEAN dirty = TRUE;
  BOOLEAN running = TRUE;
  uint32_t idle_ticks = 0;

  while (running) {
    if (dirty) {
      O4mfFinalizeCrc(&cfg);
      o4mf_render_overlay(&ov, &cfg, &ui, &theme);
      present_overlay(gop, bg_buf, comp_buf, &ov, sw, sh, ox, oy, dw, dh, has_mouse, mx, my);
      dirty = FALSE;
    }

    /* Keyboard handling */
    EFI_INPUT_KEY key;
    if (!EFI_ERROR(SystemTable->ConIn->ReadKeyStroke(SystemTable->ConIn, &key))) {
      dirty = TRUE;
      if (key.ScanCode == SCAN_ESC) {
        running = FALSE;
      } else if (key.UnicodeChar >= '1' && key.UnicodeChar <= '3') {
        ui.ch = (uint8_t)(key.UnicodeChar - '1');
        ui.sel = 0;
      } else if (key.ScanCode == SCAN_LEFT && ui.sel > 0) {
        ui.sel--;
      } else if (key.ScanCode == SCAN_RIGHT && ui.sel + 1 < cfg.PointCount[ui.ch]) {
        ui.sel++;
      } else if (key.ScanCode == SCAN_UP && cfg.Points[ui.ch][ui.sel].DutyPct < 100) {
        uint8_t nd = (uint8_t)((cfg.Points[ui.ch][ui.sel].DutyPct + 5 <= 100)
          ? cfg.Points[ui.ch][ui.sel].DutyPct + 5 : 100);
        if (ui.sel + 1 == cfg.PointCount[ui.ch] || nd <= cfg.Points[ui.ch][ui.sel + 1].DutyPct) {
          cfg.Points[ui.ch][ui.sel].DutyPct = nd;
        }
      } else if (key.ScanCode == SCAN_DOWN && cfg.Points[ui.ch][ui.sel].DutyPct > 0) {
        uint8_t nd = (uint8_t)((cfg.Points[ui.ch][ui.sel].DutyPct >= 5)
          ? cfg.Points[ui.ch][ui.sel].DutyPct - 5 : 0);
        if (ui.sel == 0 || nd >= cfg.Points[ui.ch][ui.sel - 1].DutyPct) {
          cfg.Points[ui.ch][ui.sel].DutyPct = nd;
        }
      } else if (key.UnicodeChar == '+' || key.UnicodeChar == '=') {
        uint8_t nt = (uint8_t)(cfg.Points[ui.ch][ui.sel].TempC + 1);
        if (nt <= TEMP_MAX_C &&
            (ui.sel + 1 == cfg.PointCount[ui.ch] || nt < cfg.Points[ui.ch][ui.sel + 1].TempC)) {
          cfg.Points[ui.ch][ui.sel].TempC = nt;
        }
      } else if (key.UnicodeChar == '-') {
        uint8_t nt = (uint8_t)(cfg.Points[ui.ch][ui.sel].TempC - 1);
        if (nt >= TEMP_MIN_C &&
            (ui.sel == 0 || nt > cfg.Points[ui.ch][ui.sel - 1].TempC)) {
          cfg.Points[ui.ch][ui.sel].TempC = nt;
        }
      } else if (key.UnicodeChar == 'h') {
        cfg.HystDownC = (uint8_t)((cfg.HystDownC < 15) ? cfg.HystDownC + 1 : 0);
      } else if (key.UnicodeChar == 'H') {
        cfg.HystDownC = (uint8_t)((cfg.HystDownC > 0) ? cfg.HystDownC - 1 : 15);
      } else if (key.UnicodeChar == 'r' || key.UnicodeChar == 'R') {
        ui.msg = restore_factory(bs, rt, &ec, &cfg, &ui);
      } else if (key.UnicodeChar == 's' || key.UnicodeChar == 'S') {
        ui.msg = save_and_apply(bs, rt, &ec, &cfg, &ui);
      }
      continue;
    }

    /* Mouse handling */
    int32_t dx_sum = 0, dy_sum = 0;
    BOOLEAN lb = prev_lb, any_evt = FALSE;
    for (UINTN i = 0; i < n_ptrs; i++) {
      EFI_SIMPLE_POINTER_STATE ps;
      if (ptrs[i]->GetState(ptrs[i], &ps) == EFI_SUCCESS) {
        any_evt = TRUE;
        int64_t rx = (ptrs[i]->Mode && ptrs[i]->Mode->ResolutionX) ? (int64_t)ptrs[i]->Mode->ResolutionX : 8;
        int64_t ry = (ptrs[i]->Mode && ptrs[i]->Mode->ResolutionY) ? (int64_t)ptrs[i]->Mode->ResolutionY : 8;
        int64_t mul = (sw >= 1600) ? 3 : 2;
        int32_t sx_d = (int32_t)(((int64_t)ps.RelativeMovementX * mul) / (rx > 0 ? rx : 1));
        int32_t sy_d = (int32_t)(((int64_t)ps.RelativeMovementY * mul) / (ry > 0 ? ry : 1));
        if (sx_d == 0 && ps.RelativeMovementX != 0) sx_d = (ps.RelativeMovementX > 0) ? 1 : -1;
        if (sy_d == 0 && ps.RelativeMovementY != 0) sy_d = (ps.RelativeMovementY > 0) ? 1 : -1;
        dx_sum += sx_d;
        dy_sum += sy_d;
        lb = ps.LeftButton;
      }
    }

    if (any_evt) {
      has_mouse = TRUE;
      if (dx_sum || dy_sum) {
        mx += dx_sum; my += dy_sum;
        if (mx < 0) mx = 0;
        if (mx >= sw) mx = sw - 1;
        if (my < 0) my = 0;
        if (my >= sh) my = sh - 1;
        dirty = TRUE;
      }

      /* Map screen pointer coordinates to logical overlay coordinates */
      int lx = ((mx - ox) * PANEL_W) / (dw > 0 ? dw : 1);
      int ly = ((my - oy) * PANEL_H) / (dh > 0 ? dh : 1);

      BOOLEAN pressed = (lb && !prev_lb);
      BOOLEAN released = (!lb && prev_lb);
      if (released) dragging = FALSE;

      if (pressed) {
        static const int ch_x[3] = { 24, 166, 298 };
        static const int ch_w[3] = { 132, 122, 132 };

        if (in_rect(lx, ly, EXIT_X, HDR_Y + 2, EXIT_W, 30)) {
          running = FALSE;
        } else if (in_rect(lx, ly, SAVE_X, ACT_Y, SAVE_W, ACT_H)) {
          ui.msg = save_and_apply(bs, rt, &ec, &cfg, &ui);
          dirty = TRUE;
        } else if (in_rect(lx, ly, RST_X, ACT_Y, RST_W, ACT_H)) {
          ui.msg = restore_factory(bs, rt, &ec, &cfg, &ui);
          dirty = TRUE;
        } else if (in_rect(lx, ly, HYST_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          if (cfg.HystDownC > 0) cfg.HystDownC--;
          dirty = TRUE;
        } else if (in_rect(lx, ly, HYST_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          if (cfg.HystDownC < 15) cfg.HystDownC++;
          dirty = TRUE;
        } else if (in_rect(lx, ly, EMA_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          if (cfg.EmaShift > 0) cfg.EmaShift--;
          dirty = TRUE;
        } else if (in_rect(lx, ly, EMA_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          if (cfg.EmaShift < 4) cfg.EmaShift++;
          dirty = TRUE;
        } else if (in_rect(lx, ly, CRIT_MIN_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          adjust_crit(&cfg, &ui, -1);
          dirty = TRUE;
        } else if (in_rect(lx, ly, CRIT_PLS_X, PARAMS_Y, STEP_BTN_W, PARAM_H)) {
          adjust_crit(&cfg, &ui, +1);
          dirty = TRUE;
        } else {
          BOOLEAN hit = FALSE;
          for (uint8_t i = 0; i < 3; i++) {
            if (in_rect(lx, ly, ch_x[i], TAB_Y, ch_w[i], TAB_H)) {
              ui.ch = i;
              ui.sel = 0;
              hit = TRUE;
              dirty = TRUE;
              break;
            }
          }
          if (!hit) {
            int np = cfg.PointCount[ui.ch];
            int card_gap = 10;
            int card_w = (GW - (np - 1) * card_gap) / np;
            for (uint8_t i = 0; i < np; i++) {
              if (in_rect(lx, ly, GX + i * (card_w + card_gap), CARDS_Y, card_w, CARDS_H)) {
                ui.sel = i;
                hit = TRUE;
                dirty = TRUE;
                break;
              }
            }
          }
          if (!hit && in_rect(lx, ly, GX - 12, GY - 12, GW + 24, GH + 24)) {
            int best_i = -1, best_d2 = 28 * 28;
            for (uint8_t i = 0; i < cfg.PointCount[ui.ch]; i++) {
              int nx = GX + ((cfg.Points[ui.ch][i].TempC - TEMP_MIN_C) * GW) / (TEMP_MAX_C - TEMP_MIN_C);
              int ny = GY + GH - (cfg.Points[ui.ch][i].DutyPct * GH) / 100;
              int d2 = (lx - nx) * (lx - nx) + (ly - ny) * (ly - ny);
              if (d2 < best_d2) { best_d2 = d2; best_i = i; }
            }
            if (best_i >= 0) {
              ui.sel = (uint8_t)best_i;
              dragging = TRUE;
              dirty = TRUE;
            }
          }
        }
      }

      if (dragging && lb) {
        int nt = TEMP_MIN_C + ((lx - GX) * (TEMP_MAX_C - TEMP_MIN_C) + GW / 2) / GW;
        int nd = 100 - ((ly - GY) * 100 + GH / 2) / GH;
        if (nt < TEMP_MIN_C) nt = TEMP_MIN_C;
        if (nt > TEMP_MAX_C) nt = TEMP_MAX_C;
        if (nd < 0) nd = 0;
        if (nd > 100) nd = 100;
        if (ui.sel > 0 && nt <= cfg.Points[ui.ch][ui.sel - 1].TempC) {
          nt = cfg.Points[ui.ch][ui.sel - 1].TempC + 1;
        }
        if (ui.sel + 1 < cfg.PointCount[ui.ch] && nt >= cfg.Points[ui.ch][ui.sel + 1].TempC) {
          nt = cfg.Points[ui.ch][ui.sel + 1].TempC - 1;
        }
        if (ui.sel > 0 && nd < cfg.Points[ui.ch][ui.sel - 1].DutyPct) {
          nd = cfg.Points[ui.ch][ui.sel - 1].DutyPct;
        }
        if (ui.sel + 1 < cfg.PointCount[ui.ch] && nd > cfg.Points[ui.ch][ui.sel + 1].DutyPct) {
          nd = cfg.Points[ui.ch][ui.sel + 1].DutyPct;
        }
        if (cfg.Points[ui.ch][ui.sel].TempC != (uint8_t)nt ||
            cfg.Points[ui.ch][ui.sel].DutyPct != (uint8_t)nd) {
          cfg.Points[ui.ch][ui.sel].TempC = (uint8_t)nt;
          cfg.Points[ui.ch][ui.sel].DutyPct = (uint8_t)nd;
          dirty = TRUE;
        }
      }
      prev_lb = lb;
    }

    bs->Stall(12000); /* ~80 Hz polling */
    idle_ticks++;
    if (ec.PatchedEc && !dragging && idle_ticks >= 85u) { /* ~1 s live telemetry refresh */
      idle_ticks = 0;
      ec_poll_status(bs, &ec, &ui);
      dirty = TRUE;
    }
  }

  /* Restore untouched original framebuffer, free buffers, and reboot.
     Use EfiResetWarm first so EC standby RAM keeps the just-applied curve! */
  gop->Blt(gop, bg_buf, EfiBltBufferToVideo, 0, 0, 0, 0, (UINTN)sw, (UINTN)sh, 0);

  bs->FreePool(ov_buf);
  bs->FreePool(comp_buf);
  bs->FreePool(bg_buf);

  if (rt && rt->ResetSystem) {
    rt->ResetSystem(EfiResetWarm, EFI_SUCCESS, 0, NULL);
    bs->Stall(1000000);
    rt->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);
  }
  return EFI_SUCCESS;
}
