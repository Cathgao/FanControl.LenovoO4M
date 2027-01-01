/* An IFR action is delivered to the owner of the form. Publish a forwarding
   ConfigAccess interface only for the Setup handle containing our action.
   Never change the OEM interface in place or take ownership of its storage. */
static CONFIG_ACCESS *setup_access;
static EFI_EVENT bind_event;
#ifdef O4MF_INLINE
enum { FORMS_PACKAGE=2, NEW_PACK=1, EXPORT_PACK=4, ADD_PACK=8 };
static EFI_HANDLE registrations[3];
static void *access_registration;
#else
static EFI_HANDLE notification;
#endif

static EFI_STATUS EFIAPI popup_extract(void *self, const CHAR16 *req, const CHAR16 **pos, CHAR16 **result) {
  (void)self;
  return setup_access->ExtractConfig(setup_access, req, pos, result);
}
static EFI_STATUS EFIAPI popup_route(void *self, const CHAR16 *req, const CHAR16 **pos) {
  (void)self;
  return setup_access->RouteConfig(setup_access, req, pos);
}
static EFI_STATUS EFIAPI popup_callback(void *self, UINTN action, UINT16 id, UINT8 type,
                                        void *value, UINTN *request) {
  static BOOLEAN pending;
  (void)self;
  if (id != POPUP_ID)
    return setup_access->Callback(setup_access, action, id, type, value, request);
  if (request) *request = 0;
  if (editing) return EFI_UNSUPPORTED;
  if (action == 3 || action == 4) { pending = FALSE; return EFI_SUCCESS; }
  if (action > 1) return EFI_UNSUPPORTED;
  /* Some browsers report CHANGING then CHANGED for a single press. */
  if (action == 1 && pending) { pending = FALSE; return EFI_SUCCESS; }
  pending = action == 0;
  editing = TRUE;
  EFI_STATUS result = run_editor(owner, system_table);
  editing = FALSE;
#ifdef O4MF_INLINE
  if (EFI_ERROR(result)) pending = FALSE;
#endif
  return result;
}
static CONFIG_ACCESS popup_access = {popup_extract, popup_route, popup_callback};

static void EFIAPI bind_popup(EFI_EVENT event, void *context) {
  (void)event; (void)context;
  EFI_BOOT_SERVICES *bs = system_table->BootServices;
  EFI_HANDLE handle = NULL;
  CONFIG_ACCESS *access = NULL;
  if (!hii || setup_access || EFI_ERROR(db->GetPackageListHandle(db, hii, &handle)) || !handle)
    return;
  if (EFI_ERROR(bs->HandleProtocol(handle, &gAccess, (void **)&access)) || !access ||
      access == &popup_access || !access->Callback || !access->ExtractConfig || !access->RouteConfig)
    return;
  owner = handle;
  setup_access = access;
  if (EFI_ERROR(bs->ReinstallProtocolInterface(handle, &gAccess, access, &popup_access))) {
    setup_access = NULL;
    owner = NULL;
  }
}

static BOOLEAN same_bytes(const UINT8 *a, const UINT8 *b, UINTN n) {
  for (UINTN i = 0; i < n; i++) if (a[i] != b[i]) return FALSE;
  return TRUE;
}

#ifdef O4MF_INLINE
/* Match the action in the original Setup form. Do not retain pointers into
   the temporary HII notification buffer. */
static BOOLEAN has_curve_button(const UINT8 *pkg, UINTN size) {
  if (size < 22 || pkg[3] != FORMS_PACKAGE || pkg[4] != 14 ||
      !same_bytes(pkg+6, setup_formset, sizeof(setup_formset))) return FALSE;
  UINTN depth = 0, cooling_depth = 0;
  for (UINTN i = 4; i+2 <= size; ) {
    UINTN len = pkg[i+1] & 127;
    if (len < 2 || len > size-i) return FALSE;
    if (pkg[i] == 41) {
      if (!depth) return FALSE;
      if (depth == cooling_depth) cooling_depth = 0;
      depth--;
    } else {
      if (cooling_depth && depth == cooling_depth && size-i >= sizeof(popup_action) &&
          same_bytes(pkg+i, popup_action, sizeof(popup_action))) return TRUE;
      if (pkg[i+1] & 128) {
        depth++;
        if (pkg[i] == 1 && len >= 6 && pkg[i+2] == 0x75 && pkg[i+3] == 0x28)
          cooling_depth = depth;
      }
    }
    i += len;
  }
  return FALSE;
}

static UINTN package_bytes(const UINT8 *p) {
  return p[0] | (p[1]<<8) | (p[2]<<16);
}

static EFI_STATUS EFIAPI forms_notify(UINT8 kind, const EFI_GUID *guid, const UINT8 *pkg,
                                      EFI_HANDLE list, UINTN reason) {
  (void)guid;
  if (!setup_access && kind == FORMS_PACKAGE && pkg && list &&
      (reason == NEW_PACK || reason == ADD_PACK || reason == EXPORT_PACK) &&
      has_curve_button(pkg, package_bytes(pkg))) {
    hii = list;
    system_table->BootServices->SignalEvent(bind_event);
  }
  return EFI_SUCCESS;
}

/* The Setup package may predate this DXE. Scan once before subscribing so
   our own exports cannot recursively fire forms_notify. */
static void find_existing_setup(EFI_BOOT_SERVICES *bs) {
  const EFI_STATUS too_small = 0x8000000000000005ull;
  UINTN bytes = 0;
  EFI_HANDLE *lists = NULL;
  if (!db->ListPackageLists || !db->ExportPackageLists ||
      db->ListPackageLists(db,FORMS_PACKAGE,NULL,&bytes,NULL) != too_small ||
      !bytes || bytes > 4096*sizeof(*lists)) return;
  UINTN capacity = bytes;
  if (EFI_ERROR(bs->AllocatePool(EfiLoaderData,capacity,(void **)&lists)) || !lists) return;
  if (!EFI_ERROR(db->ListPackageLists(db,FORMS_PACKAGE,NULL,&bytes,lists)) && bytes <= capacity) {
    for (UINTN i=0; !hii && i<bytes/sizeof(*lists); ++i) {
      UINTN n = 0;
      UINT8 *buf = NULL;
      if (db->ExportPackageLists(db,lists[i],&n,NULL) != too_small ||
          n < sizeof(popup_action)+24 || n > 4*1024*1024) continue;
      UINTN allocated = n;
      if (EFI_ERROR(bs->AllocatePool(EfiLoaderData,n,(void **)&buf)) || !buf) continue;
      if (!EFI_ERROR(db->ExportPackageLists(db,lists[i],&n,buf)) && n <= allocated) {
        for (UINTN off=20; off+4<=n; ) {
          UINTN size = package_bytes(buf+off);
          if (size<4 || size>n-off) break;
          if (has_curve_button(buf+off,size)) { hii=lists[i]; break; }
          off += size;
        }
      }
      bs->FreePool(buf);
    }
  }
  bs->FreePool(lists);
}

static EFI_STATUS publish_form(EFI_BOOT_SERVICES *bs) {
  EFI_STATUS status = bs->LocateProtocol(&gDatabase, NULL, (void **)&db);
  if (EFI_ERROR(status)) return status;
  status = bs->CreateEvent(0x200, 8, bind_popup, NULL, &bind_event);
  if (EFI_ERROR(status)) return status;
  find_existing_setup(bs);
  /* O4M's HiiDatabase matches NotifyType by equality, not by a mask.
     A single registration for 1|4|8 receives none of these events. */
  static const UINTN reasons[] = {NEW_PACK, EXPORT_PACK, ADD_PACK};
  for (UINTN i=0; i<3; i++)
    db->RegisterPackageNotify(db, FORMS_PACKAGE, NULL, forms_notify, reasons[i], &registrations[i]);
  /* Setup can publish the form before ConfigAccess. A retry never opens UI.
     Keep boot replay available even if one notification is unavailable. */
  bs->RegisterProtocolNotify(&gAccess, bind_event, &access_registration);
  if (hii) bs->SignalEvent(bind_event);
  return EFI_SUCCESS;
}
#else
/* Combined subscription used by the notification filtering test. */
static EFI_STATUS EFIAPI forms_notify(UINT8 kind, const EFI_GUID *guid, const UINT8 *pkg,
                                      EFI_HANDLE list, UINTN reason) {
  (void)guid; (void)reason;
  if (setup_access || kind != 2 || !pkg || !list) return EFI_SUCCESS;
  UINTN size = pkg[0] | (pkg[1] << 8) | (pkg[2] << 16);
  if (size < 22 || pkg[3] != 2 || pkg[4] != 14 || !same_bytes(pkg+6, setup_formset, 16))
    return EFI_SUCCESS;
  BOOLEAN cooling = FALSE;
  for (UINTN i = 4; i + 2 <= size; ) {
    UINTN len = pkg[i+1] & 127;
    if (len < 2 || len > size-i) break;
    if (pkg[i] == 1) cooling = len >= 6 && pkg[i+2] == 0x75 && pkg[i+3] == 0x28;
    if (cooling && size-i >= sizeof(popup_action) && same_bytes(pkg+i, popup_action, sizeof(popup_action))) {
      hii = list;
      system_table->BootServices->SignalEvent(bind_event);
      break;
    }
    i += len;
  }
  return EFI_SUCCESS;
}

static EFI_STATUS publish_form(EFI_BOOT_SERVICES *bs) {
  EFI_STATUS status = bs->LocateProtocol(&gDatabase, NULL, (void **)&db);
  if (EFI_ERROR(status)) return status;
  /* Defer protocol work until the HII database drops its package lock.
     EXPORT also covers a Setup package published before our driver. */
  status = bs->CreateEvent(0x200, 8, bind_popup, NULL, &bind_event);
  if (EFI_ERROR(status)) return status;
  status = db->RegisterPackageNotify(db, 2, NULL, forms_notify, 1 | 4 | 8, &notification);
  if (EFI_ERROR(status)) bs->CloseEvent(bind_event);
  return status;
}
#endif
