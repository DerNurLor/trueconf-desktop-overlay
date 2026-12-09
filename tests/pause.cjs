const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const src=fs.readFileSync(require('node:path').join(__dirname,'../extension/background.js'),'utf8');
const storage={}; let badge;
function event(){const f=[];return {addListener(v){f.push(v)},fire(...a){for(const v of f)v(...a)}}}
function port(url){return {name:'tc-desktop-page',sender:{id:'test',frameId:0,tab:{id:1},url},onMessage:event(),onDisconnect:event(),out:[],closed:false,postMessage(m){this.out.push(m)},disconnect(){this.closed=true;this.onDisconnect.fire()}}}
function worker({readGate=Promise.resolve(),writeGate=Promise.resolve()}={}){
 const connections=[],timers=new Map(),history=[];let seq=0;
 const chrome={storage:{local:{async get(k){await readGate;return {[k]:storage[k]}},async set(v){await writeGate;Object.assign(storage,v)}}},runtime:{id:'test',onConnect:event(),connectNative(){const p=port('');connections.push(p);return p}},action:{onClicked:event(),setBadgeText({text}){badge=text;history.push(text);return Promise.resolve()},setBadgeBackgroundColor(){return Promise.resolve()},setTitle(){return Promise.resolve()}}};
 vm.runInNewContext(src,{chrome,URL,Map,Number,String,Promise,setTimeout(f){timers.set(++seq,f);return seq},clearTimeout(i){timers.delete(i)}});
 return {chrome,connections,timers,history,tab(){const p=port('https://as10.trueconf.rt.ru/webrtc/test');chrome.runtime.onConnect.fire(p);return p},click(){chrome.action.onClicked.fire()}};
}
const tick=()=>new Promise(r=>setImmediate(r));
(async()=>{
 let w=worker();let p=w.tab();assert.equal(w.connections.length,0);await tick();assert.equal(w.connections.length,1);const n=w.connections[0];n.onMessage.fire({body:'H\tready'});p.onMessage.fire({kind:'snapshot',body:'S\tsession\t\t'});assert.equal(badge,'ON');
 w.click();await tick();assert.equal(badge,'OFF');assert.equal(storage.desktopPaused,true);assert.equal(n.closed,true);assert.equal(p.out.at(-1).enabled,false);assert.equal(w.timers.size,0);
 const start=w.history.length;p.onMessage.fire({kind:'snapshot',body:'S\tnew\t\t'});n.onMessage.fire({body:'H\tready'});n.onDisconnect.fire();p.disconnect();p=w.tab();await tick();assert.equal(w.connections.length,1);assert(w.history.slice(start).every(x=>x==='OFF'));
 // Simulate fresh MV3 worker with delayed storage read, while old badge remains OFF.
 let release;const gate=new Promise(r=>release=r);w=worker({readGate:gate});p=w.tab();p.onMessage.fire({kind:'snapshot',body:'S\tstale\t\t'});assert.equal(w.connections.length,0);assert.equal(badge,'OFF');assert.equal(w.history.length,0);release();await tick();assert.equal(badge,'OFF');assert.equal(w.connections.length,0);assert.equal(p.out.at(-1).enabled,false);
 w.click();await tick();assert.equal(storage.desktopPaused,false);assert.equal(w.connections.length,1);assert.equal(p.out.at(-1).enabled,true);w.connections[0].onMessage.fire({body:'H\tready'});assert.equal(badge,'SDK');p.onMessage.fire({kind:'snapshot',body:'S\tfresh\t\t'});assert.equal(badge,'ON');
 // OFF from error state and stale queued retry callback.
 w.connections[0].onDisconnect.fire();assert.equal(badge,'!');const stale=[...w.timers.values()];w.click();await tick();assert.equal(badge,'OFF');assert.equal(w.timers.size,0);for(const cb of stale)cb();assert.equal(w.connections.length,1);assert.equal(badge,'OFF');
 // Click toggles even without a tab and during startup. Rapid clicks serialize.
 w=worker();await tick();assert.equal(badge,'OFF');w.click();await tick();assert.equal(badge,'WAIT');w.click();await tick();assert.equal(badge,'OFF');p=w.tab();w.click();w.click();await tick();assert.equal(badge,'OFF');assert.equal(storage.desktopPaused,true);assert.equal(w.connections.length,1);assert.equal(w.connections[0].closed,true);
 console.log('PASS: persistent OFF; worker restart and storage-read race; stale events; cancelled retry; strict toggle from WAIT/SDK/error; rapid clicks');
})().catch(e=>{console.error(e);process.exitCode=1});
