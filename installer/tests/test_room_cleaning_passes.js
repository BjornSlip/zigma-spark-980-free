'use strict';
// Exercise the production room UI and payload without sending a robot command.
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const english=JSON.parse(fs.readFileSync(path.join(__dirname,'../../src/web/lang-en.json')));
class Element {
 constructor(tag='div'){this.tag=tag;this.children=[];this.dataset={};this.style={};this.attrs={};this.classList={toggle(){}};this.listeners={};this.disabled=false;}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(){this.children=[];}
 setAttribute(key,value){this.attrs[key]=value;}
 addEventListener(event,callback){this.listeners[event]=callback;}
 focus(){document.activeElement=this;}
 click(){if(!this.disabled){this.focus();this.listeners.click?.();}}
}
const elements=Object.fromEntries(['rooms-panel','rooms-status','room-clean-summary','room-list','room-clean','room-merge','room-split','room-cancel'].map(id=>[id,new Element()]));
const document={activeElement:null,querySelector:()=>new Element(),createElement:tag=>new Element(tag)};
const t=key=>english[key]??key,tf=(key,...values)=>t(key).replace(/\{(\d+)\}/g,(_,n)=>values[n]);
const sent=[];
const ctx=vm.createContext({document,$:id=>elements[id],t,tf,drawMap(){},sTime:()=>0,toast(){},mapContext:m=>({map_id:m?.map_id,width:m?.width,height:m?.height,map_origin:m?.map_origin}),displayedMap:()=>({}),sendCommand:async(action,extra)=>{sent.push({action,...extra});return true;}});
const start=source.indexOf('const roomPalette='),end=source.indexOf('function visibleMapZones(');
assert(start>=0&&end>start);
vm.runInContext(source.slice(start,end),ctx);
const map={map_id:'31',width:232,height:345,map_origin:[53,203],available:true};
const snapshot=(signature='old',mapId='31',ids=[0,1,7])=>({available:true,editable:true,map_context:{...map,map_id:mapId,room_signature:signature},rooms:ids.map(room_id=>({room_id}))});
const json=value=>JSON.parse(JSON.stringify(value));
function setup(){
 ctx.app={tool:'rooms',map:{...map},status:{capabilities:{rooms:true}},connected:true,rooms:snapshot(),roomPick:[],roomPasses:new Map(),roomSelectionContext:null,roomLine:null,roomSplit:false};
 ctx.renderRooms();
}
function element(id){
 const visit=node=>node instanceof Element?(node.dataset.roomControl===String(id)?node:node.children.map(visit).find(Boolean)):null;
 return visit(elements['room-list']);
}
function expectPayload(expected){assert.deepEqual(json(ctx.roomCleanPayload()),expected===null?null:{rooms:expected});}
(async()=>{
 setup();
 assert.equal(elements['room-clean'].disabled,true);
 assert.equal(elements['room-clean-summary'].hidden,true);
 element(7).click();expectPayload([{room_id:7,times:1}]);
 assert.equal(element('7:1').attrs['aria-pressed'],'true');
 assert.equal(element('7:2').attrs['aria-pressed'],'false');
 element('7:2').click();
 assert.equal(element('7:2').attrs['aria-pressed'],'true');
 assert.equal(document.activeElement,element('7:2'),'focus follows updated control');
 const focused=element('7:2');
 ctx.app.rooms=snapshot();ctx.renderRooms();
 assert.equal(element('7:2'),focused,'unchanged polling preserves the DOM and focus');
 expectPayload([{room_id:7,times:2}]);
 element(1).click();element('1:3').click();element(0).click();
 assert.equal(elements['room-clean-summary'].textContent,'Cleaning plan: Room 7: 2 passes · Room 1: 3 passes · Room 0: 1 pass');
 expectPayload([{room_id:7,times:2},{room_id:1,times:3},{room_id:0,times:1}]);
 ctx.setRoomPasses(7,4);ctx.setRoomPasses(7,0);ctx.setRoomPasses(7,'3');
 expectPayload([{room_id:7,times:2},{room_id:1,times:3},{room_id:0,times:1}]);
 assert.equal(elements['room-merge'].disabled,true);
 element(0).click();assert.equal(elements['room-merge'].disabled,false);
 // Deselecting and reselecting a room resets only that room to one pass.
 element(7).click();assert.equal(element('7:2'),undefined);
 element(7).click();expectPayload([{room_id:1,times:3},{room_id:7,times:1}]);
 // Context changes with unchanged room IDs still clear selection and counts.
 ctx.app.rooms=snapshot('new');ctx.renderRooms();expectPayload(null);
 assert.equal(elements['room-clean'].disabled,true);
 element(7).click();expectPayload([{room_id:7,times:1}]);
 element('7:3').click();ctx.app.map={...map,map_id:'32'};ctx.app.rooms=snapshot('new','32');ctx.renderRooms();
 expectPayload(null);element(7).click();expectPayload([{room_id:7,times:1}]);
 // Clearing and leaving room mode resets all state.
 ctx.clearRooms();ctx.renderRooms();expectPayload(null);
 element(7).click();element('7:2').click();ctx.clearRooms();ctx.app.tool='pan';ctx.renderRooms();
 ctx.app.tool='rooms';ctx.renderRooms();element(7).click();expectPayload([{room_id:7,times:1}]);
 // No command or pass changes while editing, waiting, busy, or disconnected.
 for(const overrides of [{roomSplit:true},{busy:true},{connected:false},{activeArea:{locked:true}},{pendingZones:{}}]){
  Object.assign(ctx.app,overrides);ctx.renderRooms();assert.equal(elements['room-clean'].disabled,true);
  if(overrides.busy){const picked=[...ctx.app.roomPick];ctx.toggleRoom(1);assert.deepEqual(json(ctx.app.roomPick),picked);assert.equal(elements['room-cancel'].disabled,true);}
  expectPayload(null);ctx.setRoomPasses(7,3);await ctx.cleanSelectedRooms();assert.equal(sent.length,0);
  Object.assign(ctx.app,{roomSplit:false,busy:false,connected:true,activeArea:null,pendingZones:null});ctx.renderRooms();
 }
 ctx.app.rooms.editable=false;ctx.renderRooms();ctx.app.busy=true;ctx.renderRooms();assert.equal(element(7).disabled,true);
 ctx.app.busy=false;ctx.renderRooms();assert.equal(element(7).disabled,false);ctx.app.rooms.editable=true;ctx.renderRooms();
 ctx.app.rooms.operation={phase:'waiting'};ctx.renderRooms();assert.equal(element('7:3').disabled,true);expectPayload(null);
 delete ctx.app.rooms.operation;ctx.renderRooms();
 assert.equal(elements['room-split'].disabled,false);
 element('7:3').click();element(1).click();element('1:2').click();
 ctx.api=async()=>snapshot('new','32');
 await ctx.cleanSelectedRooms();assert.deepEqual(json(sent),[{action:'room_clean',rooms:[{room_id:7,times:3},{room_id:1,times:2}],map_context:snapshot('new','32').map_context}]);
 expectPayload(null);
 // Failed dispatch keeps the selection for inspection, not automatic retry.
 element(7).click();element('7:2').click();ctx.sendCommand=async()=>false;
 await ctx.cleanSelectedRooms();expectPayload([{room_id:7,times:2}]);
 ctx.app.rooms.available=false;ctx.renderRooms();expectPayload(null);
 // The native API permits at most 16 rooms per command.
 setup();ctx.app.rooms=snapshot('new','31',Array.from({length:17},(_,i)=>i));ctx.renderRooms();
 for(let id=0;id<17;id++)element(id).click();
 assert.equal(elements['room-clean'].disabled,true);expectPayload(null);
 assert.equal(elements['rooms-status'].textContent,'Select at most 16 rooms to clean.');
 element(16).click();assert.equal(elements['room-clean'].disabled,false);
 assert.equal(ctx.roomCleanPayload().rooms.length,16);
 // All shipped languages include the new user-visible and accessible labels.
 for(const lang of ['en','de','es','pl','ru']){
  const dict=JSON.parse(fs.readFileSync(path.join(__dirname,'../../src/web','lang-'+lang+'.json')));
  assert.ok(dict['app.rooms_passes']);assert.ok(dict['app.rooms_passes_for'].includes('{0}'));
  if(lang!=='en')assert.notEqual(dict['app.rooms_passes'],english['app.rooms_passes']);
 }
 console.log('Room cleaning passes: mixed counts, reset, polling, gating, dispatch and translations PASS');
})().catch(error=>{console.error(error);process.exitCode=1;});
