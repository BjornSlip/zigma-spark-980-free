'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),zlib=require('node:zlib');
const web=path.join(__dirname,'../../src/web');
const ctx={Blob,DecompressionStream,TextDecoder,Uint8Array,DataView,Map,console};
vm.createContext(ctx);vm.runInContext(fs.readFileSync(path.join(web,'update.js'),'utf8'),ctx);
function archive(files){
 const local=[],central=[];let offset=0;
 for(const [name,text,options={}] of files){
  const data=Buffer.from(text),method=options.stored?0:8,compressed=method?zlib.deflateRawSync(data):data,n=Buffer.from(name);
  const crc=ctx.updateCrc32(data),head=Buffer.alloc(30),record=Buffer.alloc(46);
  head.writeUInt32LE(0x04034b50);head.writeUInt16LE(20,4);head.writeUInt16LE(method,8);head.writeUInt32LE(crc,14);head.writeUInt32LE(compressed.length,18);head.writeUInt32LE(data.length,22);head.writeUInt16LE(n.length,26);
  record.writeUInt32LE(0x02014b50);record.writeUInt16LE(20,4);record.writeUInt16LE(20,6);record.writeUInt16LE(method,10);record.writeUInt32LE(crc,16);record.writeUInt32LE(compressed.length,20);record.writeUInt32LE(data.length,24);record.writeUInt16LE(n.length,28);record.writeUInt32LE(offset,42);
  local.push(head,n,compressed);central.push(record,n);offset+=head.length+n.length+compressed.length;
 }
 const directory=Buffer.concat(central),end=Buffer.alloc(22);end.writeUInt32LE(0x06054b50);end.writeUInt16LE(files.length,8);end.writeUInt16LE(files.length,10);end.writeUInt32LE(directory.length,12);end.writeUInt32LE(offset,16);
 return Buffer.concat([...local,directory,end]);
}
const file=bytes=>({name:'zigma-deployment-test.zip',size:bytes.length,arrayBuffer:async()=>bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.length)});
const manifest=JSON.stringify({format_version:1,project:'zigma-free',version:'test',files:[{source:'web/src/app.js'}]});
const fixture=(extra=[])=>archive([['release/update-manifest.json',manifest],['release/SHA256SUMS','a'.repeat(64)+'  web/src/app.js\n'],['release/web/src/app.js','test payload'],...extra]);
(async()=>{
 const pkg=await ctx.updatePackage(file(fixture()));
 assert.equal(pkg.version,'test');assert.equal(pkg.sizes['web/src/app.js'],12);
 assert.equal(new TextDecoder().decode(await ctx.updateZipRead(pkg.zip,pkg.zip.entries.get('release/web/src/app.js'))),'test payload');
 const stored=archive([['file','stored',{stored:true}]]),zip=ctx.updateZipIndex(await file(stored).arrayBuffer());
 assert.equal(new TextDecoder().decode(await ctx.updateZipRead(zip,zip.entries.get('file'))),'stored');
 await assert.rejects(ctx.updatePackage(file(archive([['app.js','no manifest']]))),/update_manifest/);
 await assert.rejects(ctx.updatePackage(file(fixture([['release/update-manifest.json',manifest]]))),/update_zip/);
 await assert.rejects(ctx.updatePackage(file(fixture([['../escape','unsafe']]))),/update_zip/);
 await assert.rejects(ctx.updatePackage(file(fixture([['release/other/update-manifest.json',manifest]]))),/update_manifest/);
 const broken=fixture();broken[50]^=255;await assert.rejects(ctx.updatePackage(file(broken)));
 const forged=Buffer.from(stored);forged.writeUInt32LE(100000000,stored.indexOf(Buffer.from([0x50,0x4b,0x01,0x02]))+24);
 assert.throws(()=>ctx.updateZipIndex(forged.buffer.slice(forged.byteOffset,forged.byteOffset+forged.length)),/update_zip/);
 await assert.rejects(ctx.updatePackage({name:'old.zip',size:65*1024*1024}),/update_zip/);
 const dictionaries=['en','es','de','ru'].map(lang=>JSON.parse(fs.readFileSync(path.join(web,`lang-${lang}.json`))));
 const source=fs.readFileSync(path.join(web,'update.js'),'utf8');
 for(const key of new Set(source.match(/(?:app|html)\.update_[a-z_]+/g)))for(const dictionary of dictionaries)assert.equal(typeof dictionary[key],'string',key);
 const html=fs.readFileSync(path.join(web,'index.html'),'utf8');
 for(const id of ['update-upload-form','update-package','update-upload-start','update-upload-cancel','update-upload-result','update-log-view','update-log-download','update-log-content'])assert(html.includes(`id="${id}"`));
 assert(html.indexOf('id="update-upload-form"')>html.indexOf('id="update-check-form"'));
 const elements={};ctx.$=id=>elements[id]||(elements[id]={hidden:false,textContent:'',disabled:false,removeAttribute(){}});
 ctx.t=key=>dictionaries[0][key];ctx.tf=(key,value)=>ctx.t(key).replace('{0}',value);ctx.clearTimeout=()=>{};ctx.setTimeout=()=>1;
 ctx.updateUploadRender({phase:'success',version:'test',log_available:true});
 assert.match(elements['update-upload-result'].textContent,/completed and verified/);assert(!elements['update-log-download'].hidden);
 ctx.updateUploadRender({phase:'up-to-date',version:'test',changed:0,log_available:true});
 assert.match(elements['update-upload-result'].textContent,/No changes are needed/);assert(!elements['update-upload-start'].disabled);assert(!elements['update-log-download'].hidden);
 ctx.updateUploadRender({phase:'rolled-back',log_available:true});assert.match(elements['update-upload-result'].textContent,/previous files were restored/);
 ctx.updateUploadRender({phase:'preparing',log_available:true});assert(elements['update-upload-start'].disabled);
 assert.match(ctx.updateUploadMessage('update_idle'),/idle robot/);
 assert.match(ctx.updateUploadMessage('arbitrary-server-error'),/transfer/);
 const appSource=fs.readFileSync(path.join(web,'app.js'),'utf8'),apiSource=appSource.slice(appSource.indexOf('async function api('),appSource.indexOf('function changePage('));
 const apiContext={AbortController,app:{key:'fixture'},$:()=>({open:false}),t:()=>'',setTimeout:()=>1,clearTimeout:()=>{},updateUploadMessage:()=> 'Translated update error',fetch:async()=>({ok:false,status:409,json:async()=>({error:'update_busy'})})};
 vm.createContext(apiContext);vm.runInContext(apiSource,apiContext);
 await assert.rejects(apiContext.api('/api/commands'),error=>error.message==='Translated update error'&&error.code==='update_busy');
 console.log('PASS: deployment ZIP parsing, bounded decompression, corrupt/unsafe packages, translations and upload/log states');
})().catch(error=>{console.error(error);process.exit(1);});
