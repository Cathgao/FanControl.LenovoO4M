#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "o4mf_protocol.h"

int main(void) {
  O4MF_CONFIG cfg;
  memset(&cfg, 0, sizeof(cfg));

  cfg.Magic[0] = 'O'; cfg.Magic[1] = '4'; cfg.Magic[2] = 'M'; cfg.Magic[3] = 'F';
  cfg.Version = 1;
  cfg.Seq = 1;
  cfg.Flags = O4MF_FLAG_ENABLE | O4MF_FLAG_HOLD_GLITCH | O4MF_FLAG_LINEAR_INTERP;
  cfg.ChEnable = 0x07;
  cfg.TempSource = O4MF_TEMP_SRC_TEMP4;
  cfg.EmaShift = 2;
  cfg.HystDownC = 3;
  cfg.RampUpPct = 20;
  cfg.RampDownPct = 5;
  cfg.CritTempC = 90;
  cfg.CritDutyPct = 100;
  cfg.MinValidTempC = 10;
  cfg.MaxValidTempC = 115;

  cfg.PointCount[0] = 5;
  cfg.Points[0][0] = (O4MF_POINT){ 30, 25 };
  cfg.Points[0][1] = (O4MF_POINT){ 45, 35 };
  cfg.Points[0][2] = (O4MF_POINT){ 60, 55 };
  cfg.Points[0][3] = (O4MF_POINT){ 75, 80 };
  cfg.Points[0][4] = (O4MF_POINT){ 85, 100 };

  cfg.PointCount[1] = 5;
  cfg.Points[1][0] = (O4MF_POINT){ 30, 20 };
  cfg.Points[1][1] = (O4MF_POINT){ 50, 35 };
  cfg.Points[1][2] = (O4MF_POINT){ 65, 55 };
  cfg.Points[1][3] = (O4MF_POINT){ 80, 85 };
  cfg.Points[1][4] = (O4MF_POINT){ 90, 100 };

  cfg.PointCount[2] = 5;
  cfg.Points[2][0] = (O4MF_POINT){ 30, 25 };
  cfg.Points[2][1] = (O4MF_POINT){ 50, 40 };
  cfg.Points[2][2] = (O4MF_POINT){ 65, 60 };
  cfg.Points[2][3] = (O4MF_POINT){ 80, 85 };
  cfg.Points[2][4] = (O4MF_POINT){ 90, 100 };

  O4mfFinalizeCrc(&cfg);

  /* Must match Python prototype CRC-8 = 0xFC byte-for-byte */
  assert(sizeof(cfg) == 64);
  assert(cfg.Crc8 == 0xFC);
  assert(O4mfValidateConfig(&cfg) == O4MF_ERR_OK);

  /* Curve evaluation checks */
  assert(O4mfEvalCurve(cfg.Points[0], cfg.PointCount[0], 20, 1) == 25);
  assert(O4mfEvalCurve(cfg.Points[0], cfg.PointCount[0], 45, 1) == 35);
  assert(O4mfEvalCurve(cfg.Points[0], cfg.PointCount[0], 52, 1) == 44); /* 35 + 20*7/15 = 44 */
  assert(O4mfEvalCurve(cfg.Points[0], cfg.PointCount[0], 52, 0) == 35); /* step mode */
  assert(O4mfEvalCurve(cfg.Points[0], cfg.PointCount[0], 95, 1) == 100);

  /* Corruption detection */
  cfg.Points[0][2].DutyPct ^= 1;
  assert(O4mfValidateConfig(&cfg) == O4MF_ERR_CRC_MISMATCH);

  /* Non-monotonic rejection */
  cfg.Points[0][2].TempC = 40;
  O4mfFinalizeCrc(&cfg);
  assert(O4mfValidateConfig(&cfg) == O4MF_ERR_INVALID_CURVE);

  printf("O4MF C header cross-check OK (sizeof=%zu, crc8=0xFC)\n", sizeof(cfg));
  return 0;
}
