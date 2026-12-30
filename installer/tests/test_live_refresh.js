const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),path=require('node:path');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const worker=fs.readFileSync(path.join(__dirname,'../../src/robot/src/zigma_http_work.h'),'utf8');
const initial={available:true,map_id:'16',width:2,height:2,map_origin:[0,0],cells:[0,1,2,3],path:[]};
const app={key:'first',page:'control',mapView:'map',map:initial,tool:'pan',selection:null,areaQueue:[],view:{zoom:1,panX:0,panY:0}};
const elements=new Map(),calls=[],renders=[],pending=[];
let battery=80,statusError=null,reset=false,detailResolve,geometry={...initial};
const context={app,manualHolding:false,laserView:{overlay:false},console,t:k=>k,
 api:async(url,options)=>{
  calls.push({url,options});
  if(url==='/api/status'){
   if(statusError)throw statusError;
   return {working_status:'AutoClean',battery_level:battery,map_geometry:{...geometry},map_reset_pending:reset};
  }
  assert.equal(url,'/api/map');return new Promise((resolve,reject)=>pending.push({resolve,reject}));
 },
 displayedMap:()=>({geometry:false,map:app.map}),editableMapFrame:()=>true,
 mapContext:m=>({map_id:m?.map_id,width:m?.width,height:m?.height,map_origin:m?.map_origin}),
 renderStatus(){renders.push(app.status.battery_level);if(app.status.map_reset_pending)app.map={available:false,reset_pending:true};},
 renderSelection(){},renderZones(){},renderRooms(){},drawMap(){},updateZoneFeedback(){},
 roomsReady:()=>false,roomsWaiting:()=>false,loadRooms:async()=>{},setTool:tool=>{app.tool=tool;},
 loadDetailedMap:()=>new Promise(resolve=>{detailResolve=resolve;}),toast(){},manualPad:{release(){}},
 $:id=>{if(!elements.has(id))elements.set(id,{classList:{add(){},remove(){}},textContent:'',disabled:false});return elements.get(id);}};
vm.createContext(context);
vm.runInContext(source.slice(source.indexOf('async function refresh()'),source.indexOf('function systemText(')),context);
const mapCalls=()=>calls.filter(x=>x.url==='/api/map');
const abort=()=>Object.assign(new Error('Timed out'),{name:'AbortError'});
(async()=>{
 assert.equal(await context.refresh(),true);
 assert.equal(app.apiBusy,false);assert.equal(app.mapBusy,true);assert.equal(app.connected,true);
 assert.deepEqual(renders,[80]);assert.equal(mapCalls().length,1);
 const mapTimeout=mapCalls()[0].options.timeoutMs;
 assert.equal(mapTimeout,20000);
 assert(mapTimeout>Number(worker.match(/#define MAP_WORKER_TIMEOUT_MS (\d+)/)[1]));
 battery=79;assert.equal(await context.refresh(),true);
 assert.equal(app.status.battery_level,79);assert.equal(mapCalls().length,1);
 assert.deepEqual(renders,[80,79]);
 const updated={...initial,path:[{x:1,y:1}]};pending.shift().resolve(updated);await app.mapTask;
 assert.equal(app.map,updated);assert.equal(app.mapBusy,false);assert.equal(app.status.battery_level,79);
 assert.deepEqual(renders,[80,79,79],'Map-dependent controls render again with the latest status');

 // Map timeout/busy responses leave status polling and the connection available.
 await context.refresh();battery=78;await context.refresh();
 pending.shift().reject(abort());await app.mapTask;
 assert.equal(app.connected,true);assert.equal(app.status.battery_level,78);assert.equal(app.map,updated);
 assert.equal(app.mapFailures,1);
 await context.refresh();pending.shift().reject(Object.assign(new Error('busy'),{code:'map_refresh_pending'}));await app.mapTask;
 assert.equal(app.mapFailures,1);assert.equal(app.connected,true);

 // A response from a previous access key cannot replace the map or its ETag.
 await context.refresh();app.key='second';await context.refresh({map:false});
 app.mapTag='obsolete';pending.shift().resolve({...initial,map_id:'old-key'});await app.mapTask;
 assert.equal(app.map,updated);assert.equal(app.mapTag,null);assert.equal(app.connected,true);

 // A reset observed while fetching must not be undone by the old response.
 await context.refresh();reset=true;await context.refresh({map:false});const placeholder=app.map;
 pending.shift().resolve(initial);await app.mapTask;assert.equal(app.map,placeholder);
 reset=false;app.map=updated;

 // Normal grid growth must not starve every slow response; a different map ID
 // observed during a request must still invalidate the previous map's response.
 await context.refresh();geometry={...geometry,width:3};await context.refresh({map:false});
 pending.shift().resolve(updated);await app.mapTask;assert.equal(app.map,updated);
 await context.refresh();geometry={...geometry,map_id:'17'};await context.refresh({map:false});
 pending.shift().resolve({...initial,map_id:'obsolete'});await app.mapTask;assert.equal(app.map,updated);
 geometry={...initial};

 // Manual control starting mid-request must not apply the fetched map.
 await context.refresh();context.manualHolding=true;
 pending.shift().resolve(initial);await app.mapTask;
 assert.equal(app.map,updated);assert.equal(app.mapBusy,false);context.manualHolding=false;

 // An old map cannot restore a connection after the status request failed.
 await context.refresh();statusError=abort();assert.equal(await context.refresh({map:false}),false);
 pending.shift().resolve(initial);await app.mapTask;
 assert.equal(app.connected,false);assert.equal(app.map,updated);
 statusError=null;

 // Detailed map reads also leave the status channel free.
 app.mapView='detailed';await context.refresh();pending.shift().resolve(updated);
 await new Promise(resolve=>setImmediate(resolve));assert.equal(typeof detailResolve,'function');
 battery=77;await context.refresh({map:false});assert.equal(app.status.battery_level,77);
 assert.equal(app.apiBusy,false);detailResolve();await app.mapTask;
 app.mapView='map';

 // A real authorization failure still invalidates the connection.
 await context.refresh();pending.shift().reject(Object.assign(new Error('Unauthorized'),{status:401}));await app.mapTask;
 assert.equal(app.connected,false);assert.equal(pending.length,0);

 // The request deadline covers the body, not only receipt of HTTP headers.
 let timeout,cleared=false,signal;
 const http={app:{key:'test'},AbortController,
  setTimeout:(fn,ms)=>{timeout={fn,ms};return 1;},clearTimeout:()=>{cleared=true;},
  fetch:async(url,options)=>{signal=options.signal;return {status:200,ok:true,headers:{get:()=>null},json:()=>new Promise((resolve,reject)=>signal.addEventListener('abort',()=>reject(abort()),{once:true}))};}};
 vm.createContext(http);vm.runInContext(source.slice(source.indexOf('async function api('),source.indexOf('function changePage(')),http);
 const bodyRequest=http.api('/api/map',{timeoutMs:mapTimeout});
 await new Promise(resolve=>setImmediate(resolve));assert.equal(cleared,false);assert.equal(timeout.ms,20000);
 timeout.fn();await assert.rejects(bodyRequest,{name:'AbortError'});assert.equal(cleared,true);
 console.log('Live refresh PASS: immediate status, independent single-flight map/detail reads, deadlines, reset/auth/disconnect races and map errors');
})().catch(error=>{console.error(error);process.exitCode=1;});
