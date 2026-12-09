/* Small Xlib adapter; all app state, IPC and layout are in Rust. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#ifdef TC_XFT
#include <X11/Xft/Xft.h>
static XftFont *xf; static XftDraw *xd;
#endif
#include <locale.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
/* Shape extension prototypes (avoid build-time header dependency). */
extern Bool XShapeQueryExtension(Display*,int*,int*);
extern void XShapeCombineMask(Display*,Window,int,int,int,Pixmap,int);
static Display *d; static Window w; static GC gc,mg; static Pixmap buf,mask;
static XFontSet fs; static XIM im; static XIC ic; static int screen, ww,hh, shape;
 static Atom clipboard,utf8,paste;
/* Window geometry is independent of pixels. Only change Shape when geometry changes. */
#define TC_RECTS 256
struct shape_rect { int x,y,w,h,r; };
static struct shape_rect geometry[TC_RECTS], previous[TC_RECTS];
static size_t geometry_n, previous_n;
static int geometry_overflow, previous_valid, mapped;
#ifdef TC_XFT
#define TC_COLORS 32
static struct { unsigned long rgb; XftColor value; } colors[TC_COLORS];
static size_t color_n;
#endif

/* Return 1 on success. Override redirect: own stacking, no WM decoration. */
int tc_init(int width,int height){
 setlocale(LC_ALL,""); XSetLocaleModifiers("");
 d=XOpenDisplay(NULL); if(!d)return 0; screen=DefaultScreen(d);ww=width;hh=height;
 XSetWindowAttributes a={0}; a.override_redirect=True; a.background_pixel=0; a.event_mask=ExposureMask|EnterWindowMask|LeaveWindowMask|ButtonPressMask|ButtonReleaseMask|Button1MotionMask|KeyPressMask|FocusChangeMask|StructureNotifyMask;
 w=XCreateWindow(d,RootWindow(d,screen),DisplayWidth(d,screen)-width-20,DisplayHeight(d,screen)-height-50,width,height,0,CopyFromParent,InputOutput,CopyFromParent,CWOverrideRedirect|CWBackPixel|CWEventMask,&a);
 XStoreName(d,w,"TrueConf Desktop");
 gc=XCreateGC(d,w,0,NULL);XSetGraphicsExposures(d,gc,False);buf=XCreatePixmap(d,w,width,height,DefaultDepth(d,screen));mask=XCreatePixmap(d,w,width,height,1);mg=XCreateGC(d,mask,0,NULL);
 int e,b;shape=XShapeQueryExtension(d,&e,&b);
 if(!shape){fprintf(stderr,"X11 Shape is required for a click-through overlay\n");return 0;}
#ifdef TC_XFT
 xf=XftFontOpenName(d,screen,"sans:style=Regular:pixelsize=14:antialias=true");
 if(xf)xd=XftDrawCreate(d,buf,DefaultVisual(d,screen),DefaultColormap(d,screen));
 if(!xd&&xf){XftFontClose(d,xf);xf=NULL;}
 if(!xf)
#endif
 {
 char **missing=NULL,*def=NULL;int n=0;
 fs=XCreateFontSet(d,"-*-sans-medium-r-normal--14-*-*-*-*-*-*-*,-*-*-medium-r-normal--14-*-*-*-*-*-*-*,fixed",&missing,&n,&def);if(missing)XFreeStringList(missing);
 if(!fs){fprintf(stderr,"X11 font set unavailable\n");return 0;}
 }
 im=XOpenIM(d,NULL,NULL,NULL);if(im)ic=XCreateIC(im,XNInputStyle,XIMPreeditNothing|XIMStatusNothing,XNClientWindow,w,XNFocusWindow,w,NULL);
 clipboard=XInternAtom(d,"CLIPBOARD",False);utf8=XInternAtom(d,"UTF8_STRING",False);paste=XInternAtom(d,"TC_PASTE",False);
 Atom type=XInternAtom(d,"_NET_WM_WINDOW_TYPE",False), notif=XInternAtom(d,"_NET_WM_WINDOW_TYPE_NOTIFICATION",False);
 XChangeProperty(d,w,type,XA_ATOM,32,PropModeReplace,(unsigned char*)&notif,1);
 /* Map only after the first frame and its shape are ready. */
 return 1;
}
static void roundrect(Drawable target,GC g,int x,int y,int width,int height,int r){
 if(width<=0||height<=0)return;
 if(r*2>height)r=height/2;
 if(r*2>width)r=width/2;
 if(r<=0){XFillRectangle(d,target,g,x,y,width,height);return;}
 int diameter=2*r;
 XFillRectangle(d,target,g,x+r,y,width-diameter,height);XFillRectangle(d,target,g,x,y+r,width,height-diameter);
 XFillArc(d,target,g,x,y,diameter,diameter,0,23040);XFillArc(d,target,g,x+width-diameter,y,diameter,diameter,0,23040);
 XFillArc(d,target,g,x,y+height-diameter,diameter,diameter,0,23040);XFillArc(d,target,g,x+width-diameter,y+height-diameter,diameter,diameter,0,23040);
}
static void clear_mask(void){XSetForeground(d,mg,0);XFillRectangle(d,mask,mg,0,0,ww,hh);XSetForeground(d,mg,1);}
static void paint_shape(struct shape_rect q){roundrect(mask,mg,q.x,q.y,q.w,q.h,q.r);}
int tc_begin(void){geometry_n=0;geometry_overflow=0;XSetForeground(d,gc,0);XFillRectangle(d,buf,gc,0,0,ww,hh);return 1;}
void tc_rect(int x,int y,int width,int height,int r,unsigned long color){
 if(width<=0||height<=0)return;
 XSetForeground(d,gc,color);roundrect(buf,gc,x,y,width,height,r);
 struct shape_rect q={x,y,width,height,r};
 if(!geometry_overflow&&geometry_n<TC_RECTS){geometry[geometry_n++]=q;return;}
 /* Defensive fallback: retain every rectangle if a future layout exceeds the cache. */
 if(!geometry_overflow){clear_mask();for(size_t i=0;i<geometry_n;i++)paint_shape(geometry[i]);geometry_overflow=1;}
 paint_shape(q);
}
void tc_line(int x1,int y1,int x2,int y2,int thickness,unsigned long color){
 XSetForeground(d,gc,color);XSetLineAttributes(d,gc,thickness,LineSolid,CapRound,JoinRound);
 XDrawLine(d,buf,gc,x1,y1,x2,y2);XSetLineAttributes(d,gc,0,LineSolid,CapButt,JoinMiter);
 /* Icons sit within already-shaped buttons, so no change to mask is necessary. */
}
int tc_width(const char *s,int n){
#ifdef TC_XFT
 if(xf){XGlyphInfo ext;XftTextExtentsUtf8(d,xf,(const FcChar8*)s,n,&ext);return ext.xOff;}
#endif
 return Xutf8TextEscapement(fs,s,n);
}
void tc_text(int x,int y,const char *s,int n,unsigned long color){
#ifdef TC_XFT
 if(xf){
  /* RGB pixels match the existing Xlib palette on the usual TrueColor visual. */
  for(size_t i=0;i<color_n;i++)if(colors[i].rgb==color){XftDrawStringUtf8(xd,&colors[i].value,xf,x,y,(const FcChar8*)s,n);return;}
  XftColor col;XRenderColor rgba={(unsigned short)(((color>>16)&255)*257),(unsigned short)(((color>>8)&255)*257),(unsigned short)((color&255)*257),65535};
  if(XftColorAllocValue(d,DefaultVisual(d,screen),DefaultColormap(d,screen),&rgba,&col)){
   XftDrawStringUtf8(xd,&col,xf,x,y,(const FcChar8*)s,n);
   if(color_n<TC_COLORS){colors[color_n].rgb=color;colors[color_n++].value=col;}
   else XftColorFree(d,DefaultVisual(d,screen),DefaultColormap(d,screen),&col);
  }return;
 }
#endif
 XSetForeground(d,gc,color);Xutf8DrawString(d,buf,fs,gc,x,y,s,n);
}
void tc_repaint(void){if(mapped){XCopyArea(d,buf,w,gc,0,0,ww,hh,0,0);XFlush(d);}}
void tc_present(int raise){
 if(geometry_overflow||!previous_valid||geometry_n!=previous_n||memcmp(geometry,previous,geometry_n*sizeof(*geometry))!=0){
  if(!geometry_overflow){clear_mask();for(size_t i=0;i<geometry_n;i++)paint_shape(geometry[i]);}
  /* The default input region is already intersected with the bounding shape. */
  XShapeCombineMask(d,w,0,0,0,mask,0);
  previous_valid=!geometry_overflow;previous_n=geometry_n;memcpy(previous,geometry,geometry_n*sizeof(*geometry));
 }
 if(!mapped){XMapRaised(d,w);mapped=1;}else if(raise)XRaiseWindow(d,w);
 tc_repaint();
}
void tc_focus(void){XSetInputFocus(d,w,RevertToPointerRoot,CurrentTime);if(ic)XSetICFocus(ic);XFlush(d);}
void tc_unfocus(void){Window now;int r;XGetInputFocus(d,&now,&r);if(now==w){/* PointerRoot avoids BadWindow if previous app disappeared. */XSetInputFocus(d,PointerRoot,RevertToPointerRoot,CurrentTime);}if(ic)XUnsetICFocus(ic);XFlush(d);}
void tc_move(int x,int y){int sw=DisplayWidth(d,screen),sh=DisplayHeight(d,screen);if(x<0)x=0;if(y<0)y=0;if(x>sw-ww)x=sw-ww;if(y>sh-hh)y=sh-hh;XMoveWindow(d,w,x<0?0:x,y<0?0:y);XFlush(d);}
/* kind: 1 expose, 2 enter, 3 leave, 4 button, 5 motion, 6 release,
   7 key/text, 8 paste. Poll X and a private wake fd, not a spin loop. */
struct tc_event {int kind,x,y,rx,ry,button;unsigned long key;int len;char text[4096];};
int tc_next(int fd,int timeout,struct tc_event *o){memset(o,0,sizeof(*o));
 int queued=XPending(d);struct pollfd p[2]={{ConnectionNumber(d),POLLIN,0},{fd,POLLIN,0}};
 int r=poll(p,2,queued?0:timeout);if(r<0)return 0;
 if(p[1].revents&(POLLIN|POLLHUP|POLLERR))return -1;
 if(!queued&&r==0)return 0;
 if(!XPending(d))return 0;
 XEvent e;XNextEvent(d,&e);if(XFilterEvent(&e,None))return 0;
 switch(e.type){case Expose:if(e.xexpose.count==0)o->kind=1;break;case EnterNotify:if(e.xcrossing.mode==NotifyNormal&&e.xcrossing.detail!=NotifyInferior)o->kind=2;break;case LeaveNotify:if(e.xcrossing.mode==NotifyNormal&&e.xcrossing.detail!=NotifyInferior)o->kind=3;break;
 case ButtonPress:o->kind=4;o->x=e.xbutton.x;o->y=e.xbutton.y;o->rx=e.xbutton.x_root;o->ry=e.xbutton.y_root;o->button=e.xbutton.button;break;
 case ButtonRelease:o->kind=6;break;case FocusOut:o->kind=9;break;case MotionNotify:{/* Drop only adjacent motion events, never button releases. */
 while(XEventsQueued(d,QueuedAlready)>0){XEvent next;XPeekEvent(d,&next);if(next.type!=MotionNotify||next.xmotion.window!=w)break;XNextEvent(d,&e);}
 o->kind=5;o->rx=e.xmotion.x_root;o->ry=e.xmotion.y_root;break;}
 case KeyPress:{KeySym k=0;Status s=0;int n=ic?Xutf8LookupString(ic,&e.xkey,o->text,sizeof(o->text)-1,&k,&s):XLookupString(&e.xkey,o->text,sizeof(o->text)-1,&k,NULL);if((e.xkey.state&ControlMask)&&(k==XK_v||k==XK_V)){XConvertSelection(d,clipboard,utf8,paste,w,CurrentTime);XFlush(d);break;}o->kind=7;o->key=k;o->len=(n>0&&n<(int)sizeof(o->text))?n:0;break;}
 case SelectionNotify:{if(e.xselection.property==None)break;Atom type;int format;unsigned long n,after;unsigned char *p=NULL;if(XGetWindowProperty(d,w,paste,0,1024,True,utf8,&type,&format,&n,&after,&p)==Success&&p&&format==8){o->kind=8;o->len=n<sizeof(o->text)?(int)n:(int)sizeof(o->text)-1;memcpy(o->text,p,o->len);}if(p)XFree(p);break;}
 default:break;}return o->kind;
}

void tc_time(uint64_t ms,char *out){time_t t=(time_t)(ms/1000);struct tm tm;memset(out,0,16);if(localtime_r(&t,&tm))strftime(out,16,"%H:%M",&tm);}

void tc_set_open(int open){(void)open;}
int tc_keyboard_active(void){return 1;}
int tc_backend_ok(void){return d!=NULL;}
void tc_end_drag(void){}
void tc_shutdown(void){if(d){XCloseDisplay(d);d=NULL;}}
