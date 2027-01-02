'use strict';
// No network or robot: exercise actual UI helpers and mocked confirmation/dispatch.
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const web=path.join(__dirname,'../../src/web'),source=fs.readFileSync(path.join(web,'app.js'),'utf8');
const english=JSON.parse(fs.readFileSync(path.join(web,'lang-en.json')));
class Element{
 constructor(){this.value='';this.options=[];this.textContent='';this.disabled=false;}
 append(option){this.options.push(option);}
 replaceChildren(){this.options=[];}
 addEventListener(){}
}
const elements=Object.fromEntries(['floor-select','floor-activate','floor-current','floor-refresh','floor-status'].map(id=>[id,new Element()]));
const id='a'.repeat(32),other='b'.repeat(32),item={uid:id,version:'v1',id:'31',name:'Downstairs',kind:'master',deleted:false,verified:true,created_at:123};
const upstairs={...item,uid:other,id:'32',name:'Upstairs'};
const catalog={items:[{id:'31',name:'Downstairs'},{id:'32',name:'Upstairs'}],native_active_id:'32',restore_available:true,reset_pending:false,restore_context:{id:'32',idle:true,log_inode:22,log_offset:42}};
const status={fresh:true,error:'NoError',working_status:'Standby',show_floor_switch_home:true};
const t=key=>english[key]??key,tf=(key,...v)=>t(key).replace(/\{(\d+)\}/g,(_,n)=>v[n]);
let calls=[],confirmed=true,apiCatalog=catalog,apiLibrary={items:[item]},apiStatus=status,fail=false;
let nextId=0,confirmationDetail="";
const ctx=vm.createContext({document:{createElement:()=>new Element(),documentElement:{lang:'en'}},$:id=>elements[id],t,tf,app:{page:'control',connected:true,status,map:{available:true,map_id:'32'}},savedMapMutation:false,manualHolding:false,saveArea(){},setTool(){},renderZones(){},drawMap(){},renderStatus(){},newCopyId:()=>String(++nextId).padStart(32,'0'),confirmMapAction:async(_title,detail)=>{confirmationDetail=detail;return confirmed;},api:async(url,options)=>{
 calls.push({url,options});if(url==='/api/maps')return apiCatalog;if(url==='/api/map-library')return apiLibrary;if(url==='/api/status')return apiStatus;
 if(fail)throw fail===true?Error('timeout'):fail;return {accepted:true};
}});
const start=source.indexOf('async function dispatchMasterRestore('),end=source.indexOf('function mapCard(',start);
assert(start>=0&&end>start);vm.runInContext(source.slice(start,end),ctx);
const state=()=>vm.runInContext('floorState',ctx),post=()=>calls.filter(x=>x.options?.method==='POST');
async function setup(){Object.assign(ctx.app,{page:'control',connected:true,status,map:{available:true,map_id:'32'},busy:false,pending:null,activeArea:null,pendingZones:null});Object.assign(state(),{pending:null,working:false,message:'',loading:false,catalog:null,copies:[],defaultUid:'',signature:''});ctx.savedMapMutation=false;confirmed=true;apiStatus=status;apiCatalog=catalog;apiLibrary={items:[item]};fail=false;calls=[];await ctx.loadFloorSwitch();elements['floor-select'].value=id;ctx.renderFloorSwitch();}
(async()=>{
 assert.equal(ctx.floorCopies({items:[item,{...item,uid:other,deleted:true},{...item,uid:other,verified:false},{...item,uid:other,kind:'deletion_backup'}]}).length,1);
 assert.equal(ctx.floorActiveLabel(catalog,status,{available:true,map_id:'32'}),'Upstairs');
 assert.equal(ctx.floorActiveLabel(catalog,status,{available:true,map_id:'31'}),t('app.floor_unknown'));
 assert.equal(ctx.floorActiveLabel({...catalog,native_active_id:null,reference_file_slot:'31'},status),tf('app.floor_reference','Downstairs'));
 assert.equal(ctx.floorActiveLabel({...catalog,reset_pending:true},status),t('app.floor_unknown'));
 assert.equal(ctx.floorCanRestore(catalog,status),true);
 for(const invalid of [{working_status:'AutoClean'},{fresh:false},{error:'Error'},{map_reset_pending:true}])assert.equal(ctx.floorCanRestore(catalog,{...status,...invalid}),false);
 assert.equal(ctx.floorCanRestore({...catalog,restore_context:{id:'32',idle:true}},status),false);
 await setup();apiLibrary={items:[item,upstairs]};await ctx.loadFloorSwitch();
 assert.equal(elements['floor-select'].value,other);assert.equal(elements['floor-activate'].disabled,true);
 assert.equal(elements['floor-select'].options.some(option=>option.value===''),false);
 await ctx.switchFloor();assert.equal(post().length,0);
 elements['floor-select'].value=id;ctx.renderFloorSwitch();await ctx.loadFloorSwitch();
 assert.equal(elements['floor-select'].value,id);assert.equal(elements['floor-activate'].disabled,false);
 ctx.app.map={available:true,map_id:'31'};apiCatalog={...catalog,native_active_id:'31'};await ctx.loadFloorSwitch();
 assert.equal(elements['floor-select'].value,id);assert.equal(elements['floor-activate'].disabled,true);assert.equal(post().length,0);
 const duplicate={...upstairs,uid:'c'.repeat(32)};
 assert.equal(ctx.floorDefaultUid(catalog,status,{available:true,map_id:'32'},[upstairs,duplicate]),'');
 assert.equal(ctx.floorDefaultUid({...catalog,restoration:{phase:'new_map_observed',uid:duplicate.uid}},status,{available:true,map_id:'32'},[upstairs,duplicate]),duplicate.uid);
 assert.equal(ctx.floorDefaultUid(catalog,status,{available:true,map_id:'31'},[upstairs]),'');
 assert.equal(ctx.floorDefaultUid({...catalog,reset_pending:true},status,{available:true,map_id:'32'},[upstairs]),'');
 await setup();assert.equal(elements['floor-activate'].disabled,false);confirmed=false;await ctx.switchFloor();assert.equal(post().length,0);
 await setup();apiCatalog={...catalog,restore_context:{...catalog.restore_context,id:'33'}};await ctx.switchFloor();assert.equal(post().length,0);
 await setup();apiLibrary={items:[{...item,version:'v2'}]};await ctx.switchFloor();assert.equal(post().length,0);
 await setup();apiStatus={...status,working_status:'AutoClean'};await ctx.switchFloor();assert.equal(post().length,0);
 await setup();apiStatus={...status,show_floor_switch_home:false};await ctx.switchFloor();assert.equal(post().length,0,'fresh opt-out after confirmation blocks dispatch');assert.equal(ctx.app.status.show_floor_switch_home,false);
 await setup();await ctx.switchFloor();assert.equal(post().length,1);
 const req=JSON.parse(post()[0].options.body);assert.equal(post()[0].url,'/api/map-library/activate');
 assert.deepEqual(Object.keys(req).sort(),['active_backup_uid','active_id','confirm','confirmation_text','operation_uid','target_backup_uid','uid','version'].sort());
 assert.equal(req.uid,id);assert.equal(req.active_id,'32');assert.equal(req.version,'v1');assert.equal(req.confirm,true);assert.equal(req.confirmation_text,'RESTORE');assert.equal(new Set([req.operation_uid,req.active_backup_uid,req.target_backup_uid]).size,3);
 assert.equal(ctx.app.map.reset_pending,true);assert.equal(elements['floor-activate'].disabled,true);
 await ctx.switchFloor();assert.equal(post().length,1);
 assert.equal(ctx.floorOutcome({uid:id,operation_uid:'old',phase:'new_map_observed'},state().pending),null);
 assert.equal(ctx.floorOutcome({uid:id,operation_uid:req.operation_uid,phase:'native_restored'},state().pending),'app.map_import_confirmed');
 ctx.app.status={...status,map_restore:{uid:id,operation_uid:req.operation_uid,phase:'new_map_observed'}};ctx.renderFloorSwitch();assert.equal(state().pending,null);assert.equal(elements['floor-status'].textContent,t('app.master_restored'));
 // Confirmed pre-dispatch rejection must release the pending lock without a reload.
 for(const error of [
  Object.assign(Error('Restore requires an idle robot'),{status:409,code:'Restore requires an idle robot'}),
  Object.assign(Error('Invalid JSON'),{status:400,code:'Invalid JSON'}),
  Object.assign(Error('Restore could not be recorded; no order sent'),{status:500,code:'Restore could not be recorded; no order sent'})
 ]){
  await setup();fail=error;await ctx.switchFloor();
  assert.equal(post().length,1);assert.equal(state().pending,null);
  assert.match(elements['floor-status'].textContent,/rejected before dispatch/i);
  assert.match(confirmationDetail,/custom room names will be reset/i);
  // A fresh catalog is enough to re-enable the control; no matching
  // restoration operation exists for the rejected request.
  await ctx.loadFloorSwitch();await Promise.resolve();
  assert.equal(elements['floor-select'].disabled,false);
  assert.equal(elements['floor-activate'].disabled,false);
  assert.equal(post().length,1);
  fail=false;await ctx.switchFloor();assert.equal(post().length,2);assert.ok(state().pending);
 }
 // Unknown transport and server failures are not proof of non-dispatch.
 for(const error of [
  Object.assign(Error('Master library unavailable'),{status:503,code:'Master library unavailable'}),
  Object.assign(Error('Unexpected server failure'),{status:500,code:'Unexpected server failure'}),
  Object.assign(Error('Invalid response'),{status:409})
 ]){
  await setup();fail=error;await ctx.switchFloor();await ctx.loadFloorSwitch();
  assert.ok(state().pending);assert.equal(elements['floor-select'].disabled,true);
  await ctx.switchFloor();assert.equal(post().length,1);
 }
 await setup();fail=true;await ctx.switchFloor();assert.equal(post().length,1);assert.ok(state().pending);await ctx.loadFloorSwitch();assert.ok(state().pending);assert.match(elements['floor-status'].textContent,/not confirmed/i);await ctx.switchFloor();assert.equal(post().length,1);
 // One shared control keeps identity and pending state when changing pages.
 await setup();
 const home={append(node){node.parentElement=this;}},maps={append(node){node.parentElement=this;}};
 const widget={parentElement:home,hidden:false,open:true};
 Object.assign(elements,{'floor-switch':widget,'floor-switch-home':home,'floor-switch-maps':maps});
 ctx.renderFloorSwitch();assert.equal(widget.parentElement,home);assert.equal(widget.hidden,false);
 ctx.app.status={...status,show_floor_switch_home:false};calls=[];
 ctx.renderFloorSwitch();assert.equal(widget.hidden,true);assert.equal(widget.open,false);
 assert.equal(elements['floor-activate'].disabled,true);assert.equal(elements['floor-refresh'].disabled,true);
 await ctx.loadFloorSwitch();await ctx.switchFloor();assert.equal(calls.length,0);
 ctx.app.page='maps';ctx.renderFloorSwitch();
 assert.equal(widget.parentElement,maps);assert.equal(widget.hidden,true);
 await ctx.loadFloorSwitch();await ctx.switchFloor();assert.equal(calls.length,0,'disabled in Saved maps too');
 ctx.app.status={...status};delete ctx.app.status.show_floor_switch_home;
 ctx.renderFloorSwitch();assert.equal(widget.hidden,true);await ctx.loadFloorSwitch();await ctx.switchFloor();assert.equal(calls.length,0,'absent setting defaults off');
 ctx.app.status={...status,show_floor_switch_home:true};ctx.renderFloorSwitch();assert.equal(widget.hidden,false);
 await ctx.loadFloorSwitch();elements['floor-select'].value=id;
 await ctx.switchFloor();assert.equal(post().length,1);assert.ok(state().pending);
 const pending=state().pending;ctx.app.status={...status,show_floor_switch_home:false};ctx.app.page='control';ctx.renderFloorSwitch();
 assert.equal(widget.parentElement,home);assert.equal(widget.hidden,true);assert.equal(state().pending,pending);
 ctx.app.page='maps';ctx.renderFloorSwitch();assert.equal(widget.hidden,true);assert.equal(state().pending,pending);
 ctx.app.status={...status,show_floor_switch_home:true};ctx.renderFloorSwitch();assert.equal(widget.hidden,false);assert.equal(state().pending,pending);
 await ctx.switchFloor();assert.equal(post().length,1);
 for(const lang of ['en','de','es','pl','ru']){const pack=JSON.parse(fs.readFileSync(path.join(web,'lang-'+lang+'.json')));for(const key of Object.keys(english).filter(k=>k.startsWith('app.floor_')||k.startsWith('html.floor_')))assert.ok(pack[key],lang+': '+key);}
 console.log('Quick floor switching: verified masters, identity and version guards, cancellation, single dispatch, matching native confirmation, rejection recovery, warning and uncertain delivery PASS');
})().catch(error=>{console.error(error);process.exitCode=1;});
