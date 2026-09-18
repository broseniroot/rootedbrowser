#!/usr/bin/env python3
# r8945 patch 1: execute ui.mount js, slot-aware mounting, live re-apply hook,
# and stop "cefQuery is not defined" spam on ordinary web pages.
import sys

P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()

# ---------------------------------------------------------------- 1. media
old1 = ("cefQuery({request:JSON.stringify({cmd:'moduleMediaReport',items,event,index}),"
        "onSuccess:()=>{},onFailure:()=>{}})")
new1 = ("if(typeof window.cefQuery==='function')window.cefQuery({request:JSON.stringify("
        "{cmd:'moduleMediaReport',items,event,index}),onSuccess:()=>{},onFailure:()=>{}})")
assert s.count(old1) == 1, 'anchor: media report call'
s = s.replace(old1, new1)

old2 = 'bind();send();setInterval(send,2000)})();'
new2 = "bind();send();if(typeof window.cefQuery==='function')setInterval(send,2000)})();"
assert s.count(old2) == 1, 'anchor: media interval'
s = s.replace(old2, new2)

# ---------------------------------------------------------- 2. mount runtime
old3 = ('std::string js="(()=>{document.querySelectorAll(\'[data-rooted-v2]\').forEach(x=>x.remove());'
        'for(const m of "+json(a)+"){const x=document.createElement(\'section\');'
        "x.dataset.rootedV2='1';x.dataset.designId=`module.${m.moduleId}.${m.slot}`;"
        "x.innerHTML='<style>'+String(m.css||'')+'</style>'+String(m.html||'');"
        '(document.querySelector(\'main,.page-main\')||document.body).append(x)}})();";')
assert s.count(old3) == 1, 'anchor: mount injection'

runtime = r""";const SHADOW=['cefQuery','RootedDesign','rooted','fetch','XMLHttpRequest','WebSocket','localStorage','sessionStorage','indexedDB','importScripts'];const push=(level,text)=>{try{if(typeof window.cefQuery==='function')window.cefQuery({request:JSON.stringify({cmd:'debugPush',level:String(level),err:'[rooted-module] '+String(text)}),onSuccess:()=>{},onFailure:()=>{}})}catch(_){}try{(level==='error'?console.error:console.log)('[rooted-module]',String(text))}catch(_){}};const SLOTS={top:'header,.page-head,.topbar,.head',bottom:'footer,.page-foot,.foot',sidebar:'aside,.sidebar,.side,nav.side',main:'main,.page-main',widget:'.widgets,main,.page-main'};const host=(slot)=>document.querySelector(SLOTS[String(slot||'main')]||SLOTS.main)||document.querySelector('main,.page-main')||document.body;const rect=(el)=>{if(!el)return null;const r=el.getBoundingClientRect();return{x:r.x,y:r.y,width:r.width,height:r.height,top:r.top,left:r.left}};const run=(m,x)=>{if(!m.js)return;const api={mountId:String(m.mountId||''),moduleId:String(m.moduleId||''),page:String(m.page||''),slot:String(m.slot||'main'),settings:m.settings||{},root:x,log:(t)=>push('info',(m.moduleId||'module')+': '+String(t)),error:(t)=>push('error',(m.moduleId||'module')+': '+String(t)),query:(sel)=>{try{return x.querySelector(String(sel))}catch(_){return null}},queryAll:(sel)=>{try{return[...x.querySelectorAll(String(sel))]}catch(_){return[]}},readPage:(sel)=>{try{return[...document.querySelectorAll(String(sel))].slice(0,200).map(el=>({tag:el.tagName.toLowerCase(),id:el.id||'',className:typeof el.className==='string'?el.className:'',text:(el.textContent||'').trim().slice(0,160),rect:rect(el)}))}catch(_){return[]}},measure:(sel)=>{try{return rect(sel?document.querySelector(String(sel)):x)}catch(_){return null}},count:(sel)=>{try{return document.querySelectorAll(String(sel)).length}catch(_){return 0}}};try{const fn=new Function('root','api',...SHADOW,String(m.js));fn(x,api,...SHADOW.map(()=>undefined))}catch(err){push('error',(m.moduleId||'module')+' ui.mount js: '+String(err&&err.message||err))}};const apply=(list)=>{const live=Array.isArray(list)?list:[];document.querySelectorAll('[data-rooted-v2]').forEach(x=>x.remove());for(const m of live){const x=document.createElement('section');x.dataset.rootedV2='1';x.dataset.mountId=String(m.mountId||'');x.dataset.rootedSlot=String(m.slot||'main');x.dataset.designId='module.'+m.moduleId+'.'+m.slot;x.innerHTML='<style>'+String(m.css||'')+'</style>'+String(m.html||'');host(m.slot).append(x);run(m,x)}window.__rootedModuleMounts=live;try{window.dispatchEvent(new CustomEvent('rooted-module-mounts',{detail:{count:live.length}}))}catch(_){}};window.__rootedApplyModuleMounts=apply;apply(mounts)})();"""

new3 = 'std::string js=std::string("(()=>{const mounts=")+json(a)+R"MV2(' + runtime + ')MV2";'
assert ')MV2"' not in runtime, 'raw-string delimiter collision'
s = s.replace(old3, new3)

open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
print('mount runtime bytes:', len(runtime))
