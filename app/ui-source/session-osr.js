// 8.9.10.12: session-restore strip rendered off-screen (shell.cc ShowSessionPrompt,
// session_osr.cc). Active only with ?osr=1: the page is transparent and draws
// the whole motion itself — an orb drops out from under the toolbar, morphs
// into the strip and the content materialises; hiding plays it backwards and
// the orb rises back into the toolbar seam. Same timings and curves as the
// approved demo (session-motion-demo.html). The native side only shows the
// window and waits for {cmd:"sessionMotionDone",serial}. 8.9.10.13: this is the
// "genie" of scopes.session.panelMotion (default); its duration scales the
// timeline (900 ms open); fade / slide / custom are native (session_osr.cc),
// the page then just jumps to rest (instant).
(()=>{"use strict";
if(new URLSearchParams(location.search).get("osr")!=="1")return;
const html=document.documentElement,bar=document.querySelector(".session-bar");if(!bar)return;
html.dataset.osr="1";
// 8.9.10.13: tabs at the bottom (?dir=up) — the orb rises out of the chrome
// below: bar at top 56 of 132 units, glow room above, seam on the bottom edge.
const up=new URLSearchParams(location.search).get("dir")==="up";if(up)html.dataset.dir="up";
const css=`
html[data-osr]{--u:calc(100vh / 132)}
html[data-osr],html[data-osr] body,html[data-osr] body.session-banner,html[data-osr] body.session-sheet{background:transparent!important;border:0!important;border-radius:0!important;box-shadow:none!important;margin:0;overflow:hidden;-webkit-backdrop-filter:none!important;backdrop-filter:none!important}
html[data-osr] #rooted-design-background{display:none!important}
html[data-osr] .osr-stage{position:fixed;left:calc(var(--u) * 8);right:calc(var(--u) * 8);top:calc(var(--u) * 8);height:calc(var(--u) * 68);pointer-events:none}
html[data-osr] .osr-stage.live{pointer-events:auto}
html[data-osr][data-dir=up] .osr-stage{top:calc(var(--u) * 56)}
html[data-osr] body.session-banner .session-bar{position:absolute!important;inset:0!important;height:auto!important;margin:0!important;border:0!important;border-radius:12px!important;background:linear-gradient(90deg,color-mix(in srgb,var(--accent) 8%,var(--surface)),var(--surface) 46%)!important;box-shadow:inset 0 1px color-mix(in srgb,var(--text) 5%,transparent)!important;animation:none!important;opacity:0;will-change:clip-path,opacity}
/* 8.9.10.15 (owner: полоса просвечивает при своём фоне): workspace.css makes the
   bar transparent over a custom background (0,4,2) — the windowed strip shows
   its own wallpaper there, but in OSR the wallpaper layer is hidden and the
   page under the strip showed through. Opaque again; Design surfaces.session
   (design-api.js, 0,6,3) still sets its own opacity. */
html[data-osr][data-rooted-background]:not([data-rooted-background="default"]) body.session-banner .session-bar{background:linear-gradient(90deg,color-mix(in srgb,var(--accent) 8%,var(--surface)),var(--surface) 46%)!important}
html[data-osr] body.session-banner .session-bar>*{animation:none!important}
html[data-osr] body.session-banner .session-icon{position:relative;z-index:2;will-change:transform,border-radius,opacity}
html[data-osr] .session-copy,html[data-osr] .session-sites,html[data-osr] .session-actions{opacity:0;will-change:transform,opacity,filter}
html[data-osr] .osr-glow{position:absolute;left:50%;top:50%;width:150px;height:150px;margin:-75px 0 0 -75px;border-radius:50%;pointer-events:none;background:radial-gradient(circle,color-mix(in srgb,var(--accent) 40%,transparent) 0,color-mix(in srgb,var(--accent) 12%,transparent) 38%,transparent 68%);opacity:0;filter:blur(2px);will-change:transform,opacity}
html[data-osr] .osr-seam{position:absolute;left:50%;top:calc(var(--u) * -8);width:140px;height:2px;margin-left:-70px;border-radius:2px;pointer-events:none;opacity:0;background:linear-gradient(90deg,transparent,var(--accent),transparent);filter:blur(.5px);will-change:transform,opacity}
html[data-osr][data-dir=up] .osr-seam{top:calc(100% + var(--u) * 8 - 2px)}
html[data-osr] .osr-rim{position:absolute;inset:0;border-radius:12px;pointer-events:none;border:1px solid color-mix(in srgb,var(--accent) 45%,transparent);opacity:0;will-change:clip-path,opacity}
html[data-osr] .osr-sweep{position:absolute;inset:0;border-radius:12px;pointer-events:none;overflow:hidden;opacity:0;will-change:opacity}
html[data-osr] .osr-sweep::before{content:"";position:absolute;top:0;bottom:0;left:var(--sx,50%);width:240px;margin-left:-120px;background:linear-gradient(90deg,transparent,color-mix(in srgb,var(--accent) 22%,transparent),transparent)}`;
const style=document.createElement("style");style.id="rooted-session-osr";style.textContent=css;document.head.append(style);
const el=c=>{const d=document.createElement("div");d.className=c;d.setAttribute("aria-hidden","true");return d;};
const stage=el("osr-stage"),seam=el("osr-seam"),glow=el("osr-glow"),sweep=el("osr-sweep"),rim=el("osr-rim");
stage.removeAttribute("aria-hidden");bar.replaceWith(stage);stage.append(seam,glow,bar,sweep,rim);
const icon=bar.querySelector(".session-icon"),copy=bar.querySelector(".session-copy"),late=[...bar.querySelectorAll(".session-sites,.session-actions")];
// CSS cubic-bezier, same solver as omnibox_policy.h (OmniboxBezier).
function bez(x1,y1,x2,y2){
  const bx=u=>((1-3*x2+3*x1)*u+(3*x2-6*x1))*u*u+3*x1*u,by=u=>((1-3*y2+3*y1)*u+(3*y2-6*y1))*u*u+3*y1*u,dx=u=>3*(1-3*x2+3*x1)*u*u+2*(3*x2-6*x1)*u+3*x1;
  return t=>{if(t<=0)return 0;if(t>=1)return 1;let u=t;
    for(let i=0;i<8;i++){const e=bx(u)-t,d=dx(u);if(Math.abs(e)<1e-6)return by(u);if(Math.abs(d)<1e-6)break;u-=e/d;}
    let lo=0,hi=1;u=t;for(let i=0;i<40;i++){const x=bx(u);if(Math.abs(x-t)<1e-6)break;if(x<t)lo=u;else hi=u;u=(lo+hi)/2;}return by(u);};
}
const clamp=(v,a=0,b=1)=>Math.min(b,Math.max(a,v)),lerp=(a,b,t)=>a+(b-a)*t;
const E={soft:bez(.2,.8,.2,1),morph:bez(.5,0,.1,1),pop:bez(.34,1.45,.64,1),fade:bez(.4,0,.2,1)};
// Three phases, raw progress 0..1 each: orb (a), morph (b), materialise (c).
const OPEN={a:[0,320],b:[230,690],c:[470,900]};
const CLOSE={c:[0,260],b:[150,580],a:[640,940]};
const ORB=46;let ua=0,ub=0,uc=0,run=null,raf=0,pace=1;  // pace: Design panelMotion.duration / 900
function render(){
  const W=stage.clientWidth,H=stage.clientHeight,cx=W/2,cy=H/2;
  const A=E.pop(ua),B=E.morph(ub),C1=E.soft(clamp(uc/.8)),C2=E.soft(clamp((uc-.2)/.8));
  const orbScale=lerp(.18,1,A),drop=lerp(up?34:-34,0,E.soft(ua)),orbAlpha=E.fade(clamp(ua/.55));
  const w=lerp(ORB,W,B),h=lerp(ORB,H,clamp(B*1.15)),r=lerp(ORB/2,12,clamp((B-.15)/.85));
  const sw=w*orbScale,sh=h*orbScale,sr=r*orbScale,top=cy-sh/2+drop,left=cx-sw/2;
  const clip=`inset(${top}px ${W-left-sw}px ${H-top-sh}px ${left}px round ${sr}px)`;
  bar.style.clipPath=rim.style.clipPath=sweep.style.clipPath=clip;
  bar.style.opacity=orbAlpha;
  rim.style.opacity=orbAlpha*lerp(1,0,clamp((ub-.35)/.65));
  glow.style.opacity=(orbAlpha*(1-clamp(ub*1.3))*.95).toFixed(3);
  glow.style.transform=`translateY(${drop}px) scale(${lerp(.4,1.15,A)+B*.6})`;
  const s=Math.sin(Math.PI*clamp(ua));
  seam.style.opacity=(s*(1-clamp(ub*2))).toFixed(3);seam.style.transform=`scaleX(${lerp(.2,1,s)})`;
  sweep.style.opacity=(Math.sin(Math.PI*clamp(ub))*.9).toFixed(3);sweep.style.setProperty("--sx",(50+B*55)+"%");
  if(icon){
    // The icon rides the left edge of the shape: centred in the orb, then
    // carried to its slot, never clipped.
    const half=icon.offsetWidth/2||21,slot=icon.offsetLeft+half,ix=(left+Math.min(sw/2,slot))-slot;
    icon.style.transform=`translate(${ix}px,${drop}px) scale(${lerp(.6,1,A)*lerp(.92,1,B)})`;
    icon.style.borderRadius=lerp(21,14,B)+"px";icon.style.opacity=orbAlpha;
  }
  if(copy){copy.style.opacity=C1;copy.style.filter=C1>=1?"none":`blur(${lerp(8,0,C1)}px)`;copy.style.transform=`translateX(${lerp(40,0,C1)}px) scale(${lerp(.97,1,C1)})`;}
  for(const n of late){n.style.opacity=C2;n.style.filter=C2>=1?"none":`blur(${lerp(8,0,C2)}px)`;n.style.transform=`translateX(${lerp(-40,0,C2)}px) scale(${lerp(.97,1,C2)})`;}
  stage.classList.toggle("live",uc>.6);
}
let finish=null;
function animate(target,instant,then){
  finish=then||null;
  const T=target?OPEN:CLOSE,cur={a:ua,b:ub,c:uc},order=Object.keys(T);
  const first=instant?null:order.find(k=>Math.abs(cur[k]-target)>1e-4);
  if(!first){ua=ub=uc=target;run=null;render();done();return;}
  const shift=T[first][0],plan={};
  for(const k of order){const[s,e]=T[k];plan[k]={from:cur[k],delay:Math.max(0,s-shift)*pace,dur:Math.max(1,(e-s)*pace*Math.abs(target-cur[k]))};}
  run={target,plan,start:performance.now()};
  if(!raf)raf=requestAnimationFrame(tick);
}
function tick(now){
  raf=0;if(!run)return;
  const t0=now-run.start;let over=true;
  for(const[k,p]of Object.entries(run.plan)){const t=clamp((t0-p.delay)/p.dur);if(t<1)over=false;const v=lerp(p.from,run.target,t);if(k==="a")ua=v;else if(k==="b")ub=v;else uc=v;}
  render();
  if(over){run=null;done();}else raf=requestAnimationFrame(tick);
}
function done(){const f=finish;finish=null;if(f)requestAnimationFrame(()=>requestAnimationFrame(f));}
const reduced=()=>matchMedia("(prefers-reduced-motion: reduce)").matches||html.dataset.motion==="none";
addEventListener("rooted-native",e=>{
  const d=e.detail;if(d?.type!=="panelMotion"||!d.osr)return;
  const instant=!!d.instant||reduced();
  pace=Number(d.duration)>0?Math.min(3000,Number(d.duration))/900:1;
  if(d.show){animate(1,instant);return;}
  const serial=d.serial;
  animate(0,instant,()=>window.RootedUI?.send?.({cmd:"sessionMotionDone",serial}));
});
addEventListener("resize",()=>{if(!run)render();});
render();
})();
