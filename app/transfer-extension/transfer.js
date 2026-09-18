(() => {
  'use strict';
  const $=id=>document.getElementById(id), button=$('export'), status=$('status'), password=$('passphrase');
  const encode=bytes=>{ let s=''; for(let i=0;i<bytes.length;i+=16384) s+=String.fromCharCode(...bytes.subarray(i,i+16384)); return btoa(s); };
  button.addEventListener('click',async event=>{
    if(!event.isTrusted || button.disabled) return;
    if(!$('consent').checked) {status.textContent='Сначала подтвердите согласие на перенос.';return;}
    if(password.value.length<12 || password.value.length>1024) {status.textContent='Укажите отдельный пароль длиной от 12 до 1024 символов.';return;}
    button.disabled=true; status.textContent='Ожидаем разрешение исходного браузера…';
    let cookies=[], plain=null, secret=null, blobUrl='';
    try {
      const granted=await chrome.permissions.request({permissions:['cookies'],origins:['<all_urls>']});
      if(!granted) throw new Error('Разрешение отменено. Cookies не экспортированы.');
      secret=new TextEncoder().encode(password.value); password.value='';
      status.textContent='Читаем cookies текущего обычного профиля…';
      cookies=await chrome.cookies.getAll({});
      if(cookies.length>100000) throw new Error('Слишком много cookies для одного файла переноса.');
      // Only the browser-produced API records. Preserve hostOnly/session/partition
      // metadata; never infer or widen a cookie scope during export.
      plain=new TextEncoder().encode(JSON.stringify({format:'rooted.cookies/v1',exportedAt:new Date().toISOString(),cookies}));
      if(plain.byteLength>23*1024*1024) throw new Error('Файл cookies слишком большой для безопасного переноса.');
      const salt=crypto.getRandomValues(new Uint8Array(16)),iv=crypto.getRandomValues(new Uint8Array(12));
      const material=await crypto.subtle.importKey('raw',secret,'PBKDF2',false,['deriveKey']); secret.fill(0);secret=null;
      const key=await crypto.subtle.deriveKey({name:'PBKDF2',hash:'SHA-256',salt,iterations:310000},material,{name:'AES-GCM',length:256},false,['encrypt']);
      const encrypted=new Uint8Array(await crypto.subtle.encrypt({name:'AES-GCM',iv,tagLength:128},key,plain));
      plain.fill(0);plain=null;
      const count=cookies.length, isolated=cookies.filter(c=>c.partitionKey || c.firstPartyDomain || c.sameParty).length;
      for(const cookie of cookies) cookie.value=''; cookies=[];
      const envelope={format:'rooted.cookie-transfer/v1',kdf:'PBKDF2-SHA256',iterations:310000,cipher:'AES-256-GCM',salt:encode(salt),iv:encode(iv),data:encode(encrypted)};
      blobUrl=URL.createObjectURL(new Blob([JSON.stringify(envelope)],{type:'application/json'}));
      await chrome.downloads.download({url:blobUrl,filename:'rooted-cookies.rooted-transfer.json',saveAs:true});
      const downloaded=blobUrl; blobUrl=''; setTimeout(()=>URL.revokeObjectURL(downloaded),60000);
      status.textContent=`Создан зашифрованный файл: ${count} cookies. Откройте ROOTED → Импорт → Файл cookies и введите тот же пароль.\nИзолированных cookies: ${isolated}; ROOTED пропустит их, если не может сохранить исходную изоляцию. Дождитесь завершения загрузки файла.`;
    } catch(error) {status.textContent=error?.message || 'Не удалось создать файл переноса.';}
    finally {
      password.value=''; if(secret)secret.fill(0); if(plain)plain.fill(0);
      for(const cookie of cookies) cookie.value=''; if(blobUrl)URL.revokeObjectURL(blobUrl);
      // A one-shot helper does not keep access to all sites after the operation.
      try {
        const removed=await chrome.permissions.remove({permissions:['cookies'],origins:['<all_urls>']});
        if(!removed) throw new Error('permission_not_removed');
      } catch(_) {status.textContent+='\nНе удалось отозвать временный доступ к cookies. Удалите расширение после переноса.';}
      button.disabled=false;
    }
  });
})();
