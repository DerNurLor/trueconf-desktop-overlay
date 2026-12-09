#define _GNU_SOURCE
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "layer_shell.h"
#include "presentation.h"
#include "raster.h"
#include <sys/mman.h>
#include <sys/types.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <limits.h>

/* The application uses the standard libwayland client ABI and the small layer
 * shell binding above. Core wire request numbers are stable protocol opcodes. */
typedef struct wl_proxy P;
#define V(p) wl_proxy_get_version(p)
#define REQ(p,op,...) wl_proxy_marshal_flags((p),(op),NULL,V(p),0,##__VA_ARGS__)
#define NEW(p,op,iface,...) wl_proxy_marshal_flags((p),(op),&(iface),V(p),0,##__VA_ARGS__)
#define DESTROY(p,op) wl_proxy_marshal_flags((p),(op),NULL,V(p),WL_MARSHAL_FLAG_DESTROY)
#define LISTEN(p,listener,data) wl_proxy_add_listener((p),(void(**)(void))(listener),(data))
#define MAX_RECTS 256
#define MAX_EVENTS 48
#define MAX_OUTPUTS 8
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define CLAMP(v,lo,hi) MIN(MAX((v),(lo)),(hi))
struct tc_event {int kind,x,y,rx,ry,button;unsigned long key;int len;char text[4096];};
static struct wl_display *display;
static P *registry,*startup_sync,*compositor,*shm,*shell,*surface,*layer,*seat,*pointer,*keyboard,*ddm,*device;
static int registry_done;
static P *cursor_surface,*cursor_buffer,*presentation;
static int profile,clock_valid;
static clockid_t presentation_clock;
static uint64_t frame_id;
static int64_t render_start;
static struct feedback_slot {P *proxy;struct timespec submitted;uint64_t id;} feedbacks[4];
static uint32_t *cursor_pixels;
static uint32_t globals_seat,globals_shell,globals_compositor,globals_shm;
static int ww,hh,configured,failed,deferred,open_ui,focus_mode,keyboard_inside,state_dirty;
static int px,py,hover,button_down,move_pending,margin_r=20,margin_b=50,next_r,next_b;
static int scroll_accum;
static struct output {P *proxy;uint32_t name;int w,h,scale,transform;} outputs[MAX_OUTPUTS],*current_output;
static struct slot {P *buffer;struct tc_canvas canvas;int busy;} slots[2],*drawing,*last;
static struct tc_box geometry[MAX_RECTS],old_geometry[MAX_RECTS];
static size_t geometry_n,old_geometry_n;
static int geometry_valid;
static struct tc_event events[MAX_EVENTS];
static unsigned qhead,qlen;
static struct xkb_context *xctx;
static struct xkb_keymap *keymap;
static struct xkb_state *xstate;
static int repeat_rate,repeat_delay;
static uint32_t repeat_key;
static int64_t repeat_at;
static int paste_fd=-1,paste_len;
static char paste_text[4096];
static int64_t paste_deadline;
struct offer {P *proxy; int utf8,plain,upper;struct offer *next;};
static struct offer *selected_offer,*drag_offer,*offers;
static int64_t ms_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static int64_t us_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static void presentation_clock_id(void*d,P*p,uint32_t id){(void)d;(void)p;struct timespec t;presentation_clock=(clockid_t)id;clock_valid=clock_gettime(presentation_clock,&t)==0;}
static const struct {void(*clock_id)(void*,P*,uint32_t);} presentation_listener={presentation_clock_id};
static void feedback_output(void*d,P*p,P*out){(void)d;(void)p;(void)out;}
static void feedback_presented(void*d,P*p,uint32_t hi,uint32_t lo,uint32_t ns,uint32_t refresh,uint32_t seq_hi,uint32_t seq_lo,uint32_t flags){
 (void)seq_hi;(void)seq_lo;struct feedback_slot*f=d;double secs=(double)(((uint64_t)hi<<32)|lo);double ms=(secs-(double)f->submitted.tv_sec)*1000.0+((double)ns-f->submitted.tv_nsec)/1000000.0;
 fprintf(stderr,"[tc-profile] frame=%llu presented_ms=%.3f refresh_ms=%.3f flags=0x%x\n",(unsigned long long)f->id,ms,refresh/1000000.0,flags);
 wl_proxy_destroy(p);f->proxy=NULL;
}
static void feedback_discarded(void*d,P*p){struct feedback_slot*f=d;fprintf(stderr,"[tc-profile] frame=%llu discarded\n",(unsigned long long)f->id);wl_proxy_destroy(p);f->proxy=NULL;}
static const struct {void(*output)(void*,P*,P*);void(*presented)(void*,P*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);void(*discarded)(void*,P*);} feedback_listener={feedback_output,feedback_presented,feedback_discarded};
static void request_feedback(uint64_t id){if(!profile||!presentation||!clock_valid)return;for(int i=0;i<4;i++)if(!feedbacks[i].proxy){struct feedback_slot*f=&feedbacks[i];if(clock_gettime(presentation_clock,&f->submitted)<0)return;f->id=id;f->proxy=NEW(presentation,1,tc_feedback_interface,surface,NULL);if(f->proxy&&LISTEN(f->proxy,&feedback_listener,f)<0){wl_proxy_destroy(f->proxy);f->proxy=NULL;}return;}}

static void fail(const char *msg){if(!failed)fprintf(stderr,"TrueConf Wayland: %s\n",msg);failed=1;}
static void push(struct tc_event e){
 /* Adjacent pointer moves are replaceable, while button/key order is preserved. */
 if(e.kind==5&&qlen&&events[(qhead+qlen-1)%MAX_EVENTS].kind==5){events[(qhead+qlen-1)%MAX_EVENTS]=e;return;}
 if(e.kind==1){for(unsigned i=0;i<qlen;i++)if(events[(qhead+i)%MAX_EVENTS].kind==1)return;}
 if(qlen==MAX_EVENTS){
  if(e.kind==5||(e.kind==4&&e.button>=4))return;
  unsigned i;for(i=0;i<qlen;i++){struct tc_event*old=&events[(qhead+i)%MAX_EVENTS];if(old->kind==5||(old->kind==4&&old->button>=4))break;}
  if(i==qlen){fail("event queue overflow");return;}
  for(;i+1<qlen;i++)events[(qhead+i)%MAX_EVENTS]=events[(qhead+i+1)%MAX_EVENTS];
  qlen--;
 }
 events[(qhead+qlen)%MAX_EVENTS]=e;qlen++;
}
static void simple(int kind){struct tc_event e={.kind=kind};push(e);}
static int pop(struct tc_event *e){if(!qlen)return 0;*e=events[qhead];qhead=(qhead+1)%MAX_EVENTS;qlen--;return e->kind;}
static int new_mapping(size_t bytes,uint32_t **pixels){
 int fd=memfd_create("trueconf-pixels",MFD_CLOEXEC|MFD_ALLOW_SEALING);if(fd<0)return -1;
 if(ftruncate(fd,(off_t)bytes)<0){close(fd);return -1;}
 void *p=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);if(p==MAP_FAILED){close(fd);return -1;}
 /* Prevent size changes while the compositor has the descriptor. */
 if(fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0){munmap(p,bytes);close(fd);return -1;}
 *pixels=p;return fd;
}
static P *make_buffer(int w,int h,uint32_t **pixels){
 size_t bytes=(size_t)w*h*4;int fd=new_mapping(bytes,pixels);if(fd<0)return NULL;
 P *pool=NEW(shm,0,wl_shm_pool_interface,NULL,fd,(int32_t)bytes);close(fd);
 if(!pool){munmap(*pixels,bytes);*pixels=NULL;return NULL;}
 P *b=NEW(pool,0,wl_buffer_interface,NULL,0,w,h,w*4,0u /* ARGB8888 */);DESTROY(pool,1);
 if(!b){munmap(*pixels,bytes);*pixels=NULL;}return b;
}
static void buffer_release(void *data,P *p){(void)p;struct slot*s=data;s->busy=0;if(deferred){deferred=0;simple(1);}}
static const struct {void(*release)(void*,P*);} buffer_listener={buffer_release};
static int allocate_slot(struct slot*s){s->canvas.w=ww;s->canvas.h=hh;s->canvas.rows=calloc((size_t)hh,sizeof(*s->canvas.rows));if(!s->canvas.rows){fail("cannot allocate row spans");return 0;}s->buffer=make_buffer(ww,hh,&s->canvas.pixels);if(!s->buffer){fail("cannot allocate SHM buffer");return 0;}if(LISTEN(s->buffer,&buffer_listener,s)<0){fail("cannot listen for buffer release");return 0;}return 1;}
static void cursor_release(void *data,P*p){(void)data;(void)p;}
static const struct {void(*release)(void*,P*);} cursor_buffer_listener={cursor_release};
static void cursor_enter(void*d,P*s,P*o){(void)d;(void)s;(void)o;}
static const struct {void(*enter)(void*,P*,P*);void(*leave)(void*,P*,P*);} cursor_surface_listener={cursor_enter,cursor_enter};
static void show_cursor(uint32_t serial){
 if(!cursor_surface){
  cursor_surface=NEW(compositor,0,wl_surface_interface,NULL);if(!cursor_surface)return;
  LISTEN(cursor_surface,&cursor_surface_listener,NULL);
  cursor_buffer=make_buffer(16,24,&cursor_pixels);if(!cursor_buffer){DESTROY(cursor_surface,0);cursor_surface=NULL;return;}LISTEN(cursor_buffer,&cursor_buffer_listener,NULL);
  /* Simple high-contrast arrow. Unlike a cursor theme it requires no new library. */
  for(int y=1;y<20;y++){int right=y<14?MIN(y,12):5;for(int x=1;x<=right;x++){
   if(y>=14&&x<3)continue;
   cursor_pixels[y*16+x]=(x==1||x==right||y==1||y==19||(y==13&&x>=6))?0xff17202au:0xfff8f8f8u;
  }}
  REQ(cursor_surface,1,cursor_buffer,0,0);REQ(cursor_surface,2,0,0,16,24);REQ(cursor_surface,6);
 }
 REQ(pointer,0,serial,cursor_surface,1,1);
}
static void output_geometry(void*d,P*p,int32_t x,int32_t y,int32_t pw,int32_t ph,int32_t sub,const char*m,const char*model,int32_t tr){(void)p;(void)x;(void)y;(void)pw;(void)ph;(void)sub;(void)m;(void)model;((struct output*)d)->transform=tr;}
static void output_mode(void*d,P*p,uint32_t flags,int32_t w,int32_t h,int32_t refresh){(void)p;(void)refresh;if(flags&1){struct output*o=d;o->w=w;o->h=h;}}
static void output_done(void*d,P*p){(void)d;(void)p;}
static void output_scale(void*d,P*p,int32_t scale){(void)p;((struct output*)d)->scale=MAX(1,scale);}
static const struct {void(*geometry)(void*,P*,int32_t,int32_t,int32_t,int32_t,int32_t,const char*,const char*,int32_t);void(*mode)(void*,P*,uint32_t,int32_t,int32_t,int32_t);void(*done)(void*,P*);void(*scale)(void*,P*,int32_t);} output_listener={output_geometry,output_mode,output_done,output_scale};
static void surface_enter(void*d,P*p,P*out){(void)d;(void)p;for(int i=0;i<MAX_OUTPUTS;i++)if(outputs[i].proxy==out){current_output=&outputs[i];break;}}
static void surface_leave(void*d,P*p,P*out){(void)d;(void)p;if(current_output&&current_output->proxy==out)current_output=NULL;}
static const struct {void(*enter)(void*,P*,P*);void(*leave)(void*,P*,P*);} surface_listener={surface_enter,surface_leave};
static void apply_move(void){
 if(!move_pending)return;
 move_pending=0;int maxr=8192,maxb=8192;
 struct output *o=current_output;if(!o)for(int i=0;i<MAX_OUTPUTS;i++)if(outputs[i].proxy){o=&outputs[i];break;}
 if(o&&o->w>0&&o->h>0){int w=o->w/MAX(1,o->scale),h=o->h/MAX(1,o->scale);if(o->transform&1){int t=w;w=h;h=t;}maxr=MAX(0,w-ww);maxb=MAX(0,h-hh);}
 int r=CLAMP(next_r,0,maxr),b=CLAMP(next_b,0,maxb);if(r==margin_r&&b==margin_b)return;
 margin_r=r;margin_b=b;REQ(layer,3,0,margin_r,margin_b,0);REQ(surface,6);state_dirty=0;
}
static int fixed_int(int32_t n){return n/256;}
static void pointer_enter(void*d,P*p,uint32_t serial,P*s,int32_t x,int32_t y){(void)d;(void)p;if(s!=surface)return;px=fixed_int(x);py=fixed_int(y);hover=1;show_cursor(serial);simple(2);}
static void pointer_leave(void*d,P*p,uint32_t serial,P*s){(void)d;(void)p;(void)serial;(void)s;hover=0;scroll_accum=0;simple(3);}
static void pointer_motion(void*d,P*p,uint32_t time,int32_t x,int32_t y){(void)d;(void)p;(void)time;px=fixed_int(x);py=fixed_int(y);if(button_down){struct tc_event e={.kind=5,.x=px,.y=py,.rx=px-margin_r,.ry=py-margin_b};push(e);}}
static void pointer_button(void*d,P*p,uint32_t serial,uint32_t time,uint32_t button,uint32_t state){(void)d;(void)p;(void)serial;(void)time;if(button!=0x110)return; /* BTN_LEFT */
 if(state==1){button_down=1;move_pending=0;struct tc_event e={.kind=4,.x=px,.y=py,.rx=px-margin_r,.ry=py-margin_b,.button=1};push(e);}else{button_down=0;simple(6);}
}
static void pointer_axis(void*d,P*p,uint32_t time,uint32_t axis,int32_t value){(void)d;(void)p;(void)time;if(axis!=0)return;scroll_accum=CLAMP(scroll_accum+CLAMP(value,-25600,25600),-25600,25600);int count=0;while(abs(scroll_accum)>=2560&&count++<4){int down=scroll_accum>0;scroll_accum+=down?-2560:2560;struct tc_event e={.kind=4,.x=px,.y=py,.button=down?5:4};push(e);}}
static void pointer_frame(void*d,P*p){(void)d;(void)p;}
static void pointer_axis_source(void*d,P*p,uint32_t s){(void)d;(void)p;(void)s;}
static void pointer_axis_stop(void*d,P*p,uint32_t t,uint32_t a){(void)d;(void)p;(void)t;if(!a)scroll_accum=0;}
static void pointer_axis_discrete(void*d,P*p,uint32_t a,int32_t s){(void)d;(void)p;(void)a;(void)s;}
static const struct {void(*enter)(void*,P*,uint32_t,P*,int32_t,int32_t);void(*leave)(void*,P*,uint32_t,P*);void(*motion)(void*,P*,uint32_t,int32_t,int32_t);void(*button)(void*,P*,uint32_t,uint32_t,uint32_t,uint32_t);void(*axis)(void*,P*,uint32_t,uint32_t,int32_t);void(*frame)(void*,P*);void(*source)(void*,P*,uint32_t);void(*stop)(void*,P*,uint32_t,uint32_t);void(*discrete)(void*,P*,uint32_t,int32_t);} pointer_listener={pointer_enter,pointer_leave,pointer_motion,pointer_button,pointer_axis,pointer_frame,pointer_axis_source,pointer_axis_stop,pointer_axis_discrete};

static void clear_paste(void){if(paste_fd>=0)close(paste_fd);paste_fd=-1;paste_len=0;paste_deadline=0;}
static void offer_mime(void*d,P*p,const char*mime){(void)p;struct offer*o=d;if(!strcmp(mime,"text/plain;charset=utf-8"))o->utf8=1;else if(!strcmp(mime,"text/plain"))o->plain=1;else if(!strcmp(mime,"UTF8_STRING"))o->upper=1;}
static const struct {void(*offer)(void*,P*,const char*);} offer_listener={offer_mime};
static void destroy_offer(struct offer*o){if(o){struct offer**q=&offers;while(*q&&*q!=o)q=&(*q)->next;if(*q)*q=o->next;if(selected_offer==o)selected_offer=NULL;if(drag_offer==o)drag_offer=NULL;DESTROY(o->proxy,2);free(o);}}
static void data_offer(void*d,P*p,P*o){(void)d;(void)p;struct offer*f=calloc(1,sizeof(*f));if(!f){DESTROY(o,2);fail("out of memory for clipboard");return;}f->proxy=o;f->next=offers;offers=f;if(LISTEN(o,&offer_listener,f)<0){destroy_offer(f);fail("clipboard listener error");}}
static void data_enter(void*d,P*p,uint32_t serial,P*s,int32_t x,int32_t y,P*o){(void)d;(void)p;(void)serial;(void)s;(void)x;(void)y;if(drag_offer)destroy_offer(drag_offer);drag_offer=o?wl_proxy_get_user_data(o):NULL;}
static void data_leave(void*d,P*p){(void)d;(void)p;destroy_offer(drag_offer);drag_offer=NULL;}
static void data_motion(void*d,P*p,uint32_t t,int32_t x,int32_t y){(void)d;(void)p;(void)t;(void)x;(void)y;}
static void data_drop(void*d,P*p){(void)d;(void)p;destroy_offer(drag_offer);drag_offer=NULL;}
static void data_selection(void*d,P*p,P*o){(void)d;(void)p;struct offer*n=o?wl_proxy_get_user_data(o):NULL;if(n!=selected_offer){destroy_offer(selected_offer);selected_offer=n;}}
static const struct {void(*offer)(void*,P*,P*);void(*enter)(void*,P*,uint32_t,P*,int32_t,int32_t,P*);void(*leave)(void*,P*);void(*motion)(void*,P*,uint32_t,int32_t,int32_t);void(*drop)(void*,P*);void(*selection)(void*,P*,P*);} device_listener={data_offer,data_enter,data_leave,data_motion,data_drop,data_selection};
static void request_paste(void){
 struct offer*o=selected_offer;if(!o||paste_fd>=0||!keyboard_inside)return;
 const char*mime=o->utf8?"text/plain;charset=utf-8":o->upper?"UTF8_STRING":o->plain?"text/plain":NULL;if(!mime)return;
 int f[2];if(pipe2(f,O_CLOEXEC)<0)return;if(fcntl(f[0],F_SETFL,O_NONBLOCK)<0){close(f[0]);close(f[1]);return;}
 paste_fd=f[0];paste_len=0;paste_deadline=ms_now()+3000;REQ(o->proxy,1,mime,f[1]);close(f[1]);
}
static void finish_paste(void){if(paste_len&&keyboard_inside){struct tc_event e={.kind=8,.len=paste_len};memcpy(e.text,paste_text,(size_t)paste_len);push(e);}clear_paste();}
static void read_paste(void){while(paste_fd>=0){ssize_t n=read(paste_fd,paste_text+paste_len,sizeof(paste_text)-(size_t)paste_len);if(n>0){paste_len+=(int)n;if(paste_len==(int)sizeof(paste_text)){finish_paste();return;}}else if(n==0){finish_paste();return;}else if(errno==EINTR)continue;else if(errno==EAGAIN)return;else{clear_paste();return;}}}
static void reset_keymap(void){if(xstate)xkb_state_unref(xstate);if(keymap)xkb_keymap_unref(keymap);xstate=NULL;keymap=NULL;repeat_at=0;}
static void keyboard_keymap(void*d,P*p,uint32_t format,int32_t fd,uint32_t size){(void)d;(void)p;if(format!=1||!size||size>4*1024*1024){close(fd);reset_keymap();return;}
 char*map=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);if(map==MAP_FAILED){reset_keymap();return;}
 struct xkb_keymap*k=NULL;if(map[size-1]==0)k=xkb_keymap_new_from_string(xctx,map,XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);munmap(map,size);reset_keymap();if(k){keymap=k;xstate=xkb_state_new(k);}}
static void keyboard_enter(void*d,P*p,uint32_t serial,P*s,struct wl_array*keys){(void)d;(void)p;(void)serial;(void)keys;keyboard_inside=s==surface;repeat_at=0;}
static void keyboard_leave(void*d,P*p,uint32_t serial,P*s){(void)d;(void)p;(void)serial;(void)s;keyboard_inside=0;repeat_at=0;clear_paste();simple(9);}
static void emit_key(uint32_t key,int repeating){if(!xstate||!keyboard_inside)return;uint32_t code=key+8;xkb_keysym_t sym=xkb_state_key_get_one_sym(xstate,code);
 int ctrl=xkb_state_mod_name_is_active(xstate,"Control",XKB_STATE_MODS_EFFECTIVE)>0;
 if(ctrl){if(!repeating&&(sym=='v'||sym=='V'||key==47))request_paste();return;}
 struct tc_event e={.kind=7,.key=sym};int n=xkb_state_key_get_utf8(xstate,code,e.text,sizeof(e.text));e.len=n>0&&n<(int)sizeof(e.text)?n:0;
 if(e.len||sym==0xff1b||sym==0xff08||sym==0xff0d||sym==0xff8d)push(e);
 if(!repeating&&repeat_rate>0&&keymap&&xkb_keymap_key_repeats(keymap,code)&&sym!=0xff0d&&sym!=0xff8d&&sym!=0xff1b){repeat_key=key;repeat_at=ms_now()+MAX(1,repeat_delay);}
}
static void keyboard_key(void*d,P*p,uint32_t serial,uint32_t time,uint32_t key,uint32_t state){(void)d;(void)p;(void)serial;(void)time;if(state==1){repeat_at=0;emit_key(key,0);}else if(key==repeat_key)repeat_at=0;}
static void keyboard_modifiers(void*d,P*p,uint32_t serial,uint32_t dep,uint32_t latch,uint32_t lock,uint32_t group){(void)d;(void)p;(void)serial;if(xstate)xkb_state_update_mask(xstate,dep,latch,lock,0,0,group);}
static void keyboard_repeat(void*d,P*p,int32_t rate,int32_t delay){(void)d;(void)p;repeat_rate=CLAMP(rate,0,50);repeat_delay=CLAMP(delay,1,5000);if(!repeat_rate)repeat_at=0;}
static const struct {void(*keymap)(void*,P*,uint32_t,int32_t,uint32_t);void(*enter)(void*,P*,uint32_t,P*,struct wl_array*);void(*leave)(void*,P*,uint32_t,P*);void(*key)(void*,P*,uint32_t,uint32_t,uint32_t,uint32_t);void(*modifiers)(void*,P*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);void(*repeat)(void*,P*,int32_t,int32_t);} keyboard_listener={keyboard_keymap,keyboard_enter,keyboard_leave,keyboard_key,keyboard_modifiers,keyboard_repeat};
static void seat_caps(void*d,P*p,uint32_t caps){(void)d;
 if((caps&1)&&!pointer){pointer=NEW(p,0,wl_pointer_interface,NULL);if(!pointer||LISTEN(pointer,&pointer_listener,NULL)<0)fail("pointer initialization failed");}
 if(!(caps&1)&&pointer){if(V(pointer)>=3)DESTROY(pointer,1);else wl_proxy_destroy(pointer);pointer=NULL;button_down=0;move_pending=0;if(hover){hover=0;simple(3);}simple(6);}
 if((caps&2)&&!keyboard){keyboard=NEW(p,1,wl_keyboard_interface,NULL);if(!keyboard||LISTEN(keyboard,&keyboard_listener,NULL)<0)fail("keyboard initialization failed");}
 if(!(caps&2)&&keyboard){if(V(keyboard)>=3)DESTROY(keyboard,0);else wl_proxy_destroy(keyboard);keyboard=NULL;keyboard_inside=0;reset_keymap();clear_paste();simple(9);}
}
static void seat_name(void*d,P*p,const char*n){(void)d;(void)p;(void)n;}
static const struct {void(*caps)(void*,P*,uint32_t);void(*name)(void*,P*,const char*);} seat_listener={seat_caps,seat_name};
static P*bind(P*r,uint32_t name,const struct wl_interface*i,uint32_t version){return wl_proxy_marshal_flags(r,0,i,version,0,name,i->name,version,NULL);}
static void global(void*d,P*r,uint32_t name,const char*iface,uint32_t version){(void)d;
 if(!strcmp(iface,"wl_compositor")&&!compositor){compositor=bind(r,name,&wl_compositor_interface,MIN(version,4));globals_compositor=name;}
 else if(!strcmp(iface,"wl_shm")&&!shm){shm=bind(r,name,&wl_shm_interface,1);globals_shm=name;}
 else if(!strcmp(iface,"zwlr_layer_shell_v1")&&!shell&&version>=4){shell=bind(r,name,&tc_layer_shell_interface,4);globals_shell=name;}
 else if(!strcmp(iface,"wl_seat")&&!seat){seat=bind(r,name,&wl_seat_interface,MIN(version,5));globals_seat=name;if(seat)LISTEN(seat,&seat_listener,NULL);}
 else if(!strcmp(iface,"wl_data_device_manager")&&!ddm){ddm=bind(r,name,&wl_data_device_manager_interface,1);}
 else if(profile&&!strcmp(iface,"wp_presentation")&&!presentation){presentation=bind(r,name,&tc_presentation_interface,1);if(presentation)LISTEN(presentation,&presentation_listener,NULL);}
 else if(!strcmp(iface,"wl_output")){for(int i=0;i<MAX_OUTPUTS;i++)if(!outputs[i].proxy){struct output*o=&outputs[i];o->proxy=bind(r,name,&wl_output_interface,MIN(version,2));o->name=name;o->scale=1;if(o->proxy)LISTEN(o->proxy,&output_listener,o);break;}}
}
static void global_remove(void*d,P*r,uint32_t name){(void)d;(void)r;if(name==globals_seat||name==globals_shell||name==globals_compositor||name==globals_shm)fail("required Wayland global was removed");for(int i=0;i<MAX_OUTPUTS;i++)if(outputs[i].proxy&&outputs[i].name==name){if(current_output==&outputs[i])current_output=NULL;wl_proxy_destroy(outputs[i].proxy);memset(&outputs[i],0,sizeof(outputs[i]));}}
static const struct {void(*global)(void*,P*,uint32_t,const char*,uint32_t);void(*remove)(void*,P*,uint32_t);} registry_listener={global,global_remove};
static void sync_done(void*d,P*p,uint32_t serial){(void)d;(void)serial;registry_done=1;startup_sync=NULL;wl_proxy_destroy(p);}
static const struct {void(*done)(void*,P*,uint32_t);} sync_listener={sync_done};
static void shm_format(void*d,P*p,uint32_t f){(void)d;(void)p;(void)f;}
static const struct {void(*format)(void*,P*,uint32_t);} shm_listener={shm_format};
static void layer_configure(void*d,P*p,uint32_t serial,uint32_t w,uint32_t h){(void)d;(void)w;(void)h;REQ(p,6,serial);configured=1;}
static void layer_closed(void*d,P*p){(void)d;(void)p;fail("compositor closed the layer surface");}
static const struct {void(*configure)(void*,P*,uint32_t,uint32_t,uint32_t);void(*closed)(void*,P*);} layer_listener={layer_configure,layer_closed};

/* No blocking Wayland roundtrip in the UI loop. Follow prepare_read/cancel_read
 * rules, including the independent browser wake fd and clipboard pipe. */
int tc_next(int fd,int timeout,struct tc_event*o){
 memset(o,0,sizeof(*o));if(failed)return -2;
 int64_t end=timeout<0?INT64_MAX:ms_now()+timeout;
 for(;;){
  if(failed)return -2;
  if(state_dirty&&!drawing&&configured){REQ(surface,6);state_dirty=0;}
  if(wl_display_dispatch_pending(display)<0){fail("dispatch failed");return -2;}
  int64_t now=ms_now();if(paste_fd>=0&&now>=paste_deadline)clear_paste();
  if(repeat_at&&now>=repeat_at){emit_key(repeat_key,1);repeat_at=repeat_rate>0?now+MAX(1,1000/repeat_rate):0;}
  if(qlen){struct pollfd wake={fd,POLLIN,0};if(fd>=0&&poll(&wake,1,0)>0&&(wake.revents&(POLLIN|POLLERR|POLLHUP)))return -1;return pop(o);}
  while(wl_display_prepare_read(display)!=0){if(wl_display_dispatch_pending(display)<0){fail("prepare read failed");return -2;}if(qlen||failed)break;}
  if(qlen||failed)continue;
  int write_blocked=0;if(wl_display_flush(display)<0){if(errno==EAGAIN)write_blocked=1;else{wl_display_cancel_read(display);fail("flush failed");return -2;}}
  now=ms_now();int64_t until=end;if(repeat_at)until=MIN(until,repeat_at);if(paste_fd>=0)until=MIN(until,paste_deadline);
  int wait=until==INT64_MAX?-1:(int)CLAMP(until-now,0,INT_MAX);
  struct pollfd fds[3]={{wl_display_get_fd(display),POLLIN|(write_blocked?POLLOUT:0),0},{fd,POLLIN,0},{paste_fd,POLLIN,0}};
  int r=poll(fds,3,wait);if(r<0){wl_display_cancel_read(display);if(errno==EINTR)continue;fail("poll failed");return -2;}
  if(fds[1].revents&(POLLIN|POLLERR|POLLHUP|POLLNVAL)){wl_display_cancel_read(display);return -1;}
  if(fds[0].revents&(POLLERR|POLLHUP|POLLNVAL)){wl_display_cancel_read(display);fail("display disconnected");return -2;}
  if(fds[0].revents&POLLIN){if(wl_display_read_events(display)<0){fail("display read failed");return -2;}}else wl_display_cancel_read(display);
  if(fds[2].revents&(POLLIN|POLLHUP))read_paste();else if(fds[2].revents&(POLLERR|POLLNVAL))clear_paste();
  if(wl_display_dispatch_pending(display)<0){fail("dispatch failed");return -2;}
  /* Return for a protocol-only event too, so startup/configure and Rust's own
   * timers make progress; never spin when idle. */
  if(failed)return -2;
  if(qlen)continue;
  if(r>0||ms_now()>=end)return 0;
 }
}
int tc_init(int w,int h){
 if(w<1||h<1||w>2048||h>2048)return 0;
 ww=w;hh=h;const char *p=getenv("TRUECONF_PROFILE");profile=p&&!strcmp(p,"1");
 if(!raster_init())return 0;
 xctx=xkb_context_new(XKB_CONTEXT_NO_FLAGS);if(!xctx){fail("cannot initialize xkbcommon");return 0;}
 display=wl_display_connect(NULL);if(!display){fail("WAYLAND_DISPLAY is unavailable");return 0;}
 registry=wl_proxy_marshal_flags((P*)display,1,&wl_registry_interface,1,0,NULL);
 if(!registry||LISTEN(registry,&registry_listener,NULL)<0){fail("registry discovery failed");return 0;}
 startup_sync=NEW((P*)display,0,wl_callback_interface,NULL);
 if(!startup_sync||LISTEN(startup_sync,&sync_listener,NULL)<0){fail("registry sync failed");return 0;}
 int64_t discovery_end=ms_now()+4000;while(!registry_done&&!failed&&ms_now()<discovery_end){struct tc_event dummy;if(tc_next(-1,(int)MAX(0,discovery_end-ms_now()),&dummy)==-2)break;}
 if(!registry_done||failed){fail("registry discovery timed out");return 0;}
 if(!compositor||!shm||!shell||!seat){fail("requires wl_compositor, wl_shm, wl_seat and layer-shell v4+");return 0;}
 if(LISTEN(shm,&shm_listener,NULL)<0){fail("SHM listener failed");return 0;}
 if(ddm){device=NEW(ddm,1,wl_data_device_interface,NULL,seat);if(!device||LISTEN(device,&device_listener,NULL)<0){fail("clipboard initialization failed");return 0;}}
 surface=NEW(compositor,0,wl_surface_interface,NULL);if(!surface||LISTEN(surface,&surface_listener,NULL)<0){fail("surface creation failed");return 0;}
 layer=NEW(shell,0,tc_layer_surface_interface,NULL,surface,NULL,3u,"trueconf-desktop");if(!layer||LISTEN(layer,&layer_listener,NULL)<0){fail("layer surface creation failed");return 0;}
 REQ(layer,0,(uint32_t)w,(uint32_t)h);REQ(layer,1,10u /* bottom|right */);REQ(layer,2,-1);REQ(layer,3,0,margin_r,margin_b,0);REQ(layer,4,0u);
 P*region=NEW(compositor,1,wl_region_interface,NULL);if(!region){fail("input region allocation failed");return 0;}REQ(surface,5,region);DESTROY(region,0);REQ(surface,6);
 int64_t end=ms_now()+4000;while(!configured&&!failed&&ms_now()<end){struct tc_event dummy;int r=tc_next(-1,(int)MAX(0,end-ms_now()),&dummy);if(r==-2)break;}
 if(!configured||failed){fail("no layer-shell configure received");return 0;}
 return allocate_slot(&slots[0]);
}
int tc_begin(void){
 if(failed||!configured)return 0;
 drawing=NULL;
 for(int i=0;i<2;i++)if(slots[i].buffer&&!slots[i].busy&& &slots[i]!=last){drawing=&slots[i];break;}
 if(!drawing)for(int i=0;i<2;i++)if(slots[i].buffer&&!slots[i].busy){drawing=&slots[i];break;}
 if(!drawing)for(int i=0;i<2;i++)if(!slots[i].buffer){if(!allocate_slot(&slots[i]))return 0;drawing=&slots[i];break;}
 if(!drawing){deferred=1;return 0;}
 if(profile)render_start=us_now();
 raster_clear(&drawing->canvas);geometry_n=0;return 1;
}
void tc_rect(int x,int y,int w,int h,int r,unsigned long color){if(!drawing||w<=0||h<=0)return;struct tc_box b={x,y,w,h,r};raster_rect(&drawing->canvas,b,(uint32_t)color);if(geometry_n<MAX_RECTS)geometry[geometry_n++]=b;else fail("layout exceeded input region capacity");}
void tc_line(int x,int y,int x2,int y2,int t,unsigned long color){if(drawing)raster_line(&drawing->canvas,x,y,x2,y2,t,(uint32_t)color);}
void tc_text(int x,int y,const char*s,int n,unsigned long color){if(drawing)raster_text(&drawing->canvas,x,y,s,n,(uint32_t)color);}
int tc_width(const char*s,int n){return raster_width(s,n);}
static void add_region_box(P*region,struct tc_box b){int y=MAX(0,b.y),end=MIN(hh,b.y+b.h);while(y<end){int inset=raster_inset(b,y-b.y),x=MAX(0,b.x+inset),right=MIN(ww,b.x+b.w-inset),next=y+1;while(next<end&&raster_inset(b,next-b.y)==inset)next++;if(right>x)REQ(region,1,x,y,right-x,next-y);y=next;}}
static int update_region(void){if(geometry_valid&&geometry_n==old_geometry_n&&!memcmp(geometry,old_geometry,geometry_n*sizeof(*geometry)))return 0;P*r=NEW(compositor,1,wl_region_interface,NULL);if(!r){fail("input region allocation failed");return 0;}for(size_t i=0;i<geometry_n;i++)add_region_box(r,geometry[i]);REQ(surface,5,r);DESTROY(r,0);memcpy(old_geometry,geometry,geometry_n*sizeof(*geometry));old_geometry_n=geometry_n;geometry_valid=1;return 1;}
static struct tc_bounds diff_bounds(struct tc_canvas*a,struct tc_canvas*b,struct tc_bounds bounds){
 struct tc_bounds diff={0};for(int y=bounds.y0;y<bounds.y1;y++){
  struct tc_span aa=a->rows[y],bb=b->rows[y];int left,right;
  if(aa.x0>=aa.x1){left=bb.x0;right=bb.x1;}else if(bb.x0>=bb.x1){left=aa.x0;right=aa.x1;}else{left=MIN(aa.x0,bb.x0);right=MAX(aa.x1,bb.x1);}
  if(left>=right)continue;
  size_t off=(size_t)y*a->w;
  if(!memcmp(a->pixels+off+left,b->pixels+off+left,(size_t)(right-left)*4))continue;
  while(left<right&&a->pixels[off+left]==b->pixels[off+left])left++;
  while(right>left&&a->pixels[off+right-1]==b->pixels[off+right-1])right--;
  diff=raster_union(diff,(struct tc_bounds){left,y,right,y+1});
 }return diff;
}
static struct tc_bounds previous_paint;
void tc_present(int raise){(void)raise;if(!drawing||failed)return;
 int64_t after_render=profile?us_now():0;
 struct tc_bounds bounds=raster_union(drawing->canvas.painted,previous_paint);if(last&&last!=drawing)bounds=diff_bounds(&drawing->canvas,&last->canvas,bounds);
 int64_t after_damage=profile?us_now():0;
 int region_changed=update_region();if(failed){drawing=NULL;return;}
 int64_t after_region=profile?us_now():0;
 int submitted=0;
 if(!last||bounds.x1>bounds.x0){
  REQ(surface,1,drawing->buffer,0,0);
  if(bounds.x1>bounds.x0&&bounds.y1>bounds.y0)REQ(surface,2,bounds.x0,bounds.y0,bounds.x1-bounds.x0,bounds.y1-bounds.y0);else REQ(surface,2,0,0,ww,hh);
  request_feedback(++frame_id);REQ(surface,6);state_dirty=0;drawing->busy=1;last=drawing;previous_paint=drawing->canvas.painted;submitted=1;
 }else if(region_changed||state_dirty){REQ(surface,6);state_dirty=0;}
 if(profile)fprintf(stderr,"[tc-profile] frame=%llu render_us=%lld diff_us=%lld region_us=%lld submit_us=%lld damage=%dx%d input_changed=%d buffer_count=%d submitted=%d\n",(unsigned long long)frame_id,(long long)(after_render-render_start),(long long)(after_damage-after_render),(long long)(after_region-after_damage),(long long)(us_now()-after_region),bounds.x1-bounds.x0,bounds.y1-bounds.y0,region_changed,(slots[0].buffer!=NULL)+(slots[1].buffer!=NULL),submitted);
 drawing=NULL;
}
int tc_backend_ok(void){return !failed;}
void tc_repaint(void){} /* Compositor retains committed buffers, no Expose. */
static void set_focus_mode(int mode){if(!layer||focus_mode==mode)return;focus_mode=mode;REQ(layer,4,(uint32_t)mode);state_dirty=1;}
void tc_set_open(int open){open_ui=open;set_focus_mode(open?2:0);if(!open){repeat_at=0;clear_paste();}}
void tc_focus(void){if(open_ui)set_focus_mode(2);}
int tc_keyboard_active(void){return keyboard_inside;}
void tc_unfocus(void){set_focus_mode(0);repeat_at=0;clear_paste();}
void tc_move(int x,int y){next_r=-x;next_b=-y;move_pending=1;}
/* Apply one move on the actual release, after Rust has processed queued motion. */
void tc_end_drag(void){apply_move();}
void tc_shutdown(void){
 clear_paste();reset_keymap();if(xctx)xkb_context_unref(xctx);xctx=NULL;
 if(display){
  while(offers){struct offer*o=offers;offers=o->next;wl_proxy_destroy(o->proxy);free(o);}selected_offer=drag_offer=NULL;
  for(int i=0;i<4;i++)if(feedbacks[i].proxy)wl_proxy_destroy(feedbacks[i].proxy);
  for(int i=0;i<2;i++)if(slots[i].buffer)wl_proxy_destroy(slots[i].buffer);
  for(int i=0;i<MAX_OUTPUTS;i++)if(outputs[i].proxy)wl_proxy_destroy(outputs[i].proxy);
  P*objects[]={cursor_buffer,cursor_surface,layer,surface,pointer,keyboard,device,seat,ddm,presentation,shell,shm,compositor,startup_sync,registry};
  for(size_t i=0;i<sizeof(objects)/sizeof(objects[0]);i++)if(objects[i])wl_proxy_destroy(objects[i]);
  wl_display_disconnect(display);display=NULL;
 }
 for(int i=0;i<2;i++){if(slots[i].canvas.pixels)munmap(slots[i].canvas.pixels,(size_t)ww*hh*4);free(slots[i].canvas.rows);}
 if(cursor_pixels)munmap(cursor_pixels,16*24*4);
 raster_destroy();
}
void tc_time(uint64_t ms,char*out){time_t t=(time_t)(ms/1000);struct tm tm;memset(out,0,16);if(localtime_r(&t,&tm))strftime(out,16,"%H:%M",&tm);}
