/* Protocol-level test compositor, NOT a window manager or a performance test. */
#define _GNU_SOURCE
#include <wayland-server-core.h>
#include <xkbcommon/xkbcommon.h>
#include "../src/layer_shell.h"
#include "../src/presentation.h"
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#define W 390
#define H 480
#define FN(x) (void(*)(void))(x)
static struct wl_resource *pointer,*keyboard,*data_device;
static uint32_t control_mask;
static int frames,configured,acked,focus_mode,region_updates,close_after_frame,margin_updates;
struct region {unsigned char p[W*H];};
struct surface {struct wl_resource *res,*role,*buffer,*next,*feedback;int attach;struct region region;};
static void destroy(struct wl_client*c,struct wl_resource*r){(void)c;wl_resource_destroy(r);}
static void free_data(struct wl_resource*r){free(wl_resource_get_user_data(r));}
static void no_i(struct wl_client*c,struct wl_resource*r,int32_t i){(void)c;(void)r;(void)i;}
static void no_u(struct wl_client*c,struct wl_resource*r,uint32_t i){(void)c;(void)r;(void)i;}
static void no_uu(struct wl_client*c,struct wl_resource*r,uint32_t a,uint32_t b){(void)c;(void)r;(void)a;(void)b;}
static void no_iiii(struct wl_client*c,struct wl_resource*r,int32_t a,int32_t b,int32_t e,int32_t f){(void)c;(void)r;(void)a;(void)b;(void)e;(void)f;}
static void no_obj(struct wl_client*c,struct wl_resource*r,struct wl_resource*o){(void)c;(void)r;(void)o;}
static void region_add(struct wl_client*c,struct wl_resource*r,int32_t x,int32_t y,int32_t w,int32_t h){(void)c;struct region*d=wl_resource_get_user_data(r);assert(w>0&&h>0);for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++)if(i>=0&&i<W&&j>=0&&j<H)d->p[j*W+i]=1;}
static void region_sub(struct wl_client*c,struct wl_resource*r,int32_t x,int32_t y,int32_t w,int32_t h){(void)c;(void)r;(void)x;(void)y;(void)w;(void)h;abort();}
static void (*const region_impl[])(void)={FN(destroy),FN(region_add),FN(region_sub)};
static void make_region(struct wl_client*c,struct wl_resource*r,uint32_t id){(void)r;struct wl_resource*q=wl_resource_create(c,&wl_region_interface,1,id);assert(q);struct region*d=calloc(1,sizeof(*d));assert(d);wl_resource_set_implementation(q,region_impl,d,free_data);}
static void attach(struct wl_client*c,struct wl_resource*r,struct wl_resource*b,int32_t x,int32_t y){(void)c;assert(!x&&!y);struct surface*s=wl_resource_get_user_data(r);s->next=b;s->attach=1;}
static void input_region(struct wl_client*c,struct wl_resource*r,struct wl_resource*o){(void)c;struct surface*s=wl_resource_get_user_data(r);assert(o);memcpy(&s->region,wl_resource_get_user_data(o),sizeof(s->region));region_updates++;}
static void offer_accept(struct wl_client*c,struct wl_resource*r,uint32_t serial,const char*mime){(void)c;(void)r;(void)serial;(void)mime;}
static void offer_receive(struct wl_client*c,struct wl_resource*r,const char*mime,int fd){(void)c;(void)r;assert(!strcmp(mime,"text/plain;charset=utf-8"));const char*s="Привет из clipboard";assert(write(fd,s,strlen(s))==(ssize_t)strlen(s));close(fd);}
static void (*const offer_impl[])(void)={FN(offer_accept),FN(offer_receive),FN(destroy)};
static void send_clipboard(struct wl_client*c){if(!data_device)return;struct wl_resource*o=wl_resource_create(c,&wl_data_offer_interface,1,0);assert(o);wl_resource_set_implementation(o,offer_impl,NULL,NULL);wl_resource_post_event(data_device,0,o);wl_resource_post_event(o,0,"text/plain;charset=utf-8");wl_resource_post_event(data_device,5,o);}
static void commit(struct wl_client*c,struct wl_resource*r){struct surface*s=wl_resource_get_user_data(r);if(!s->role){if(s->attach){s->buffer=s->next;s->attach=0;}return;}
 if(!configured){assert(!s->attach);configured=1;wl_resource_post_event(s->role,0,123u,W,H);return;}
 if(!s->attach)return;
 assert(acked&&s->next);s->attach=0;struct wl_shm_buffer*b=wl_shm_buffer_get(s->next);assert(b&&wl_shm_buffer_get_width(b)==W&&wl_shm_buffer_get_height(b)==H);assert(wl_shm_buffer_get_stride(b)==W*4);
 wl_shm_buffer_begin_access(b);uint32_t*p=wl_shm_buffer_get_data(b);frames++;assert((p[450*W+20]>>24)==255);assert(s->region.p[450*W+20]);
 if(frames==2){assert((p[120*W+20]>>24)==255);assert(s->region.p[120*W+20]);assert(!s->region.p[120*W+330]);assert(focus_mode==2);}
 else {assert(!p[120*W+20]);assert(!s->region.p[120*W+20]);assert(focus_mode==0);}
 wl_shm_buffer_end_access(b);if(s->buffer)wl_resource_post_event(s->buffer,0);s->buffer=s->next;
 if(frames==1&&pointer){wl_resource_post_event(pointer,0,1u,r,20*256,450*256);}
 if(frames==1&&close_after_frame){wl_resource_post_event(s->role,1);return;}
 if(frames==2&&keyboard){struct wl_array empty={0};wl_resource_post_event(keyboard,1,2u,r,&empty);wl_resource_post_event(keyboard,4,3u,0u,0u,0u,0u);wl_resource_post_event(keyboard,3,4u,100u,30u,1u);wl_resource_post_event(keyboard,3,5u,101u,30u,0u);send_clipboard(c);wl_resource_post_event(keyboard,4,6u,control_mask,0u,0u,0u);wl_resource_post_event(keyboard,3,7u,102u,47u,1u);wl_resource_post_event(keyboard,3,8u,103u,47u,0u);wl_resource_post_event(keyboard,4,9u,0u,0u,0u,0u);
  if(pointer){wl_resource_post_event(pointer,2,200u,50*256,430*256);wl_resource_post_event(pointer,3,11u,201u,0x110u,1u);wl_resource_post_event(pointer,2,202u,80*256,410*256);wl_resource_post_event(pointer,3,12u,203u,0x110u,0u);}
 }
 if(frames==3&&keyboard){wl_resource_post_event(keyboard,2,10u,r);}
 if(s->feedback){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);uint64_t sec=t.tv_sec;wl_resource_post_event(s->feedback,1,(uint32_t)(sec>>32),(uint32_t)sec,(uint32_t)t.tv_nsec,16666667u,0u,(uint32_t)frames,1u);wl_resource_destroy(s->feedback);s->feedback=NULL;}
 printf("PASS server: frame %d; focus=%d; region updates=%d\n",frames,focus_mode,region_updates);fflush(stdout);
}
static void frame_cb(struct wl_client*c,struct wl_resource*r,uint32_t id){(void)r;(void)c;(void)id;abort();}
static void (*const surface_impl[])(void)={FN(destroy),FN(attach),FN(no_iiii),FN(frame_cb),FN(no_obj),FN(input_region),FN(commit),FN(no_i),FN(no_i),FN(no_iiii)};
static void make_surface(struct wl_client*c,struct wl_resource*r,uint32_t id){struct wl_resource*q=wl_resource_create(c,&wl_surface_interface,wl_resource_get_version(r),id);assert(q);struct surface*s=calloc(1,sizeof(*s));assert(s);s->res=q;wl_resource_set_implementation(q,surface_impl,s,free_data);}
static void (*const compositor_impl[])(void)={FN(make_surface),FN(make_region)};
static void bind_compositor(struct wl_client*c,void*d,uint32_t v,uint32_t id){(void)d;struct wl_resource*r=wl_resource_create(c,&wl_compositor_interface,v,id);assert(r);wl_resource_set_implementation(r,compositor_impl,NULL,NULL);}
static void focus(struct wl_client*c,struct wl_resource*r,uint32_t mode){(void)c;(void)r;assert(mode==0||mode==2);focus_mode=mode;}
static void ack(struct wl_client*c,struct wl_resource*r,uint32_t serial){(void)c;(void)r;assert(serial==123);acked=1;}
static void set_margin(struct wl_client*c,struct wl_resource*r,int32_t top,int32_t right,int32_t bottom,int32_t left){(void)c;(void)r;assert(!top&&!left);margin_updates++;if(margin_updates==1){assert(right==20&&bottom==50);}else{assert(margin_updates==2&&right==0&&bottom==70);puts("PASS server: drag committed once at release");fflush(stdout);}}
static void (*const layer_impl[])(void)={FN(no_uu),FN(no_u),FN(no_i),FN(set_margin),FN(focus),FN(no_obj),FN(ack),FN(destroy),FN(no_u)};
static void get_layer(struct wl_client*c,struct wl_resource*r,uint32_t id,struct wl_resource*surface,struct wl_resource*out,uint32_t layer,const char*ns){(void)out;assert(layer==3&&!strcmp(ns,"trueconf-desktop"));struct surface*s=wl_resource_get_user_data(surface);s->role=wl_resource_create(c,&tc_layer_surface_interface,wl_resource_get_version(r),id);assert(s->role);wl_resource_set_implementation(s->role,layer_impl,s,NULL);}
static void (*const shell_impl[])(void)={FN(get_layer),FN(destroy)};
static void bind_shell(struct wl_client*c,void*d,uint32_t v,uint32_t id){(void)d;struct wl_resource*r=wl_resource_create(c,&tc_layer_shell_interface,v,id);assert(r);wl_resource_set_implementation(r,shell_impl,NULL,NULL);}
static void cursor(struct wl_client*c,struct wl_resource*r,uint32_t serial,struct wl_resource*s,int32_t x,int32_t y){(void)c;(void)r;(void)s;(void)x;(void)y;assert(serial==1);}
static void (*const pointer_impl[])(void)={FN(cursor),FN(destroy)};
static void (*const keyboard_impl[])(void)={FN(destroy)};
static void get_pointer(struct wl_client*c,struct wl_resource*r,uint32_t id){pointer=wl_resource_create(c,&wl_pointer_interface,wl_resource_get_version(r),id);assert(pointer);wl_resource_set_implementation(pointer,pointer_impl,NULL,NULL);}
static void get_keyboard(struct wl_client*c,struct wl_resource*r,uint32_t id){keyboard=wl_resource_create(c,&wl_keyboard_interface,wl_resource_get_version(r),id);assert(keyboard);wl_resource_set_implementation(keyboard,keyboard_impl,NULL,NULL);
 struct xkb_context*ctx=xkb_context_new(0);assert(ctx);struct xkb_rule_names names={.layout="ru"};struct xkb_keymap*k=xkb_keymap_new_from_names(ctx,&names,0);assert(k);uint32_t mod=xkb_keymap_mod_get_index(k,"Control");assert(mod<32);control_mask=1u<<mod;char*map=xkb_keymap_get_as_string(k,1);assert(map);size_t n=strlen(map)+1;int fd=memfd_create("mock-keymap",MFD_CLOEXEC);assert(fd>=0&&write(fd,map,n)==(ssize_t)n);wl_resource_post_event(keyboard,0,1u,fd,(uint32_t)n);close(fd);free(map);xkb_keymap_unref(k);xkb_context_unref(ctx);wl_resource_post_event(keyboard,5,0,0);
}
static void get_touch(struct wl_client*c,struct wl_resource*r,uint32_t id){(void)c;(void)r;(void)id;abort();}
static void (*const seat_impl[])(void)={FN(get_pointer),FN(get_keyboard),FN(get_touch),FN(destroy)};
static void bind_seat(struct wl_client*c,void*d,uint32_t v,uint32_t id){(void)d;struct wl_resource*r=wl_resource_create(c,&wl_seat_interface,v,id);assert(r);wl_resource_set_implementation(r,seat_impl,NULL,NULL);wl_resource_post_event(r,0,3u);wl_resource_post_event(r,1,"test-seat");}
static void source(struct wl_client*c,struct wl_resource*r,uint32_t id){(void)c;(void)r;(void)id;abort();}
static void get_device(struct wl_client*c,struct wl_resource*r,uint32_t id,struct wl_resource*seat){(void)r;(void)seat;data_device=wl_resource_create(c,&wl_data_device_interface,1,id);assert(data_device);wl_resource_set_implementation(data_device,NULL,NULL,NULL);}
static void (*const ddm_impl[])(void)={FN(source),FN(get_device)};
static void bind_ddm(struct wl_client*c,void*d,uint32_t v,uint32_t id){(void)d;struct wl_resource*r=wl_resource_create(c,&wl_data_device_manager_interface,v,id);assert(r);wl_resource_set_implementation(r,ddm_impl,NULL,NULL);}
static void get_feedback(struct wl_client*c,struct wl_resource*r,struct wl_resource*surface,uint32_t id){(void)r;struct surface*s=wl_resource_get_user_data(surface);assert(!s->feedback);s->feedback=wl_resource_create(c,&tc_feedback_interface,1,id);assert(s->feedback);wl_resource_set_implementation(s->feedback,NULL,NULL,NULL);}
static void (*const presentation_impl[])(void)={FN(destroy),FN(get_feedback)};
static void bind_presentation(struct wl_client*c,void*d,uint32_t v,uint32_t id){(void)d;struct wl_resource*r=wl_resource_create(c,&tc_presentation_interface,v,id);assert(r);wl_resource_set_implementation(r,presentation_impl,NULL,NULL);wl_resource_post_event(r,0,(uint32_t)CLOCK_MONOTONIC);}
int main(int argc,char**argv){int no_layer=argc>1&&!strcmp(argv[1],"--no-layer");close_after_frame=argc>1&&!strcmp(argv[1],"--close-after-frame");struct wl_display*d=wl_display_create();assert(d);assert(!wl_display_init_shm(d));assert(wl_global_create(d,&wl_compositor_interface,4,NULL,bind_compositor));if(!no_layer)assert(wl_global_create(d,&tc_layer_shell_interface,4,NULL,bind_shell));assert(wl_global_create(d,&wl_seat_interface,5,NULL,bind_seat));assert(wl_global_create(d,&wl_data_device_manager_interface,1,NULL,bind_ddm));assert(wl_global_create(d,&tc_presentation_interface,1,NULL,bind_presentation));assert(!wl_display_add_socket(d,"tc-test"));puts("READY");fflush(stdout);wl_display_run(d);return 0;}
