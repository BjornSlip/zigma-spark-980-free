'use strict';
// Test physical calibration against independent metre/foot conversions and
// coarse preview sampling, rather than only checking the rendered label.
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const ctx=vm.createContext({});
vm.runInContext(source.slice(source.indexOf('function navigationPose('),source.indexOf('function drawMap()')),ctx);
const close=(actual,expected)=>assert(Math.abs(actual-expected)<1e-7,`${actual} != ${expected}`);
let scale=ctx.mapScaleData(80,'m2',600);assert.equal(scale.unit,'m');assert.equal(scale.distance,1);close(scale.width,80);
scale=ctx.mapScaleData(80,'ft2',600);assert.equal(scale.unit,'ft');assert.equal(scale.distance,1);close(scale.metres,.3048);close(scale.width,24.384);
const display={map:{available:true,resolution_m:.05}},geometry={scale:4};
scale=ctx.mapScaleForDisplay(display,geometry,600,{area_unit:'ft2'});close(scale.width,24.384);
close(ctx.mapScaleForDisplay(display,{scale:8},600,{area_unit:'ft2'}).width,scale.width*2);
close(ctx.mapMetresPerCell({available:true,resolution:.05},{}),.05);
for(const source of ['local_shm_snapshot','local_core_geometry'])close(ctx.mapMetresPerCell({available:true,source},{}),.05);
close(ctx.mapMetresPerCell({available:true,source:'issue15_navigation_cache',resolution_m:.5},{}),.5);
close(ctx.mapMetresPerCell({available:true,source:'xstyle_navigation_cache',resolution_m:.1},{}),.1);
const detailed={detailed:true,map:{available:true,resolution_m:.05,preview_step:4}};
close(ctx.mapMetresPerCell(detailed.map,{},true),.2);
close(ctx.mapScaleForDisplay(detailed,{scale:16},600,{area_unit:'m2'}).width,80);
const frame={available:true,map_id:'17',width:200,height:150,map_origin:[50,60]};
const pose={...frame,kind:'navigation_pose_cache',frame:'map_grid',resolution_m:.1,x:80,y:40,heading:0,cache_read_at:Date.now()/1000};
close(ctx.mapMetresPerCell(frame,{navigation_pose:pose}),.1);
assert.equal(ctx.mapMetresPerCell(frame,{navigation_pose:{...pose,map_id:'18'}}),null,'unrelated pose cannot calibrate the map');
assert.equal(ctx.mapMetresPerCell(frame,{navigation_pose:{...pose,cache_read_at:1}}),null,'stale pose cannot calibrate an unknown frame');
for(const bad of [{available:false,resolution_m:.05},{available:true},{available:true,source:'future-map'},
 {available:true,source:'local_core_geometry',frame:'native_geometry_bounds'},
 {available:true,source:'local_shm_snapshot',resolution_m:0},{available:true,resolution_m:-.1},
 {available:true,resolution_m:NaN},{available:true,resolution_m:'0.05'},
 {available:true,resolution_m:.05,preview_step:0}]){
 const detailed=Object.hasOwn(bad,'preview_step');assert.equal(ctx.mapMetresPerCell(bad,{},detailed),null);
}
assert.equal(ctx.mapScaleForDisplay({map:frame},{scale:4},600,{}),null);
for(const bad of [0,-1,NaN,Infinity])assert.equal(ctx.mapScaleData(bad,'m2',600),null);
assert.equal(ctx.mapScaleData(80,'m2',20),null);
for(const areaUnit of ['m2','ft2'])for(const pixelsPerMetre of [.01,.2,2,20,80,160,800,40000])for(const width of [100,280,800]){
 const bar=ctx.mapScaleData(pixelsPerMetre,areaUnit,width);assert(bar);
 close(bar.width,bar.metres*pixelsPerMetre);
 close(bar.metres,bar.distance*(areaUnit==='ft2'?.3048:1));
 assert(bar.width>=12-1e-6&&bar.width<=Math.min(180,width-32)+1e-6,'adaptive scale stays readable and fits');
}
console.log('Map scale PASS: metres/feet, zoom, native resolutions, sampled detailed previews, matching pose, unknown units and adaptive size');
