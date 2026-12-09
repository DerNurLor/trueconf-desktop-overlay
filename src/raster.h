/* Small software renderer. All pixels are premultiplied ARGB8888. No fontconfig,
 * no system locale scanning and no GPU context. Font file stays on the host. */
#ifndef TC_RASTER_H
#define TC_RASTER_H
#include <stdint.h>
#include <stddef.h>
struct tc_bounds { int x0,y0,x1,y1; };
struct tc_box { int x,y,w,h,r; };
struct tc_span { int x0,x1; };
struct tc_canvas { uint32_t *pixels; int w,h; struct tc_bounds painted; struct tc_span *rows; };
int raster_init(void);
void raster_destroy(void);
void raster_clear(struct tc_canvas *c);
void raster_rect(struct tc_canvas *c,struct tc_box b,uint32_t color);
void raster_line(struct tc_canvas *c,int x,int y,int x2,int y2,int t,uint32_t color);
int raster_width(const char *s,int n);
void raster_text(struct tc_canvas *c,int x,int y,const char *s,int n,uint32_t color);
int raster_inset(struct tc_box b,int row);
struct tc_bounds raster_union(struct tc_bounds a,struct tc_bounds b);
#endif
