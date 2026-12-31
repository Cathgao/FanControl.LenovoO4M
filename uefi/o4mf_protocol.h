/** @file
  O4MF v1 UEFI <-> IT8638E EC custom fan curve protocol header.
  Matches docs/UEFI_EC_PROTOCOL.md and tools/o4mf_ec_patch.py byte-for-byte.
**/

#ifndef _O4MF_PROTOCOL_H_
#define _O4MF_PROTOCOL_H_

#include <stdint.h>

#define O4MF_MAGIC_0            'O'
#define O4MF_MAGIC_1            '4'
#define O4MF_MAGIC_2            'M'
#define O4MF_MAGIC_3            'F'
#define O4MF_PROTO_VERSION      1u
#define O4MF_MAX_CHANNELS       3u
#define O4MF_MAX_POINTS         6u
#define O4MF_CFG_SIZE           64u

/* PMC2 register offsets (XDATA 0x9500..0x95FF) */
#define O4MF_PMC2_CRIT_LIMIT    0x00u
#define O4MF_PMC2_TEMP4         0x01u
#define O4MF_PMC2_TEMP1         0x03u
#define O4MF_PMC2_TEMP2         0x04u
#define O4MF_PMC2_TEMP3         0x06u
#define O4MF_PMC2_MANUAL_DUTY0  0x19u
#define O4MF_PMC2_WARN_LIMIT    0x29u
#define O4MF_PMC2_MANUAL_MASK   0x30u

/* Indirect mailbox window in PMC2[0x75..0x80] (12 contiguous unused bytes) */
#define O4MF_MB_CMD             0x75u
#define O4MF_MB_SEQ             0x76u
#define O4MF_MB_ADDR            0x77u
#define O4MF_MB_LEN             0x78u
#define O4MF_MB_DATA0           0x79u
#define O4MF_MB_DATA1           0x7Au
#define O4MF_MB_DATA2           0x7Bu
#define O4MF_MB_DATA3           0x7Cu
#define O4MF_MB_STATUS          0x7Du
#define O4MF_MB_ACK_SEQ         0x7Eu
#define O4MF_MB_ERR             0x7Fu
#define O4MF_MB_FILT_TEMP       0x80u

/* Commands */
#define O4MF_CMD_NOP            0x00u
#define O4MF_CMD_GET_INFO       0x01u
#define O4MF_CMD_BEGIN_WRITE    0x02u
#define O4MF_CMD_WRITE_CHUNK    0x03u
#define O4MF_CMD_READ_CHUNK     0x04u
#define O4MF_CMD_COMMIT         0x05u
#define O4MF_CMD_ABORT          0x06u
#define O4MF_CMD_DISABLE        0x07u
#define O4MF_CMD_PING           0x08u

/* Status bits */
#define O4MF_ST_ACTIVE_VALID    (1u << 0)
#define O4MF_ST_STAGING         (1u << 1)
#define O4MF_ST_LAST_OK         (1u << 2)
#define O4MF_ST_SENSOR_VALID    (1u << 3)
#define O4MF_ST_CRIT_ACTIVE     (1u << 4)
#define O4MF_ST_FALLBACK        (1u << 5)

/* Error codes */
#define O4MF_ERR_OK             0x00u
#define O4MF_ERR_BAD_CMD        0x01u
#define O4MF_ERR_BAD_STATE      0x02u
#define O4MF_ERR_BAD_RANGE      0x03u
#define O4MF_ERR_BAD_HEADER     0x04u
#define O4MF_ERR_CRC_MISMATCH   0x05u
#define O4MF_ERR_INVALID_CURVE  0x06u

/* Flags */
#define O4MF_FLAG_ENABLE        (1u << 0)
#define O4MF_FLAG_HOLD_GLITCH   (1u << 1)
#define O4MF_FLAG_LINEAR_INTERP (1u << 2)

/* Temp sources */
#define O4MF_TEMP_SRC_TEMP4     0x01u  /* PMC2[0x01] recommended */
#define O4MF_TEMP_SRC_TEMP1     0x02u  /* PMC2[0x03] */
#define O4MF_TEMP_SRC_TEMP2     0x03u  /* PMC2[0x04] stock */
#define O4MF_TEMP_SRC_TEMP3     0x04u  /* PMC2[0x06] */

/* Placeholder GUID — regenerate before shipping production firmware */
#define LENOVO_O4M_FAN_CURVE_GUID \
  { 0xE4F4040Du, 0x704Du, 0x4F34u, { 0x4Du, 0x46u, 0x55u, 0x45u, 0x46u, 0x49u, 0x00u, 0x01u } }

#define LENOVO_O4M_FAN_CURVE_VAR_NAME  L"LenovoO4MFanCurve"

#pragma pack(push, 1)
typedef struct {
  uint8_t TempC;
  uint8_t DutyPct;
} O4MF_POINT;

typedef struct {
  uint8_t    Magic[4];                                    /* 0x00: "O4MF" */
  uint8_t    Version;                                     /* 0x04: 0x01 */
  uint8_t    Seq;                                         /* 0x05: revision */
  uint8_t    Flags;                                       /* 0x06: O4MF_FLAG_* */
  uint8_t    ChEnable;                                    /* 0x07: bit0=CPU, bit1=Rear, bit2=Top+Front */
  uint8_t    TempSource;                                  /* 0x08: O4MF_TEMP_SRC_* */
  uint8_t    EmaShift;                                    /* 0x09: 0..4 */
  uint8_t    HystDownC;                                   /* 0x0A: 0..15 */
  uint8_t    RampUpPct;                                   /* 0x0B: 1..100 */
  uint8_t    RampDownPct;                                 /* 0x0C: 1..100 */
  uint8_t    CritTempC;                                   /* 0x0D: 60..105 */
  uint8_t    CritDutyPct;                                 /* 0x0E: 80..100 */
  uint8_t    MinValidTempC;                               /* 0x0F: 5..40 */
  uint8_t    MaxValidTempC;                               /* 0x10: 80..126 */
  uint8_t    PointCount[O4MF_MAX_CHANNELS];               /* 0x11: 2..6 per enabled ch */
  O4MF_POINT Points[O4MF_MAX_CHANNELS][O4MF_MAX_POINTS];  /* 0x14: 36 bytes */
  uint8_t    Reserved[7];                                 /* 0x38: must be 0 */
  uint8_t    Crc8;                                        /* 0x3F: CRC-8/SMBUS over 0x00..0x3E */
} O4MF_CONFIG;
#pragma pack(pop)

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
_Static_assert(sizeof(O4MF_CONFIG) == O4MF_CFG_SIZE, "O4MF_CONFIG must be exactly 64 bytes");
#endif

static inline uint8_t
O4mfCrc8Smbus (
  const uint8_t *Data,
  uint32_t       Length
  )
{
  uint8_t  Crc = 0x00u;
  uint32_t i;
  uint8_t  Bit;

  for (i = 0; i < Length; i++) {
    Crc ^= Data[i];
    for (Bit = 0; Bit < 8; Bit++) {
      Crc = (Crc & 0x80u) ? (uint8_t)((Crc << 1) ^ 0x07u) : (uint8_t)(Crc << 1);
    }
  }
  return Crc;
}

static inline void
O4mfFinalizeCrc (
  O4MF_CONFIG *Cfg
  )
{
  Cfg->Crc8 = O4mfCrc8Smbus ((const uint8_t *)Cfg, O4MF_CFG_SIZE - 1u);
}

static inline uint8_t
O4mfValidateConfig (
  const O4MF_CONFIG *Cfg
  )
{
  uint8_t Ch;
  uint8_t i;

  if (Cfg->Magic[0] != O4MF_MAGIC_0 || Cfg->Magic[1] != O4MF_MAGIC_1 ||
      Cfg->Magic[2] != O4MF_MAGIC_2 || Cfg->Magic[3] != O4MF_MAGIC_3 ||
      Cfg->Version != O4MF_PROTO_VERSION) {
    return O4MF_ERR_BAD_HEADER;
  }

  for (i = 0; i < 7u; i++) {
    if (Cfg->Reserved[i] != 0u) {
      return O4MF_ERR_BAD_HEADER;
    }
  }

  if (O4mfCrc8Smbus ((const uint8_t *)Cfg, O4MF_CFG_SIZE - 1u) != Cfg->Crc8) {
    return O4MF_ERR_CRC_MISMATCH;
  }

  if ((Cfg->Flags & ~0x07u) != 0u || (Cfg->ChEnable & ~0x07u) != 0u) {
    return O4MF_ERR_INVALID_CURVE;
  }
  if (Cfg->TempSource < 1u || Cfg->TempSource > 4u ||
      Cfg->EmaShift > 4u || Cfg->HystDownC > 15u ||
      Cfg->RampUpPct < 1u || Cfg->RampUpPct > 100u ||
      Cfg->RampDownPct < 1u || Cfg->RampDownPct > 100u ||
      Cfg->MinValidTempC < 5u || Cfg->MinValidTempC > 40u ||
      Cfg->MaxValidTempC < 80u || Cfg->MaxValidTempC > 126u ||
      Cfg->CritTempC < 60u || Cfg->CritTempC > 105u ||
      Cfg->CritDutyPct < 80u || Cfg->CritDutyPct > 100u ||
      !(Cfg->MinValidTempC < Cfg->CritTempC && Cfg->CritTempC < Cfg->MaxValidTempC)) {
    return O4MF_ERR_INVALID_CURVE;
  }

  for (Ch = 0; Ch < O4MF_MAX_CHANNELS; Ch++) {
    uint8_t Pc = Cfg->PointCount[Ch];
    if ((Cfg->ChEnable & (1u << Ch)) != 0u) {
      if (Pc < 2u || Pc > O4MF_MAX_POINTS) {
        return O4MF_ERR_INVALID_CURVE;
      }
      for (i = 0; i < Pc; i++) {
        uint8_t T = Cfg->Points[Ch][i].TempC;
        uint8_t D = Cfg->Points[Ch][i].DutyPct;
        if (T > 125u || D > 100u) {
          return O4MF_ERR_INVALID_CURVE;
        }
        if (i > 0u && (T <= Cfg->Points[Ch][i - 1u].TempC || D < Cfg->Points[Ch][i - 1u].DutyPct)) {
          return O4MF_ERR_INVALID_CURVE;
        }
      }
    } else if (Pc != 0u) {
      return O4MF_ERR_INVALID_CURVE;
    }

    for (i = Pc; i < O4MF_MAX_POINTS; i++) {
      if (Cfg->Points[Ch][i].TempC != 0u || Cfg->Points[Ch][i].DutyPct != 0u) {
        return O4MF_ERR_INVALID_CURVE;
      }
    }
  }

  return O4MF_ERR_OK;
}

static inline uint8_t
O4mfEvalCurve (
  const O4MF_POINT *Pts,
  uint8_t           Count,
  uint8_t           TempC,
  uint8_t           Linear
  )
{
  uint8_t i;

  if (Count == 0u) {
    return 100u;
  }
  if (TempC <= Pts[0].TempC) {
    return Pts[0].DutyPct;
  }
  if (TempC >= Pts[Count - 1u].TempC) {
    return Pts[Count - 1u].DutyPct;
  }

  for (i = 0; i < (uint8_t)(Count - 1u); i++) {
    uint8_t T0 = Pts[i].TempC;
    uint8_t D0 = Pts[i].DutyPct;
    uint8_t T1 = Pts[i + 1u].TempC;
    uint8_t D1 = Pts[i + 1u].DutyPct;
    if (TempC >= T0 && TempC <= T1) {
      if (!Linear || T1 == T0 || D1 == D0) {
        return D0;
      }
      return (uint8_t)(D0 + ((uint16_t)(D1 - D0) * (uint16_t)(TempC - T0)) / (uint16_t)(T1 - T0));
    }
  }

  return Pts[Count - 1u].DutyPct;
}

#endif /* _O4MF_PROTOCOL_H_ */
