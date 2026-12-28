// Exercise the production pointer handlers in browser event order.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),path=require('node:path');
const text=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const handlers=new Map(),canvas={style:{},addEventListener(type,handler){
 if(!handlers.has(type))handlers.set(type,[]);handlers.get(type).push(handler);
}};
const ctx=vm.createContext({app:{tool:'pan',view:{zoom:2,panX:10,panY:20},drag:null},
 $:()=>canvas,showMapCoordinates(){},toGrid:()=>({x:0,y:0}),drawMap(){}});
vm.runInContext(text.slice(text.indexOf("const canvas=$('map');"),text.indexOf('new ResizeObserver(drawMap)')),ctx);
function emit(type,pointerId,extra={}){for(const handler of handlers.get(type)||[])handler({pointerId,...extra});}
function pinch(){vm.runInContext("mapPointers.clear();mapPointers.set(1,{x:100,y:100});mapPointers.set(2,{x:200,y:100});mapPinch={ids:[1,2]};app.drag=null",ctx);}
for(const lifted of [1,2]){
 pinch();const remaining=lifted===1?2:1;
 emit('pointerup',lifted);
 assert.equal(ctx.app.drag.pointerId,remaining);
 emit('lostpointercapture',lifted);
 assert.equal(ctx.app.drag.pointerId,remaining,'capture loss from the lifted finger preserves the remaining drag');
 const x=remaining===1?100:200;
 emit('pointermove',remaining,{clientX:x+30,clientY:140});
 assert.equal(ctx.app.view.panX,40);assert.equal(ctx.app.view.panY,60);
 emit('pointerup',remaining);assert.equal(ctx.app.drag,null);
 ctx.app.view.panX=10;ctx.app.view.panY=20;
}
for(const type of ['pointercancel','lostpointercapture']){
 pinch();emit('pointerup',1);emit(type,2);
 assert.equal(ctx.app.drag,null,'losing the active pointer still cancels its drag');
}
// Existing mouse/drawing drags do not carry pointerId and must still terminate.
for(const type of ['pointerup','pointercancel','lostpointercapture']){
 ctx.app.drag={mode:'draw'};emit(type,9);assert.equal(ctx.app.drag,null);
}
console.log('Pinch-to-pan handoff, either finger lifted, active cancellation and legacy drag cleanup: PASS');
