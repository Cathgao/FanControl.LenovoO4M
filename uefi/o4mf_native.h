/* This is a buffer VarStore on the ConfigAccess handle, not an EFI variable.
   The browser owns input, focus, navigation and rendering of every row. */
typedef struct {
  UINT8 channel, point;
  O4MF_POINT pairs[3][5];
  UINT8 hyst, ema, crit;
} VIEW;
_Static_assert(sizeof(VIEW) == VIEW_SIZE && offsetof(VIEW, hyst) == 32, "IFR offsets");

typedef struct {
  void *NewString, *GetString;
  EFI_STATUS (EFIAPI *SetString)(void *, EFI_HANDLE, UINT16, const char *, const CHAR16 *, void *);
} HII_STRINGS;
typedef struct {
  UINT32 flags;
  UINT16 width, height;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL *bitmap;
} HII_BITMAP;
typedef struct {
  void *NewImage, *GetImage;
  EFI_STATUS (EFIAPI *SetImage)(void *, EFI_HANDLE, UINT16, const HII_BITMAP *);
} HII_IMAGES;
typedef struct {
  void *ExtractConfig, *ExportConfig, *RouteConfig;
  EFI_STATUS (EFIAPI *BlockToConfig)(void *, const CHAR16 *, const UINT8 *, UINTN, CHAR16 **, const CHAR16 **);
  EFI_STATUS (EFIAPI *ConfigToBlock)(void *, const CHAR16 *, UINT8 *, UINTN *, const CHAR16 **);
} HII_ROUTING;
typedef struct {
  EFI_STATUS (EFIAPI *SendForm)(void *, EFI_HANDLE *, UINTN, EFI_GUID *, UINT16, void *, UINTN *);
  EFI_STATUS (EFIAPI *BrowserCallback)(void *, UINTN *, CHAR16 *, BOOLEAN, EFI_GUID *, const CHAR16 *);
} FORM_BROWSER;

static EFI_GUID gStrings = {0xfd96974,0x23aa,0x4cdc,{0xb9,0xcb,0x98,0xd1,0x77,0x50,0x32,0x2a}};
static EFI_GUID gImages = {0x31a6406a,0x6bdf,0x4e46,{0xb2,0xa2,0xeb,0xaa,0x89,0xc4,0x09,0x20}};
static EFI_GUID gRouting = {0x587e72d7,0xcc50,0x4f79,{0x82,0x09,0xca,0x29,0x1f,0xc1,0xa1,0x0f}};
static EFI_GUID gBrowser = {0xb9d4c360,0xbcfb,0x4f9b,{0x92,0x98,0x53,0xc1,0x36,0x98,0x22,0x58}};
static EFI_GUID gView = VIEW_GUID;
static HII_ROUTING *routing;
static HII_IMAGES *images;
static HII_STRINGS *strings;
static VIEW draft, initial;
static O4MF_CONFIG baseline;
static UI_STATE telemetry;
static BOOLEAN incompatible, form_open;
static UINT16 handled;

static void initialize_view(void) {
  incompatible = FALSE;
#ifdef O4MF_PREVIEW
  load_defaults(&baseline);
#else
  if (!read_curve(system_table->RuntimeServices, &baseline)) {
    load_defaults(&baseline);
    baseline.Flags &= ~O4MF_FLAG_ENABLE;
  } else {
    /* Never silently truncate a profile made by another O4MF client. */
    for (int c = 0; c < 3; ++c)
      if (baseline.PointCount[c] != 5) incompatible = TRUE;
    if (incompatible) load_defaults(&baseline);
  }
#endif
  draft.channel = draft.point = 0;
  for (int c = 0; c < 3; ++c)
    memcpy(draft.pairs[c], baseline.Points[c], sizeof(draft.pairs[c]));
  draft.hyst = baseline.HystDownC;
  draft.ema = baseline.EmaShift;
  draft.crit = baseline.CritTempC;
  initial = draft;
}

static BOOLEAN compose(const VIEW *v, O4MF_CONFIG *cfg) {
  if (v->channel >= 3 || v->point >= 5) return FALSE;
  *cfg = baseline;
  for (int c = 0; c < 3; ++c) {
    for (int p = 0; p < 5; ++p) {
      O4MF_POINT pair = v->pairs[c][p];
      if (pair.TempC < TEMP_MIN_C || pair.TempC > TEMP_MAX_C) return FALSE;
      cfg->Points[c][p] = pair;
    }
  }
  cfg->HystDownC = v->hyst;
  cfg->EmaShift = v->ema;
  cfg->CritTempC = v->crit;
  O4mfFinalizeCrc(cfg);
  return O4mfValidateConfig(cfg) == O4MF_ERR_OK;
}

/* HII config strings contain GUID, NAME, PATH and one or more block ranges. */
static UINTN length16(const CHAR16 *p) {
  UINTN n = 0;
  while (p[n]) ++n;
  return n;
}

static BOOLEAN view_header(const CHAR16 *s) {
  const CHAR16 *prefix = VIEW_HEADER;
  while (*prefix) {
    UINT16 a = *s++, b = *prefix++;
    if (a >= 'A' && a <= 'F') a += 32;
    if (b >= 'A' && b <= 'F') b += 32;
    if (a != b) return FALSE;
  }
  return !*s || *s == '&';
}

static EFI_STATUS EFIAPI extract(void *self, const CHAR16 *req, const CHAR16 **pos, CHAR16 **result) {
  (void)self;
  if (!pos || !result) return EFI_UNSUPPORTED;
  *pos = req;
  *result = NULL;
  if (req && !view_header(req)) return EFI_NOT_FOUND;
  BOOLEAN full = !req || length16(req) == length16(VIEW_HEADER);
  const CHAR16 *request = full ? VIEW_HEADER VIEW_FIELDS : req;
  EFI_STATUS status = routing->BlockToConfig(routing, request, (const UINT8 *)&initial,
                                             sizeof(initial), result, pos);
  if (full) *pos = req && !EFI_ERROR(status) ? req + length16(req) : req;
  return status;
}

static EFI_STATUS EFIAPI route(void *self, const CHAR16 *req, const CHAR16 **pos) {
  (void)self;
  if (!pos || !req) return EFI_UNSUPPORTED;
  *pos = req;
  if (!view_header(req)) return EFI_NOT_FOUND;
  /* F10 on unrelated pages must not enable a curve or undo a restore. */
  *pos = req + length16(req);
  return EFI_SUCCESS;
}

/* Read the browser's actual pending values for Save. Reset them after Restore.
   BrowserCallback transports the body only, without the routing header. */
static BOOLEAN exchange_view(VIEW *v, BOOLEAN read) {
  EFI_BOOT_SERVICES *bs = system_table->BootServices;
  FORM_BROWSER *browser = NULL;
  if (EFI_ERROR(bs->LocateProtocol(&gBrowser, NULL, (void **)&browser)) ||
      !browser || !browser->BrowserCallback) return FALSE;
  const CHAR16 *end;
  UINTN header = length16(VIEW_HEADER) + 1;
  if (!read) {
    CHAR16 *config = NULL;
    if (EFI_ERROR(routing->BlockToConfig(routing, VIEW_HEADER VIEW_FIELDS, (UINT8 *)v,
                                         sizeof(*v), &config, &end)) || !config) return FALSE;
    UINTN size = (length16(config + header)+1)*sizeof(CHAR16);
    EFI_STATUS s = browser->BrowserCallback(browser, &size, config+header, FALSE, &gView, VIEW_NAME);
    bs->FreePool(config);
    return !EFI_ERROR(s);
  }
  static CHAR16 config[2048];
  memcpy(config, VIEW_HEADER L"&", sizeof(VIEW_HEADER L"&"));
  UINTN size = sizeof(config) - header * sizeof(CHAR16);
  if (EFI_ERROR(browser->BrowserCallback(browser, &size, config+header, TRUE, &gView, VIEW_NAME)) ||
      !config[header] || size > sizeof(config) - header*sizeof(CHAR16)) return FALSE;
  config[2047] = 0;
  VIEW pending = *v;
  size = sizeof(pending);
  if (EFI_ERROR(routing->ConfigToBlock(routing, config, (UINT8 *)&pending, &size, &end))) return FALSE;
  *v = pending;
  return TRUE;
}

static void set_label(UINT16 token, const CHAR16 *en, const CHAR16 *fr, const CHAR16 *zh) {
  if (!strings || !hii) return;
  strings->SetString(strings, hii, token, "en-US", en, NULL);
  strings->SetString(strings, hii, token, "fr-FR", fr, NULL);
  strings->SetString(strings, hii, token, "zh-chs", zh, NULL);
}

enum { CURRENT, EDITED, INVALID, SAVED, STOCK, NV_ERROR, APPLY_ERROR, NO_EC, DISABLE_ERROR, UNSUPPORTED_PROFILE };
static void show_status(int state) {
  switch (state) {
    case INVALID: set_label(29,L"Check temperature and speed",L"Vérifier les valeurs",L"请检查温度和速度"); break;
    case SAVED: set_label(29,L"Saved and applied",L"Enregistré et appliqué",L"已保存并应用"); break;
    case STOCK: set_label(29,L"Lenovo cooling",L"Mode Lenovo",L"联想智能散热"); break;
    case NV_ERROR: set_label(29,L"NVRAM error",L"Erreur NVRAM",L"NVRAM 更新失败"); break;
    case APPLY_ERROR: set_label(29,L"Saved, EC update failed",L"Enregistré, erreur EC",L"已保存，EC 应用失败"); break;
    case DISABLE_ERROR: set_label(29,L"Cleared, check EC",L"Effacé, vérifier EC",L"已清除，请检查 EC"); break;
    case NO_EC: set_label(29,L"EC unavailable",L"EC non détecté",L"未检测到 EC"); break;
    case EDITED: set_label(29,L"Unsaved",L"Non enregistré",L"未保存"); break;
    case UNSUPPORTED_PROFILE: set_label(29,L"Unsupported profile",L"Profil non pris en charge",L"不支持此设置"); break;
    default:
      if (telemetry.have_telemetry && telemetry.ec_crit_active)
        set_label(29,L"Thermal protection",L"Protection thermique",L"高温保护");
      else if (telemetry.have_telemetry && telemetry.ec_active)
        set_label(29,L"Custom",L"Personnalisé",L"自定义运行中");
      else if (telemetry.have_telemetry) show_status(STOCK);
      else set_label(29,L"Fan speed",L"Vitesse",L"风扇速度");
  }
}

#define PLOT_WIDTH  (GX + GW + 32)
#define PLOT_HEIGHT (GY + GH + 33)
static void preview(void) {
  O4MF_CONFIG cfg;
  if (!compose(&draft, &cfg)) return;
  telemetry.ch = draft.channel;
  telemetry.sel = draft.point;
  /* Keep exact values visible even if the vendor ignores statement images. */
  char line[140];
  char *q = append_u8(append_str(line, "FAN"), draft.channel+1);
  if (telemetry.have_telemetry) {
    q = append_u8(append_str(q, "  "), telemetry.ec_raw_temp);
    q = append_u8(append_str(q, "C / "), telemetry.ec_duty[draft.channel]);
    q = append_str(q, "%    ");
  }
  for (UINT8 i=0; i<5; ++i) {
    O4MF_POINT pt = cfg.Points[draft.channel][i];
    q = append_u8(append_str(q, i == draft.point ? "  [" : "  "), pt.TempC);
    q = append_u8(append_str(q,"C/"), pt.DutyPct);
    q = append_str(q, i == draft.point ? "%]" : "%");
  }
  CHAR16 label[140];
  for (UINTN j=0; j<=(UINTN)(q-line); ++j) label[j] = (UINT8)line[j];
  set_label(28, label, label, label);
  if (!images || !hii) return;
  EFI_BOOT_SERVICES *bs = system_table->BootServices;
  O4MF_RGBA_FB fb = {NULL, PLOT_WIDTH, PLOT_HEIGHT};
  if (EFI_ERROR(bs->AllocatePool(4, fb.w*fb.h*4, (void **)&fb.px)) || !fb.px) return;
  UI_THEME th;
  make_theme(&th, TRUE);
  fb_fill(&fb, 0, 0, fb.w, fb.h, (COL){255,255,255,255});
  draw_plot(&fb, &cfg, &telemetry, &th);
  for (int i=0; i<fb.w*fb.h; ++i) fb.px[i] &= 0xffffff;
  HII_BITMAP img = {0, PLOT_WIDTH, PLOT_HEIGHT, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)fb.px};
  images->SetImage(images, hii, 1, &img);
  bs->FreePool(fb.px);
}

static int apply_action(UINT16 id) {
#ifdef O4MF_PREVIEW
  if (id == VIEW_RESTORE) {
    initialize_view();
    exchange_view(&draft, FALSE);
    return STOCK;
  }
  VIEW current = draft;
  exchange_view(&current, TRUE);
  O4MF_CONFIG checked;
  if (!compose(&current, &checked)) return INVALID;
  initial = draft = current;
  return SAVED;
#else
  EFI_BOOT_SERVICES *bs = system_table->BootServices;
  EFI_RUNTIME_SERVICES *rt = system_table->RuntimeServices;
  EC_CTX ec;
  O4MF_CONFIG cfg = baseline;
  if (id == VIEW_SAVE) {
    if (incompatible) return UNSUPPORTED_PROFILE;
    VIEW current = draft;
    exchange_view(&current, TRUE);
    if (!compose(&current, &cfg)) return INVALID;
    draft = current;
    if (!connect_ec(bs, &ec)) return NO_EC;
    UINT8 seq = cfg.Seq;
    save_and_apply(bs, rt, &ec, &cfg, &telemetry);
    if (cfg.Seq == seq) return NV_ERROR;
    baseline = cfg;
    initial = draft;
    applied = telemetry.status_kind == STATUS_OK;
    return applied ? SAVED : APPLY_ERROR;
  }
  connect_ec(bs, &ec);
  cfg.Flags |= O4MF_FLAG_ENABLE;
  restore_factory(bs, rt, &ec, &cfg, &telemetry);
  if (cfg.Flags & O4MF_FLAG_ENABLE) return NV_ERROR;
  applied = FALSE;
  initialize_view();
  exchange_view(&draft, FALSE);
  return telemetry.status_kind == STATUS_OK ? STOCK : DISABLE_ERROR;
#endif
}

static EFI_STATUS EFIAPI native_callback(void *self, UINTN action, UINT16 id, UINT8 type,
                                        void *value, UINTN *request) {
  (void)self;
  if (request) *request = 0;
  if (editing) return EFI_UNSUPPORTED;
  BOOLEAN field = id >= VIEW_FIELD && id < VIEW_FIELD + VIEW_SIZE;
  if (!field && id != VIEW_SAVE && id != VIEW_RESTORE) return EFI_UNSUPPORTED;
  if (action == 4) { form_open = FALSE; handled = 0; return EFI_SUCCESS; }
  if (action == 3) {
    if (form_open) return EFI_SUCCESS;
    form_open = editing = TRUE;
    draft = initial;
#ifdef O4MF_PREVIEW
    set_label(29,L"RAM test",L"Test RAM",L"仅测试");
#else
    EC_CTX ec;
    memset(&telemetry, 0, sizeof(telemetry));
    telemetry.ec_filt_temp = 255;
    if (connect_ec(system_table->BootServices, &ec))
      ec_poll_status(system_table->BootServices, &ec, &telemetry);
    show_status(incompatible ? UNSUPPORTED_PROFILE : telemetry.have_telemetry ? CURRENT : NO_EC);
#endif
    preview();
    editing = FALSE;
    return EFI_SUCCESS;
  }
  if (field && action == 2 && value && type == 0) {
    *(UINT8 *)value = ((UINT8 *)&draft)[id - VIEW_FIELD];
    return EFI_SUCCESS;
  }
  if (action > 1) return EFI_UNSUPPORTED;
  if (field && (!value || type != 0)) return EFI_UNSUPPORTED;
  if (action == 1 && handled == id && (!field || ((UINT8 *)&draft)[id-VIEW_FIELD] == *(UINT8 *)value)) {
    handled = 0;
    return EFI_SUCCESS;
  }
  handled = action == 0 ? id : 0;
  editing = TRUE;
  EFI_STATUS result = EFI_SUCCESS;
  if (field) {
    VIEW next = draft;
    ((UINT8 *)&next)[id-VIEW_FIELD] = *(UINT8 *)value;
    O4MF_CONFIG cfg;
    if (!compose(&next, &cfg)) {
      handled = 0;
      show_status(INVALID);
      result = 0x8000000000000002ull; /* EFI_INVALID_PARAMETER */
    } else {
      draft = next;
      if (id >= VIEW_FIELD+2) show_status(EDITED);
      preview();
    }
  } else {
    int status = apply_action(id);
    show_status(status);
    preview();
  }
  editing = FALSE;
  return result;
}
