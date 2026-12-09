'use strict';
const HOST = 'org.trueconf_desktop.bridge';
const ORIGIN = 'https://as10.trueconf.rt.ru';
const tabs = new Map();
let active = null, native = null, retry = null, startup = null;
let nativeReady = false, paused = true, initialized = false, lastError = '', storageError = '';
const PAUSE_KEY = 'desktopPaused';
let clicks = Promise.resolve();

function status(text, description, color = '#5270a2') {
    chrome.action.setBadgeText({text}).catch(()=>{});
    chrome.action.setBadgeBackgroundColor({color}).catch(()=>{});
    chrome.action.setTitle({title:'TrueConf Desktop: '+description}).catch(()=>{});
}
function show() {
    if (!initialized) return;
    if (paused) return status('OFF',storageError || 'выключено; только нажатие включает снова','#777777');
    if (!active) return status('WAIT','откройте или обновите вкладку TrueConf');
    if (lastError) return status('!',lastError+'; нажмите для выключения','#b94444');
    if (!nativeReady) return status('…','запуск нативного окна');
    if (!tabs.get(active)) return status('SDK','окно запущено; ожидаю входа и загрузки чатов');
    status('ON','нативное окно и состояние чатов доступны','#287d57');
}
function valid(p) {
    try {return p.name==='tc-desktop-page' && p.sender?.id===chrome.runtime.id &&
        p.sender.frameId===0 && Number.isInteger(p.sender.tab?.id) && new URL(p.sender.url).origin===ORIGIN;}
    catch {return false;}
}
function stopNative() {
    clearTimeout(retry);clearTimeout(startup);retry=null;startup=null;
    nativeReady=false;
    if(native){const n=native;native=null;try{n.disconnect();}catch{}}
}
function scheduleRetry(){clearTimeout(retry);if(initialized&&!paused&&active)retry=setTimeout(()=>{retry=null;connect();},5000);}
function reportFailure(message) {lastError=String(message||'Native host disconnected').slice(0,250);show();scheduleRetry();}
function pushState(){
    if(!initialized||paused||!native||!active)return;
    try{native.postMessage({body:tabs.get(active)||'O'});}
    catch(e){stopNative();reportFailure(e.message);}
}
function connect(){
    if(!initialized||paused||!active||native){show();return;}
    clearTimeout(retry);retry=null;lastError='';show();
    try{
        const n=chrome.runtime.connectNative(HOST);native=n;
        n.onMessage.addListener(message=>{
            if(paused||n!==native||!active)return;
            const body=message?.body;
            if(body==='H\tready'){
                nativeReady=true;lastError='';clearTimeout(startup);startup=null;show();
                try{active.postMessage({kind:'resync'});}catch{}
                return;
            }
            if(!nativeReady||!tabs.get(active)||typeof body!=='string'||body.length>32000||!body.startsWith('K\t'))return;
            try{active.postMessage({kind:'command',body});}catch{}
        });
        n.onDisconnect.addListener(()=>{
            const reason=chrome.runtime.lastError?.message;
            if(paused||n!==native)return;
            native=null;nativeReady=false;clearTimeout(startup);startup=null;
            reportFailure(reason||'Нативная программа завершилась');
        });
        startup=setTimeout(()=>{if(native===n&&!nativeReady){stopNative();reportFailure('Нативное окно не подтвердило запуск (проверьте --demo)');}},12000);
        pushState();
    }catch(e){stopNative();reportFailure(e.message);}
}
function choose(){
    if(!initialized||paused){show();return;}
    const old=active;
    // Prefer a tab whose chat SDK is ready, otherwise keep the first valid tab.
    if(!active||!tabs.has(active)||!tabs.get(active))active=[...tabs.keys()].find(p=>tabs.get(p))||[...tabs.keys()][0]||null;
    if(!active){stopNative();lastError='';show();return;}
    if(active!==old&&native)pushState();
    if(!native&&!retry)connect();else show();
}
chrome.runtime.onConnect.addListener(p=>{
    if(!valid(p)){p.disconnect();return;}
    tabs.set(p,null);
    p.onMessage.addListener(m=>{
        if(!initialized||paused||!tabs.has(p))return;
        if(m?.kind==='offline'){
            if(!tabs.get(p))return;
            tabs.set(p,null);const previous=active;choose();
            if(active===p&&previous===p)pushState();show();return;
        }
        if(m?.kind!=='snapshot'||typeof m.body!=='string'||m.body.length>700000||!m.body.startsWith('S\t'))return;
        const previous=active,old=tabs.get(p);tabs.set(p,m.body);choose();
        if(p===active&&previous===active&&old!==m.body)pushState();show();
    });
    p.onDisconnect.addListener(()=>{tabs.delete(p);choose();});
    if(initialized){tell(p);choose();}
});
function tell(p) {try{p.postMessage({kind:'enabled',enabled:initialized&&!paused});}catch{}}
function broadcast(){for(const p of tabs.keys())tell(p);}
function suspend(){paused=true;stopNative();lastError='';active=null;for(const p of tabs.keys())tabs.set(p,null);broadcast();show();}
// Register event listeners synchronously; gate all native work on persisted state.
const ready=(async()=>{
    try{const saved=await chrome.storage.local.get(PAUSE_KEY);paused=saved[PAUSE_KEY]===true;}
    catch(e){paused=true;storageError='Не удалось прочитать настройку: '+String(e.message||e);}
    initialized=true;broadcast();choose();show();
})();
chrome.action.onClicked.addListener(()=>{
    clicks=clicks.then(async()=>{
        await ready;
        if(!paused){
            storageError='';suspend();
            try{await chrome.storage.local.set({[PAUSE_KEY]:true});}
            catch(e){storageError='OFF: не удалось сохранить настройку; '+String(e.message||e);show();}
            return;
        }
        // Never start the host until explicit enable is persisted.
        try{await chrome.storage.local.set({[PAUSE_KEY]:false});}
        catch(e){storageError='OFF: не удалось сохранить включение; '+String(e.message||e);show();return;}
        paused=false;storageError='';lastError='';broadcast();choose();show();
    }).catch(e=>{suspend();storageError=String(e.message||e);show();});
});
show();
