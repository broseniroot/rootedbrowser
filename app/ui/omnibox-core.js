/* Shared, DOM-free omnibox model. Used in the worker and regression tests. */
(function (root) {
  'use strict';
  const EN = "qwertyuiop[]asdfghjkl;'zxcvbnm,.", RU = 'йцукенгшщзхъфывапролджэячсмитьбю';
  const engines = Object.freeze({ddg:['DuckDuckGo','https://duckduckgo.com/?q='],google:['Google','https://www.google.com/search?q='],bing:['Bing','https://www.bing.com/search?q='],brave:['Brave Search','https://search.brave.com/search?q=']});
  const clean = value => String(value ?? '').replace(/[\u0000-\u001f\u007f\u202a-\u202e\u2066-\u2069]/g, ' ').trim();
  const fold = value => clean(value).normalize('NFKD').replace(/\p{M}/gu, '').toLowerCase().replace(/ё/g, 'е');
  function variants(q) {
    const out = [q];
    for (const [from,to] of [[EN,RU],[RU,EN]]) {
      const s = [...q].map(c => from.includes(c) ? to[from.indexOf(c)] : c).join('');
      if (s !== q && !out.includes(s)) out.push(s);
    }
    return out;
  }
  function searchUrl(query, engine) { return (engines[engine] || engines.ddg)[1] + encodeURIComponent(query); }
  function destination(value, engine = 'ddg') {
    const q = String(value ?? '').trim();
    if (!q) return {kind:'empty',url:''};
    // Never execute script/data URLs offered by the omnibox. Unsupported schemes
    // still go through native external-protocol consent, but are never suggested.
    if (/^(?:javascript|vbscript|data):/i.test(q)) return {kind:'search',url:searchUrl(q,engine)};
    if (/^(?:https?|file|rooted|chrome):\/\//i.test(q) || /^about:/i.test(q)) return {kind:'url',url:q};
    if (!/[\s\u0000-\u001f]/u.test(q)) {
      try {
        const u = new URL('http://' + q);
        const h = u.hostname;
        if (!u.username && !u.password && ((h.includes('.') && !h.endsWith('.') && !h.includes('..')) || h === 'localhost' || /^\[.+\]$/.test(h)) && !/[<>"'\\]/.test(q))
          return {kind:'url',url:u.href};
      } catch (_) {}
      if (/^[a-z][a-z0-9+.-]*:/i.test(q)) return {kind:'external',url:q};
    }
    return {kind:'search',url:searchUrl(q,engine)};
  }
  function safeUrl(value) {
    if (typeof value !== 'string' || value.length > 8192 || /[\u0000-\u001f\u007f]/.test(value)) return '';
    try { const u = new URL(value); return ['https:','http:','rooted:'].includes(u.protocol) && !u.username && !u.password ? u.href : ''; } catch (_) { return ''; }
  }
  function remoteAllowed(value) {
    const q = String(value ?? '').trim();
    // Query completions only. URLs, intranet names, email, file paths, long
    // identifiers and common secret formats stay on the device (defence in depth).
    return q.length >= 1 && q.length <= 160 && !q.startsWith('? ') &&
      !/[\u0000-\u001f\u007f.@:/\\?#=&%<>]/.test(q) &&
      !/^(?:localhost|password|passwd|пароль|bearer|token|secret|api[-_ ]?key|sk[-_]|gh[pousr]_|AKIA|eyJ)/i.test(q) &&
      !/\b[\p{L}\p{N}_-]{32,}\b/u.test(q) && !/\b\d{6,}\b/.test(q);
  }
  function typo(a, b) {
    if (a === b) return true;
    if (Math.abs(a.length-b.length)>1) return false;
    let i=0; while (i<a.length && a[i]===b[i]) i++;
    if (a.length===b.length) return a.slice(i+1)===b.slice(i+1) || (a[i]===b[i+1] && a[i+1]===b[i] && a.slice(i+2)===b.slice(i+2));
    return a.length>b.length ? a.slice(i+1)===b.slice(i) : a.slice(i)===b.slice(i+1);
  }
  function prepare(sources = {}) {
    const records = new Map();
    const add = (r,kind) => {
      if (!r) return;
      const url = safeUrl(r.u || r.url); if (!url) return;
      const u = new URL(url), title = clean(r.t || r.title || u.hostname).slice(0,512);
      let row = records.get(url);
      if (!row) { row = {url,title,host:u.hostname.replace(/^www\./,''),n:0,at:0,bookmark:false,tabId:0}; records.set(url,row); }
      if (kind === 'history') {row.n=Math.max(row.n,Number(r.n)||0);row.at=Math.max(row.at,Number(r.at)||0);}
      if (kind === 'bookmark') {row.bookmark=true;row.title=title;}
      if (kind === 'tab') {row.tabId=Number(r.id)||0;row.title=title;}
    };
    for (const r of (sources.history || []).slice(0,20000)) add(r,'history');
    for (const r of (sources.bookmarks || []).slice(0,10000)) add(r,'bookmark');
    for (const r of (sources.tabs || []).slice(0,1000)) add(r,'tab');
    return [...records.values()].map(r => {
      let decoded=r.url;try{decoded=decodeURI(decoded);}catch(_){}
      const titleFold=fold(r.title),urlFold=fold(decoded.replace(/^https?:\/\//,''));
      return {...r,titleFold,urlFold,hostFold:fold(r.host),words:fold(r.title+' '+decoded).split(/[^\p{L}\p{N}]+/u).filter(Boolean)};
    });
  }
  function match(row, q) {
    if (!q) return 80;
    if (row.hostFold===q || row.urlFold===q || row.urlFold===q+'/') return 900;
    if (row.hostFold.startsWith(q)) return 760;
    if (row.urlFold.startsWith(q)) return 710;
    if (row.titleFold.startsWith(q)) return 640;
    const terms=q.split(/\s+/).filter(Boolean);
    if (terms.every(t => row.words.some(w=>w.startsWith(t)))) return 560;
    if (terms.every(t => row.titleFold.includes(t) || row.urlFold.includes(t))) return 450;
    if (terms.length===1 && q.length>=4 && q.length<=48 && row.words.some(w => typo(q,w.slice(0,q.length)) || typo(q,w))) return 250;
    return 0;
  }
  function suggest({query='',engine='ddg',index=[],remote=[],activeId=0,now=Date.now(),limit=7} = {}) {
    const raw=String(query).trim(), q=fold(raw), aiMode=raw.startsWith('? '), aiText=aiMode?raw.slice(2).trim():raw;
    const ai={key:'ai:'+aiText,kind:'ai',title:'Спросить ИИ',detail:aiText,text:aiText};
    if (aiMode) return aiText ? [ai] : [];
    const result=[], d=destination(raw,engine), name=(engines[engine]||engines.ddg)[0];
    if (raw) result.push({key:'primary:'+raw,kind:d.kind==='search'?'search':'url',title:raw,detail:d.kind==='search'?'Поиск в '+name:d.kind==='external'?'Открыть внешнее приложение':'Перейти по адресу',url:d.url,text:raw});
    const candidates=[], qs=variants(q);
    for (const row of index) {
      const base=Math.max(...qs.map((v,i)=>Math.max(0,match(row,v)-(i?95:0))));
      if (!base || (!q && row.tabId===Number(activeId))) continue;
      const age=Math.max(0,now/1000-row.at)/86400;
      const score=base+Math.min(75,Math.log2(1+Math.max(0,row.n))*12)+65/(1+age/14)+(row.bookmark?32:0)+(row.tabId && row.tabId!==Number(activeId)?48:0);
      const isTab=row.tabId && row.tabId!==Number(activeId);
      candidates.push({key:'local:'+row.url,kind:isTab?'tab':row.bookmark?'bookmark':'history',title:row.title,detail:isTab?'Переключиться на вкладку · '+row.host:row.url,url:row.url,tabId:isTab?row.tabId:0,score,host:row.host});
    }
    const seen=new Set([q]);
    if (raw && d.kind==='search') for (const v of remote.slice(0,12)) {
      if (typeof v !== 'string' || v.length>240) continue;
      const text=clean(v), key=fold(text); if(!text || seen.has(key)) continue;
      seen.add(key);candidates.push({key:'remote:'+key,kind:'suggestion',title:text,detail:name+' · поиск',url:searchUrl(text,engine),text,score:500-candidates.filter(r=>r.kind==='suggestion').length*12});
    }
    candidates.sort((a,b)=>b.score-a.score || a.key.localeCompare(b.key));
    const hosts=new Map();let web=0;
    for (const r of candidates) {
      if (result.length >= Math.max(1,Math.min(12,limit))-(raw?1:0)) break;
      if (r.url===d.url || (r.host && (hosts.get(r.host)||0)>=2 && !q.includes('/'))) continue;
      if (r.kind==='suggestion' && web++>=3) continue;
      if(r.host)hosts.set(r.host,(hosts.get(r.host)||0)+1);
      const {score,host,...publicRow}=r;result.push(publicRow);
    }
    if (raw) result.push(ai);
    return result;
  }
  root.RootedOmniboxCore=Object.freeze({clean,fold,variants,destination,remoteAllowed,prepare,suggest,searchUrl,safeUrl,engines});
})(typeof self==='object'?self:globalThis);
