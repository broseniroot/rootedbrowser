/* v5: transport recovery, usage, attachments and export. Never owns credentials. */
(function(root){
'use strict';
const delays = Object.freeze([2000,5000,10000]);
function error(value){
 let d=value;
 if(typeof d==='string'){try{d=JSON.parse(d);}catch{d={message:d};}}
 if(!d||typeof d!=='object')d={message:String(value)};
 const e=value instanceof Error?value:new Error(d.message||'Ошибка провайдера');
 Object.assign(e,d);
 e.status=Number(d.status)||Number(/^HTTP (\d{3})\b/i.exec(e.message)?.[1])||0;
 if(!e.retryAfterMs && d.retryAfter)e.retryAfterMs=retryAfter(d.retryAfter);
 if(!e.retryAfterMs){const s=/Retry-After:\s*(.+)$/i.exec(e.message)?.[1];if(s)e.retryAfterMs=retryAfter(s);}
 return e;
}
function retryAfter(s,now=Date.now()){
 if(/^\d+(\.\d+)?$/.test(String(s).trim()))return Number(s)*1000;
 const t=Date.parse(s);return Number.isFinite(t)?Math.max(0,t-now):0;
}
// Round 8: some providers randomly reject a request as "sensitive content"
// (HTTP 400) and accept the very same request a few seconds later.
const sensitiveDelays=Object.freeze([1500,2000,3000,4000,5000,6000,8000]);
function sensitive(e){return /sensitive content|modify your input and try again|content[_\s-]*(?:filter|policy)[_\s-]*(?:triggered|violation)?|data_inspection_failed|inappropriate content/i.test(String(e?.code||'')+' '+String(e?.message||''));}
function retryable(e){
 if(e.name==='AbortError'||e.cancelled)return false;
 if(sensitive(e))return true;
 // Quota/billing failures are terminal even if a proxy labels them 429/retryable.
 // A user may explicitly retry after changing the model/provider or balance.
 if(/insufficient[_\s-]*(?:quota|balance|credit)|credit.*insufficient|balance.*insufficient|billing[_\s-]*(?:hard[_\s-]*limit|not[_\s-]*active)|exceeded.*(?:current quota|credit balance)/i.test(String(e.code||'')+' '+String(e.message||'')))return false;
 if(e.status)return e.status===408||e.status===429||(e.status>=500&&e.status<=599);
 return e.retryable===true||['timeout','network','rate_limit_error','rate_limit_exceeded','overloaded_error','server_error'].includes(e.code)||/Network error|Response stream interrupted|таймаут|Ответ оборвался(?: без завершения)?/i.test(e.message);
}
function aborted(){return Object.assign(new Error('Остановлено пользователем'),{name:'AbortError',cancelled:true});}
function sleep(ms,signal,tick=()=>{}){
 return new Promise((resolve,reject)=>{
  if(signal?.aborted){reject(aborted());return;}
  const end=Date.now()+ms;
  const progress=()=>tick(Math.max(0,Math.ceil((end-Date.now())/1000)));
  let interval=setInterval(progress,250),timer=setTimeout(()=>finish(),ms);
  function finish(e){clearTimeout(timer);clearInterval(interval);signal?.removeEventListener('abort',cancel);e?reject(e):resolve();}
  const cancel=()=>finish(aborted());signal?.addEventListener('abort',cancel,{once:true});progress();
 });
}
async function retry(request,{signal,onWait=()=>{},onError=()=>{},wait=sleep}={}){
 for(let attempt=0;;attempt++){
  if(signal?.aborted)throw aborted();
  try{return await request(attempt);}catch(raw){
   const e=error(raw);onError(e,attempt);
   if(signal?.aborted)throw aborted();
   const list=sensitive(e)?sensitiveDelays:delays;
   if(!retryable(e)||attempt>=list.length){e.exhausted=retryable(e);throw e;}
   const pause=Math.max(list[attempt],Number(e.retryAfterMs)||0);
   if(pause>300000){e.exhausted=true;e.message+=' Автоповтор отложен: Retry-After больше 5 минут.';throw e;}
   await wait(pause,signal,seconds=>onWait({attempt:attempt+1,max:list.length,sensitive:sensitive(e),seconds,ms:pause,error:e}));
  }
 }
}
const num=v=>Number.isFinite(Number(v))?Math.max(0,Math.floor(Number(v))):0;
function usage(raw,kind,estimatedInput=0,estimatedOutput=0){
 const u=raw||{};const hasInput=Number.isFinite(u.prompt_tokens??u.input_tokens),hasOutput=Number.isFinite(u.completion_tokens??u.output_tokens);
 const cache=kind==='anthropic'?num(u.cache_read_input_tokens)+num(u.cache_creation_input_tokens):0;
 const input=hasInput?num(u.prompt_tokens??u.input_tokens)+cache:num(estimatedInput);
 const output=hasOutput?num(u.completion_tokens??u.output_tokens):num(estimatedOutput);
 return {input,output,total:input+output,estimated:!hasInput||!hasOutput};
}
function chatUsage(chat){
 const total={input:0,output:0,requests:0,estimated:false};
 for(const m of chat.messages||[]){
  const rows=m.usageAttempts?.length?m.usageAttempts:(m.usage?[usage(m.usage,m.kind)]:[]);
  for(const u of rows){total.input+=num(u.input);total.output+=num(u.output);total.requests++;total.estimated ||= !!u.estimated;}
 }
 total.total=total.input+total.output;return total;
}
function dayKey(d=new Date()){return d.getFullYear()+'-'+String(d.getMonth()+1).padStart(2,'0')+'-'+String(d.getDate()).padStart(2,'0');}
const validImage=x=>x&&typeof x.dataUrl==='string'&&/^data:image\/(png|jpeg|webp);base64,[A-Za-z0-9+/=]+$/.test(x.dataUrl)&&x.dataUrl.length<=2100000;
function imageContent(text,images,kind,vision){
 if(!images?.length)return text;
 if(!vision)throw Error('В этом диалоге есть изображения. Выберите Vision-модель; изображения не будут тихо удалены из запроса.');
 if(images.length>4||images.some(x=>!validImage(x)))throw Error('Некорректное изображение в диалоге');
 if(kind==='responses')return [{type:'input_text',text},...images.map(x=>({type:'input_image',image_url:x.dataUrl}))];
 if(kind==='anthropic')return [{type:'text',text},...images.map(x=>({type:'image',source:{type:'base64',media_type:x.dataUrl.split(';')[0].slice(5),data:x.dataUrl.split(',')[1]}}))];
 return [{type:'text',text},...images.map(x=>({type:'image_url',image_url:{url:x.dataUrl}}))];
}
async function imageFromBlob(blob,name='Изображение'){
 if(!['image/png','image/jpeg','image/webp'].includes(blob.type))throw Error('Поддерживаются PNG, JPEG и WebP. SVG и анимации не отправляются.');
 if(blob.size>12*1024*1024)throw Error('Исходное изображение: максимум 12 МБ.');
 const url=URL.createObjectURL(blob),img=new Image();
 try{
  await new Promise((ok,no)=>{img.onload=ok;img.onerror=()=>no(Error('Не удалось декодировать изображение'));img.src=url;});
  if(!img.naturalWidth||!img.naturalHeight||img.naturalWidth*img.naturalHeight>50000000)throw Error('Изображение слишком большое.');
  const scale=Math.min(1,2048/Math.max(img.naturalWidth,img.naturalHeight));
  const canvas=document.createElement('canvas');canvas.width=Math.max(1,Math.round(img.naturalWidth*scale));canvas.height=Math.max(1,Math.round(img.naturalHeight*scale));
  const ctx=canvas.getContext('2d');ctx.fillStyle='#fff';ctx.fillRect(0,0,canvas.width,canvas.height);ctx.drawImage(img,0,0,canvas.width,canvas.height);
  let dataUrl=canvas.toDataURL('image/jpeg',.86);
  if(dataUrl.length>2000000)dataUrl=canvas.toDataURL('image/jpeg',.62);
  const result={id:crypto.randomUUID(),name:String(name).slice(0,120),width:canvas.width,height:canvas.height,dataUrl};
  if(!validImage(result))throw Error('После сжатия изображение больше 1,5 МБ. Уменьшите его.');
  return result;
 }finally{URL.revokeObjectURL(url);img.src='';}
}
function markdown(chat){
 const one=s=>String(s||'').replace(/[\r\n]+/g,' ').trim();
 const fence=s=>{const text=String(s||'');const n=Math.max(3,...[...text.matchAll(/`+/g)].map(m=>m[0].length+1));const f='`'.repeat(n);return f+'json\n'+text+'\n'+f;};
 const lines=['# '+one(chat.title||'Диалог ROOTED AI'),'','Экспортировано: '+new Date().toISOString(),'','> Обычный .md не зашифрован. Изображения не встраиваются; контекст и технические данные — ниже.',''];
 for(const m of chat.messages||[]){
  if(m.role==='user')lines.push('## Вы','',m.text||'','');
  else if(m.role==='assistant')lines.push('## '+one(m.modelLabel||m.model||'ROOTED AI')+(m.incomplete?' · ответ не завершён':''),'',m.text||'','');
  else if(m.role==='event')lines.push('> '+one(m.text),'');
  else if(m.role==='error')lines.push('## Ошибка / остановка','',m.text||'','');
  else if(m.role==='tool')lines.push('### Инструмент: '+one(m.name),'',fence(JSON.stringify({arguments:m.args,result:m.data,durationMs:m.durationMs},null,2)),'');
  for(const a of m.retryHistory||[])if(a.text)lines.push('### Частичный ответ попытки '+a.attempt,'',a.text,'');
  if(m.context)lines.push('### Контекст страницы','',fence(JSON.stringify(m.context,null,2)),'');
  for(const x of m.images||[])lines.push('Изображение: '+one(x.name)+' ('+num(x.width)+' × '+num(x.height)+'); пиксели остаются в зашифрованной истории.','');
 }
 const u=chatUsage(chat);lines.push('---','Токены: '+(u.estimated?'≈ ':'')+u.input+' вход / '+u.output+' выход · '+u.requests+' запросов.','');return lines.join('\n');
}
function notificationSummary(value){
 const clean=String(value||'').slice(0,40000)
  .replace(/```[\s\S]*?(?:```|$)/g,' [Фрагмент кода] ')
  .replace(/!\[[^\]]*\]\([^)]*\)/g,'').replace(/\[([^\]]+)\]\([^)]*\)/g,'$1')
  .replace(/https?:\/\/[^\s<>]+/g,'[ссылка]').replace(/<[^>]*>/g,'')
  .replace(/(?:api[_ -]?key|token|password|пароль|секрет)\s*[:=]\s*[^\s,;]+/gi,'[секрет скрыт]')
  .replace(/(?:sk|sess)-[A-Za-z0-9_-]{12,}/g,'[ключ скрыт]')
  .replace(/^\s*[#>*-]+\s*/gm,'').replace(/[*_`~]/g,'').replace(/\s+/g,' ').trim();
 const sentences=clean.match(/[^.!?]+[.!?]+(?:\s|$)|[^.!?]+$/g)||[clean];
 let excerpt='';for(const sentence of sentences.slice(0,3)){if((excerpt+sentence).length>480)break;excerpt+=sentence;}
 if(!excerpt)excerpt=[...clean].slice(0,477).join('')+(clean.length>477?'…':'');
 return excerpt.trim();
}
const api={notificationSummary,delays,sensitiveDelays,sensitive,error,retryAfter,retryable,retry,sleep,usage,chatUsage,dayKey,imageContent,validImage,imageFromBlob,markdown};
if(typeof module!=='undefined')module.exports=api;root.RootedAIRuntime=api;
})(globalThis);
