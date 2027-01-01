/* End-to-end editor test. Use EFI callbacks for pointer input, not direct
   writes to UI state. Nothing here talks to a physical device. */
typedef EFI_GRAPHICS_OUTPUT_BLT_PIXEL PIX;
static int w,h,px,py,frame,event_no,restored,highlight;
static PIX *background;
static EFI_GRAPHICS_OUTPUT_MODE_INFORMATION info;
static EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mode={.Info=&info};
static void test_bounds(int *x,int *y,int *dw,int *dh) {
#ifdef O4MF_POPUP
  *dw = w < PANEL_W ? w : PANEL_W;
  *dh = *dw * PANEL_H / PANEL_W;
  *x = (w-*dw)/2; *y = (h-*dh)/2;
#else
  pane_fit(pane,x,y,dw,dh);
#endif
}
static EFI_STATUS EFIAPI blit(EFI_GRAPHICS_OUTPUT_PROTOCOL *g,PIX *buf,
    EFI_GRAPHICS_OUTPUT_BLT_OPERATION op,UINTN a,UINTN b,UINTN c,UINTN d,UINTN width,UINTN height,UINTN delta) {
  (void)g;
  assert(!a&&!b&&!c&&!d&&!delta&&width==(UINTN)w&&height==(UINTN)h);
  size_t n=width*height*4;
  if (op==EfiBltVideoToBltBuffer) { memcpy(buf,background,n); return EFI_SUCCESS; }
  assert(op==EfiBltBufferToVideo);
  if (!memcmp(buf,background,n)) { restored++;return EFI_SUCCESS; }
  int x,y,dw,dh;
  test_bounds(&x,&y,&dw,&dh);
#ifdef O4MF_POPUP
  for (int j=0;j<h;j++) {
    int left = j<y || j>=y+dh ? w : x;
    assert(!memcmp(buf+j*w,background+j*w,left*4));
    assert(!memcmp(buf+j*w+x+dw,background+j*w+x+dw,(w-x-dw)*4));
  }
#else
  assert(!memcmp(buf,background,w*h/8*4));
  for (int j=0;j<h;j++) assert(!memcmp(buf+j*w,background+j*w,w/6*4));
#endif
  if (++frame==1 && w==1920) {
#ifdef O4MF_POPUP
    FILE *fp=fopen("build/popup-preview.bmp","wb");
    PIX paper=buf[(y+10)*w+x+10];
    assert(!memcmp(&paper,buf+(y+350)*w+x+390,4)); /* below curve */
    for(int j=554;j<578;j++) for(int i=845;i<955;i++)
      assert(!memcmp(&paper,buf+(y+j)*w+x+i,4)); /* no resolution */
#else
    FILE *fp=fopen("build/drag-pane.bmp","wb");
#endif
    assert(fp);
    UINT32 header[]={54+dw*dh*4,0,54,40,dw,-dh,0x200001,0,dw*dh*4,0,0,0,0};
    fwrite("BM",1,2,fp); fwrite(header,1,sizeof(header),fp);
    for(int j=0;j<dh;j++) fwrite(buf+(y+j)*w+x,4,dw,fp);
    fclose(fp);
  }
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI pointer_read(EFI_SIMPLE_POINTER_PROTOCOL *self, EFI_SIMPLE_POINTER_STATE *s) {
  (void)self;
  static const int moves[][3]={
    {339,284,0},{339,284,1},{372,270,1},{372,270,0}, /* P2 -> 48 C, 40% */
    {742,530,0},{742,530,1},{742,530,0},{880,30,0},{880,30,1}};
  assert(event_no<9);
  int x,y,dw,dh;
  test_bounds(&x,&y,&dw,&dh);
  if (!event_no) { px=x+dw/2; py=y+dh/2; }
  const int *m=moves[event_no++];
  int tx=x+(m[0]*dw+480)/960,ty=y+(m[1]*dh+290)/580;
  *s=(EFI_SIMPLE_POINTER_STATE){tx-px,ty-py,0,m[2],0};
  px=tx; py=ty;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI find_mouse(int t,EFI_GUID *g,void *key,UINTN *n,EFI_HANDLE **out) {
  assert(t==ByProtocol && g==&gEfiSimplePointerProtocolGuid && !key);
  *n=1;*out=malloc(sizeof(EFI_HANDLE)); **out=&st;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI mouse(EFI_HANDLE handle, EFI_GUID *g, void **out) {
#ifdef O4MF_DIRECT
  if (g==&gAccess) { assert(handle==&bs); *out=current; return 0; }
#endif
  static EFI_SIMPLE_POINTER_MODE pm;
  static EFI_SIMPLE_POINTER_PROTOCOL p={.Mode=&pm,.GetState=pointer_read};
  pm.ResolutionX=pm.ResolutionY=w>=1600?3:2;
  assert(handle==&st && g==&gEfiSimplePointerProtocolGuid);
  *out=&p;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI locate(EFI_GUID *g,void *r,void **out) {
  static EFI_GRAPHICS_OUTPUT_PROTOCOL graphics={.Mode=&mode,.Blt=blit};
#ifdef O4MF_DIRECT
  static HII_DATABASE db1={.RegisterPackageNotify=subscribe,.GetPackageListHandle=get_owner,
#ifdef O4MF_INLINE
    .ListPackageLists=list_forms,.ExportPackageLists=export_forms,
#endif
  };
#else
  static HII_DATABASE db1={.NewPackageList=publish};
#endif
  assert(!r);
  if (g==&gDatabase) *out=&db1;
  else if(g==&gEfiGraphicsOutputProtocolGuid) *out=&graphics;
  else return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI alloc(int t,UINTN n,void **p){(void)t;*p=malloc(n);assert(*p);return 0;}
static EFI_STATUS EFIAPI release(void *p){free(p);return 0;}
static EFI_STATUS EFIAPI keys(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *p,EFI_INPUT_KEY *key){
#ifdef O4MF_POPUP
  if (keyboard) { *key=(EFI_INPUT_KEY){keyboard++ == 1 ? SCAN_UP : SCAN_ESC,0}; return 0; }
#endif
  (void)p;(void)key;return EFI_NOT_FOUND;
}
static void simulate(int width,int height,int row) {
  w=info.HorizontalResolution=width;h=info.VerticalResolution=height;
  highlight=row;frame=event_no=restored=saved=commits=writes=0;
  background=malloc(w*h*4);
  for(int y=0;y<h;y++) for(int x=0;x<w;x++)
    background[y*w+x]=highlight && y>=h/4 && y<h/3 && x>=w/4 && x<w*9/10 ?
                          (PIX){248,235,201,0}:(PIX){252,251,250,0};
  UINTN request=0;
#ifdef O4MF_DIRECT
  int probes=probe_count;
  for(int i=0;i<2;i++) {
    assert(!current->Callback(current,3,0,0,NULL,&request));
    assert(!current->Callback(current,3,POPUP_ID,0,NULL,&request));
    assert(current->Callback(current,2,POPUP_ID,0,NULL,&request)==EFI_UNSUPPORTED);
    assert(current->Callback(current,0x1000,POPUP_ID,0,NULL,&request)==EFI_UNSUPPORTED);
    if (!i) {
      assert(!current->Callback(current,4,POPUP_ID,0,NULL,&request));
      assert(!current->Callback(current,4,0,0,NULL,&request));
    }
    assert(!request && !frame && !event_no && !restored && !writes && probe_count==probes);
  }
  for(int i=0;i<2;i++) assert(!current->Callback(current,i,POPUP_ID,0,NULL,&request));
  assert(restored==1 && frame>3 && writes==1 && commits==1 && saved && !request);
  keyboard=1;
  assert(!current->Callback(current,1,POPUP_ID,0,NULL,&request));
  assert(restored==2 && writes==1 && commits==1 && !request);
  assert(!current->Callback(current,4,POPUP_ID,0,NULL,&request));
  assert(!current->Callback(current,3,POPUP_ID,0,NULL,&request) && restored==2);
  assert(!current->Callback(current,0,POPUP_ID,0,NULL,&request));
  assert(!current->Callback(current,4,POPUP_ID,0,NULL,&request));
  assert(restored==3 && writes==1 && commits==1 && !request);
  puts("PASS silent F1, direct action once, Esc, reopen");
  keyboard=0;
#elif defined(O4MF_COOLING)
  assert(registered && owner==&st && hii==&bs);
  /* Reproduce F1 preload, then navigation to the visible cooling menu.
     No callback from either sequence may capture GOP or probe the EC. */
  int probes=probe_count;
  for(int i=0;i<2;i++) {
    assert(!registered->Callback(registered,3,0,0,NULL,&request) && request==0);
    assert(!registered->Callback(registered,3,DRAG_ACTION,0,NULL,&request) && request==0);
    assert(registered->Callback(registered,2,DRAG_ACTION,0,NULL,&request)==EFI_UNSUPPORTED);
    assert(registered->Callback(registered,0,0x4100,0,NULL,&request)==EFI_UNSUPPORTED);
    assert(registered->Callback(registered,1,0x2876,0,NULL,&request)==EFI_UNSUPPORTED);
    if (!i) assert(!registered->Callback(registered,4,0,0,NULL,&request));
    assert(!request && !frame && !event_no && !restored && !writes && probe_count==probes);
  }
  /* A single activation, even with both callbacks, must open exactly once.
     Never request that the browser exit the cooling page on return. */
  assert(!registered->Callback(registered,0,DRAG_ACTION,0,NULL,&request) && !request);
  assert(!registered->Callback(registered,1,DRAG_ACTION,0,NULL,&request) && !request);
  assert(restored==1 && frame>3 && writes==1 && commits==1 && saved);
  keyboard=1;
  assert(!registered->Callback(registered,1,DRAG_ACTION,0,NULL,&request) && !request);
  assert(restored==2 && writes==1 && commits==1);
  assert(!registered->Callback(registered,4,DRAG_ACTION,0,NULL,&request) && !request);
  assert(!registered->Callback(registered,3,DRAG_ACTION,0,NULL,&request) && restored==2);
  assert(!registered->Callback(registered,0,DRAG_ACTION,0,NULL,&request) && !request);
  assert(!registered->Callback(registered,4,0,0,NULL,&request) && !request);
  assert(restored==3 && writes==1 && commits==1);
  keyboard=0;
  puts("PASS F1 and navigation silent, direct curve action, Esc stays on cooling, reopen");
#elif defined(O4MF_POPUP)
  assert(registered && owner==&st && hii==&bs);
  assert(registered->Callback(registered,2,DRAG_ACTION,0,NULL,&request)==EFI_UNSUPPORTED);
  assert(registered->Callback(registered,3,0x2876,0,NULL,&request)==EFI_UNSUPPORTED);
  assert(!frame && !restored && !writes && !request);
  /* FORM_OPEN is sufficient. A second notification for the same page must
     not launch the popup again. Explicit actions still work after Esc. */
  assert(!registered->Callback(registered,3,DRAG_ACTION,0,NULL,&request) && request==5);
  assert(!registered->Callback(registered,3,0,0,NULL,&request) && !request);
  assert(restored==1 && frame>3 && writes==1 && commits==1 && saved);
  keyboard=1;
  assert(!registered->Callback(registered,0,DRAG_ACTION,0,NULL,&request) && !request);
  assert(!registered->Callback(registered,1,DRAG_ACTION,0,NULL,&request) && request==5);
  assert(restored==2 && writes==1 && commits==1);
  assert(!registered->Callback(registered,4,DRAG_ACTION,0,NULL,&request) && !request);
  assert(!registered->Callback(registered,3,0,0,NULL,&request) && request==5);
  assert(restored==3);
  assert(!registered->Callback(registered,4,0,0,NULL,&request));
  /* No FORM_OPEN from firmware, or no input available during FORM_OPEN. */
  assert(!registered->Callback(registered,1,DRAG_ACTION,0,NULL,&request) && request==5);
  assert(restored==4);
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *input=st.ConIn;
  st.ConIn=NULL;
  assert(!registered->Callback(registered,3,DRAG_ACTION,0,NULL,&request) && !request);
  st.ConIn=input;
  assert(!registered->Callback(registered,1,DRAG_ACTION,0,NULL,&request) && request==5);
  assert(restored==5 && writes==1 && commits==1);
  assert(!registered->Callback(registered,4,0,0,NULL,&request));
  keyboard=0;
  puts("PASS private FORM_OPEN, deduplication, reentry, explicit action and Esc");
#else
  for(int i=0;i<2;i++) assert(!native_callback(NULL,i,DRAG_ACTION,0,NULL,&request));
  assert(restored==1 && frame>3 && writes==1 && commits==1 && saved && !request);
  if (row) assert(pane.x==w/4 && pane.y==h/4);
#endif
  fprintf(stderr,"%d result %d %d\n",w,active.Points[0][1].TempC,active.Points[0][1].DutyPct);
  assert(active.Points[0][1].DutyPct==40 && active.Points[0][1].TempC==48);
  assert(!memcmp(&active,&nv,sizeof(nv)));
  free(background);
  printf("PASS %dx%d: drag FAN1 P2 to 48C 40%%, save once, restore screen\n",w,h);
}
#ifdef O4MF_INLINE
/* Keep only the edited NVRAM curve across simulated loss of EC power. */
static void check_cold_boot(int late_ec, int invalid_crc) {
  int before=writes;
  assert(saved);
  if (invalid_crc) nv.Crc8 ^= 1;
  memset(&active,0,sizeof(active));
  memset(&stage,0,sizeof(stage));
  memset(regs,0,sizeof(regs));
  regs[O4MF_MB_ACK_SEQ]=255;
  regs[O4MF_PMC2_CRIT_LIMIT]=95;
  applied=editing=FALSE;
  setup_access=NULL; current=&original; hii=owner=NULL;
  memset(listeners,0,sizeof(listeners));
  st.ConIn=NULL;
  offline=late_ec;
  commits=frame=0;
  assert(!efi_main(NULL,&st));
  notifies[0](&contexts[0],contexts[0]);
  assert(commits==(!late_ec && !invalid_crc));
  offline=0;
  notifies[1](&contexts[1],contexts[1]);
  assert(commits==!invalid_crc && applied==!invalid_crc);
  assert(writes==before && !frame);
  if (invalid_crc) nv.Crc8 ^= 1;
  else assert(!memcmp(&active,&nv,sizeof(nv)));
}
#endif

int main(void) {
  EFI_RUNTIME_SERVICES rt={.GetVariable=getvar,.SetVariable=setvar};
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL input={.ReadKeyStroke=keys};
  st.BootServices=&bs;st.RuntimeServices=&rt;st.ConIn=&input;
  bs.AllocatePool=alloc;bs.FreePool=release;bs.Stall=stall;bs.LocateProtocol=locate;
  bs.CreateEventEx=create;bs.CloseEvent=close_event;bs.InstallMultipleProtocolInterfaces=install;
  bs.LocateHandleBuffer=find_mouse;bs.HandleProtocol=mouse;
  regs[O4MF_PMC2_CRIT_LIMIT]=95;
#ifdef O4MF_DIRECT
  bs.CreateEvent=make_event;bs.SignalEvent=signal_bind;bs.ReinstallProtocolInterface=replace;
#ifdef O4MF_INLINE
  bs.RegisterProtocolNotify=access_notify;
#endif
#endif
#ifdef O4MF_POPUP
  regs[O4MF_MB_FILT_TEMP]=40;
  regs[O4MF_MB_STATUS]=O4MF_ST_ACTIVE_VALID;
#endif
  assert(!efi_main(NULL,&st));
#ifdef O4MF_DIRECT
  check_setup();
#endif
  notifies[0](&contexts[0],contexts[0]);
  assert(!commits&&!writes);
  simulate(1920,1080,1);simulate(1280,720,0);simulate(1024,768,1);
#ifdef O4MF_POPUP
  simulate(800,600,1);
#endif
  notifies[1](&contexts[1],contexts[1]);
  assert(commits==2 && writes==1);
#ifdef O4MF_INLINE
  check_cold_boot(0,0);
  check_cold_boot(1,0);
  check_cold_boot(0,1);
  puts("PASS cold boot, late EC retry, CRC rejection, no UI or NVRAM writes");
#endif
  return 0;
}
