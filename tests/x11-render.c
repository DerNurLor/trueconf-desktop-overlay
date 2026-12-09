/* Native adapter regression test: compile against old or new x11.c. */
#ifndef ADAPTER
#define ADAPTER "../src/x11.c"
#endif
#include ADAPTER
#include <assert.h>
#include <unistd.h>
extern void XShapeSelectInput(Display*,Window,unsigned long);
static void frame(int expanded){
 tc_begin();
 tc_rect(8,433,374,39,13,0x344354);
 tc_rect(9,434,372,37,12,0x151d29);
 tc_text(30,458,"TrueConf",8,0xedf2f8);
 if(expanded){
  for(int i=0;i<4;i++){tc_rect(8,70+i*72,250,57,12,0x202936);tc_text(20,100+i*72,"Test message",12,0xedf2f8);}
  tc_rect(8,385,320,41,12,0x283544);tc_rect(335,385,47,41,10,0x325eac);
 }
#ifdef OLD
 tc_present(0xffffffffUL,0);
#else
 tc_present(0);
#endif
}
static Window point(int x,int y){Window root,child;int rx,ry,wx,wy;unsigned maskbits;XWarpPointer(d,None,RootWindow(d,screen),0,0,0,0,DisplayWidth(d,screen)-ww-20+x,DisplayHeight(d,screen)-hh-50+y);XSync(d,False);assert(XQueryPointer(d,RootWindow(d,screen),&root,&child,&rx,&ry,&wx,&wy,&maskbits));return child;}
int main(void){
 assert(tc_init(390,480));frame(0);XSync(d,False);
 assert(point(20,450)==w);assert(point(20,100)!=w);
 frame(1);XSync(d,False);assert(point(20,100)==w);assert(point(300,100)!=w);
 unsigned long start=NextRequest(d);for(int i=0;i<30;i++)frame(1);unsigned long requests=NextRequest(d)-start;XSync(d,False);
 printf("30 unchanged-layout frames: %lu X11 requests\n",requests);
#ifndef OLD
 start=NextRequest(d);tc_repaint();printf("cached Expose restore: %lu X11 requests\n",NextRequest(d)-start);
 assert(NextRequest(d)-start==1);
#endif
 frame(0);XSync(d,False);assert(point(20,100)!=w);assert(point(20,450)==w);
 printf("PASS: expanded/collapsed bounding and input shape\n");
#ifndef OLD
 /* Native wake must be serviced even if X events are already queued. */
 int fds[2];assert(pipe(fds)==0);assert(write(fds[1],"x",1)==1);struct tc_event ev;assert(tc_next(fds[0],100,&ev)==-1);close(fds[0]);close(fds[1]);
 printf("PASS: IPC wake priority\n");
#endif
 return 0;
}
