'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const ctx=vm.createContext({t:()=> 'Invalid preview'});
vm.runInContext(source.slice(source.indexOf('function savedMapPalette('),source.indexOf('function recolourSavedPreviews(')),ctx);
const fixture=(w,h,pixels)=>({preview_width:w,preview_height:h,pixels,orientation:'row0_top_v2',encoding:'occupancy-u8-hex'});
const light=[[247,249,245],[215,185,138],[174,191,178]],dark=[[30,32,36],[180,141,90],[126,131,141]];
for(const palette of [light,dark]){
 const image=ctx.savedPreviewPixels(fixture(4,1,'000180ff'),palette);
 assert.deepEqual([...image.slice(0,4)],[0,0,0,0],'unobserved cells reveal the map background');
 assert.deepEqual([...image.slice(4,8)],[...palette[2],255]);
 assert.deepEqual([...image.slice(8,12)],[...palette[1],255]);
 assert.deepEqual([...image.slice(12,16)],[...palette[0],255]);
 const gradation=ctx.savedPreviewPixels(fixture(2,1,'4081'),palette);
 assert.notDeepEqual([...gradation.slice(0,3)],palette[0]);
 assert.notDeepEqual([...gradation.slice(0,3)],palette[1],'retain intermediate occupancy detail');
}
const big=fixture(801,603,'01'.repeat(801*603));
let image=ctx.savedPreviewPixels(big,light);assert.equal(image.length,801*603*4);
assert.deepEqual([...image.slice(-4)],[...light[2],255],'the final native cell is retained');
image=ctx.savedPreviewPixels(fixture(1000,1000,'ff'.repeat(1000000)),dark);assert.equal(image.length,4000000);
assert.deepEqual([...image.slice(-4)],[...dark[0],255]);
for(const bad of [fixture(2049,1,'01'.repeat(2049)),fixture(1001,1000,'01'.repeat(1001000)),fixture(2,2,'00'),fixture(1,1,'zz'),fixture(0,1,''),{...fixture(1,1,'01'),orientation:'legacy'}])assert.throws(()=>ctx.savedPreviewPixels(bad,light),/Invalid preview/);
console.log('Saved map preview PASS: full native resolution, transparent unknown cells, themed occupancy detail, complete payload and format validation');

// Match the normal view's physical scale and framing when native metadata
// proves alignment, even when the saved file has larger unobserved margins.
ctx.app={map:{available:true,map_id:'16',width:283,height:289,map_origin:[253,193]},status:{working_status:'PileCharging'},view:{zoom:1.6,panX:17,panY:-23}};
const detail={available:true,map_id:'16',width:400,height:480,grid_origin:[320,320],resolution_m:.05,preview_step:1};
ctx.$=()=>({getBoundingClientRect:()=>({width:900,height:700})});ctx.displayedMap=()=>({map:ctx.app.map});
vm.runInContext(source.split('\n').find(line=>line.startsWith('function detailedOverlayGeometry(')),ctx);
vm.runInContext(source.slice(source.indexOf('function geometry()'),source.indexOf('function toScreen(')),ctx);
const normal=ctx.geometry();ctx.displayedMap=()=>({map:detail,detailed:true});const detailed=ctx.geometry();
assert.equal(detailed.scale,normal.scale);
const overlay=ctx.detailedOverlayGeometry(detail,ctx.app.map,ctx.app.status,detailed);
assert(Math.abs(overlay.left-normal.left)<1e-8&&Math.abs(overlay.top-normal.top)<1e-8);
detail.preview_step=2;detail.width=200;detail.height=240;
assert.equal(ctx.geometry().scale,normal.scale*2);
detail.standalone_saved_preview=true;assert.notEqual(ctx.geometry().scale,normal.scale*2,'standalone maps keep their own independently fitted frame');
console.log('Detailed map framing PASS: aligned saved occupancy shares the normal viewport and retains standalone fallback');
