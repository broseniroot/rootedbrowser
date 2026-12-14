// Verify read-only translation for the setup preview, including plural forms.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
const src=readFileSync(new URL('../ui-source/i18n.js',import.meta.url),'utf8');
const messages={
  'en-US':{plain:'Hello {name}',n:{one:'{count} item',other:'{count} items'}},
  'ru-RU':{plain:'Привет, {name}',n:{one:'{count} файл',few:'{count} файла',many:'{count} файлов',other:'{count} файла'}},
};
for(const native of [false,true])for(const locale of ['en-US','ru-RU']){
  const events=[],writes=[],reads=[];
  const root={dataset:{locale},lang:locale};
  const sandbox={document:{documentElement:root},addEventListener(){},
    localStorage:{getItem:key=>{reads.push(key);return null},setItem:(...args)=>writes.push(args)},
    dispatchEvent:e=>events.push(e)};
  if(native)sandbox.cefQuery=q=>writes.push(q);
  sandbox.window=sandbox;
  runInNewContext(src.replace('/*ROOTED_MESSAGES*/{}',JSON.stringify(messages)),sandbox);
  const i=sandbox.RootedI18n;
  const before=JSON.stringify(root);
  assert.equal(i.tFor('ru-RU','plain',{name:'A'}),'Привет, A');
  assert.equal(i.tFor('en-US','plain',{name:'Я'}),'Hello Я');
  for(const [count,ru,en] of [[1,'файл','item'],[2,'файла','items'],[11,'файлов','items'],[21,'файл','items']]){
    assert.equal(i.tFor('ru-RU','n',{count}),count+' '+ru);
    assert.equal(i.tFor('en-US','n',{count}),count+' '+en);
    assert.equal(i.t('n',{count}),count+' '+(locale==='ru-RU'?ru:en));
  }
  for(const invalid of ['fr-FR','ru','',undefined,null,'__proto__'])assert.throws(()=>i.tFor(invalid,'plain'),{name:'RangeError'});
  assert.equal(i.tFor('en-US','missing'),'[missing]');
  assert.equal(i.locale,locale);
  assert.equal(JSON.stringify(root),before);
  assert.deepEqual([...writes,...reads,...events],[]);
  console.log('PASS tFor',locale,native?'native':'preview','plurals, unknown locale, no events or writes');
}
