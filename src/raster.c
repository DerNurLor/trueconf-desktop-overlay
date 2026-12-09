#include "raster.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#define CACHE 192
#define SIDE 32
static FT_Library library;
static FT_Face face;
static struct glyph { uint32_t cp; int valid,advance,left,top,w,h; uint64_t use; unsigned char alpha[SIDE*SIDE]; } cache[CACHE];
static uint64_t clock_use;
static int mn(int a,int b){return a<b?a:b;}
static int mx(int a,int b){return a>b?a:b;}
static int empty(struct tc_bounds a){return a.x0>=a.x1||a.y0>=a.y1;}
struct tc_bounds raster_union(struct tc_bounds a,struct tc_bounds b){if(empty(a))return b;if(empty(b))return a;return(struct tc_bounds){mn(a.x0,b.x0),mn(a.y0,b.y0),mx(a.x1,b.x1),mx(a.y1,b.y1)};}
static void mark(struct tc_canvas*c,int x,int y,int w,int h){struct tc_bounds b={mx(0,x),mx(0,y),mn(c->w,x+w),mn(c->h,y+h)};if(!empty(b)){c->painted=raster_union(c->painted,b);if(c->rows)for(int y=b.y0;y<b.y1;y++){struct tc_span*r=&c->rows[y];if(r->x0>=r->x1)*r=(struct tc_span){b.x0,b.x1};else{r->x0=mn(r->x0,b.x0);r->x1=mx(r->x1,b.x1);}}}}
int raster_init(void){
 if(FT_Init_FreeType(&library))return 0;
 const char *env=getenv("TRUECONF_FONT");
 const char *paths[]={env&&*env?env:NULL,"/usr/share/fonts/TTF/DejaVuSans.ttf","/usr/share/fonts/noto/NotoSans-Regular.ttf","/usr/share/fonts/TTF/NotoSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf","/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"};
 for(size_t i=0;i<sizeof(paths)/sizeof(paths[0]);i++)if(paths[i]&&!FT_New_Face(library,paths[i],0,&face))break;
 if(!face||FT_Set_Pixel_Sizes(face,0,14)){raster_destroy();fprintf(stderr,"TrueConf: no usable font; install ttf-dejavu or set TRUECONF_FONT\n");return 0;}
 return 1;
}
void raster_destroy(void){if(face)FT_Done_Face(face);if(library)FT_Done_FreeType(library);face=NULL;library=NULL;memset(cache,0,sizeof(cache));clock_use=0;}
static uint32_t next_cp(const char **s,const char *end){
 const unsigned char*p=(const unsigned char*)*s;unsigned c=*p++;unsigned need=0;uint32_t val=c,min=0;
 if(c<128){}else if((c&224)==192){need=1;val=c&31;min=128;}else if((c&240)==224){need=2;val=c&15;min=2048;}else if((c&248)==240){need=3;val=c&7;min=65536;}else{*s=(const char*)p;return 0xfffd;}
 for(unsigned i=0;i<need;i++){if((const char*)p>=end||(*p&192)!=128){*s=(const char*)p;return 0xfffd;}val=(val<<6)|(*p++&63);}
 *s=(const char*)p;if(val<min||val>0x10ffff||(val>=0xd800&&val<=0xdfff))return 0xfffd;return val;
}
static struct glyph *glyph(uint32_t cp){
 struct glyph*g=&cache[0];for(int i=0;i<CACHE;i++){if(cache[i].valid&&cache[i].cp==cp){cache[i].use=++clock_use;return &cache[i];}if(!cache[i].valid||cache[i].use<g->use)g=&cache[i];}
 memset(g,0,sizeof(*g));g->valid=1;g->cp=cp;g->use=++clock_use;
 FT_UInt ix=FT_Get_Char_Index(face,cp);if(!ix)ix=FT_Get_Char_Index(face,0xfffd);if(!ix)ix=FT_Get_Char_Index(face,'?');
 if(FT_Load_Glyph(face,ix,FT_LOAD_RENDER|FT_LOAD_TARGET_NORMAL)){g->advance=8;return g;}
 FT_GlyphSlot slot=face->glyph;FT_Bitmap*b=&slot->bitmap;g->advance=(int)((slot->advance.x+32)/64);g->left=slot->bitmap_left;g->top=slot->bitmap_top;
 if(b->pixel_mode!=FT_PIXEL_MODE_GRAY&&b->pixel_mode!=FT_PIXEL_MODE_MONO)return g;
 g->w=mn((int)b->width,SIDE);g->h=mn((int)b->rows,SIDE);
 for(int y=0;y<g->h;y++){const unsigned char*row=b->buffer+(b->pitch>=0?y*b->pitch:((int)b->rows-1-y)*(-b->pitch));for(int x=0;x<g->w;x++)g->alpha[y*SIDE+x]=b->pixel_mode==FT_PIXEL_MODE_MONO?((row[x/8]&(128>>(x%8)))?255:0):row[x];}
 return g;
}
void raster_clear(struct tc_canvas*c){struct tc_bounds b=c->painted;for(int y=b.y0;y<b.y1;y++){int x0=b.x0,x1=b.x1;if(c->rows){x0=c->rows[y].x0;x1=c->rows[y].x1;c->rows[y]=(struct tc_span){0,0};}if(x0<x1)memset(c->pixels+(size_t)y*c->w+x0,0,(size_t)(x1-x0)*4);}c->painted=(struct tc_bounds){0,0,0,0};}
int raster_inset(struct tc_box b,int row){int r=mn(mx(0,b.r),mn(b.w,b.h)/2);if(!r)return 0;int d=row<r?r-1-row:row>=b.h-r?row-(b.h-r):0;if(!d)return 0;int x=0;while(x<r&&(r-1-x)*(r-1-x)+d*d>r*r)x++;return x;}
void raster_rect(struct tc_canvas*c,struct tc_box b,uint32_t color){if(b.w<=0||b.h<=0)return;mark(c,b.x,b.y,b.w,b.h);for(int y=mx(0,b.y);y<mn(c->h,b.y+b.h);y++){int i=raster_inset(b,y-b.y);int start=mx(0,b.x+i),end=mn(c->w,b.x+b.w-i);for(int x=start;x<end;x++)c->pixels[(size_t)y*c->w+x]=0xff000000u|(color&0xffffffu);}}
void raster_line(struct tc_canvas*c,int x,int y,int x2,int y2,int t,uint32_t color){int dx=abs(x2-x),sx=x<x2?1:-1,dy=-abs(y2-y),sy=y<y2?1:-1,err=dx+dy;t=mx(1,mn(t,8));for(;;){raster_rect(c,(struct tc_box){x-t/2,y-t/2,t,t,t/2},color);if(x==x2&&y==y2)break;int e=2*err;if(e>=dy){err+=dy;x+=sx;}if(e<=dx){err+=dx;y+=sy;}}}
static uint32_t blend(uint32_t dst,uint32_t rgb,unsigned a){unsigned inv=255-a;unsigned r=(((rgb>>16)&255)*a+((dst>>16)&255)*inv+127)/255,g=(((rgb>>8)&255)*a+((dst>>8)&255)*inv+127)/255,b=((rgb&255)*a+(dst&255)*inv+127)/255,alpha=a+((dst>>24)*inv+127)/255;return(alpha<<24)|(r<<16)|(g<<8)|b;}
int raster_width(const char*s,int n){if(n<=0||!face)return 0;const char*end=s+n;int w=0;while(s<end){struct glyph*g=glyph(next_cp(&s,end));if(w>INT_MAX-g->advance)return INT_MAX;w+=g->advance;}return w;}
void raster_text(struct tc_canvas*c,int x,int y,const char*s,int n,uint32_t color){if(n<=0||!face)return;const char*end=s+n;while(s<end){struct glyph*g=glyph(next_cp(&s,end));int gx=x+g->left,gy=y-g->top;mark(c,gx,gy,g->w,g->h);for(int yy=mx(0,gy);yy<mn(c->h,gy+g->h);yy++)for(int xx=mx(0,gx);xx<mn(c->w,gx+g->w);xx++){unsigned a=g->alpha[(yy-gy)*SIDE+xx-gx];if(a){uint32_t*p=c->pixels+(size_t)yy*c->w+xx;*p=blend(*p,color,a);}}x+=g->advance;}}
