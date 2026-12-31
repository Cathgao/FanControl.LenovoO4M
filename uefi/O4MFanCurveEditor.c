/** @file
  Lenovo Legion T5-26AMR5 (IT8638E) UEFI GOP graphical fan curve editor skeleton.

  Designed for safe testing in QEMU/OVMF first (when no IT8638E is present,
  runs in UI-only preview mode without touching hardware ports).
  Uses O4MF v1 protocol over PMC2[0x75..0x80] — see docs/UEFI_EC_PROTOCOL.md.
**/

#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Protocol/GraphicsOutput.h>

#include "o4mf_protocol.h"

STATIC EFI_GUID gLenovoO4mFanCurveGuid = LENOVO_O4M_FAN_CURVE_GUID;

/* Super I/O IT8638E ports */
#define SIO_INDEX_PORT   0x2Eu
#define SIO_DATA_PORT    0x2Fu
#define SIO_CHIP_IT8638  0x8638u
#define SIO_LDN_PMC2     0x12u

/* Graph geometry (in pixels, centered for 800x600 or larger GOP modes) */
#define TEMP_MIN_C       20
#define TEMP_MAX_C       105
#define GRAPH_W          520
#define GRAPH_H          300

typedef struct {
  BOOLEAN  Present;
  BOOLEAN  PatchedEc;
  UINT16   Pmc2DataPort;
  UINT16   Pmc2CmdPort;
  UINT8    Seq;
} O4MF_EC_CTX;

STATIC CONST CHAR16 *mChNames[O4MF_MAX_CHANNELS] = {
  L"FAN1 (CPU)",
  L"FAN2 (Rear)",
  L"FAN3 (Top+Front)"
};

STATIC VOID
LoadDefaultConfig (
  OUT O4MF_CONFIG *Cfg
  )
{
  ZeroMem (Cfg, sizeof (*Cfg));
  Cfg->Magic[0]      = O4MF_MAGIC_0;
  Cfg->Magic[1]      = O4MF_MAGIC_1;
  Cfg->Magic[2]      = O4MF_MAGIC_2;
  Cfg->Magic[3]      = O4MF_MAGIC_3;
  Cfg->Version       = O4MF_PROTO_VERSION;
  Cfg->Seq           = 1;
  Cfg->Flags         = O4MF_FLAG_ENABLE | O4MF_FLAG_HOLD_GLITCH | O4MF_FLAG_LINEAR_INTERP;
  Cfg->ChEnable      = 0x07u;
  Cfg->TempSource    = O4MF_TEMP_SRC_TEMP4;
  Cfg->EmaShift      = 2;
  Cfg->HystDownC     = 3;
  Cfg->RampUpPct     = 20;
  Cfg->RampDownPct   = 5;
  Cfg->CritTempC     = 90;
  Cfg->CritDutyPct   = 100;
  Cfg->MinValidTempC = 10;
  Cfg->MaxValidTempC = 115;

  Cfg->PointCount[0] = 5;
  Cfg->Points[0][0]  = (O4MF_POINT){ 30, 25 };
  Cfg->Points[0][1]  = (O4MF_POINT){ 45, 35 };
  Cfg->Points[0][2]  = (O4MF_POINT){ 60, 55 };
  Cfg->Points[0][3]  = (O4MF_POINT){ 75, 80 };
  Cfg->Points[0][4]  = (O4MF_POINT){ 85, 100 };

  Cfg->PointCount[1] = 5;
  Cfg->Points[1][0]  = (O4MF_POINT){ 30, 20 };
  Cfg->Points[1][1]  = (O4MF_POINT){ 50, 35 };
  Cfg->Points[1][2]  = (O4MF_POINT){ 65, 55 };
  Cfg->Points[1][3]  = (O4MF_POINT){ 80, 85 };
  Cfg->Points[1][4]  = (O4MF_POINT){ 90, 100 };

  Cfg->PointCount[2] = 5;
  Cfg->Points[2][0]  = (O4MF_POINT){ 30, 25 };
  Cfg->Points[2][1]  = (O4MF_POINT){ 50, 40 };
  Cfg->Points[2][2]  = (O4MF_POINT){ 65, 60 };
  Cfg->Points[2][3]  = (O4MF_POINT){ 80, 85 };
  Cfg->Points[2][4]  = (O4MF_POINT){ 90, 100 };

  O4mfFinalizeCrc (Cfg);
}

/* -------------------------------------------------------------------------
 * Dynamic IT8638E PMC2 discovery & mailbox I/O
 * ------------------------------------------------------------------------- */
STATIC UINT8
SioRead (
  IN UINT8 Reg
  )
{
  IoWrite8 (SIO_INDEX_PORT, Reg);
  return IoRead8 (SIO_DATA_PORT);
}

STATIC VOID
SioWrite (
  IN UINT8 Reg,
  IN UINT8 Val
  )
{
  IoWrite8 (SIO_INDEX_PORT, Reg);
  IoWrite8 (SIO_DATA_PORT, Val);
}

STATIC BOOLEAN
DiscoverIt8638Pmc2 (
  OUT O4MF_EC_CTX *Ctx
  )
{
  UINT16 ChipId;
  UINT8  OrigLdn;
  UINT8  Enabled;
  UINT16 Bar1, Bar2;

  ZeroMem (Ctx, sizeof (*Ctx));

  /* Enter MB PnP mode */
  IoWrite8 (SIO_INDEX_PORT, 0x87);
  IoWrite8 (SIO_INDEX_PORT, 0x01);
  IoWrite8 (SIO_INDEX_PORT, 0x55);
  IoWrite8 (SIO_INDEX_PORT, 0x55);

  ChipId = (UINT16)((SioRead (0x20) << 8) | SioRead (0x21));
  if (ChipId != SIO_CHIP_IT8638) {
    SioWrite (0x02, 0x02);
    return FALSE;
  }

  OrigLdn = SioRead (0x07);
  SioWrite (0x07, SIO_LDN_PMC2);
  Enabled = SioRead (0x30);
  Bar1    = (UINT16)((SioRead (0x60) << 8) | SioRead (0x61));
  Bar2    = (UINT16)((SioRead (0x62) << 8) | SioRead (0x63));
  SioWrite (0x07, OrigLdn);
  SioWrite (0x02, 0x02); /* Exit MB PnP mode */

  if ((Enabled & 0x01u) == 0u || Bar1 == 0u || Bar2 == 0u) {
    return FALSE;
  }

  Ctx->Present      = TRUE;
  Ctx->Pmc2DataPort = Bar1;
  Ctx->Pmc2CmdPort  = Bar2;
  return TRUE;
}

STATIC BOOLEAN
WaitIbfClear (
  IN UINT16 CmdPort
  )
{
  UINTN i;
  for (i = 0; i < 10000; i++) {
    if ((IoRead8 (CmdPort) & 0x02u) == 0u) {
      return TRUE;
    }
    gBS->Stall (1);
  }
  return FALSE;
}

STATIC BOOLEAN
WaitObfSet (
  IN UINT16 CmdPort
  )
{
  UINTN i;
  for (i = 0; i < 10000; i++) {
    if ((IoRead8 (CmdPort) & 0x01u) != 0u) {
      return TRUE;
    }
    gBS->Stall (1);
  }
  return FALSE;
}

STATIC BOOLEAN
Pmc2Read (
  IN  O4MF_EC_CTX *Ctx,
  IN  UINT8        Offset,
  OUT UINT8       *Value
  )
{
  if (!WaitIbfClear (Ctx->Pmc2CmdPort)) return FALSE;
  IoWrite8 (Ctx->Pmc2CmdPort, 0x80);
  if (!WaitIbfClear (Ctx->Pmc2CmdPort)) return FALSE;
  IoWrite8 (Ctx->Pmc2DataPort, Offset);
  if (!WaitObfSet (Ctx->Pmc2CmdPort)) return FALSE;
  *Value = IoRead8 (Ctx->Pmc2DataPort);
  return TRUE;
}

STATIC BOOLEAN
Pmc2Write (
  IN O4MF_EC_CTX *Ctx,
  IN UINT8        Offset,
  IN UINT8        Value
  )
{
  if (!WaitIbfClear (Ctx->Pmc2CmdPort)) return FALSE;
  IoWrite8 (Ctx->Pmc2CmdPort, 0x81);
  if (!WaitIbfClear (Ctx->Pmc2CmdPort)) return FALSE;
  IoWrite8 (Ctx->Pmc2DataPort, Offset);
  if (!WaitIbfClear (Ctx->Pmc2CmdPort)) return FALSE;
  IoWrite8 (Ctx->Pmc2DataPort, Value);
  return TRUE;
}

STATIC BOOLEAN
O4mfSendCmd (
  IN  O4MF_EC_CTX *Ctx,
  IN  UINT8        Cmd,
  IN  UINT8        Addr,
  IN  UINT8        Len,
  IN  CONST UINT8  InData[4],
  OUT UINT8        OutData[4],
  OUT UINT8       *ErrOut,
  OUT UINT8       *StatusOut
  )
{
  UINT8 Seq;
  UINT8 i;
  UINTN Retry;
  UINT8 Ack = 0, CmdReg = 0;

  Seq = (Ctx->Seq >= 255u) ? 1u : (UINT8)(Ctx->Seq + 1u);
  Ctx->Seq = Seq;

  if (!Pmc2Write (Ctx, O4MF_MB_ADDR, Addr)) return FALSE;
  if (!Pmc2Write (Ctx, O4MF_MB_LEN, Len)) return FALSE;
  for (i = 0; i < 4; i++) {
    if (!Pmc2Write (Ctx, (UINT8)(O4MF_MB_DATA0 + i), InData ? InData[i] : 0u)) {
      return FALSE;
    }
  }
  if (!Pmc2Write (Ctx, O4MF_MB_SEQ, Seq)) return FALSE;
  if (!Pmc2Write (Ctx, O4MF_MB_CMD, Cmd)) return FALSE;

  /* Wait up to ~50 ms for EC tick to process mailbox */
  for (Retry = 0; Retry < 50; Retry++) {
    gBS->Stall (1000);
    if (Pmc2Read (Ctx, O4MF_MB_ACK_SEQ, &Ack) && Pmc2Read (Ctx, O4MF_MB_CMD, &CmdReg)) {
      if (Ack == Seq && CmdReg == O4MF_CMD_NOP) {
        break;
      }
    }
  }
  if (Ack != Seq || CmdReg != O4MF_CMD_NOP) {
    return FALSE;
  }

  if (OutData) {
    for (i = 0; i < 4; i++) {
      if (!Pmc2Read (Ctx, (UINT8)(O4MF_MB_DATA0 + i), &OutData[i])) return FALSE;
    }
  }
  if (ErrOut && !Pmc2Read (Ctx, O4MF_MB_ERR, ErrOut)) return FALSE;
  if (StatusOut && !Pmc2Read (Ctx, O4MF_MB_STATUS, StatusOut)) return FALSE;
  return TRUE;
}

STATIC BOOLEAN
O4mfPingEc (
  IN OUT O4MF_EC_CTX *Ctx
  )
{
  CONST UINT8 Token[4] = { 0x5Au, 0xA5u, 0x3Cu, 0xC3u };
  UINT8       Resp[4]  = { 0 };
  UINT8       Err = 0xFFu;
  UINT8       i;

  if (!Ctx->Present) {
    return FALSE;
  }
  if (!O4mfSendCmd (Ctx, O4MF_CMD_PING, 0, 0, Token, Resp, &Err, NULL)) {
    Ctx->PatchedEc = FALSE;
    return FALSE;
  }
  for (i = 0; i < 4; i++) {
    if (Resp[i] != (UINT8)(~Token[i])) {
      Ctx->PatchedEc = FALSE;
      return FALSE;
    }
  }
  Ctx->PatchedEc = (Err == O4MF_ERR_OK);
  return Ctx->PatchedEc;
}

STATIC EFI_STATUS
O4mfUploadAndCommit (
  IN O4MF_EC_CTX       *Ctx,
  IN CONST O4MF_CONFIG *Cfg
  )
{
  CONST UINT8 *Raw = (CONST UINT8 *)Cfg;
  UINT8        Err = 0;
  UINT8        St  = 0;
  UINT8        Off;
  UINT8        In[4], Out[4];

  if (!Ctx->PatchedEc) {
    return EFI_UNSUPPORTED;
  }
  if (O4mfValidateConfig (Cfg) != O4MF_ERR_OK) {
    return EFI_INVALID_PARAMETER;
  }
  if (!O4mfSendCmd (Ctx, O4MF_CMD_BEGIN_WRITE, 0, 0, NULL, NULL, &Err, &St) || Err != O4MF_ERR_OK) {
    return EFI_DEVICE_ERROR;
  }
  for (Off = 0; Off < O4MF_CFG_SIZE; Off = (UINT8)(Off + 4u)) {
    CopyMem (In, Raw + Off, 4);
    if (!O4mfSendCmd (Ctx, O4MF_CMD_WRITE_CHUNK, Off, 4, In, NULL, &Err, &St) || Err != O4MF_ERR_OK) {
      O4mfSendCmd (Ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL);
      return EFI_DEVICE_ERROR;
    }
  }
  /* Readback verify staging buffer before atomic commit */
  for (Off = 0; Off < O4MF_CFG_SIZE; Off = (UINT8)(Off + 4u)) {
    In[0] = 1; /* staging */
    In[1] = In[2] = In[3] = 0;
    if (!O4mfSendCmd (Ctx, O4MF_CMD_READ_CHUNK, Off, 4, In, Out, &Err, &St) ||
        Err != O4MF_ERR_OK ||
        CompareMem (Out, Raw + Off, 4) != 0) {
      O4mfSendCmd (Ctx, O4MF_CMD_ABORT, 0, 0, NULL, NULL, NULL, NULL);
      return EFI_CRC_ERROR;
    }
  }
  if (!O4mfSendCmd (Ctx, O4MF_CMD_COMMIT, 0, 0, NULL, NULL, &Err, &St) ||
      Err != O4MF_ERR_OK ||
      (St & O4MF_ST_ACTIVE_VALID) == 0u) {
    return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Minimal GOP pixel rendering primitives (zero external font/GUI deps)
 * ------------------------------------------------------------------------- */
STATIC VOID
FillRect (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop,
  IN UINTN                         X,
  IN UINTN                         Y,
  IN UINTN                         W,
  IN UINTN                         H,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL Color
  )
{
  Gop->Blt (Gop, &Color, EfiBltVideoFill, 0, 0, X, Y, W, H, 0);
}

STATIC VOID
DrawLine (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop,
  IN INTN                          X0,
  IN INTN                          Y0,
  IN INTN                          X1,
  IN INTN                          Y1,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL Color
  )
{
  INTN Dx = (X1 >= X0) ? (X1 - X0) : (X0 - X1);
  INTN Dy = (Y1 >= Y0) ? (Y1 - Y0) : (Y0 - Y1);
  INTN Sx = (X0 < X1) ? 1 : -1;
  INTN Sy = (Y0 < Y1) ? 1 : -1;
  INTN Err = Dx - Dy;

  for (;;) {
    FillRect (Gop, (UINTN)X0, (UINTN)Y0, 2, 2, Color);
    if (X0 == X1 && Y0 == Y1) break;
    INTN E2 = 2 * Err;
    if (E2 > -Dy) { Err -= Dy; X0 += Sx; }
    if (E2 <  Dx) { Err += Dx; Y0 += Sy; }
  }
}

STATIC VOID
RenderCurve (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop,
  IN CONST O4MF_CONFIG            *Cfg,
  IN UINT8                         Ch,
  IN UINT8                         SelPt
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Bg      = { 0x1E, 0x1A, 0x16, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Panel   = { 0x2A, 0x24, 0x20, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Grid    = { 0x44, 0x3C, 0x36, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL CurveC  = { 0xFF, 0xB8, 0x40, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL PointC  = { 0xE8, 0xE8, 0xE8, 0 };
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL SelC    = { 0x30, 0x90, 0xFF, 0 };

  UINTN ScreenW = Gop->Mode->Info->HorizontalResolution;
  UINTN ScreenH = Gop->Mode->Info->VerticalResolution;
  UINTN Gx = (ScreenW > GRAPH_W) ? ((ScreenW - GRAPH_W) / 2) : 0;
  UINTN Gy = (ScreenH > GRAPH_H) ? ((ScreenH - GRAPH_H) / 2) : 0;
  UINTN i;
  UINT8 Linear = (Cfg->Flags & O4MF_FLAG_LINEAR_INTERP) ? 1u : 0u;
  INTN  PrevX = -1, PrevY = -1;

  FillRect (Gop, 0, 0, ScreenW, ScreenH, Bg);
  FillRect (Gop, Gx, Gy, GRAPH_W, GRAPH_H, Panel);

  /* Grid lines (every 10% duty and 10C) */
  for (i = 0; i <= 10; i++) {
    UINTN Y = Gy + (GRAPH_H * i) / 10;
    FillRect (Gop, Gx, Y, GRAPH_W, 1, Grid);
  }
  for (i = 0; i <= 8; i++) {
    UINTN X = Gx + (GRAPH_W * i) / 8;
    FillRect (Gop, X, Gy, 1, GRAPH_H, Grid);
  }

  /* Sampled curve polyline */
  for (i = 0; i <= (UINTN)(TEMP_MAX_C - TEMP_MIN_C); i++) {
    UINT8 T = (UINT8)(TEMP_MIN_C + i);
    UINT8 D = O4mfEvalCurve (Cfg->Points[Ch], Cfg->PointCount[Ch], T, Linear);
    INTN  Px = (INTN)(Gx + (i * GRAPH_W) / (TEMP_MAX_C - TEMP_MIN_C));
    INTN  Py = (INTN)(Gy + GRAPH_H - (D * GRAPH_H) / 100);
    if (PrevX >= 0) {
      DrawLine (Gop, PrevX, PrevY, Px, Py, CurveC);
    }
    PrevX = Px;
    PrevY = Py;
  }

  /* Control points */
  for (i = 0; i < Cfg->PointCount[Ch]; i++) {
    INTN T = Cfg->Points[Ch][i].TempC;
    INTN D = Cfg->Points[Ch][i].DutyPct;
    if (T < TEMP_MIN_C) T = TEMP_MIN_C;
    if (T > TEMP_MAX_C) T = TEMP_MAX_C;
    INTN Px = (INTN)(Gx + ((UINTN)(T - TEMP_MIN_C) * GRAPH_W) / (TEMP_MAX_C - TEMP_MIN_C));
    INTN Py = (INTN)(Gy + GRAPH_H - ((UINTN)D * GRAPH_H) / 100);
    FillRect (Gop, (UINTN)(Px - 5), (UINTN)(Py - 5), 11, 11, (i == SelPt) ? SelC : PointC);
  }
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS                    Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  O4MF_EC_CTX                   Ec;
  O4MF_CONFIG                   Cfg;
  UINTN                         VarSize = sizeof (Cfg);
  UINT8                         Ch = 0;
  UINT8                         SelPt = 0;
  BOOLEAN                       Running = TRUE;
  EFI_INPUT_KEY                 Key;
  UINTN                         Idx;

  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || Gop == NULL) {
    SystemTable->ConOut->OutputString (SystemTable->ConOut, L"O4MF: GOP not available.\r\n");
    return Status;
  }

  /* Load persisted config from NVRAM or fall back to defaults */
  Status = gRT->GetVariable (
                  LENOVO_O4M_FAN_CURVE_VAR_NAME,
                  &gLenovoO4mFanCurveGuid,
                  NULL,
                  &VarSize,
                  &Cfg
                  );
  if (EFI_ERROR (Status) || VarSize != sizeof (Cfg) || O4mfValidateConfig (&Cfg) != O4MF_ERR_OK) {
    LoadDefaultConfig (&Cfg);
  }

  /* Probe hardware safely; if missing (e.g. QEMU/OVMF) stay in preview mode */
  if (DiscoverIt8638Pmc2 (&Ec)) {
    O4mfPingEc (&Ec);
  }

  while (Running) {
    RenderCurve (Gop, &Cfg, Ch, SelPt);
    SystemTable->ConOut->SetCursorPosition (SystemTable->ConOut, 0, 0);
    SystemTable->ConOut->OutputString (SystemTable->ConOut, mChNames[Ch]);
    SystemTable->ConOut->OutputString (
      SystemTable->ConOut,
      Ec.PatchedEc ? L" [EC: O4MF OK]" :
      (Ec.Present  ? L" [EC: STOCK]"   : L" [PREVIEW/OVMF]")
      );
    SystemTable->ConOut->OutputString (
      SystemTable->ConOut,
      L" | 1-3:Ch  L/R:Pt  U/D:Duty  E:Mode  H:Hyst  S:Save  D:Off  R:Reset  ESC:Exit"
      );

    gBS->WaitForEvent (1, &SystemTable->ConIn->WaitForKey, &Idx);
    Status = SystemTable->ConIn->ReadKeyStroke (SystemTable->ConIn, &Key);
    if (EFI_ERROR (Status)) {
      continue;
    }

    if (Key.ScanCode == SCAN_ESC) {
      Running = FALSE;
    } else if (Key.UnicodeChar >= L'1' && Key.UnicodeChar <= L'3') {
      Ch    = (UINT8)(Key.UnicodeChar - L'1');
      SelPt = 0;
    } else if (Key.ScanCode == SCAN_LEFT && SelPt > 0) {
      SelPt--;
    } else if (Key.ScanCode == SCAN_RIGHT && SelPt + 1 < Cfg.PointCount[Ch]) {
      SelPt++;
    } else if (Key.ScanCode == SCAN_UP && Cfg.Points[Ch][SelPt].DutyPct < 100) {
      UINT8 NewD = (UINT8)((Cfg.Points[Ch][SelPt].DutyPct + 5 <= 100) ? Cfg.Points[Ch][SelPt].DutyPct + 5 : 100);
      if (SelPt + 1 == Cfg.PointCount[Ch] || NewD <= Cfg.Points[Ch][SelPt + 1].DutyPct) {
        Cfg.Points[Ch][SelPt].DutyPct = NewD;
      }
    } else if (Key.ScanCode == SCAN_DOWN && Cfg.Points[Ch][SelPt].DutyPct > 0) {
      UINT8 NewD = (UINT8)((Cfg.Points[Ch][SelPt].DutyPct >= 5) ? Cfg.Points[Ch][SelPt].DutyPct - 5 : 0);
      if (SelPt == 0 || NewD >= Cfg.Points[Ch][SelPt - 1].DutyPct) {
        Cfg.Points[Ch][SelPt].DutyPct = NewD;
      }
    } else if (Key.UnicodeChar == L'e' || Key.UnicodeChar == L'E') {
      Cfg.Flags ^= O4MF_FLAG_LINEAR_INTERP;
    } else if (Key.UnicodeChar == L'h' || Key.UnicodeChar == L'H') {
      Cfg.HystDownC = (UINT8)((Cfg.HystDownC + 1u) % 11u);
    } else if (Key.UnicodeChar == L'r' || Key.UnicodeChar == L'R') {
      LoadDefaultConfig (&Cfg);
    } else if (Key.UnicodeChar == L's' || Key.UnicodeChar == L'S') {
      Cfg.Seq++;
      O4mfFinalizeCrc (&Cfg);
      if (O4mfValidateConfig (&Cfg) == O4MF_ERR_OK) {
        gRT->SetVariable (
               LENOVO_O4M_FAN_CURVE_VAR_NAME,
               &gLenovoO4mFanCurveGuid,
               EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
               sizeof (Cfg),
               &Cfg
               );
        if (Ec.PatchedEc) {
          O4mfUploadAndCommit (&Ec, &Cfg);
        }
      }
    } else if (Key.UnicodeChar == L'd' || Key.UnicodeChar == L'D') {
      if (Ec.PatchedEc) {
        O4mfSendCmd (&Ec, O4MF_CMD_DISABLE, 0, 0, NULL, NULL, NULL, NULL);
      }
    }
  }

  return EFI_SUCCESS;
}
