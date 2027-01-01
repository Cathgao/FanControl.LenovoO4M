/* Native HII fan controls and EC replay. x64 UEFI only. */
#ifdef O4MF_PREVIEW
#include "build/o4mf_preview.h"
#else
#ifdef O4MF_INLINE
#include "build/o4mf_inline.h"
#elif defined(O4MF_DIRECT)
#include "build/o4mf_popup.h"
#elif defined(O4MF_COOLING)
#include "build/o4mf_cooling.h"
#elif defined(O4MF_POPUP)
#include "build/o4mf_launch.h"
#elif defined(O4MF_DRAG)
#include "build/o4mf_drag.h"
#else
#include "build/o4mf_hii.h"
#endif

static EFI_GUID gEndDxe = {0x02ce967a,0xdd7e,0x4ffc,{0x9e,0xe7,0x81,0x0c,0xf0,0x47,0x08,0x80}};
static EFI_GUID gReady = {0x7ce88fb3,0x4bd7,0x4679,{0x87,0xa8,0xa8,0xd8,0xde,0xe5,0x0d,0x2b}};
static BOOLEAN applied;
#endif
static EFI_GUID gDatabase = {0xef9fc172,0xa1b2,0x4693,{0xb3,0x27,0x6d,0x32,0xfc,0x41,0x60,0x42}};
#ifndef O4MF_DIRECT
static EFI_GUID gDevicePath = {0x09576e91,0x6d3f,0x11d2,{0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
#endif
static EFI_GUID gAccess = {0x330d4706,0xf2a0,0x4e4f,{0xa3,0x69,0xb6,0x6f,0xa8,0xd5,0x43,0x85}};
static EFI_SYSTEM_TABLE *system_table;
static BOOLEAN editing;
static EFI_HANDLE hii, owner;

typedef EFI_STATUS (EFIAPI *PACKAGE_NOTIFY)(UINT8, const EFI_GUID *, const UINT8 *, EFI_HANDLE, UINTN);
typedef struct {
  EFI_STATUS (EFIAPI *NewPackageList)(void *, const void *, EFI_HANDLE, EFI_HANDLE *);
  EFI_STATUS (EFIAPI *RemovePackageList)(void *, EFI_HANDLE);
  void *UpdatePackageList;
  EFI_STATUS (EFIAPI *ListPackageLists)(void *, UINT8, const EFI_GUID *, UINTN *, EFI_HANDLE *);
  EFI_STATUS (EFIAPI *ExportPackageLists)(void *, EFI_HANDLE, UINTN *, UINT8 *);
  EFI_STATUS (EFIAPI *RegisterPackageNotify)(void *, UINT8, const EFI_GUID *, PACKAGE_NOTIFY, UINTN, EFI_HANDLE *);
  void *UnregisterPackageNotify, *FindKeyboardLayouts, *GetKeyboardLayout, *SetKeyboardLayout;
  EFI_STATUS (EFIAPI *GetPackageListHandle)(void *, EFI_HANDLE, EFI_HANDLE *);
} HII_DATABASE;
static HII_DATABASE *db;

typedef struct {
  EFI_STATUS (EFIAPI *ExtractConfig)(void *, const CHAR16 *, const CHAR16 **, CHAR16 **);
  EFI_STATUS (EFIAPI *RouteConfig)(void *, const CHAR16 *, const CHAR16 **);
  EFI_STATUS (EFIAPI *Callback)(void *, UINTN, UINT16, UINT8, void *, UINTN *);
} CONFIG_ACCESS;

#ifdef O4MF_DIRECT
#include "o4mf_popup.h"
#else
#ifdef O4MF_EMBEDDED
static EFI_STATUS EFIAPI extract(void *self, const CHAR16 *req, const CHAR16 **pos, CHAR16 **result) {
  (void)self;
  if (pos) *pos = req;
  if (result) *result = NULL;
  return EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI route(void *self, const CHAR16 *req, const CHAR16 **pos) {
  return extract(self,req,pos,NULL);
}
static EFI_STATUS EFIAPI native_callback(void *self, UINTN action, UINT16 id, UINT8 type,
                                        void *value, UINTN *request) {
  static BOOLEAN changed_pending;
  (void)self; (void)type; (void)value;
  if (request) *request = 0;
#if defined(O4MF_POPUP) && !defined(O4MF_COOLING)
  /* Private form, no VarStore. Some browsers send one OPEN for the form
     (id 0), others one per callback question. Never launch on RETRIEVE. */
  enum { CHANGING=0, CHANGED=1, FORM_OPEN=3, FORM_CLOSE=4, FORM_DISCARD_EXIT=5 };
  static BOOLEAN opened;
  if (editing || (id != DRAG_ACTION && !(id == 0 && (action == FORM_OPEN || action == FORM_CLOSE))))
    return EFI_UNSUPPORTED;
  if (action == FORM_CLOSE) {
    opened = changed_pending = FALSE;
    return EFI_SUCCESS;
  }
  if (action == FORM_OPEN) {
    if (opened) return EFI_SUCCESS;
    opened = TRUE;
    changed_pending = FALSE;
  } else if (action == CHANGED && changed_pending) {
    changed_pending = FALSE;
    if (request) *request = FORM_DISCARD_EXIT;
    return EFI_SUCCESS;
  } else if (action != CHANGING && action != CHANGED) {
    return EFI_UNSUPPORTED;
  }
  editing = TRUE;
  EFI_STATUS status = run_editor(owner,system_table);
  editing = FALSE;
  changed_pending = action == CHANGING && !EFI_ERROR(status);
  /* If GOP isn't ready at OPEN, leave the explicit editor action available.
     A form-only return request never submits the user's Setup changes. */
  if (EFI_ERROR(status)) return action == FORM_OPEN ? EFI_SUCCESS : status;
  if (request && action != CHANGING) *request = FORM_DISCARD_EXIT;
  return EFI_SUCCESS;
#else
#ifdef O4MF_COOLING
  /* Lenovo sends FORM_OPEN during F1, before drawing any Setup page.
     Only the curve ACTION may enter the editor, never a form notification. */
  if (editing) return EFI_UNSUPPORTED;
  if ((action == 3 || action == 4) && (id == DRAG_ACTION || !id)) {
    changed_pending = FALSE;
    return EFI_SUCCESS;
  }
  if (id != DRAG_ACTION) return EFI_UNSUPPORTED;
#else
  if (id != DRAG_ACTION || editing) return EFI_UNSUPPORTED;
  if (action == 3 || action == 4) { changed_pending = FALSE; return EFI_SUCCESS; }
#endif
  if (action > 1) return EFI_UNSUPPORTED;
  if (action == 1 && changed_pending) { changed_pending = FALSE; return EFI_SUCCESS; }
  changed_pending = action == 0;
  editing = TRUE;
  EFI_STATUS status = run_editor(owner,system_table);
  editing = FALSE;
#ifdef O4MF_COOLING
  if (EFI_ERROR(status)) changed_pending = FALSE;
#endif
  return status;
#endif
}
#else
#include "o4mf_native.h"
#endif
static CONFIG_ACCESS access_protocol = {extract, route, native_callback};

static EFI_STATUS publish_form(EFI_BOOT_SERVICES *bs) {
  EFI_STATUS status = bs->LocateProtocol(&gDatabase, NULL, (void **)&db);
  if (EFI_ERROR(status)) return status;
#ifndef O4MF_EMBEDDED
  status = bs->LocateProtocol(&gRouting, NULL, (void **)&routing);
  if (EFI_ERROR(status)) return status;
  bs->LocateProtocol(&gImages, NULL, (void **)&images);
  bs->LocateProtocol(&gStrings, NULL, (void **)&strings);
  initialize_view();
#endif
  status = bs->InstallMultipleProtocolInterfaces(&owner, &gDevicePath, vendor_path,
                                                 &gAccess, &access_protocol, NULL);
  if (EFI_ERROR(status)) return status;
  status = db->NewPackageList(db, packages, owner, &hii);
  if (EFI_ERROR(status))
    bs->UninstallMultipleProtocolInterfaces(owner, &gDevicePath, vendor_path,
                                           &gAccess, &access_protocol, NULL);
  return status;
}
#endif

#ifdef O4MF_PREVIEW
/* Run only on explicit USB launch. No events, hardware I/O or variable calls. */
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
  (void)image;
  system_table = st;
  EFI_BOOT_SERVICES *bs = st->BootServices;
  FORM_BROWSER *browser = NULL;
  EFI_STATUS status = bs->LocateProtocol(&gBrowser, NULL, (void **)&browser);
  if (EFI_ERROR(status) || !browser || !browser->SendForm) {
    if (st->ConOut) st->ConOut->OutputString(st->ConOut,L"O4MF: Form Browser 2 unavailable.\r\n");
    bs->Stall(3000000);
    return EFI_UNSUPPORTED;
  }
  status = publish_form(bs);
  if (EFI_ERROR(status)) return status;
  set_label(29,L"RAM test",L"Test RAM",L"仅测试");
  preview();
  UINTN request = 0;
  status = browser->SendForm(browser, &hii, 1, &gView, 1, NULL, &request);
  db->RemovePackageList(db, hii);
  bs->UninstallMultipleProtocolInterfaces(owner, &gDevicePath, vendor_path,
                                         &gAccess, &access_protocol, NULL);
  return status;
}
#else
/* No OS runtime code, no writes to flash on boot. Retry at ReadyToBoot only
   if the earlier event couldn't finish, e.g. PMC2 was not enabled yet. */
static void EFIAPI replay(EFI_EVENT event, void *context) {
  EFI_SYSTEM_TABLE *st = context;
  EFI_BOOT_SERVICES *bs = st->BootServices;
  O4MF_CONFIG cfg;
  EC_CTX ec;
  bs->CloseEvent(event);
#ifdef O4MF_DIRECT
  bind_popup(NULL, st);
#endif
  if (applied || editing || !read_curve(st->RuntimeServices, &cfg)) return;
  if (connect_ec(bs, &ec))
    applied = o4mf_upload_commit(bs, &ec, &cfg);
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st) {
  (void)image;
  EFI_BOOT_SERVICES *bs = st->BootServices;
  EFI_EVENT end, ready;
  system_table = st;
  EFI_STATUS status = bs->CreateEventEx(0x200, 8, replay, st, &gReady, &ready);
  if (EFI_ERROR(status)) return status;
  status = publish_form(bs);
  if (EFI_ERROR(status)) {
    bs->CloseEvent(ready);
    return status;
  }
#ifndef O4MF_EMBEDDED
  show_status(incompatible ? UNSUPPORTED_PROFILE : CURRENT);
  preview();
#endif
  bs->CreateEventEx(0x200, 8, replay, st, &gEndDxe, &end);
  return EFI_SUCCESS;
}
#endif
