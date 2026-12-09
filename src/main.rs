use std::{collections::{HashMap,VecDeque}, io::{self, Read}, os::unix::{io::AsRawFd,net::UnixStream}, sync::{Arc,Mutex,mpsc}, time::{Duration,Instant,SystemTime,UNIX_EPOCH}};
use std::os::raw::{c_char,c_int,c_ulong};
mod native;
const W:i32=390; const H:i32=480; const LIMIT:usize=768*1024;
#[repr(C)] struct Event {kind:c_int,x:c_int,y:c_int,rx:c_int,ry:c_int,button:c_int,key:c_ulong,len:c_int,text:[u8;4096]}
extern "C" {fn tc_init(w:c_int,h:c_int)->c_int;fn tc_begin()->c_int;fn tc_set_open(open:c_int);fn tc_keyboard_active()->c_int;fn tc_backend_ok()->c_int;fn tc_end_drag();fn tc_shutdown();fn tc_rect(x:c_int,y:c_int,w:c_int,h:c_int,r:c_int,color:c_ulong);fn tc_line(x1:c_int,y1:c_int,x2:c_int,y2:c_int,thickness:c_int,color:c_ulong);fn tc_text(x:c_int,y:c_int,s:*const c_char,n:c_int,color:c_ulong);fn tc_width(s:*const c_char,n:c_int)->c_int;fn tc_present(raise:c_int);fn tc_repaint();fn tc_next(fd:c_int,timeout:c_int,e:*mut Event)->c_int;fn tc_focus();fn tc_unfocus();fn tc_move(x:c_int,y:c_int);fn tc_time(ms:u64,buf:*mut c_char);}
#[derive(Clone,Default,PartialEq)] struct Message {id:String,author:String,text:String,mine:bool,time:u64}
#[derive(Clone,Default,PartialEq)] struct Chat {id:String,title:String,unread:usize,loaded:bool,messages:Vec<Message>}
#[derive(Clone,Default,PartialEq)] struct Snapshot {session:String,notice:String,notice_chat:String,chats:Vec<Chat>}
struct Command {id:u64,session:String,action:String,chat:String,text:String,created:Instant}
struct Bus {snapshot:Arc<Snapshot>,last:Option<Instant>,queue:VecDeque<Command>,acks:VecDeque<(u64,bool,String)>,next:u64,signal:Option<mpsc::Sender<()>>,closed:bool}
impl Bus {fn new()->Self{Self{snapshot:Arc::default(),last:None,queue:VecDeque::new(),acks:VecDeque::new(),next:(SystemTime::now().duration_since(UNIX_EPOCH).unwrap_or_default().as_millis() as u64)*65536+(std::process::id() as u64&65535),signal:None,closed:false}}}
fn decode(s:&str)->Option<String>{let b=s.as_bytes();let mut out=Vec::with_capacity(b.len());let mut i=0;while i<b.len(){if b[i]==b'%' {if i+2>=b.len(){return None}let a=(b[i+1] as char).to_digit(16)?;let c=(b[i+2] as char).to_digit(16)?;out.push((a*16+c) as u8);i+=3;}else{out.push(b[i]);i+=1;}}String::from_utf8(out).ok()}
fn enc(s:&str)->String{let mut o=String::new();for b in s.bytes(){if b.is_ascii_alphanumeric()||b"-_.~".contains(&b){o.push(b as char)}else{use std::fmt::Write;let _=write!(o,"%{:02X}",b);}}o}
fn parse(body:&str)->Option<(Snapshot,Option<(u64,bool,String)>)>{let mut snap=Snapshot::default();let mut ack=None;let mut total=0;let mut lines=body.lines();let first:Vec<_>=lines.next()?.split('\t').collect();if first.len()!=4||first[0]!="S"{return None}snap.session=decode(first[1])?;snap.notice=decode(first[2])?;snap.notice_chat=decode(first[3])?;if snap.session.len()>150{return None}for line in lines{let f:Vec<_>=line.split('\t').collect();match f.as_slice(){["C",id,title,unread,loaded] if snap.chats.len()<256=>{let id=decode(id)?;if id.len()>512||snap.chats.iter().any(|c|c.id==id){return None}snap.chats.push(Chat{id,title:decode(title)?.chars().take(150).collect(),unread:unread.parse().ok()?,loaded:*loaded=="1",messages:Vec::new()});},["M",chat,id,author,text,mine,time] if total<600=>{let chat=decode(chat)?;if let Some(c)=snap.chats.iter_mut().find(|c|c.id==chat){let id=decode(id)?;if c.messages.len()<100&&!c.messages.iter().any(|m|m.id==id){c.messages.push(Message{id,author:decode(author)?.chars().take(150).collect(),text:decode(text)?.chars().take(4096).collect(),mine:*mine=="1",time:time.parse().ok()?});total+=1;}}},["R",id,ok,msg]=>{ack=Some((id.parse().ok()?,*ok=="1",decode(msg)?));},_=>return None}}Some((snap,ack))}
const WHITE:c_ulong=0xEDF2F8;
const MUTED:c_ulong=0xA1B0C1;
const BG:c_ulong=0x202936;
const BLUE:c_ulong=0x325EAC;
const SURFACE:c_ulong=0x151D29;
const EDGE:c_ulong=0x344354;
const FIELD:c_ulong=0x283544;
const ACCENT:c_ulong=0x91B6FF;
const GREEN:c_ulong=0x5DD2A0;
const INSET:i32=8;
const RIGHT:i32=W-INSET;
const FOOT:i32=H-47;
const ICON:i32=30;
const GAP:i32=5;
const LABEL_W:i32=RIGHT-INSET-3*(ICON+GAP);
const SIDEBAR_X:i32=RIGHT-46;
fn rect(x:i32,y:i32,w:i32,h:i32,r:i32,c:c_ulong){unsafe{tc_rect(x,y,w,h,r,c)}}fn text(x:i32,y:i32,s:&str,c:c_ulong){unsafe{tc_text(x,y,s.as_ptr() as *const c_char,s.len() as i32,c)}}fn width(s:&str)->i32{unsafe{tc_width(s.as_ptr() as *const c_char,s.len() as i32)}}
// Width is measured by the actual font backend. Search only UTF-8 boundaries.
fn fit_prefix(s:&str,max:i32)->usize {
 if s.is_empty()||max<=0{return 0}
 let ends:Vec<usize>=s.char_indices().map(|(i,_)|i).chain(std::iter::once(s.len())).collect();
 // Probe exponentially, so a long message does not load/measure all its glyphs.
 let last=ends.len()-1;let(mut lo,mut hi)=(0,1.min(last));
 loop {if width(&s[..ends[hi]])>max{break}lo=hi;if hi==last{return s.len()}hi=(hi*2).min(last);}
 while lo+1<hi {let mid=(lo+hi)/2;if width(&s[..ends[mid]])<=max{lo=mid}else{hi=mid}}
 ends[lo]
}
fn clip(s:&str,max:i32)->String {
 let clean:String=s.chars().filter(|c|!c.is_control()).collect();
 if fit_prefix(&clean,max)==clean.len(){return clean}
 let ellipsis="…";let room=max-width(ellipsis);if room<0{return String::new()}
 let n=fit_prefix(&clean,room);let mut out=clean[..n].to_owned();out.push_str(ellipsis);out
}
fn line(x1:i32,y1:i32,x2:i32,y2:i32,c:c_ulong){unsafe{tc_line(x1,y1,x2,y2,2,c)}}
fn center(x:i32,y:i32,w:i32,h:i32,s:&str,c:c_ulong){let s=clip(s,w-8);text(x+(w-width(&s))/2,y+h/2+5,&s,c);}
#[derive(Clone,Copy)] enum Glyph{Expand,Collapse,Pin,Close,Send,History,More}
fn glyph(x:i32,y:i32,g:Glyph,c:c_ulong){match g{
 Glyph::Expand=>{line(x-5,y+2,x,y-3,c);line(x,y-3,x+5,y+2,c);},
 Glyph::Collapse=>{line(x-5,y-2,x,y+3,c);line(x,y+3,x+5,y-2,c);},
 Glyph::Close=>{line(x-4,y-4,x+4,y+4,c);line(x+4,y-4,x-4,y+4,c);},
 Glyph::Pin=>{line(x-4,y-5,x+4,y-5,c);line(x-3,y-5,x-3,y,c);line(x+3,y-5,x+3,y,c);line(x-5,y,x+5,y,c);line(x,y,x,y+6,c);},
 Glyph::Send=>{line(x-7,y+6,x+7,y-6,c);line(x-7,y-5,x+7,y-6,c);line(x+7,y-6,x+4,y+7,c);line(x-7,y-5,x-2,y,c);line(x-2,y,x+4,y+7,c);},
 Glyph::History=>{line(x,y+5,x,y-5,c);line(x-4,y-1,x,y-5,c);line(x,y-5,x+4,y-1,c);},
 Glyph::More=>{line(x-5,y-2,x,y+3,c);line(x,y+3,x+5,y-2,c);},
}}

fn wrap(s:&str,max:i32,limit:usize)->Vec<String>{
 let clean:String=s.chars().filter(|c|*c=='\n'||!c.is_control()).collect();
 let mut lines=Vec::new();let mut paragraphs=clean.split('\n').peekable();
 while let Some(mut part)=paragraphs.next(){
  loop {
   let mut n=fit_prefix(part,max);
   if n==0&&!part.is_empty(){n=part.chars().next().unwrap().len_utf8();}
   lines.push(part[..n].to_owned());part=&part[n..];
   if lines.len()>=limit {
    if !part.is_empty()||paragraphs.peek().is_some(){if let Some(last)=lines.last_mut(){let n=fit_prefix(last,max-width("…"));last.truncate(n);last.push('…');}}
    return lines;
   }
   if part.is_empty(){break}
  }
 }
 lines
}
#[derive(Clone)] enum Hit {Toggle,Pin,Close,Input,Send,Older,Chat(String),Drag,More}
struct Ui {snap:Arc<Snapshot>,online:bool,active:String,notice:String,hover:bool,pin:bool,open:bool,focus:bool,deadline:Instant,draft:String,drafts:HashMap<String,String>,pending:Option<(u64,Instant)>,status:String,scroll:usize,tab_offset:usize,hits:Vec<(i32,i32,i32,i32,Hit)>,drag:Option<(i32,i32)>,last_loaded:String}
impl Ui {fn new()->Self{let now=Instant::now();Self{snap:Arc::default(),online:false,active:String::new(),notice:String::new(),hover:false,pin:false,open:false,focus:false,deadline:now,draft:String::new(),drafts:HashMap::new(),pending:None,status:String::new(),scroll:0,tab_offset:0,hits:vec![],drag:None,last_loaded:String::new()}}
fn hit(&mut self,x:i32,y:i32,w:i32,h:i32,k:Hit){self.hits.push((x,y,w,h,k));}
fn button(&mut self,x:i32,y:i32,w:i32,h:i32,s:&str,k:Hit,c:c_ulong){rect(x,y,w,h,9,c);center(x,y,w,h,s,WHITE);self.hit(x,y,w,h,k);}
fn icon(&mut self,x:i32,y:i32,w:i32,h:i32,g:Glyph,k:Hit,bg:c_ulong,fg:c_ulong){rect(x,y,w,h,9,bg);glyph(x+w/2,y+h/2,g,fg);self.hit(x,y,w,h,k);}
fn show(&mut self){self.open=true;self.deadline=Instant::now()+Duration::from_secs(9);}
fn selected(&self)->Option<&Chat>{self.snap.chats.iter().find(|c|c.id==self.active)}
fn enqueue(&mut self,bus:&Arc<Mutex<Bus>>,action:&str,body:String){if !self.online||self.active.is_empty(){return}let mut b=bus.lock().unwrap();if b.snapshot.session!=self.snap.session||b.queue.len()>8{return}if action=="send"&&self.pending.is_some(){return}let id=b.next;b.next+=1;b.queue.push_back(Command{id,session:self.snap.session.clone(),action:action.into(),chat:self.active.clone(),text:body,created:Instant::now()});if let Some(signal)=&b.signal{let _=signal.send(());}if action=="send"{self.pending=Some((id,Instant::now()));self.status="Отправка…".into();}}
fn choose(&mut self,id:String,bus:&Arc<Mutex<Bus>>){if self.pending.is_some(){return}if self.active!=id{self.drafts.insert(self.active.clone(),std::mem::take(&mut self.draft));self.active=id;self.draft=self.drafts.remove(&self.active).unwrap_or_default();self.scroll=0;}self.show();self.ensure_history(bus);}
fn ensure_history(&mut self,bus:&Arc<Mutex<Bus>>){if self.open&&self.online&&self.selected().map_or(false,|c|!c.loaded)&&self.last_loaded!=self.active{self.last_loaded=self.active.clone();self.enqueue(bus,"history",String::new());}}
fn sync(&mut self,bus:&Arc<Mutex<Bus>>)->bool{let old_title=self.selected().map(|c|c.title.clone());let old_active=self.active.clone();let was_open=self.open;let (snap,online,acks)={let mut b=bus.lock().unwrap();let on=b.last.is_some();(b.snapshot.clone(),on,std::mem::take(&mut b.acks))};let old_online=self.online;let updated=!Arc::ptr_eq(&self.snap,&snap)||!acks.is_empty();self.online=online;if self.snap.session!=snap.session{self.active.clear();self.draft.clear();self.drafts.clear();self.pending=None;self.last_loaded.clear();self.notice=snap.notice.clone();self.scroll=0;}self.snap=snap;if !online{self.active.clear();self.draft.clear();self.drafts.clear();self.pending=None;self.last_loaded.clear();if old_online{self.status="TrueConf отключён".into();}}
if !self.snap.chats.iter().any(|c|c.id==self.active){self.active=self.snap.chats.first().map(|c|c.id.clone()).unwrap_or_default();self.scroll=0;}
let changed=online&&!self.snap.notice.is_empty()&&self.snap.notice!=self.notice; if changed{self.notice=self.snap.notice.clone();if self.draft.is_empty()&&self.pending.is_none(){let next=self.snap.notice_chat.clone();if self.snap.chats.iter().any(|c|c.id==next){self.drafts.insert(self.active.clone(),std::mem::take(&mut self.draft));self.active=next;self.draft=self.drafts.remove(&self.active).unwrap_or_default();self.scroll=0;}}else if let Some(c)=self.snap.chats.iter().find(|c|c.id==self.snap.notice_chat){self.status=format!("Новое сообщение: {}",c.title);}self.show();}for (id,ok,msg) in acks{if self.pending.as_ref().map(|p|p.0)==Some(id){self.pending=None;if ok{self.draft.clear();self.status="Отправлено".into();}else{self.status=msg;}}else if !ok{self.status=msg;}}self.ensure_history(bus);changed||old_online!=online||((was_open||self.open)&&updated)||old_active!=self.active||old_title.as_deref()!=self.selected().map(|c|c.title.as_str())}
fn draw(&mut self,raise:bool){
 self.hits.clear();
 unsafe{tc_set_open(self.open as i32);if tc_begin()==0{return;}}
 let label=if self.online{self.selected().map(|c|c.title.clone()).unwrap_or_else(||"Нет чатов".into())}else{"TrueConf: нет связи".into()};
 // The toolbar never moves on hover. All other elements grow upwards from it.
 rect(INSET,FOOT,RIGHT-INSET,39,13,EDGE);
 rect(INSET+1,FOOT+1,RIGHT-INSET-2,37,12,SURFACE);
 rect(INSET+12,FOOT+15,8,8,4,if self.online{GREEN}else{MUTED});
 text(INSET+28,FOOT+25,&clip(&label,LABEL_W-34),WHITE);
 self.hit(INSET,FOOT,LABEL_W,39,Hit::Drag);
 let ix=INSET+LABEL_W;let iy=FOOT+4;
 self.icon(ix,iy,ICON,ICON,if self.open{Glyph::Collapse}else{Glyph::Expand},Hit::Toggle,BG,MUTED);
 self.icon(ix+ICON+GAP,iy,ICON,ICON,Glyph::Pin,Hit::Pin,if self.pin{BLUE}else{BG},if self.pin{WHITE}else{MUTED});
 self.icon(ix+2*(ICON+GAP),iy,ICON,ICON,Glyph::Close,Hit::Close,BG,MUTED);
 if self.open{
  let sidebar=self.snap.chats.len()>1;
  let right=if sidebar{SIDEBAR_X-7}else{RIGHT};
  let body_w=right-INSET;
  let compose_y=FOOT-48;
  // Composer and toolbar are separated by a small, consistent gap.
  let send_w=38;let field_w=body_w-send_w-6;
  rect(INSET,compose_y,field_w,41,12,if self.focus{ACCENT}else{EDGE});
  rect(INSET+1,compose_y+1,field_w-2,39,11,FIELD);
  let placeholder=if self.online&&self.selected().is_some(){"Написать сообщение…"}else{"Ожидание чата…"};
  let shown=if self.draft.is_empty(){clip(placeholder,field_w-24)}else{
   let available=field_w-24;
   let ends:Vec<usize>=self.draft.char_indices().map(|(i,_)|i).chain(std::iter::once(self.draft.len())).collect();
   let last=ends.len()-1;let(mut lo,mut hi)=(0,1.min(last));
   while hi<last&&width(&self.draft[ends[last-hi]..])<=available{lo=hi;hi=(hi*2).min(last);}
   if width(&self.draft[ends[last-hi]..])<=available{lo=hi;}else{while lo+1<hi{let mid=(lo+hi)/2;if width(&self.draft[ends[last-mid]..])<=available{lo=mid}else{hi=mid}}}
   self.draft[ends[last-lo]..].to_owned()
  };
  text(INSET+12,compose_y+26,&shown,if self.draft.is_empty(){MUTED}else{WHITE});
  if self.focus&&self.pending.is_none(){let cursor=if self.draft.is_empty(){INSET+12}else{INSET+12+width(&shown)};line(cursor,compose_y+12,cursor,compose_y+29,ACCENT);}
  self.hit(INSET,compose_y,field_w,41,Hit::Input);
  let can_send=self.online&&self.selected().is_some()&&self.pending.is_none()&&!self.draft.trim().is_empty();
  self.icon(right-send_w,compose_y,send_w,41,Glyph::Send,Hit::Send,if can_send{BLUE}else{BG},if can_send{WHITE}else{MUTED});
  let mut y=compose_y-7;
  if !self.status.is_empty(){let h=26; y-=h;rect(INSET,y,body_w,h,9,BG);text(INSET+10,y+18,&clip(&self.status,body_w-20),MUTED);y-=6;}
  let mut has_chat=false;
  // No fixed blank message area: position the newest message just above input.
  if let Some(c)=self.selected(){
   has_chat=true;
   let end=c.messages.len().saturating_sub(self.scroll);
   for m in c.messages[..end].iter().rev(){
    let max_bw=body_w-28;
    let lines=wrap(&m.text,max_bw-24,7);
    let author=clip(if m.mine{"Вы"}else{&m.author},max_bw-24);
    let mut stamp=String::new();
    if m.time>0{let mut b=[0u8;16];unsafe{tc_time(m.time,b.as_mut_ptr() as *mut c_char)};stamp=std::str::from_utf8(&b[..5]).unwrap_or("").trim_matches('\0').to_owned();}
    let h=32+lines.len() as i32*19+if stamp.is_empty(){0}else{17};
    if y-h<40{break}
    let bw=(lines.iter().map(|l|width(l)).max().unwrap_or(0).max(width(&author)).max(width(&stamp))+24).max(102).min(max_bw);
    y-=h;let x=if m.mine{right-bw}else{INSET};
    let fill=if m.mine{BLUE}else{BG};
    rect(x,y,bw,h,13,fill);
    text(x+12,y+17,&author,if m.mine{0xD6E4FF}else{ACCENT});
    for (i,l) in lines.iter().enumerate(){text(x+12,y+36+i as i32*19,&clip(l,bw-24),WHITE);}
    if !stamp.is_empty(){text(x+bw-width(&stamp)-12,y+h-8,&stamp,if m.mine{0xD6E4FF}else{MUTED});}
    y-=7;
   }
   if c.messages.is_empty(){
    y-=49;rect(INSET,y,body_w,49,12,BG);
    center(INSET,y+1,body_w,47,if c.loaded{"Пока нет сообщений"}else{"Загрузка истории…"},MUTED);y-=7;
   }
  }else{
   y-=49;rect(INSET,y,body_w,49,12,BG);
   center(INSET,y+1,body_w,47,if self.online{"Нет доступных чатов"}else{"Подключение к TrueConf…"},MUTED);y-=7;
  }
  if has_chat{
   let hy=y-28;let hw=126;
   rect(INSET,hy,hw,28,9,BG);glyph(INSET+15,hy+14,Glyph::History,MUTED);text(INSET+29,hy+19,"История",WHITE);self.hit(INSET,hy,hw,28,Hit::Older);
  }
  if sidebar{
   // A narrow list, bottom-aligned instead of floating at the top of the desktop.
   let count=self.snap.chats.len();let offset=self.tab_offset.min(count.saturating_sub(1));
   let tabs:Vec<_>=self.snap.chats.iter().skip(offset).take(6).map(|c|{
    let initials=c.title.split_whitespace().take(2).filter_map(|s|s.chars().next()).collect::<String>().to_uppercase();
    (c.id.clone(),if initials.is_empty(){"?".into()}else{initials},c.unread)
   }).collect();
   let more=count>6;let rail_h=tabs.len() as i32*39+if more{32}else{0};
   let top=FOOT-7-rail_h;
   rect(SIDEBAR_X,top,46,rail_h,12,SURFACE);
   for (i,(id,label,unread)) in tabs.into_iter().enumerate(){
    let ty=top+3+i as i32*39;let active=id==self.active;
    self.button(SIDEBAR_X+3,ty,40,33,&label,Hit::Chat(id),if active{BLUE}else{BG});
    if unread>0{rect(RIGHT-10,ty+1,7,7,3,GREEN);}
   }
   if more{self.icon(SIDEBAR_X+3,FOOT-36,40,25,Glyph::More,Hit::More,BG,MUTED);}
  }
 }
 unsafe{tc_present(raise as i32)}
}
fn send(&mut self,bus:&Arc<Mutex<Bus>>){if self.pending.is_none()&&!self.draft.trim().is_empty(){let body=self.draft.trim().to_owned();self.enqueue(bus,"send",body);}}
fn input(&mut self,s:&str){if self.pending.is_some(){return}for c in s.chars().filter(|c|!c.is_control()){if self.draft.len()+c.len_utf8()<=4096{self.draft.push(c);}}}
}
struct BackendGuard;
impl Drop for BackendGuard {fn drop(&mut self){unsafe{tc_shutdown()}}}
fn main()->io::Result<()> {let args:Vec<String>=std::env::args().collect();if args.iter().any(|a|a=="--install"){return native::install()}let demo=args.iter().any(|a|a=="--demo");if !demo&&args.get(1).map(String::as_str)!=Some(native::expected_origin().as_str()){return Err(io::Error::new(io::ErrorKind::PermissionDenied,"Launch via the registered browser extension, or use --demo / --install"))}let bus=Arc::new(Mutex::new(Bus::new()));let (mut rx,tx)=UnixStream::pair()?;rx.set_nonblocking(true)?;if demo{let mut b=bus.lock().unwrap();b.last=Some(Instant::now());b.snapshot=Arc::new(Snapshot{session:"demo".into(),notice:String::new(),notice_chat:String::new(),chats:vec![Chat{id:"1".into(),title:"Общий чат".into(),loaded:true,messages:vec![Message{id:"1".into(),author:"Анна".into(),text:"Проверка русского текста".into(),mine:false,time:0}],..Chat::default()},Chat{id:"2".into(),title:"Группа".into(),loaded:true,..Chat::default()}]});}
let _guard=BackendGuard;
 if unsafe{tc_init(W,H)}==0{return Err(io::Error::new(io::ErrorKind::Other,"Unable to initialize selected graphical backend (see stderr)"))}
 let mut ui=Ui::new();ui.sync(&bus);ui.draw(true);
 if unsafe{tc_backend_ok()}==0{return Err(io::Error::new(io::ErrorKind::Other,"Failed to draw initial frame"));}
 if !demo{native::start(bus.clone(),tx)?;}
 loop {
  if !demo&&bus.lock().unwrap().closed{break}
  // In the default low-latency mode there are no animation frames. Wake only for an
  // event, the dismissal deadline, or a pending-send timeout.
  let now=Instant::now();
  let mut wait:Option<Duration>=None;
  if ui.open&&!ui.hover&&!ui.pin&&!ui.focus&&ui.draft.is_empty(){wait=Some(ui.deadline.saturating_duration_since(now));}
  if let Some((_,started))=ui.pending{let remaining=Duration::from_secs(35).saturating_sub(started.elapsed());wait=Some(wait.map_or(remaining,|w|w.min(remaining)));}
  let timeout=wait.map_or(-1,|d|if d.is_zero(){0}else{d.as_millis().max(1).min(i32::MAX as u128) as i32});
  let mut ev:Event=unsafe{std::mem::zeroed()};
  let kind=unsafe{tc_next(rx.as_raw_fd(),timeout,&mut ev)};
  if kind == -2 {return Err(io::Error::new(io::ErrorKind::BrokenPipe,"Wayland connection lost or backend failure"));}
  let mut redraw=false;let mut raise=false;let mut expose=false;
  if kind==-1 {
   let mut buf=[0;512];while let Ok(n)=rx.read(&mut buf){if n==0{break}}
   let was_open=ui.open;let old_notice=ui.notice.clone();
   redraw=ui.sync(&bus);raise=(!was_open&&ui.open)||(!ui.notice.is_empty()&&ui.notice!=old_notice);
  }else{match kind{
   1=>{if cfg!(feature="wayland"){redraw=true;}else{expose=true;}},
   2=>{let was_open=ui.open;ui.hover=true;ui.show();ui.ensure_history(&bus);redraw=!was_open;raise=!was_open;},
   3=>{ui.hover=false;if ui.focus&&unsafe{tc_keyboard_active()}==0{ui.focus=false;redraw=true;}ui.deadline=Instant::now()+Duration::from_secs(9);},
   4=>{
    if ev.button==4||ev.button==5{
     let old=(ui.scroll,ui.tab_offset);
     if ui.snap.chats.len()>1&&ev.x>=SIDEBAR_X&&ev.y<FOOT{
      if ev.button==4{ui.tab_offset=ui.tab_offset.saturating_sub(1)}else{ui.tab_offset=(ui.tab_offset+1).min(ui.snap.chats.len().saturating_sub(1));}
     }else if ev.button==4{ui.scroll=(ui.scroll+1).min(ui.selected().map_or(0,|c|c.messages.len().saturating_sub(1)));}else{ui.scroll=ui.scroll.saturating_sub(1);}
     redraw=old!=(ui.scroll,ui.tab_offset);
    }else if ev.button==1{
     let h=ui.hits.iter().rev().find(|(x,y,w,h,_)|ev.x>=*x&&ev.x<*x+*w&&ev.y>=*y&&ev.y<*y+*h).map(|p|p.4.clone());
     redraw=h.is_some();match h{
      Some(Hit::Close)=>break,
      Some(Hit::Toggle)=>{ui.open=!ui.open;if !ui.open{ui.focus=false;unsafe{tc_unfocus()}}else{ui.show();ui.ensure_history(&bus);raise=true;}},
      Some(Hit::Pin)=>{ui.pin=!ui.pin;ui.show();},
      Some(Hit::Input)=>{if !ui.focus{ui.focus=true;unsafe{tc_focus()};}else{redraw=false;}},
      Some(Hit::Send)=>ui.send(&bus),Some(Hit::Older)=>ui.enqueue(&bus,"older",String::new()),Some(Hit::Chat(id))=>ui.choose(id,&bus),
      Some(Hit::Drag)=>{ui.drag=Some((ev.x,ev.y));redraw=!ui.open;ui.show();},
      Some(Hit::More)=>{ui.tab_offset=(ui.tab_offset+6)%ui.snap.chats.len().max(1);},None=>{}
     }
    }
   },
   5=>{if let Some((x,y))=ui.drag{unsafe{tc_move(ev.rx-x,ev.ry-y)}}},6=>{if ui.drag.take().is_some(){unsafe{tc_end_drag()}}},
   9=>{redraw=ui.focus;ui.focus=false;},
   7 if ui.focus=>{match ev.key{0xff1b=>{ui.focus=false;if cfg!(feature="wayland"){ui.open=false;}unsafe{tc_unfocus()}},0xff0d|0xff8d=>ui.send(&bus),0xff08=>{if ui.pending.is_none(){ui.draft.pop();}},_=>{if let Ok(s)=std::str::from_utf8(&ev.text[..ev.len.max(0).min(4096) as usize]){ui.input(s);}}}redraw=true;},
   8 if ui.focus=>{let b=&ev.text[..ev.len.max(0).min(4096) as usize];match std::str::from_utf8(b){Ok(s)=>ui.input(s),Err(e) if e.error_len().is_none()=>{if let Ok(s)=std::str::from_utf8(&b[..e.valid_up_to()]){ui.input(s);}},_=>{}}redraw=true;},_=>{}
  }}
  if ui.pending.as_ref().map_or(false,|p|p.1.elapsed()>=Duration::from_secs(35)){ui.pending=None;ui.status="Нет подтверждения; проверьте чат перед повтором".into();redraw=true;}
  if ui.open&&!ui.hover&&!ui.pin&&!ui.focus&&ui.draft.is_empty()&&Instant::now()>=ui.deadline{ui.open=false;redraw=true;}
  if redraw{ui.draw(raise);}else if expose{unsafe{tc_repaint()};}
 }
 Ok(())
}
