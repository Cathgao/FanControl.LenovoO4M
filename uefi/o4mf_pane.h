/* The native form supplies a single highlighted row. Use its bounds when
   visible. For keyboard themes without a highlight, use the 26AMR layout. */
typedef struct { int x,y,w,h; } DRAG_PANE;
static int pane_highlight(EFI_GRAPHICS_OUTPUT_BLT_PIXEL p) {
  return p.Blue > 172 && p.Green > 153 && p.Blue-p.Red > 14 && p.Green-p.Red > 9;
}
static DRAG_PANE locate_pane(const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *pixels,int w,int h) {
  DRAG_PANE r = {w*24/100,h*29/100,w*66/100,h*63/100};
  for (int y=h/6; y<h*45/100; y++) {
    const EFI_GRAPHICS_OUTPUT_BLT_PIXEL *row = pixels+y*w;
    int a=w/2,b=a;
    while(a>0 && pane_highlight(row[a-1])) --a;
    while(b<w && pane_highlight(row[b])) ++b;
    if (a<w/8 || a>w*40/100 || b<w*78/100 || b-a<w/2) continue;
    if (!pane_highlight(pixels[(y+h/60)*w+w/2])) continue;
    r.x=a; r.y=y; r.w=b-a; r.h=h*94/100-y;
    break;
  }
  return r;
}
static void pane_fit(DRAG_PANE r,int *x,int *y,int *w,int *h) {
  *w=r.w;
  if (*w*PANEL_H>r.h*PANEL_W) *w=r.h*PANEL_W/PANEL_H;
  *h=*w*PANEL_H/PANEL_W;
  *x=r.x+(r.w-*w)/2;
  *y=r.y;
}
static DRAG_PANE pane;
static void cover_pane(EFI_GRAPHICS_OUTPUT_BLT_PIXEL *dst,int w) {
  /* Preserve the source buffer for the original browser after closing. */
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL paper = dst[(pane.y+pane.h*3/4)*w+pane.x+pane.w/2];
  if (paper.Red < 204 || paper.Blue < 204 || paper.Green < 204)
    paper=(EFI_GRAPHICS_OUTPUT_BLT_PIXEL){255,255,255,0};
  for (int y=pane.y;y<pane.y+pane.h;y++)
    for (int x=pane.x;x<pane.x+pane.w;x++) dst[y*w+x]=paper;
}
