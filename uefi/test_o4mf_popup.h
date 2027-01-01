static int keyboard;
static PACKAGE_NOTIFY listeners[16];
static int dispatch(UINTN reason,const UINT8 *pkg) {
  /* The board's HII database compares the registered value for equality. */
  if (!listeners[reason]) return 0;
  assert(!listeners[reason](2,NULL,pkg,&hii,reason));
  return 1;
}
#ifdef O4MF_INLINE
static EFI_EVENT access_event;
static const UINT8 *published;
static EFI_STATUS EFIAPI access_notify(EFI_GUID *g, EFI_EVENT event, void **out) {
  assert(g==&gAccess && event==bind_event);
  access_event=event; *out=&access_event; return 0;
}
static EFI_STATUS EFIAPI list_forms(void *d,UINT8 t,const EFI_GUID *g,UINTN *n,EFI_HANDLE *out) {
  assert(d==db && t==2 && !g);
  if (!published) return EFI_NOT_FOUND;
  *n=sizeof(*out);
  if (!out) return 0x8000000000000005ull;
  *out=&hii; return 0;
}
static EFI_STATUS EFIAPI export_forms(void *d,EFI_HANDLE h,UINTN *n,UINT8 *out) {
  assert(d==db && h==&hii && published);
  UINTN len=package_bytes(published);
  *n=20+len+4;
  if (!out) return 0x8000000000000005ull;
  memset(out,0,*n);
  memcpy(out+16,n,4);
  memcpy(out+20,published,len);
  out[20+len]=4; out[23+len]=0xdf;
  return 0;
}
#endif
static EFI_STATUS EFIAPI make_event(UINT32 type, UINTN tpl, void (EFIAPI *cb)(EFI_EVENT,void *),
                                    void *ctx, EFI_EVENT *event) {
  assert(type==0x200 && tpl==8 && cb==bind_popup && !ctx);
  *event=&bind_event;
  return 0;
}
static EFI_STATUS EFIAPI signal_bind(EFI_EVENT event) {
  assert(event==&bind_event);
  bind_popup(event,NULL);
  return 0;
}
static EFI_STATUS EFIAPI subscribe(void *d,UINT8 type,const EFI_GUID *g,PACKAGE_NOTIFY cb,UINTN reasons,EFI_HANDLE *out) {
  assert(d==db && type==2 && !g && reasons<16 && !listeners[reasons]);
  listeners[reasons]=cb; *out=&listeners[reasons];
  return 0;
}
static EFI_STATUS EFIAPI get_owner(void *d,EFI_HANDLE h,EFI_HANDLE *out) {
  assert(d==db && h==&hii);
  *out=&bs;
  return 0;
}
static CONFIG_ACCESS original;
static CONFIG_ACCESS *current=&original;
static EFI_STATUS EFIAPI replace(EFI_HANDLE h,EFI_GUID *g,void *old,void *next) {
  assert(h==&bs && g==&gAccess && old==&original && next==&popup_access);
  current=next;
  return 0;
}
static EFI_STATUS EFIAPI oem_read(void *s,const CHAR16 *req,const CHAR16 **pos,CHAR16 **result) {
  assert(s==&original && !req && !pos && !result); return EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI oem_write(void *s,const CHAR16 *req,const CHAR16 **pos) {
  assert(s==&original && !req && !pos); return EFI_DEVICE_ERROR;
}
static EFI_STATUS EFIAPI oem_action(void *s,UINTN a,UINT16 id,UINT8 t,void *v,UINTN *r) {
  assert(s==&original);
  if (!id) { assert(a==3 || a==4); *r=0; return 0; }
  assert(a<=1 && id==0x2876 && t==3 && v==&bs);
  *r=6; return 0;
}
static void check_delivery(const UINT8 *pkg) {
#ifdef O4MF_INLINE
  assert(access_event && !hii && !setup_access);
  published=pkg;
  find_existing_setup(&bs);
  assert(hii==&hii && !signal_bind(bind_event) && current==&popup_access);
  published=NULL;
  const UINTN reasons[]={1,4,8};
  for (int i=0;i<3;i++) {
    setup_access=NULL; owner=hii=NULL;
    current=i ? &original : NULL;
    assert(dispatch(reasons[i],pkg) && hii==&hii);
    if (!i) {
      assert(!setup_access);
      current=&original;
      assert(!signal_bind(access_event));
    }
    assert(current==&popup_access && setup_access==&original && owner==&bs);
    assert(dispatch(4,pkg) && setup_access==&original);
  }
  puts("PASS existing Setup, separate NEW/EXPORT/ADD, delayed ConfigAccess");
#else
  assert(listeners[13] && !dispatch(1,pkg) && !dispatch(4,pkg) && !dispatch(8,pkg));
  assert(current==&original);
  puts("PASS combined subscription receives no Setup events");
  /* Bypass event filtering to test the editor in isolation. */
  assert(!listeners[13](2,NULL,pkg,&hii,1) && current==&popup_access);
#endif
}
static void check_setup(void) {
  original=(CONFIG_ACCESS){oem_read,oem_write,oem_action};
  UINT8 pkg[4+39+6+sizeof(popup_action)+4]={sizeof(pkg),0,0,2,14,0xa7};
  memcpy(pkg+6,setup_formset,16);
  memcpy(pkg+43,(UINT8[]){1,0x86,0x75,0x28,0x8f,7},6);
  memcpy(pkg+49,popup_action,sizeof(popup_action));
  memcpy(pkg+sizeof(pkg)-4,(UINT8[]){41,2,41,2},4);
  pkg[45]--;
  dispatch(1,pkg);
  assert(!hii && current==&original);
  pkg[45]++;
  pkg[6]^=1;
  dispatch(4,pkg);
  assert(!hii && current==&original);
  pkg[6]^=1;
  const char *path=getenv("O4MF_SETUP_FORMS");
  if (path) {
    FILE *fp=fopen(path,"rb");
    assert(fp && !fseek(fp,0,SEEK_END));
    long n=ftell(fp);
    assert(n>4 && n<0x1000000 && !fseek(fp,0,SEEK_SET));
    UINT8 *data=malloc(n);
    assert(data && fread(data,1,n,fp)==(size_t)n);
    fclose(fp);
    assert((data[0] | data[1]<<8 | data[2]<<16)==n);
    check_delivery(data);
    free(data);
    puts("PASS Setup form from ROM");
  } else {
    check_delivery(pkg);
  }
  assert(setup_access==&original);
  assert(current->ExtractConfig(current,NULL,NULL,NULL)==EFI_NOT_FOUND);
  assert(current->RouteConfig(current,NULL,NULL)==EFI_DEVICE_ERROR);
  UINTN r=0;
  assert(!current->Callback(current,0,0x2876,3,&bs,&r) && r==6);
  assert(!current->Callback(current,1,0x2876,3,&bs,&r) && r==6);
  assert(!current->Callback(current,3,POPUP_ID,0,NULL,&r) && !r);
  assert(current->Callback(current,2,POPUP_ID,0,NULL,&r)==EFI_UNSUPPORTED);
  puts("PASS Setup action routing, original controls and no auto-open");
}
