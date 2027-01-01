/* Exercise the USB application without runtime services, EC, GOP or events. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define O4MF_DXE
#define O4MF_PREVIEW
#include "o4mf_gop_app.c"

static int step;
static EFI_STATUS EFIAPI install(EFI_HANDLE *h, ...) {
  assert(step++ == 0);
  *h = &step;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI publish(void *p, const void *list, EFI_HANDLE h, EFI_HANDLE *out) {
  assert(step++ == 1 && p == db && list == packages && h == &step);
  *out = packages;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI send(void *p, EFI_HANDLE *handles, UINTN n, EFI_GUID *guid,
                              UINT16 form, void *dims, UINTN *request) {
  assert(step++ == 2 && p && n == 1 && handles[0] == packages && guid == &gView &&
         !memcmp(packages+26,guid,16) && form == 1 && !dims);
  UINT8 point = 1, speed = 40;
  assert(!native_callback(NULL,3,VIEW_FIELD,0,NULL,request));
  assert(!native_callback(NULL,0,VIEW_FIELD+1,0,&point,request));
  assert(!native_callback(NULL,0,VIEW_FIELD+5,0,&speed,request));
  assert(initial.pairs[0][1].DutyPct == 35 && draft.pairs[0][1].DutyPct == 40);
  assert(!native_callback(NULL,0,VIEW_SAVE,0,NULL,request));
  assert(initial.pairs[0][1].DutyPct == 40);
  assert(!native_callback(NULL,0,VIEW_RESTORE,0,NULL,request));
  assert(initial.pairs[0][1].DutyPct == 35 && draft.pairs[0][1].DutyPct == 35);
  assert(!native_callback(NULL,4,VIEW_FIELD,0,NULL,request));
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI unpublish(void *p, EFI_HANDLE h) {
  assert(step++ == 3 && p == db && h == packages);
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI uninstall(EFI_HANDLE h, ...) {
  assert(step++ == 4 && h == &step);
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI locate(EFI_GUID *guid, void *reg, void **out) {
  static FORM_BROWSER browser = {.SendForm=send};
  static HII_DATABASE database = {.NewPackageList=publish,.RemovePackageList=unpublish};
  static HII_ROUTING router;
  assert(!reg);
  if (guid == &gBrowser) *out = &browser;
  else if (guid == &gDatabase) *out = &database;
  else if (guid == &gRouting) *out = &router;
  else return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
int main(void) {
  EFI_BOOT_SERVICES bs = {.LocateProtocol=locate,.InstallMultipleProtocolInterfaces=install,
                          .UninstallMultipleProtocolInterfaces=uninstall};
  EFI_SYSTEM_TABLE st = {.BootServices=&bs};
  assert(!efi_main(NULL,&st) && step == 5);
  puts("PASS: USB SendForm, RAM-only edit/save/restore, cleanup without runtime services");
  return 0;
}
