/* User-only settings. Saved tokens are never returned, cached or logged. */
(()=>{
'use strict';const box=document.getElementById('notificationSettings');if(!box)return;
const tr = (key, fallback, params) => window.RootedI18n?.t(key, params) ??
    (params ? fallback.replace(/\{(\w+)\}/g, (_, name) => params[name]) : fallback);
const R=RootedUI,$=id=>document.getElementById(id);let config={},busy=false;
const status=text=>{$('notificationStatus').textContent=text;};
async function load(){
 config=await R.json({cmd:'notificationsGet'});
 for(const key of ['desktop','always','includeTitle','includeSummary'])$('notify-'+key).checked=!!config[key];
 for(const key of ['telegram','discord']){const p=config[key]||{};$('notify-'+key).checked=!!p.enabled;$('notify-'+key+'-target').value=p.target||'';$('notify-'+key+'-token').value='';$('notify-'+key+'-clear').checked=false;}
 $('notify-discord-type').value=config.discord?.targetType||'channel';
 $('notify-telegram-feedback').checked=!!config.telegram?.feedback;
 $('notify-telegram-control').checked=!!config.telegram?.control;
 refreshLabels();
}
function refreshLabels(){
 for(const key of ['telegram','discord']){
  const p=config[key]||{};
  $('notify-'+key+'-saved').textContent=p.hasToken?tr("settings.notify.saved", "Токен сохранён в Windows DPAPI"):tr("settings.notify.unset", "Токен не задан");
  const enabled=!!p.enabled&&!!p.hasToken;
  const el=$('notify-'+key+'-state');
  el.textContent=enabled?tr("settings.notify.connected", "Подключён"):tr("settings.notify.disconnected", "Не подключён");
  el.classList.toggle('connected',enabled);
 }
 preview();
}
function preview(){$('notify-preview-summary').textContent=$('notify-includeSummary').checked?tr("settings.notify.withSummary", "Страница изучена. Основные выводы собраны; полный результат доступен в диалоге."):tr("settings.notify.noSummary", "Краткий итог выключен. Передаётся только факт готовности.");$('notify-preview-title').hidden=!$('notify-includeTitle').checked;}
for(const key of ['includeSummary','includeTitle'])$('notify-'+key).addEventListener('change',preview);
function lock(v){busy=v;box.querySelectorAll('button,input,select').forEach(el=>el.disabled=v);}
$('notificationSave').onclick=async()=>{
 if(busy)return;lock(true);
 try{
  const next={revision:config.revision||0};for(const key of ['desktop','always','includeTitle','includeSummary'])next[key]=$('notify-'+key).checked;
  for(const key of ['telegram','discord']){const token=$('notify-'+key+'-token').value.trim();next[key]={enabled:$('notify-'+key).checked,target:$('notify-'+key+'-target').value.trim(),clearToken:$('notify-'+key+'-clear').checked,targetType:key==='discord'?$('notify-discord-type').value:'chat',...(token?{token}:{})};}
  next.telegram.feedback=$('notify-telegram-feedback').checked;
  next.telegram.control=$('notify-telegram-control').checked;
  try{await R.json({cmd:'notificationsSave',config:next});}finally{for(const key of ['telegram','discord']){if(next[key]?.token)next[key].token='';$('notify-'+key+'-token').value='';}}
  await load();status(tr("settings.notify.savedSettings", "Сохранено. Токены не доступны модели."));
 }catch(e){status(e.message||String(e));}finally{lock(false);}
};
for(const key of ['telegram','discord'])$('notify-'+key+'-test').onclick=async()=>{
 if(busy)return;lock(true);status(tr("settings.notify.sending", "Отправляю тест по сохранённым настройкам…"));
 try{const r=await R.json({cmd:'notificationsTest',channel:key});status(r.message||(r.ok?tr("settings.notify.sent", "Отправлено"):tr("settings.notify.failed", "Не удалось отправить")));}catch(e){status(e.message||String(e));}finally{lock(false);}
};
for(const key of ['telegram','discord'])$('notify-'+key+'-clear').onchange=()=>{if($('notify-'+key+'-clear').checked)$('notify-'+key).checked=false;};
addEventListener('rooted-locale',refreshLabels);
load().catch(e=>status(e.message||String(e)));
})();
