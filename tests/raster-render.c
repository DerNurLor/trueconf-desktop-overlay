#include "../src/raster.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
 assert(raster_init());
 struct tc_canvas c={.w=390,.h=480,.pixels=calloc(390*480,4),.rows=calloc(480,sizeof(struct tc_span))};assert(c.pixels&&c.rows);
 raster_rect(&c,(struct tc_box){8,433,374,39,13},0x344354);
 assert(c.pixels[450*390+20]==0xff344354);assert(c.pixels[100*390+20]==0);
 const char*s="Проверка русского текста";int width=raster_width(s,(int)strlen(s));assert(width>100&&width<260);
 raster_text(&c,20,458,s,(int)strlen(s),0xffffff);
 int lit=0;for(int y=438;y<463;y++)for(int x=20;x<20+width;x++)if(c.pixels[y*390+x]!=0xff344354&&c.pixels[y*390+x])lit++;
 assert(lit>100);
 raster_rect(&c,(struct tc_box){8,100,200,40,13},0x202936);
 assert(c.pixels[120*390+20]==0xff202936);assert(c.pixels[100*390+8]==0);
 raster_clear(&c);for(size_t i=0;i<390*480;i++)assert(!c.pixels[i]);
 raster_text(&c,10,20,"a",1,0xffffff);int found=0;
 for(size_t i=0;i<390*480;i++){uint32_t p=c.pixels[i];if(p){assert((p>>24)>=((p>>16)&255));assert((p>>24)>=(p&255));found++;}}
 assert(found>0);raster_clear(&c);free(c.pixels);free(c.rows);raster_destroy();
 printf("PASS: Cyrillic glyphs, alpha, rounded corners, clearing and bounds (width=%d)\n",width);return 0;
}
