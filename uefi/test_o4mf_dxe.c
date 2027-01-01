/* Host integration tests, no port instructions or host EFI variable access. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(O4MF_DRAG) && !defined(O4MF_POPUP)
#define O4MF_DXE
#endif
#define O4MF_TEST
#include "o4mf_gop_app.c"

static O4MF_CONFIG nv, stage, active;
static UINT8 regs[256];
static int saved, writes, commits, disables, aborts, fail_nv, corrupt_read, bad_ping, offline;
static int probe_count, no_ack, wrong_version;
static UINT32 attributes = CURVE_ATTRS;
static UINTN record_size = sizeof(nv);
static void (EFIAPI *notifies[2])(EFI_EVENT, void *);
static void *contexts[2];
static EFI_BOOT_SERVICES bs;
static EFI_SYSTEM_TABLE st;

static EFI_STATUS EFIAPI getvar(const CHAR16 *name, EFI_GUID *guid, UINT32 *attrs, UINTN *size, void *out) {
  assert(!memcmp(name, LENOVO_O4M_FAN_CURVE_VAR_NAME, sizeof(LENOVO_O4M_FAN_CURVE_VAR_NAME)));
  assert(guid == &gLenovoO4mFanCurveGuid);
  if (!saved) return EFI_NOT_FOUND;
  if (*size < record_size) return EFI_OUT_OF_RESOURCES;
  if (attrs) *attrs = attributes;
  *size = record_size;
  memcpy(out, &nv, *size);
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI setvar(const CHAR16 *name, EFI_GUID *guid, UINT32 attrs, UINTN size, void *in) {
  (void)name; (void)guid;
  writes++;
  if (fail_nv) return EFI_DEVICE_ERROR;
  if (!size && !saved) return EFI_NOT_FOUND;
  if (size) {
    assert(size == sizeof(nv) && attrs == CURVE_ATTRS);
    memcpy(&nv, in, size);
  }
  saved = !!size;
  return EFI_SUCCESS;
}
static BOOLEAN discover_it8638_pmc2(EC_CTX *ec) {
  probe_count++;
  memset(ec, 0, sizeof(*ec));
  ec->Present = !offline;
  return ec->Present;
}
static BOOLEAN pmc2_rd(EFI_BOOT_SERVICES *b, EC_CTX *ec, uint8_t off, uint8_t *v) {
  (void)b; (void)ec;
  *v = regs[off];
  return TRUE;
}
static BOOLEAN pmc2_wr(EFI_BOOT_SERVICES *b, EC_CTX *ec, uint8_t off, uint8_t v) {
  (void)b; (void)ec;
  regs[off] = v;
  if (off != O4MF_MB_CMD || no_ack) return TRUE;
  UINT8 *data = regs + O4MF_MB_DATA0;
  int addr = regs[O4MF_MB_ADDR];
  assert(regs[O4MF_MB_SEQ] != regs[O4MF_MB_ACK_SEQ]);
  switch (v) {
    case O4MF_CMD_PING:
      if (!bad_ping) for (int i = 0; i < 4; i++) data[i] ^= 255;
      break;
    case O4MF_CMD_BEGIN_WRITE:
      memset(&stage, 0, sizeof(stage));
      regs[O4MF_MB_STATUS] |= O4MF_ST_STAGING;
      break;
    case O4MF_CMD_WRITE_CHUNK:
    case O4MF_CMD_READ_CHUNK:
      assert(addr <= 60 && regs[O4MF_MB_LEN] == 4 && (regs[O4MF_MB_STATUS] & O4MF_ST_STAGING));
      if (v == O4MF_CMD_WRITE_CHUNK) memcpy((UINT8 *)&stage + addr, data, 4);
      else {
        assert(data[0] == 1);
        memcpy(data, (UINT8 *)&stage + addr, 4);
        if (corrupt_read) data[0] ^= 1;
      }
      break;
    case O4MF_CMD_ABORT:
      aborts++;
      regs[O4MF_MB_STATUS] &= ~O4MF_ST_STAGING;
      break;
    case O4MF_CMD_COMMIT:
      assert(!O4mfValidateConfig(&stage));
      active = stage;
      commits++;
      regs[O4MF_MB_STATUS] = O4MF_ST_ACTIVE_VALID;
      break;
    case O4MF_CMD_GET_INFO:
      if (!addr) {
        data[0] = 1 + wrong_version; data[1] = 3; data[2] = 6; data[3] = 64;
        break;
      }
      assert(addr == 2);
#ifdef O4MF_POPUP
      data[0] = 33; data[1] = 40; data[2] = 45; data[3] = 40;
#else
      data[0] = 55; data[1] = 40; data[2] = 45; data[3] = 60;
#endif
      break;
    case O4MF_CMD_DISABLE:
      disables++;
      regs[O4MF_MB_STATUS] = O4MF_ST_FALLBACK;
      break;
    default: assert(0);
  }
  regs[O4MF_MB_ACK_SEQ] = regs[O4MF_MB_SEQ];
  regs[off] = 0;
  return TRUE;
}

static EFI_STATUS EFIAPI create(UINT32 type, UINTN tpl, void (EFIAPI *cb)(EFI_EVENT, void *),
                               void *ctx, EFI_GUID *group, EFI_EVENT *event) {
  assert(type == 0x200 && tpl == 8);
  unsigned i = group == &gReady;
  notifies[i] = cb; contexts[i] = ctx; *event = &contexts[i];
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI close_event(EFI_EVENT e) { (void)e; return EFI_SUCCESS; }
static EFI_STATUS EFIAPI stall(UINTN us) { (void)us; return EFI_SUCCESS; }
#if defined(O4MF_POPUP) && !defined(O4MF_DIRECT)
static CONFIG_ACCESS *registered;
static int keyboard;
static EFI_STATUS EFIAPI install(EFI_HANDLE *h, ...) {
  __builtin_ms_va_list args;
  __builtin_ms_va_start(args,h);
  assert(__builtin_va_arg(args, EFI_GUID *) == &gDevicePath);
  assert(__builtin_va_arg(args, UINT8 *) == vendor_path);
  assert(__builtin_va_arg(args, EFI_GUID *) == &gAccess);
  registered=__builtin_va_arg(args, CONFIG_ACCESS *);
  assert(__builtin_va_arg(args, void *) == NULL);
  __builtin_ms_va_end(args);
  *h=&st;
  return EFI_SUCCESS;
}
#else
static EFI_STATUS EFIAPI install(EFI_HANDLE *h, ...) { *h = &st; return EFI_SUCCESS; }
#endif
#ifdef O4MF_DIRECT
#include "test_o4mf_popup.h"
#else
static EFI_STATUS EFIAPI publish(void *db, const void *list, EFI_HANDLE h, EFI_HANDLE *out) {
  (void)db;
  assert(list == packages && h == owner);
  *out = &bs;
  return EFI_SUCCESS;
}
#endif
#ifdef O4MF_EMBEDDED
#include "test_o4mf_drag.h"
#else
static int image_count, reset_count, native_available = 1, browser_ready;
static VIEW pending;
static CHAR16 last_status[96];
static EFI_STATUS EFIAPI set_string(void *p, EFI_HANDLE h, UINT16 id, const char *lang,
                                     const CHAR16 *v, void *font) {
  (void)p; (void)font;
  assert(h == hii && (id == 28 || id == 29));
  if (id == 29 && !strcmp(lang,"zh-chs")) {
    assert(length16(v) < 96);
    memcpy(last_status,v,2*(length16(v)+1));
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI set_image(void *self, EFI_HANDLE h, UINT16 id, const HII_BITMAP *img) {
  (void)self;
  assert(h == hii && id == 1 && img->width == PLOT_WIDTH && img->height == PLOT_HEIGHT);
  image_count++;
  UINT32 *px = (UINT32 *)img->bitmap;
  /* No translucent blue area under the line, even at the far right. */
  assert(px[(GY+GH-9)*img->width+GX+GW-12] == 0xffffff);
  if (image_count == 1) {
    int w = img->width, height = img->height;
    FILE *fp = fopen("build/native-curve.bmp", "wb");
    assert(fp);
    UINT32 header[] = {54+w*height*4, 0, 54, 40, w, -height, 0x200001, 0, w*height*4, 0, 0, 0, 0};
    fwrite("BM", 1, 2, fp);
    fwrite(header, 1, sizeof(header), fp);
    fwrite(px, 4, w*height, fp);
    fclose(fp);
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI to_string(void *self, const CHAR16 *req, const UINT8 *block, UINTN size,
                                    CHAR16 **out, const CHAR16 **end) {
  (void)self;
  assert(view_header(req) && size == sizeof(VIEW));
  *end = req + length16(req);
  UINTN n = length16(req);
  *out = calloc(n+2*size+8, 2);
  assert(*out);
  memcpy(*out,req,n*2);
  memcpy(*out+n,L"&VALUE=",14);
  n+=7;
  for (UINTN j=0;j<size;j++) {
    UINT8 v = block[size-1-j];
    (*out)[n++] = L"0123456789abcdef"[v>>4];
    (*out)[n++] = L"0123456789abcdef"[v&15];
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI to_block(void *self, const CHAR16 *str, UINT8 *block, UINTN *size,
                                   const CHAR16 **end) {
  (void)self;
  assert(view_header(str) && *size == sizeof(VIEW));
  *end = str + length16(str);
  const CHAR16 *q = *end - 2 * *size;
  for (UINTN j=0;j<*size;j++) {
    int a=*q++, b=*q++;
    block[*size-1-j] = (a>='a'?a-'a'+10:a-'0')*16+(b>='a'?b-'a'+10:b-'0');
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI browser_data(void *self, UINTN *size, CHAR16 *body, BOOLEAN read,
                                       EFI_GUID *guid, const CHAR16 *name) {
  (void)self;
  assert(guid == &gView && !memcmp(name,VIEW_NAME,sizeof(VIEW_NAME)));
  const CHAR16 *end;
  UINTN n = length16(VIEW_HEADER)+1;
  if (read) {
    if (!browser_ready) return EFI_UNSUPPORTED;
    CHAR16 *response;
    to_string(NULL,VIEW_HEADER VIEW_FIELDS,(UINT8 *)&pending,sizeof(pending),&response,&end);
    UINTN bytes = 2*(length16(response+n)+1);
    assert(*size >= bytes);
    memcpy(body,response+n,bytes);
    *size=bytes;
    free(response);
  } else {
    CHAR16 full[500]=VIEW_HEADER L"&";
    assert(*size <= sizeof(full)-2*n);
    memcpy(full+n,body,*size);
    UINTN width=sizeof(pending);
    to_block(NULL,full,(UINT8 *)&pending,&width,&end);
    reset_count++;
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI locate(EFI_GUID *g, void *r, void **out) {
  (void)r;
  static HII_DATABASE db = {.NewPackageList=publish};
  static HII_ROUTING rt = {.BlockToConfig=to_string,.ConfigToBlock=to_block};
  static HII_IMAGES im = {.SetImage=set_image};
  static HII_STRINGS ss = {.SetString=set_string};
  static FORM_BROWSER br = {.BrowserCallback=browser_data};
  if (g == &gDatabase) *out = &db;
  else if (g == &gRouting) *out = &rt;
  else if (g == &gImages && native_available) *out = &im;
  else if (g == &gStrings) *out = &ss;
  else if (g == &gBrowser && native_available) *out = &br;
  else return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI alloc(int t, UINTN n, void **p) { (void)t; *p = malloc(n); return EFI_SUCCESS; }
static EFI_STATUS EFIAPI release(void *p) { free(p); return EFI_SUCCESS; }
static void boot(void) {
  applied = editing = form_open = FALSE;
  handled = browser_ready = 0;
  images = NULL; strings = NULL;
  memset(&telemetry,0,sizeof(telemetry));
  owner = hii = NULL;
  memset(&active, 0, sizeof(active));
  memset(regs, 0, sizeof(regs));
  regs[O4MF_MB_ACK_SEQ] = 255;
  regs[O4MF_MB_FILT_TEMP] = 60;
  regs[O4MF_PMC2_CRIT_LIMIT] = 95;
  assert(efi_main(NULL, &st) == EFI_SUCCESS && hii == &bs);
  notifies[0](&contexts[0], contexts[0]);
}
static void ready(void) { notifies[1](&contexts[1], contexts[1]); }
static void change(UINT16 offset, UINT8 v) {
  UINTN req = 1;
  assert(!access_protocol.Callback(NULL,0,VIEW_FIELD+offset,0,&v,&req) && !req);
  assert(!access_protocol.Callback(NULL,1,VIEW_FIELD+offset,0,&v,&req));
  ((UINT8 *)&pending)[offset]=v;
}
static void edit(const char *input) {
  UINTN req = 1;
  assert(!access_protocol.Callback(NULL,3,VIEW_FIELD,0,NULL,&req) && !req);
  pending = initial;
  browser_ready = 1;
  if (*input == '^') {
    change(1,1);
    change(5,40);
    input++;
  }
  UINT16 button = *input == 's' ? VIEW_SAVE : VIEW_RESTORE;
  assert(!access_protocol.Callback(NULL,0,button,0,NULL,&req));
  assert(!access_protocol.Callback(NULL,1,button,0,NULL,&req));
  assert(!access_protocol.Callback(NULL,4,VIEW_FIELD,0,NULL,&req));
}

int main(void) {
  EFI_RUNTIME_SERVICES rt = {.GetVariable=getvar, .SetVariable=setvar};
  st.BootServices = &bs; st.RuntimeServices = &rt;
  bs.AllocatePool = alloc; bs.FreePool = release; bs.Stall = stall;
  bs.LocateProtocol = locate;
  bs.CreateEventEx = create; bs.CloseEvent = close_event; bs.InstallMultipleProtocolInterfaces = install;
  boot(); ready(); assert(!probe_count);
  fail_nv = 1; edit("s"); assert(!saved && !commits);
  fail_nv = 0; edit("^s"); assert(saved && commits == 1 && active.Points[0][1].DutyPct == 40);
  int before = writes;
  boot(); ready(); assert(applied && commits == 2 && !memcmp(&active, &nv, 64));
  offline = 1; boot(); assert(!applied);
  offline = 0; ready(); assert(applied && commits == 3);
  nv.Crc8 ^= 1; boot(); ready(); assert(!applied); nv.Crc8 ^= 1;
  record_size = 63; boot(); ready(); assert(!applied); record_size = 64;
  attributes = 2; boot(); ready(); assert(!applied); attributes = CURVE_ATTRS;
  nv.Flags &= ~O4MF_FLAG_ENABLE; O4mfFinalizeCrc(&nv); boot(); ready(); assert(!applied);
  nv.Flags |= O4MF_FLAG_ENABLE; O4mfFinalizeCrc(&nv);
  bad_ping = 1; boot(); ready(); assert(!applied); bad_ping = 0;
  wrong_version = 1; boot(); ready(); assert(!applied); wrong_version = 0;
  no_ack = 1; boot(); ready(); assert(!applied); no_ack = 0;
  corrupt_read = 1; boot(); ready(); assert(!applied && aborts == 2); corrupt_read = 0;
  assert(commits == 3 && writes == before);
  boot(); assert(applied && commits == 4);
  fail_nv = 1; edit("r"); assert(saved && !disables); fail_nv = 0;
  edit("r"); ready(); assert(!saved && disables == 1 && regs[O4MF_MB_STATUS] == O4MF_ST_FALLBACK);
  int probes = probe_count;
  boot(); ready(); assert(!applied && commits == 4 && probe_count == probes);
  edit("r"); assert(disables == 2 && !saved);
  assert(image_count && reset_count == 2 && pending.pairs[0][1].DutyPct == 35);
  CHAR16 *response = NULL;
  const CHAR16 *end;
  assert(!extract(NULL,NULL,&end,&response) && !end && view_header(response));
  assert(!route(NULL,response,&end) && !*end && !saved);
  free(response);
  assert(extract(NULL,L"GUID=0000",&end,&response)==EFI_NOT_FOUND);
  assert(!native_callback(NULL,3,VIEW_FIELD,0,NULL,NULL));
  UINT8 v=0;
  assert(!native_callback(NULL,2,VIEW_FIELD+4,0,&v,NULL) && v==45);
  v=3;
  assert(EFI_ERROR(native_callback(NULL,0,VIEW_FIELD,0,&v,NULL)));
  v=90;
  assert(EFI_ERROR(native_callback(NULL,0,VIEW_FIELD+5,0,&v,NULL)));
  assert(draft.pairs[0][1].DutyPct == 35);
  for (UINT8 c=0;c<3;c++) {
    change(0,c);
    for (UINT8 i=0;i<5;i++) {
      change(1,i);
      UINT8 off=2+10*c+2*i;
      change(off,((UINT8 *)&draft)[off]+1);
      assert(draft.pairs[c][i].TempC==initial.pairs[c][i].TempC+1);
    }
  }
  change(32,5); change(33,1); change(34,85);
  assert(!saved);
  pending.pairs[1][2].DutyPct = 58;
  assert(!native_callback(NULL,1,VIEW_SAVE,0,NULL,NULL));
  assert(saved && nv.Points[1][2].DutyPct == 58 && nv.EmaShift == 1 && nv.CritTempC == 85);
  assert(nv.Points[2][4].TempC==91 && nv.HystDownC==5);
  assert(!native_callback(NULL,1,VIEW_RESTORE,0,NULL,NULL));
  assert(!saved && reset_count==3 && !memcmp(&pending,&initial,sizeof(pending)));
  native_available = 0; boot(); ready(); edit("^s");
  assert(saved && nv.Points[0][1].DutyPct==40);
  puts("PASS: native IFR callbacks, all 15 anchors, image, browser sync, G3 replay, transient failures, restore");
  return 0;
}
#endif
