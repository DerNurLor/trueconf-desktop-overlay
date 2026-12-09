(() => {
  'use strict';
  if (location.origin !== 'https://as10.trueconf.rt.ru' || window !== top) return;
  const ORIGIN = location.origin;
  let port = null, timer = null, snapshot = null, stopped = false, enabled = false;
  const emit = (kind, body) => window.postMessage({channel:'tc-desktop-v3-extension', kind, body}, ORIGIN);
  function setEnabled(value) {
    enabled = value === true;
    if(!enabled) snapshot=null;
    emit('enabled',enabled);
  }
  function open() {
    if (stopped || port) return;
    clearTimeout(timer);timer=null;
    try {
      const p = chrome.runtime.connect({name:'tc-desktop-page'});
      port = p;
      p.onMessage.addListener(m => {
        if (p !== port || !m || typeof m !== 'object') return;
        if (m.kind === 'enabled') {setEnabled(m.enabled);return;}
        if (!enabled) return;
        if (m.kind === 'command' && snapshot && typeof m.body === 'string' && m.body.length <= 32000) emit('command',m.body);
        if (m.kind === 'resync') emit('resync');
      });
      p.onDisconnect.addListener(() => {
        const reason=chrome.runtime.lastError?.message;
        if (p !== port) return;
        port = null;setEnabled(false);
        if(reason)console.debug('[TC desktop] bridge:',reason);
        if (!stopped) timer = setTimeout(open, 3000);
      });

    } catch { if (!stopped) timer=setTimeout(open,3000); }
  }
  window.addEventListener('message', e => {
    if (e.source !== window || e.origin !== ORIGIN || e.data?.channel !== 'tc-desktop-v3-page') return;
    const {kind,body}=e.data;
    if(kind==='ready'){emit('enabled',enabled);return;}
    if(!enabled)return;
    if (kind === 'snapshot' && typeof body === 'string' && body.length <= 700000 && body.startsWith('S\t')) {
      if(snapshot===body)return;
      snapshot=body;
      if (port) {try {port.postMessage({kind,body});} catch {}} else open();
    } else if (kind==='offline') {
      snapshot=null;if(port)try{port.postMessage({kind:'offline'});}catch{}
    }
  });
  window.addEventListener('pagehide',()=>{stopped=true;setEnabled(false);clearTimeout(timer);if(port)port.disconnect();port=null;snapshot=null;});
  window.addEventListener('pageshow',e=>{if(e.persisted){stopped=false;open();}});
  // Start the native transport even if chat SDK is not initialized yet.
  open();
})();
