#!/usr/bin/env python3
# Re-applies round 4 (mouse click on the Ask AI row) and round 5 (resilient summary).
from pathlib import Path
import sys

APP = Path(__file__).resolve().parent
edits = 0


def rewrite(rel, old, new, count=1):
    global edits
    p = APP / rel
    text = p.read_text(encoding="utf-8")
    found = text.count(old)
    if found != count:
        sys.exit("anchor x%d (found %d) in %s: %s" % (count, found, rel, old[:70]))
    p.write_text(text.replace(old, new), encoding="utf-8")
    edits += 1


def insert_before(rel, anchor, block):
    global edits
    p = APP / rel
    lines = p.read_text(encoding="utf-8").split("\n")
    hits = [i for i, l in enumerate(lines) if anchor in l]
    if len(hits) != 1:
        sys.exit("insert anchor x1 (found %d) in %s: %s" % (len(hits), rel, anchor[:70]))
    lines[hits[0]:hits[0]] = block.split("\n")
    p.write_text("\n".join(lines), encoding="utf-8")
    edits += 1


# ---------------------------------------------------------------- round 4 ----
ASK_ALLOWED = """// Clicking the AI row blurs the omnibox before the choose event arrives, so a
// recent explicit pick keeps the request valid while the window stays in front.
inline bool OmniboxAskAllowed(bool chrome_focused,bool window_foreground,unsigned long long since_gesture_ms,unsigned long long grace_ms){
  if(!window_foreground)return false;
  if(chrome_focused)return true;
  return since_gesture_ms<=grace_ms;
}"""
insert_before("src/omnibox_policy.h", "inline double OmniboxEase(double t)", ASK_ALLOWED)

rewrite("src/omnibox.cc", "  ULONGLONG pending_at=0;", "  ULONGLONG pending_at=0,gesture_at=0;")

rewrite(
    "src/omnibox.cc",
    "      if(graced)s->pending=nullptr;",
    "      if(graced)s->pending=nullptr;\n"
    "      // A pointer pick is an explicit gesture: remember it so the AI request\n"
    "      // that follows the click-induced blur is still accepted.\n"
    '      if(command=="omniboxChoose")s->gesture_at=GetTickCount64();',
)

rewrite(
    "src/omnibox.cc",
    '    if(text.empty()||text.size()>16000||id.empty()||id.size()>100||!ChromeFocused(s)){cb->Failure(-2,"Invalid AI request");return true;}',
    "    const bool foreground=GetAncestor(GetForegroundWindow(),GA_ROOT)==shell->NativeWindow();\n"
    "    const unsigned long long since=s->gesture_at?static_cast<unsigned long long>(GetTickCount64()-s->gesture_at):~0ull;\n"
    "    const bool allowed=rooted::OmniboxAskAllowed(ChromeFocused(s),foreground,since,kChooseGraceMs);\n"
    "    s->gesture_at=0;\n"
    '    if(text.empty()||text.size()>16000||id.empty()||id.size()>100||!allowed){cb->Failure(-2,"Invalid AI request");return true;}',
)

ASK_ASSERTS = """ assert(OmniboxAskAllowed(true,true,0,700));
 assert(OmniboxAskAllowed(true,true,~0ull,700));
 assert(OmniboxAskAllowed(false,true,0,700));
 assert(OmniboxAskAllowed(false,true,699,700));
 assert(OmniboxAskAllowed(false,true,700,700));
 assert(!OmniboxAskAllowed(false,true,701,700));
 assert(!OmniboxAskAllowed(false,true,~0ull,700));
 assert(!OmniboxAskAllowed(true,false,0,700));
 assert(!OmniboxAskAllowed(false,false,0,700));
 for(unsigned long long ms=0;ms<=700;ms+=25)assert(OmniboxAskAllowed(false,true,ms,700));
 for(unsigned long long ms=701;ms<=8000;ms+=137)assert(!OmniboxAskAllowed(false,true,ms,700));"""
insert_before("tests/omnibox_policy_offline.cc", 'PASS privacy, input classification, ', ASK_ASSERTS)

BROWSER_CASE = (
    "await test('Clicked Ask AI row reaches the assistant after the blur it causes',async()=>{"
    "const f=await fixture('index.html');try{"
    "await fill(f.page,'how do i fix this');"
    "const model=await latest(f.page);"
    "const ai=model.rows.findIndex(r=>r.kind==='ai');assert.ok(ai>=0);"
    "await f.page.evaluate(()=>document.querySelector('#omnibox').blur());"
    "await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='omniboxHide'));"
    "await f.page.evaluate(p=>emitNative({type:'omniboxChoose',model:p.model,index:p.index}),{model:model.model,index:ai});"
    "await f.page.waitForFunction(()=>calls.some(c=>c.cmd==='omniboxAsk'));"
    "const ask=await f.page.evaluate(()=>calls.find(c=>c.cmd==='omniboxAsk'));"
    "assert.equal(ask.text,'how do i fix this');assert.ok(String(ask.requestId).length>8);"
    "}finally{await f.close()}});"
)
insert_before("tests/omnibox_browser.mjs", "Choose after the click blur still navigates", BROWSER_CASE)

# ---------------------------------------------------------------- round 5 ----
HELPERS = r"""const SUMMARY_ATTEMPTS=3;
function trimToTokens(text,limit,estimate){
 const src=String(text||'');if(!src)return '';
 if(estimate(src)<=limit)return src;
 let lo=0,hi=src.length;
 while(lo<hi){const mid=Math.ceil((lo+hi)/2);if(estimate(src.slice(0,mid))<=limit)lo=mid;else hi=mid-1;}
 let end=lo;if(end>0&&/[\uD800-\uDBFF]/.test(src[end-1]))end--;
 return src.slice(0,end);
}
function sentenceCut(text){
 const src=String(text||'');const cut=Math.max(src.lastIndexOf('. '),src.lastIndexOf('.\n'),src.lastIndexOf('\n'));
 return cut>src.length*0.5?src.slice(0,cut+1).trim():src.trim();
}
/* A weak model answers a summary request with nothing, a cut-off answer, a tool
   call or a wall of text. None of that may kill the chat: classify and salvage. */
function classifySummary(answer,maxOutput,estimate){
 const raw=String(answer&&answer.text||'').trim();
 const stop=String(answer&&answer.stopReason||'');
 const calls=!!(answer&&Array.isArray(answer.calls)&&answer.calls.length);
 const ceiling=Math.max(64,maxOutput*2);
 if(!raw)return {verdict:'empty',text:'',salvage:''};
 if(estimate(raw)>ceiling)return {verdict:'oversize',text:raw,salvage:sentenceCut(trimToTokens(raw,ceiling,estimate))};
 if(['length','max_tokens','max_output_tokens'].includes(stop))return {verdict:'truncated',text:raw,salvage:sentenceCut(raw)};
 if(calls)return {verdict:'calls',text:raw,salvage:raw};
 return {verdict:'ok',text:raw,salvage:raw};
}
function acceptSalvage(verdict,attempt){
 if(verdict==='ok')return true;
 if(verdict==='empty')return false;
 return attempt>=2;
}
function summaryHint(reason,maxOutput){
 const floor=Math.max(200,Math.round(maxOutput*0.8));
 let extra='';
 if(reason==='empty')extra=' The previous attempt returned nothing; write the checkpoint now.';
 else if(reason==='calls')extra=' The previous attempt emitted a tool call; tool calls are forbidden here, this is only a summarization request.';
 else if(reason==='truncated')extra=' The previous attempt was cut off; be much shorter and finish every sentence.';
 else if(reason==='oversize')extra=' The previous attempt was far too long; compress aggressively.';
 return '\n\nSTRICT OUTPUT RULES (highest priority): answer with plain checkpoint text only. No tool calls, no function calls, no JSON, no XML, no code fences. Stay under '+floor+' tokens.'+extra;
}
function localDigest(fragment,limit,estimate){
 const text=String(fragment||'');
 const pick=(re,skip)=>[...new Set((text.match(re)||[]).map(x=>x.slice(skip,-1)))];
 const tools=pick(/"name":"[^"]{1,60}"/g,8).slice(0,24);
 const ids=pick(/"callId":"[^"]{1,60}"/g,10).slice(0,24);
 const errors=pick(/"error":"[^"]{1,200}"/g,9).slice(0,8);
 const lines=['LOCAL DIGEST (assembled without the provider; some detail is lost).'];
 if(tools.length)lines.push('Tools: '+tools.join(', '));
 if(ids.length)lines.push('Call ids: '+ids.join(', '));
 if(errors.length)lines.push('Errors: '+errors.join(' | '));
 lines.push('Excerpt: '+text.slice(0,4000));
 return trimToTokens(lines.join('\n'),limit,estimate);
}
function localCheckpoint(messages,goal,limit,estimate){
 const list=Array.isArray(messages)?messages:[];const done=[],errors=[],dialogue=[];
 for(const m of list){
  if(m&&m.role==='tool'){
   const label=String(m.name||'tool')+(m.callId?' #'+m.callId:'');
   if(m.error)errors.push(label+' -> '+String(m.error).slice(0,200));
   else if(!m.pending)done.push(label);
  }else if(m&&(m.role==='user'||m.role==='assistant')){
   const t=String(m.text||'').trim();if(t)dialogue.push((m.role==='user'?'USER: ':'AI: ')+t.slice(0,300));
  }
 }
 const head=['LOCAL CHECKPOINT (the provider could not summarize; assembled locally, detail is lost).','GOAL (verbatim): '+String(goal||'').trim()];
 const rest=[];
 if(done.length)rest.push('Completed tool calls ('+done.length+'): '+[...new Set(done)].slice(0,40).join(', '));
 if(errors.length)rest.push('Errors: '+errors.slice(0,10).join(' | '));
 if(dialogue.length)rest.push('Recent dialogue:\n'+dialogue.slice(-12).join('\n'));
 rest.push('NEXT STEP: continue the goal above; verify uncertain side effects before repeating them.');
 let out=head.join('\n');
 for(const extra of rest){const candidate=out+'\n'+extra;if(estimate(candidate)<=limit)out=candidate;else break;}
 return estimate(out)<=limit?out:trimToTokens(out,limit,estimate);
}
/* Guarantees the stored checkpoint really is smaller than the context it replaces. */
function fitCheckpoint(chat,next,limit,estimate,before){
 const notice='\n[checkpoint trimmed locally to fit the context]';
 const cap=Math.max(1,Math.min(limit,(before||limit)-1));
 const measure=text=>estimate(effective(Object.assign({},chat,{compaction:Object.assign({},next,{text})})));
 if(measure(next.text)<=cap)return Object.assign({},next,{trimmed:false});
 const src=String(next.text||'');let lo=0,hi=src.length;
 while(lo<hi){const mid=Math.ceil((lo+hi)/2);if(measure(src.slice(0,mid)+notice)<=cap)lo=mid;else hi=mid-1;}
 let end=lo;if(end>0&&/[\uD800-\uDBFF]/.test(src[end-1]))end--;
 return Object.assign({},next,{text:src.slice(0,end)+notice,trimmed:true});
}"""

OLD_API = "const api={defaults,options,loadOptions,saveOptions,effective,budget,shouldCompact,publicTranscript,splitText,SUMMARY_SYSTEM,summaryBody,validateQuestion};"
NEW_API = (
    HELPERS
    + "\nconst api={defaults,options,loadOptions,saveOptions,effective,budget,shouldCompact,publicTranscript,"
    "splitText,SUMMARY_SYSTEM,summaryBody,validateQuestion,SUMMARY_ATTEMPTS,trimToTokens,sentenceCut,"
    "classifySummary,acceptSalvage,summaryHint,localDigest,localCheckpoint,fitCheckpoint};"
)
rewrite("ui-source/agent-runtime.js", OLD_API, NEW_API)

NEW_COMPACT = r"""  async function compact(run,p,item,meta,overhead,reserve){
    const target=run.chat;
    // A tool call still in flight is never summarized: fold the history BEFORE it
    // and keep that tail verbatim, so a pending call can no longer block summary.
    const pendingAt=target.messages.findIndex(m=>m.role==="tool"&&m.pending);
    const through=pendingAt>=0?pendingAt:target.messages.length;
    const head=Object.assign({},target,{messages:target.messages.slice(0,through)});
    const source=A.effective(head);
    const goal=target.messages.findLast(m=>m.role==="user"&&m.turnStart)?.text||item.text||"";
    const before=S.estimate(A.effective(target));
    const state=event("summary","Summary process · сохраняю цель и прогресс",target,"running");
    const notes=[];
    run.stage="Summary process";busy();
    try{await durable(target);}catch(e){notes.push("состояние сохранено только в памяти");note("Перед summary не удалось записать диалог на диск: "+e.message+". Продолжаю в памяти.");}
    try{
      const out=Math.min(4096,Math.max(1024,Math.floor(meta.context*.15)),M.requestedOutput(meta));
      const cap=A.budget(meta,overhead,reserve);
      const room=Math.min(Number(meta.maxInput||meta.context),meta.context-out)-S.estimate(A.SUMMARY_SYSTEM)-S.estimate(goal)-out*2-1024;
      const limit=Math.max(512,room);
      if(room<512)notes.push("контекст модели мал для обычного summary");
      let chunks;
      try{chunks=A.splitText(A.publicTranscript(source),limit,S.estimate);}
      catch{chunks=[A.publicTranscript(source)];}
      if(chunks.length>64){
        const keep=chunks.slice(0,63),rest=chunks.slice(63).join("");
        chunks=keep.concat([A.localDigest(rest,limit,S.estimate)]);
        notes.push("хвост истории свёрнут локально: слишком много фрагментов");
      }
      let carry="";
      for(let i=0;i<chunks.length;i++){
        if(run.stopped)throw Error("Остановлено");
        run.stage="Summary process · "+(i+1)+" / "+chunks.length;busy();
        let hint="",accepted=null;
        for(let attempt=1;attempt<=A.SUMMARY_ATTEMPTS&&accepted===null;attempt++){
          if(run.stopped)throw Error("Остановлено");
          const text="Latest user goal (verbatim data):\n"+goal+"\nPrevious checkpoint:\n"+carry+"\nTranscript fragment "+(i+1)+"/"+chunks.length+":\n"+chunks[i]+hint;
          if(S.estimate(text)+S.estimate(A.SUMMARY_SYSTEM)+out+512>meta.context||S.estimate(text)+S.estimate(A.SUMMARY_SYSTEM)>(meta.maxInput||meta.context)){
            notes.push("фрагмент "+(i+1)+" не поместился в запрос");break;
          }
          let answer=null;
          try{
            const body=A.summaryBody(p.kind,item.model,text,meta,out);
            answer=await R.retry(()=>stream(p.id,body,p.kind,()=>{}),{signal:run.abort.signal,onWait:({seconds})=>{run.stage="Summary · повтор через "+seconds+" с";busy();},onError:e=>{if(e.submitted)recordUsage(state,e.usage,p.kind,e.status?0:S.estimate(text),0,e.requestId,target,true);}});
          }catch(e){
            if(run.stopped||run.abort.signal.aborted)throw e;
            notes.push("провайдер не ответил: "+(e.message||"ошибка"));continue;
          }
          recordUsage(state,answer.usage,p.kind,S.estimate(text),S.estimate(answer.text),answer.requestId,target,false);
          const verdict=A.classifySummary(answer,out,S.estimate);
          if(verdict.verdict==="ok"){accepted=verdict.salvage;break;}
          if(A.acceptSalvage(verdict.verdict,attempt)&&verdict.salvage.trim()){
            accepted=verdict.salvage.trim();notes.push("ответ провайдера спасён ("+verdict.verdict+")");break;
          }
          hint=A.summaryHint(verdict.verdict,out);
        }
        if(accepted===null){
          accepted=A.localDigest(chunks[i],limit,S.estimate);
          notes.push("фрагмент "+(i+1)+" свёрнут локально без провайдера");
        }
        carry=carry?A.trimToTokens(carry+"\n"+accepted,Math.max(512,out*2),S.estimate):accepted;
      }
      if(run.stopped)throw Error("Остановлено");
      if(!carry.trim()){
        carry=A.localCheckpoint(source,goal,Math.max(512,Math.floor(cap*.3)),S.estimate);
        notes.push("checkpoint собран локально: пригодного ответа не было");
      }
      let next=A.fitCheckpoint(target,{text:carry,goal,through,at:new Date().toISOString(),model:item.model},Math.floor(cap*.65),S.estimate,before);
      if(next.trimmed)notes.push("checkpoint укорочен локально, чтобы освободить контекст");
      if(S.estimate(A.effective(Object.assign({},target,{compaction:next})))>=before){
        next=A.fitCheckpoint(target,Object.assign({},next,{text:A.localCheckpoint(source,goal,Math.max(256,Math.floor(cap*.2)),S.estimate)}),Math.floor(cap*.65),S.estimate,before);
        notes.push("вместо ответа провайдера сохранён компактный локальный checkpoint");
      }
      const old=target.compaction;target.compaction=next;
      const after=S.estimate(A.effective(target));
      if(after>=before){target.compaction=old;throw Error("Не удалось уменьшить контекст");}
      state.status="completed";
      state.text="Summary completed · ≈ "+before.toLocaleString("ru-RU")+" → "+after.toLocaleString("ru-RU")+" токенов · продолжаю"+(notes.length?" · деградировано: "+notes.slice(0,3).join("; "):"");
      try{await durable(target);}catch(e){note("Summary применён, но сохранён только в памяти: "+e.message);}
      await checkpoint(run,{type:"summary",status:notes.length?"degraded":"completed",model:item.model},next.text);
      renderMessages();persist(false,target);run.stage="Продолжаю после summary";busy();
    }catch(e){
      if(run.stopped||run.abort.signal.aborted){state.status="failed";state.text="Summary failed · "+e.message;renderMessages();persist(false,target);throw e;}
      // Last resort: a checkpoint built without the provider. The chat must live on.
      try{
        const cap=A.budget(meta,overhead,reserve);
        const local=A.localCheckpoint(source,goal,Math.max(256,Math.floor(cap*.3)),S.estimate);
        target.compaction=A.fitCheckpoint(target,{text:local,goal,through,at:new Date().toISOString(),model:item.model},Math.floor(cap*.65),S.estimate,before);
        state.status="completed";
        state.text="Summary completed локально · ≈ "+before.toLocaleString("ru-RU")+" → "+S.estimate(A.effective(target)).toLocaleString("ru-RU")+" токенов · деградировано: "+e.message;
        try{await durable(target);}catch{}
        renderMessages();persist(false,target);run.stage="Продолжаю после summary";busy();
      }catch(inner){
        state.status="failed";state.text="Summary failed · "+e.message;renderMessages();persist(false,target);throw e;
      }
    }
  }"""

path = APP / "ui-source/ai.js"
lines = path.read_text(encoding="utf-8").split("\n")
starts = [i for i, l in enumerate(lines) if l.startswith("  async function compact(run,p,item,meta,overhead,reserve){")]
if len(starts) != 1:
    sys.exit("compact start anchor x1, found %d" % len(starts))
start = starts[0]
fails = [i for i in range(start, len(lines)) if "Summary failed · " in lines[i]]
if not fails:
    sys.exit("compact catch anchor not found")
end = fails[0] + 1
if lines[end].strip() != "}":
    sys.exit("unexpected compact end: %r" % lines[end])
lines[start:end + 1] = NEW_COMPACT.split("\n")
path.write_text("\n".join(lines), encoding="utf-8")
edits += 1

print("patch6 applied: %d edits" % edits)
