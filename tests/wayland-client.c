/* Include the adapter to assert its buffer ownership invariants directly. */
#include "../src/wayland.c"
#include <assert.h>
static void frame(int expanded){assert(tc_begin());tc_rect(8,433,374,39,13,0x344354);tc_text(20,458,"TrueConf",8,0xffffff);if(expanded){tc_rect(8,100,250,57,12,0x202936);const char*s="Привет";tc_text(20,120,s,(int)strlen(s),0xffffff);}tc_present(0);}
static int until(int kind,int limit){int64_t end=ms_now()+limit;while(ms_now()<end){struct tc_event e;int n=tc_next(-1,(int)(end-ms_now()),&e);assert(n!=-2);if(n==kind)return 1;}return 0;}
static void memory_sample(void){FILE*f=fopen("/proc/self/smaps_rollup","r");if(!f)return;char line[256];while(fgets(line,sizeof(line),f))if(!strncmp(line,"Rss:",4)||!strncmp(line,"Pss:",4)||!strncmp(line,"Private_Clean:",14)||!strncmp(line,"Private_Dirty:",14))printf("adapter-test %s",line);fclose(f);}
int main(int argc,char**argv){
 if(argc>1&&!strcmp(argv[1],"--expect-no-layer")){assert(!tc_init(390,480));tc_shutdown();puts("PASS: missing layer-shell fails cleanly");return 0;}
 assert(tc_init(390,480));frame(0);
 if(argc>1&&!strcmp(argv[1],"--expect-close")){int64_t end=ms_now()+2000;int closed=0;while(ms_now()<end){struct tc_event e;if(tc_next(-1,(int)(end-ms_now()),&e)==-2){closed=1;break;}}assert(closed);tc_shutdown();puts("PASS: compositor closes layer without spin");return 0;}
assert(until(2,2000));assert(slots[0].busy);
 tc_set_open(1);frame(1);assert(slots[0].busy&&slots[1].busy);assert(!tc_begin());assert(deferred);
 int released=0,key=0,paste=0,drag=0,start_x=0,start_y=0;int64_t end=ms_now()+3000;while(ms_now()<end&&(!released||!key||!paste||!drag)){struct tc_event e;int n=tc_next(-1,(int)(end-ms_now()),&e);assert(n!=-2);if(n==1)released=1;if(n==4&&e.button==1){start_x=e.x;start_y=e.y;}if(n==5){tc_move(e.rx-start_x,e.ry-start_y);assert(margin_r==20&&margin_b==50);}if(n==6){tc_end_drag();assert(margin_r==0&&margin_b==70);drag=1;}if(n==7){assert(e.len==2&&!memcmp(e.text,"ф",2));key=1;}if(n==8){assert(e.len==(int)strlen("Привет из clipboard")&&!memcmp(e.text,"Привет из clipboard",e.len));paste=1;}}
 assert(released&&key&&paste&&drag&&!slots[0].busy);puts("PASS: buffer release, deferred redraw, Russian keyboard, asynchronous clipboard");
 tc_set_open(0);frame(0);assert(until(9,2000));assert(!slots[1].busy);
 assert(tc_begin());assert(drawing==&slots[1]);assert(!drawing->canvas.pixels[120*390+20]);tc_rect(8,433,374,39,13,0x344354);tc_text(20,458,"TrueConf",8,0xffffff);tc_present(0);assert(!slots[1].busy);puts("PASS: unchanged pixels do not attach another buffer; old expanded pixels cleared");
 int f[2];assert(!pipe(f));assert(write(f[1],"x",1)==1);struct tc_event e;assert(tc_next(f[0],100,&e)==-1);close(f[0]);close(f[1]);puts("PASS: browser wake priority");
 int64_t start=ms_now();while(ms_now()-start<100){assert(tc_next(-1,100,&e)>=0);}assert(ms_now()-start>=90);puts("PASS: idle waits instead of spinning");memory_sample();tc_shutdown();return 0;}
