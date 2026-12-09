(() => {
'use strict';
if(location.origin!=='https://as10.trueconf.rt.ru'||window!==top)return;
const W=window, CFG={maxText:4096,historyPage:30,maxPerChat:80,maxTotal:240};
const uid=()=>Array.from(crypto.getRandomValues(new Uint32Array(4)),x=>x.toString(36)).join('-');
const TAB=uid(),log=(...a)=>console.debug('[TC desktop]',...a),errorText=e=>String(e?.message||e||'TrueConf отклонил операцию');
let req=null,ctx=null,owner=null,connecting=false,processing=false,lastRefresh=0,notice=null;
const records=new Map(),unsub=[],inflight=new Map();
let timer=null,ack=null,stopped=true,dirty=true,poll=null,enabled=false,hidden=false;
const emit=(kind,body)=>window.postMessage({channel:'tc-desktop-v3-page',kind,body},location.origin);
    function getContext(){try{if(!req){const chunks=W.webpackChunk_tc_server_webrtc_client;if(!Array.isArray(chunks))return null;chunks.push([['tc_chat_ui_'+uid()],{},r=>{req=r;}]);}if(!req?.m?.[50429]||!req.m[99366]||!req.m[4558])return null;const state=req(50429).A,store=req(4558).A({ChatCore:req(99366).i})();if(!state?.client||state.reconnectScreen||!store?.chatManager||(!state.isChatMode&&!state.callState?.conference))return null;return {state,store,manager:store.chatManager,client:state.client,call:state.callState?.conference};}catch(e){log('SDK not ready',errorText(e));return null;}}
function live(){return !stopped&&!!owner&&!!ctx&&ctx.state.client===ctx.client&&!ctx.state.reconnectScreen&&ctx.store.chatManager===ctx.manager&&(ctx.state.isChatMode||ctx.state.callState?.conference===ctx.call);}
    function plain(raw){return String(raw??'').replace(new RegExp('<br\\s*/?\\s*>','gi'),'\n').replace(new RegExp('<[^>]*>','g'),'').replace(new RegExp('&(?:amp|lt|gt|quot|apos|nbsp|#39);','g'),x=>({'&amp;':'&','&lt;':'<','&gt;':'>','&quot;':'"','&apos;':"'",'&nbsp;':' ','&#39;':"'"})[x]).slice(0,CFG.maxText);}
    function normalized(m){try{if(!m||m.isRemoved?.())return null;const id=m.getId?.();if(id==null)return null;const author=m.getAuthor?.();let raw=m.getText?.();if(raw==null&&m.getOriginalMessage){const orig=m.getOriginalMessage();raw=orig?.getText?.();}if(raw==null&&m.getFileName)raw='📎 '+m.getFileName();if(raw==null)return null;let time=Number(m.getCreateTime?.()||Date.now());if(time>0&&time<1e12)time*=1000;if(!Number.isFinite(time))time=Date.now();return {id:String(id),author:String(author?.getDisplayName?.()||author?.displayName||'Участник').slice(0,150),text:plain(raw),time,mine:!!m.isMy?.(),edited:!!m.isEdited?.()};}catch{return null;}}
    function title(chat){try{const t=req(86296).A(chat);if(t)return String(t).slice(0,150);}catch{}try{return String(chat.getChatTitle?.()||'Чат').slice(0,150);}catch{return 'Чат';}}
    function ensure(chat){if(!chat||chat.isChatRemoved?.())return null;const id=String(chat.getChatId());if(!id)return null;let item=records.get(id);if(!item){item={id,chat,title:title(chat),messages:[],latest:null,loaded:false,end:false,rev:0,unread:0};records.set(id,item);}item.chat=chat;item.title=title(chat);return item;}
    function merge(item,msgs){const map=new Map(item.messages.map(m=>[m.id,m]));let changed=false;for(const m of msgs){if(!m)continue;const old=map.get(m.id);if(!old||JSON.stringify(old)!==JSON.stringify(m)){map.set(m.id,m);changed=true;}}if(!changed)return;item.messages=[...map.values()].sort((a,b)=>a.time-b.time||a.id.localeCompare(b.id)).slice(-CFG.maxPerChat);item.latest=item.messages.at(-1)||null;item.rev++;}
    function prune(){let n=[...records.values()].reduce((s,c)=>s+c.messages.length,0);if(n<=CFG.maxTotal)return;const sorted=[...records.values()].sort((a,b)=>(a.latest?.time||0)-(b.latest?.time||0));for(const c of sorted){if(n<=CFG.maxTotal)break;const remove=Math.min(n-CFG.maxTotal,Math.max(0,c.messages.length-1));if(remove){c.messages.splice(0,remove);n-=remove;c.end=false;c.rev++;}}}
    function publish(){if(!live())return;prune();dirty=true;schedule();}
    function seed(list){for(const chat of list||[]){const c=ensure(chat);if(!c)continue;try{const m=normalized(chat.getLastMessage?.());if(m)merge(c,[m]);}catch{}}}
    async function refresh(){if(!live())throw new Error('TrueConf отключён');const oldCtx=ctx;const list=await oldCtx.manager.getChatList();if(!live()||ctx!==oldCtx)throw new Error('Сессия изменилась');seed(list);seed(oldCtx.store.allChats);seed([oldCtx.store.selectedChat]);for(const [id,c] of records)if(c.chat.isChatRemoved?.()){records.delete(id);if(notice?.chatId===id)notice=null;}lastRefresh=Date.now();publish();}
    function listen(event,fn){const manager=ctx.manager;manager.addEventListener(event,fn);unsub.push(()=>manager.removeEventListener(event,fn));}
    function watch(){
      listen('message',({chat,message}={})=>{if(!live())return;const c=ensure(chat),m=normalized(message);if(!c||!m)return;const exists=c.messages.some(x=>x.id===m.id);merge(c,[m]);if(!exists&&!m.mine){c.unread++;notice={key:c.id+':'+m.id,chatId:c.id,received:Date.now()};}publish();});
      listen('messageEdited',({chat,message}={})=>{if(!live())return;const c=records.get(String(chat?.getChatId?.())),m=normalized(message);if(c&&m&&c.messages.some(x=>x.id===m.id)){merge(c,[m]);publish();}});
      listen('messageRemoved',({chat,message}={})=>{if(!live())return;const c=records.get(String(chat?.getChatId?.()));if(!c)return;const id=String(message?.getId?.());c.messages=c.messages.filter(x=>x.id!==id);c.latest=c.messages.at(-1)||null;c.rev++;if(notice?.key===c.id+':'+id)notice=null;publish();});
      listen('clearChatHistory',({chat}={})=>{if(!live())return;const c=records.get(String(chat?.getChatId?.()));if(!c)return;c.messages=[];c.latest=null;c.loaded=false;c.end=false;c.unread=0;c.rev++;if(notice?.chatId===c.id)notice=null;publish();});
      listen('chatAdded',({chat}={})=>{if(live()&&chat){seed([chat]);publish();}});
      listen('messageRead',({chat}={})=>{if(!live())return;const c=records.get(String(chat?.getChatId?.()));if(c){c.unread=Math.max(0,c.unread-1);publish();}});
    }
    async function load(id,older,force){if(!live())throw new Error('TrueConf отключён');const c=records.get(id);if(!c||c.chat.isChatRemoved?.())throw new Error('Чат недоступен');if(!older&&!force&&c.loaded)return 0;if(older&&(c.end||c.messages.length>=CFG.maxPerChat))return 0;if(inflight.has(id))return inflight.get(id);const oldCtx=ctx;const job=(async()=>{const cursor=older?c.messages[0]?.id:undefined;const iterator=c.chat.getChatHistory().createBackwardMessageIterator(cursor);const messages=[];let inspected=0,ended=true;for await(const m of iterator){if(!live()||ctx!==oldCtx)throw new Error('Сессия изменилась');const n=normalized(m);if(n)messages.push(n);if(++inspected>=150||messages.length>=CFG.historyPage){ended=false;break;}}if(!live()||ctx!==oldCtx)throw new Error('Сессия изменилась');merge(c,messages);c.loaded=true;if(older||!c.end)c.end=ended;c.rev++;publish();return messages.length;})();inflight.set(id,job);try{return await job;}finally{inflight.delete(id);}}
    async function sendChat(id,text){if(!live())throw new Error('TrueConf отключён');const c=records.get(id);if(!c||c.chat.isChatRemoved?.()||String(c.chat.getChatId())!==id)throw new Error('Выбранный чат больше недоступен');text=String(text||'').trim();if(!text||text.length>CFG.maxText)throw new Error('Недопустимый текст');const oldCtx=ctx;const safe=req(25993).A(text.replaceAll('&','&amp;'),true);if(!live()||ctx!==oldCtx||records.get(id)!==c)throw new Error('Чат изменился');
      // Same SDK method used by TrueConf's own store; it checks chat permissions before sending. No fallback to a different chat.
      const message=await c.chat.sendTextMessage(safe);if(!message||message.getId?.()==null)throw new Error('Отправка не подтверждена');if(live()&&ctx===oldCtx){const m=normalized(message);if(m)merge(c,[m]);
      // Do not synthesize a second message event in TrueConf's native UI.
      // The returned message updates only this overlay; normal server events remain untouched.
      publish();}return true;}

  const encode=v=>encodeURIComponent(String(v??''));
  function snapshot(){
    const lines=[['S',encode(owner),encode(notice?.key),encode(notice?.chatId)].join('\t')];
    const msgs=[];let size=lines[0].length;
    for(const c of records.values()){
      if(lines.length>256)break;
      const meta=ctx.state.allChats?.[c.id];
      const row=['C',encode(c.id),encode(c.title),Math.max(c.unread,meta?.unreadMessagesIds?.length||0),c.loaded?'1':'0'].join('\t');lines.push(row);size+=row.length+1;
      for(const m of c.messages.slice(-CFG.maxPerChat))msgs.push({c,m});
    }
    if(ack){const row=['R',ack.id,ack.ok?'1':'0',encode(ack.error||'')].join('\t');lines.push(row);size+=row.length+1;}
    // Prioritize most recent messages if the bounded local transport is full.
    const kept=[];msgs.sort((a,b)=>b.m.time-a.m.time);
    for(const {c,m} of msgs){const row=['M',encode(c.id),encode(m.id),encode(m.author),encode(m.text),m.mine?'1':'0',Math.round(m.time)].join('\t');if(size+row.length+1>700000)continue;kept.push({row,time:m.time});size+=row.length+1;}
    kept.sort((a,b)=>a.time-b.time);return lines.concat(kept.map(x=>x.row)).join('\n');
  }
function schedule(){if(timer||stopped)return;timer=setTimeout(()=>{timer=null;flush();},100);}
function flush(){if(!live()||!dirty)return;dirty=false;try{emit('snapshot',snapshot());ack=null;}catch(e){dirty=true;log(errorText(e));}}
const seenCommands=new Set(), jobs=[];
async function drain(){if(processing||!live())return;processing=true;try{while(jobs.length&&live()){const j=jobs.shift();if(j.session!==owner)continue;try{if(j.action==='send')await sendChat(j.chat,j.body);else await load(j.chat,j.action==='older',false);if(j.session===owner)ack={id:j.id,ok:true};}catch(e){if(j.session===owner)ack={id:j.id,ok:false,error:errorText(e)};}dirty=true;flush();}}finally{processing=false;}}
window.addEventListener('message',e=>{if(e.source!==window||e.origin!==location.origin||e.data?.channel!=='tc-desktop-v3-extension')return;if(e.data.kind==='enabled'){enabled=e.data.body===true;applyEnabled();return;}if(e.data.kind==='resync'){dirty=true;schedule();return;}if(e.data.kind!=='command'||!live()||typeof e.data.body!=='string')return;let a=e.data.body.split('\t');if(a.length!==6||a[0]!=='K')return;let id=a[1],session,chat,body;try{session=decodeURIComponent(a[2]);chat=decodeURIComponent(a[4]);body=decodeURIComponent(a[5]);}catch{return;}if(session!==owner||!/^\d+$/.test(id)||seenCommands.has(id))return;const action=a[3];if(!['send','history','older'].includes(action))return;seenCommands.add(id);if(seenCommands.size>1000)seenCommands.delete(seenCommands.values().next().value);if(jobs.length>=8){ack={id,ok:false,error:'Очередь занята'};dirty=true;flush();return;}jobs.push({id,session,chat,body,action});void drain();});
function disconnect(){for(const f of unsub.splice(0))try{f();}catch{}ctx=null;owner=null;notice=null;ack=null;dirty=true;records.clear();inflight.clear();seenCommands.clear();jobs.length=0;emit('offline');}
async function connect(){if(connecting||stopped)return;connecting=true;try{const next=getContext();if(!next){if(ctx)disconnect();return;}if(ctx&&(ctx.manager!==next.manager||ctx.client!==next.client||ctx.call!==next.call))disconnect();if(!ctx){ctx=next;owner=TAB+':'+uid();watch();seed(ctx.store.allChats);seed([ctx.store.selectedChat]);publish();try{await refresh();}catch(e){log(errorText(e));}lastRefresh=Date.now();}else if(!processing&&Date.now()-lastRefresh>90000){lastRefresh=Date.now();try{await refresh();}catch(e){log(errorText(e));}}}catch(e){log(errorText(e));disconnect();}finally{connecting=false;}}
function applyEnabled(){
  const next=enabled&&!hidden;
  if(!next){stopped=true;clearInterval(poll);poll=null;clearTimeout(timer);timer=null;if(ctx)disconnect();return;}
  if(!stopped)return;
  stopped=false;poll=setInterval(()=>{void connect();},3000);void connect();
}
window.addEventListener('pagehide',()=>{hidden=true;applyEnabled();});
window.addEventListener('pageshow',e=>{if(e.persisted){hidden=false;applyEnabled();emit('ready');}});
emit('ready');
})();
