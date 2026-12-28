'use strict';
// ZIPs are decoded locally, then only manifest-listed runtime files are sent in
// bounded, authenticated requests. The robot independently verifies every hash.
const updateUpload={busy:false,cancel:false,id:null,poll:null,data:null,failure:null};
const updateZipLimit=64*1024*1024;
function updateZipPath(name){return /^[A-Za-z0-9_+./-]+$/.test(name)&&!name.startsWith('/')&&!name.includes('..')&&!name.includes('//');}
function updateZipIndex(buffer){
 const bytes=new Uint8Array(buffer),view=new DataView(buffer),entries=new Map();
 const bad=()=>{throw new Error('update_zip');};
 if(bytes.length<22||bytes.length>updateZipLimit)bad();
 let end=-1;
 for(let p=bytes.length-22;p>=Math.max(0,bytes.length-65557);p--)if(view.getUint32(p,true)===0x06054b50&&p+22+view.getUint16(p+20,true)===bytes.length){end=p;break;}
 if(end<0||view.getUint16(end+4,true)||view.getUint16(end+6,true))bad();
 const count=view.getUint16(end+10,true),size=view.getUint32(end+12,true),offset=view.getUint32(end+16,true);
 if(!count||count>4096||count!==view.getUint16(end+8,true)||offset+size!==end)bad();
 let p=offset,total=0;
 for(let i=0;i<count;i++){
  if(p+46>end||view.getUint32(p,true)!==0x02014b50)bad();
  const flags=view.getUint16(p+8,true),method=view.getUint16(p+10,true),crc=view.getUint32(p+16,true),compressed=view.getUint32(p+20,true),length=view.getUint32(p+24,true);
  const namesize=view.getUint16(p+28,true),extra=view.getUint16(p+30,true),comment=view.getUint16(p+32,true),local=view.getUint32(p+42,true),attributes=view.getUint32(p+38,true);
  if(p+46+namesize+extra+comment>end||view.getUint16(p+34,true)||flags&1||![0,8].includes(method))bad();
  const name=new TextDecoder('utf-8',{fatal:true}).decode(bytes.subarray(p+46,p+46+namesize));
  const kind=(attributes>>>16)&0xf000;
  if(!updateZipPath(name)||entries.has(name)||(kind&&kind!==0x8000&&kind!==0x4000)||length>20*1024*1024)bad();
  total+=length;if(total>128*1024*1024)bad();
  if(local+30>offset||view.getUint32(local,true)!==0x04034b50||view.getUint16(local+8,true)!==method||view.getUint16(local+6,true)!==flags)bad();
  const localName=view.getUint16(local+26,true),localExtra=view.getUint16(local+28,true),start=local+30+localName+localExtra;
  if(start+compressed>offset||localName!==namesize||new TextDecoder().decode(bytes.subarray(local+30,local+30+localName))!==name)bad();
  entries.set(name,{name,method,crc,length,compressed,start,directory:name.endsWith('/')});
  p+=46+namesize+extra+comment;
 }
 if(p!==end)bad();
 return {bytes,entries};
}
function updateCrc32(bytes){
 let crc=0xffffffff;
 for(const byte of bytes){crc^=byte;for(let i=0;i<8;i++)crc=(crc>>>1)^((crc&1)?0xedb88320:0);}
 return (crc^0xffffffff)>>>0;
}
async function updateZipRead(zip,entry,limit=20*1024*1024){
 if(!entry||entry.directory||entry.length>limit)throw new Error('update_zip');
 const raw=zip.bytes.subarray(entry.start,entry.start+entry.compressed);
 if(entry.method===0){if(raw.length!==entry.length||updateCrc32(raw)!==entry.crc)throw new Error('update_checksum');return raw;}
 if(typeof DecompressionStream==='undefined')throw new Error('update_browser');
 // gzip is supported on LAN HTTP too; no Web Crypto or downloaded library is needed.
 const trailer=new Uint8Array(8),tail=new DataView(trailer.buffer);tail.setUint32(0,entry.crc,true);tail.setUint32(4,entry.length,true);
 const stream=new Blob([new Uint8Array([31,139,8,0,0,0,0,0,0,3]),raw,trailer]).stream().pipeThrough(new DecompressionStream('gzip'));
 const reader=stream.getReader(),out=new Uint8Array(entry.length);let offset=0;
 try{for(;;){const {value,done}=await reader.read();if(done)break;if(offset+value.length>out.length){await reader.cancel();throw new Error('update_zip');}out.set(value,offset);offset+=value.length;}}
 catch(error){if(error.message==='update_zip')throw error;throw new Error('update_checksum');}
 if(offset!==out.length)throw new Error('update_zip');return out;
}
async function updatePackageRead(file){
 if(!file||!file.name.toLowerCase().endsWith('.zip')||file.size>updateZipLimit)throw new Error('update_zip');
 const zip=updateZipIndex(await file.arrayBuffer());
 const manifests=[...zip.entries.keys()].filter(name=>name==='update-manifest.json'||name.endsWith('/update-manifest.json'));
 if(manifests.length!==1)throw new Error('update_manifest');
 const manifestName=manifests[0],root=manifestName.slice(0,-'update-manifest.json'.length),decoder=new TextDecoder('utf-8',{fatal:true});
 const manifest=decoder.decode(await updateZipRead(zip,zip.entries.get(manifestName),262144));
 const checksums=decoder.decode(await updateZipRead(zip,zip.entries.get(root+'SHA256SUMS'),262144));
 let data;try{data=JSON.parse(manifest);}catch{throw new Error('update_manifest');}
 if(data.format_version!==1||data.project!=='zigma-free'||!Array.isArray(data.files)||!data.files.length||data.files.length>256)throw new Error('update_manifest');
 const sizes=Object.create(null);
 for(const row of data.files){
  if(typeof row.source!=='string'||!updateZipPath(row.source)||row.source.endsWith('/')||Object.hasOwn(sizes,row.source))throw new Error('update_manifest');
  const entry=zip.entries.get(root+row.source);if(!entry||entry.directory)throw new Error('update_manifest');sizes[row.source]=entry.length;
 }
 const requirement=data.updater_requirement||{version:1,first_release:''};
 if(!Number.isInteger(requirement.version)||requirement.version<1||requirement.version>10000||
    (data.updater_requirement&&(typeof requirement.first_release!=='string'||!/^v?[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(requirement.first_release))))throw new Error('update_manifest');
 return {zip,root,manifest,checksums,sizes,version:data.version,requirement};
}
async function updatePackage(file){
 try{return await updatePackageRead(file);}
 catch(error){if(['update_zip','update_manifest','update_checksum','update_browser'].includes(error.message))throw error;throw new Error('update_zip');}
}
async function updateCheckCompatibility(requirement){
 let capabilities;
 try{capabilities=await api('/api/update/capabilities');}
 catch(error){const legacy=error.status===404||(error.status===400&&error.code==='Invalid JSON or duplicate keys');if(!legacy)throw error;capabilities={updater_version:1};}
 if(!Number.isInteger(capabilities.updater_version)||capabilities.updater_version<requirement.version){
  const error=new Error('update_updater_incompatible');error.code='update_updater_incompatible';throw error;
 }
}
function updateUploadMessage(code){
 const keys={update_updater_incompatible:'app.update_error_updater',update_zip:'app.update_error_zip',update_manifest:'app.update_error_manifest',update_checksum:'app.update_error_checksum',update_incompatible:'app.update_error_incompatible',update_storage:'app.update_error_storage',update_idle:'app.update_error_idle',update_busy:'app.update_error_busy',update_chunk:'app.update_error_transfer',update_session:'app.update_error_transfer',update_prepare:'app.update_error_prepare',update_browser:'app.update_error_browser'};
 return t(keys[code]||'app.update_error_transfer');
}
function updateRenderFailure(){
 const failure=updateUpload.failure;if(!failure||updateUpload.busy)return;
 const result=$('update-upload-result');result.textContent=failure.message;
 if(failure.release){const link=document.createElement('a');link.href='https://github.com/bultza/zigma-spark-980-free/releases/tag/'+encodeURIComponent(failure.release);link.textContent=tf('app.update_download_required',failure.release);link.target='_blank';link.rel='noopener noreferrer';result.append(document.createTextNode(' '),link);}
}
function updateUploadRender(data){
 if(data.id&&data.id!==updateUpload.data?.id){if(['uploading','preparing','installing'].includes(data.phase))updateUpload.failure=null;$('update-log-content').hidden=true;$('update-log-content').textContent='';}
 updateUpload.data=data;updateUpload.id=data.id||updateUpload.id;
 const active=['uploading','preparing','installing','rollback-failed'].includes(data.phase),running=['preparing','installing'].includes(data.phase);
 const phases={uploading:'app.update_phase_uploading',preparing:'app.update_phase_preparing',installing:'app.update_phase_installing',success:'app.update_phase_success','up-to-date':'app.update_phase_current',failed:'app.update_phase_failed',incompatible:'app.update_phase_incompatible',unhealthy:'app.update_phase_unhealthy','rolled-back':'app.update_phase_rollback','rollback-failed':'app.update_phase_rollback_failed',cancelled:'app.update_phase_cancelled'};
 $('update-upload-result').textContent=data.phase==='none'?'':t(phases[data.phase]||'app.update_phase_failed')+(data.version?' · '+data.version:'');
 $('update-log-actions').hidden=!data.log_available;
 $('update-upload-start').disabled=active||updateUpload.busy;$('update-package').disabled=active||updateUpload.busy;
 $('update-upload-cancel').hidden=data.phase!=='uploading';$('update-upload-cancel').disabled=updateUpload.cancel;
 updateRenderFailure();
 for(const id of ['update-log-view','update-log-download'])$(id).hidden=!data.log_available;
 if(running){$('update-upload-progress').hidden=false;$('update-upload-progress').removeAttribute('value');}
 if(!active&&!updateUpload.busy)$('update-upload-progress').hidden=true;
 clearTimeout(updateUpload.poll);
 if(running)updateUpload.poll=setTimeout(updateUploadRefresh,2500);
}
async function updateUploadRefresh(){
 if(!app.key)return;
 try{updateUploadRender(await api('/api/update/upload'));}
 catch{if(['preparing','installing'].includes(updateUpload.data?.phase)){
  $('update-upload-result').textContent=t('app.update_reconnecting');updateUpload.poll=setTimeout(updateUploadRefresh,2500);
 }}
}
async function updateUploadSubmit(event){
 event.preventDefault();if(updateUpload.busy)return;
 updateUpload.busy=true;updateUpload.cancel=false;updateUpload.failure=null;
 $('update-upload-start').disabled=true;$('update-package').disabled=true;
 const progress=$('update-upload-progress');progress.hidden=false;progress.value=0;
 $('update-upload-result').textContent=t('app.update_reading');
 let started=false,failure='',requirement=null,incompatible=false;
 try{
  const pkg=await updatePackage($('update-package').files[0]);
  requirement=pkg.requirement;await updateCheckCompatibility(requirement);
  if(!window.confirm(tf('app.update_confirm',pkg.version)))return;
  const plan=await api('/api/update/upload/start',{method:'POST',body:JSON.stringify({manifest:pkg.manifest,checksums:pkg.checksums,sizes:pkg.sizes}),timeoutMs:30000});
  started=true;updateUploadRender(plan);
  const total=plan.files.reduce((sum,row)=>sum+(row.unchanged?0:row.size),0);let sent=0;
  for(let index=0;index<plan.files.length;index++){
   if(updateUpload.cancel)break;
   const row=plan.files[index];
   if(row.unchanged)continue;
   const bytes=await updateZipRead(pkg.zip,pkg.zip.entries.get(pkg.root+row.source));
   for(let offset=0;offset<bytes.length;offset+=6144){
    if(updateUpload.cancel)break;
    const chunk=bytes.subarray(offset,offset+6144),data=Array.from(chunk,b=>b.toString(16).padStart(2,'0')).join('');
    const body=JSON.stringify({id:plan.id,index,offset,data});
    // Chunks are idempotent, including a lost response after a successful write.
    let response;
    for(let attempt=0;attempt<2;attempt++){try{response=await api('/api/update/upload/chunk',{method:'POST',body,timeoutMs:15000});break;}catch(error){if(attempt)throw error;}}
    if(response.offset!==offset+chunk.length)throw new Error('update_chunk');
    sent+=chunk.length;progress.value=total?Math.round(sent*100/total):100;
    $('update-upload-result').textContent=tf('app.update_progress',progress.value);
   }
  }
  if(updateUpload.cancel){await api('/api/update/upload/cancel',{method:'POST',body:JSON.stringify({id:plan.id})});}
  else{updateUploadRender(await api('/api/update/upload/install',{method:'POST',body:JSON.stringify({id:plan.id}),timeoutMs:30000}));}
 }catch(error){
  const code=error.code||error.message;incompatible=code==='update_updater_incompatible';failure=incompatible&&requirement?tf('app.update_requires_release',requirement.first_release):updateUploadMessage(code);
  if(started)await api('/api/update/upload/cancel',{method:'POST',body:JSON.stringify({id:updateUpload.id})}).catch(()=>{});
  else if(['update_zip','update_manifest','update_checksum','update_browser'].includes(code))await api('/api/update/upload/start',{method:'POST',body:JSON.stringify({failure:code})}).catch(()=>{});
 }finally{updateUpload.busy=false;updateUpload.failure=failure?{message:failure,release:incompatible?requirement?.first_release:null}:null;await updateUploadRefresh();updateRenderFailure();}
}
async function updateInstallerLog(download){
 try{
  const response=await fetch('/api/update/log',{headers:{Authorization:`Bearer ${app.key}`,'X-Zigma-Request':'1'}});
  if(!response.ok)throw new Error('update_session');
  const text=await response.text();
  if(download){const url=URL.createObjectURL(new Blob([text],{type:'text/plain;charset=utf-8'})),link=document.createElement('a');link.href=url;link.download='zigma-installer.log';link.click();setTimeout(()=>URL.revokeObjectURL(url),1000);}
  else{$('update-log-content').textContent=text;$('update-log-content').hidden=false;}
 }catch(error){$('update-upload-result').textContent=updateUploadMessage(error.message);}
}
if(typeof document!=='undefined'){
 $('update-upload-form').addEventListener('submit',updateUploadSubmit);
 $('update-upload-cancel').addEventListener('click',async()=>{
  updateUpload.cancel=true;$('update-upload-cancel').disabled=true;
  if(!updateUpload.busy){await api('/api/update/upload/cancel',{method:'POST',body:JSON.stringify({id:updateUpload.id})}).catch(()=>{});await updateUploadRefresh();}
 });
 $('update-log-view').addEventListener('click',()=>updateInstallerLog(false));
 $('update-log-download').addEventListener('click',()=>updateInstallerLog(true));
 document.addEventListener('visibilitychange',()=>{if(!document.hidden)updateUploadRefresh();});
 document.querySelector('[data-page="settings"]').addEventListener('click',updateUploadRefresh);
 setTimeout(updateUploadRefresh,1000);
}
