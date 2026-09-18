// Execute production extension with real Node WebCrypto, synthetic cookie data,
// stub permission/download APIs. Does NOT execute Chrome permissions or CNG.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {webcrypto} from 'node:crypto';
const source=fs.readFileSync(new URL('../transfer-extension/transfer.js',import.meta.url),'utf8');
const manifest=JSON.parse(fs.readFileSync(new URL('../transfer-extension/manifest.json',import.meta.url),'utf8'));
const fixtureCookie=()=>({domain:'.example.test',hostOnly:false,name:'TEST_ONLY',value:'SYNTHETIC_ONLY',path:'/private',secure:true,httpOnly:true,session:false,sameSite:'lax',expirationDate:2000000000,storeId:'0'});
const passphrase='TEST_ONLY_длинный_пароль_🔑';
async function fixture(options={}) {
  const nodes=new Map(['export','status','passphrase','consent'].map(id=>[id,{disabled:false,value:'',textContent:'',checked:true,addEventListener(_,fn){this.click=fn;}}]));
  nodes.get('passphrase').value=options.password??passphrase;nodes.get('consent').checked=options.consent??true;
  const calls=[],cookies=[fixtureCookie(),{...fixtureCookie(),name:'PARTITIONED',partitionKey:{topLevelSite:'https://other.test',hasCrossSiteAncestor:true}}];
  let blob,download;
  const chrome={permissions:{request:async request=>{calls.push(['request',request]);return options.granted??true;},remove:async request=>{calls.push(['remove',request]);if(options.removeError)throw Error('permission error');return true;}},
    cookies:{getAll:async request=>{calls.push(['cookies',request]);if(options.readError)throw Error('read error');return cookies;}},
    downloads:{download:async request=>{calls.push(['download',request]);download=request;return 1;}}};
  vm.runInNewContext(source,{document:{getElementById:id=>nodes.get(id)},chrome,crypto:webcrypto,TextEncoder,Uint8Array,Blob,btoa,
    URL:{createObjectURL:value=>{blob=value;return 'blob:synthetic';},revokeObjectURL:value=>calls.push(['revoke',value])},setTimeout:fn=>{fn();return 1;}});
  await nodes.get('export').click({isTrusted:options.trusted??true});
  return {nodes,calls,cookies,blob,download};
}
async function decrypt(envelope,password=passphrase) {
  const key=await webcrypto.subtle.importKey('raw',new TextEncoder().encode(password),'PBKDF2',false,['deriveKey']);
  const aes=await webcrypto.subtle.deriveKey({name:'PBKDF2',hash:'SHA-256',salt:Buffer.from(envelope.salt,'base64'),iterations:envelope.iterations},key,{name:'AES-GCM',length:256},false,['decrypt']);
  return webcrypto.subtle.decrypt({name:'AES-GCM',iv:Buffer.from(envelope.iv,'base64'),tagLength:128},aes,Buffer.from(envelope.data,'base64'));
}
test('explicit consent, trusted action and password length precede permissions',async()=>{
  for(const options of [{consent:false},{trusted:false},{password:'short'},{password:'x'.repeat(1025)}])assert.equal((await fixture(options)).calls.length,0);
});
test('export preserves scope in authenticated ciphertext and clears owned secrets',async()=>{
  const f=await fixture();assert.equal(f.calls.filter(x=>x[0]==='request').length,1);assert.equal(f.calls.filter(x=>x[0]==='remove').length,1);
  const envelope=JSON.parse(await f.blob.text());assert.equal(envelope.format,'rooted.cookie-transfer/v1');assert.equal(envelope.iterations,310000);assert.equal(envelope.kdf,'PBKDF2-SHA256');assert.equal(envelope.cipher,'AES-256-GCM');
  assert.equal(Buffer.from(envelope.salt,'base64').length,16);assert.equal(Buffer.from(envelope.iv,'base64').length,12);
  const payload=JSON.parse(new TextDecoder().decode(await decrypt(envelope)));assert.equal(payload.format,'rooted.cookies/v1');assert.deepEqual(payload.cookies[0],fixtureCookie());assert.equal(payload.cookies[1].partitionKey.hasCrossSiteAncestor,true);
  assert.ok(!(await f.blob.text()).includes('SYNTHETIC_ONLY'));assert.ok(f.cookies.every(c=>c.value===''));assert.equal(f.nodes.get('passphrase').value,'');assert.equal(f.nodes.get('export').disabled,false);assert.equal(f.download.saveAs,true);
});
test('wrong passphrase and changed authentication tag fail decryption',async()=>{
  const f=await fixture(),envelope=JSON.parse(await f.blob.text());await assert.rejects(()=>decrypt(envelope,'wrong'));
  const bytes=Buffer.from(envelope.data,'base64');bytes[bytes.length-1]^=1;await assert.rejects(()=>decrypt({...envelope,data:bytes.toString('base64')}));
});
test('denied permission and read errors never create a transfer file',async()=>{
  for(const options of [{granted:false},{readError:true}]){const f=await fixture(options);assert.equal(f.blob,undefined);assert.equal(f.calls.filter(x=>x[0]==='remove').length,1);assert.equal(f.nodes.get('passphrase').value,'');assert.equal(f.nodes.get('export').disabled,false);}
});
test('failed permission removal explicitly tells the user to remove the helper',async()=>{
  const f=await fixture({removeError:true});assert.match(f.nodes.get('status').textContent,/Удалите расширение/);
});
test('helper has no incognito, network or permanently granted cookie access',()=>{
  assert.equal(manifest.incognito,'not_allowed');assert.deepEqual(manifest.permissions,['downloads']);assert.deepEqual(manifest.optional_permissions,['cookies']);assert.match(manifest.content_security_policy.extension_pages,/connect-src 'none'/);
  assert.doesNotMatch(source,/fetch\(|XMLHttpRequest|WebSocket|localStorage|sessionStorage/);
});
