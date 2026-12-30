const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),assert=require('node:assert/strict');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8'),html=fs.readFileSync(path.join(__dirname,'../../src/web/index.html'),'utf8');
const english=JSON.parse(fs.readFileSync(path.join(__dirname,'../../src/web/lang-en.json'),'utf8'));
const t=k=>english[k]??k,tf=(k,...v)=>t(k).replace(/\{(\d+)\}/g,(_,n)=>v[n]);
const ctx=vm.createContext({app:{},t,tf});
for(const name of ['schedulePayload','scheduleRoomName','scheduleRoomsSummary','scheduleRoomsAvailable','scheduleRoomsProblem']){
 const re=new RegExp('^function '+name+'\\([^]*?\\n\\}|^function '+name+'\\([^\\n]*','m');
 const match=source.match(re);assert.ok(match,name);vm.runInContext(match[0],ctx);
}
const plain=x=>JSON.parse(JSON.stringify(x));
const doc={available:true,editable:false,power_available:true,map_context:{map_id:'16',room_signature:'a'},rooms:[{room_id:0,label:'Cocina'},{room_id:2,label:'Salón'}]};
ctx.app={scheduleRooms:doc,scheduleRoomMap:'16',scheduleRoomOverrides:[{room_id:2,times:2,fan_power:3}]};
assert.equal(ctx.scheduleRoomsAvailable(),true,'can configure while robot is busy');assert.equal(ctx.scheduleRoomsProblem(),'');
const job={id:1,label:'Diaria',time:'09:30',days:[0,1,2,3,4,5,6],enabled:true,action:'clean_rooms',room_map_id:'16',room_overrides:ctx.app.scheduleRoomOverrides,fan_power:2,last_result:'dispatched'};
const payload=plain(ctx.schedulePayload(job));assert.deepEqual(payload.room_overrides,[{room_id:2,times:2,fan_power:3}]);assert.equal(payload.room_map_id,'16');assert.equal(payload.fan_power,undefined);assert.equal(payload.last_result,undefined);
assert.match(ctx.scheduleRoomsSummary(job),/Salón · Room 2: 2 passes · power 3/);
doc.rooms[1].label='<img src=x>';assert.match(ctx.scheduleRoomName(2),/<img src=x>/,'name is text; renderer must use textContent');
doc.map_context.room_signature='split';assert.equal(ctx.scheduleRoomsProblem(),'','geometry ignored');
doc.rooms.push({room_id:9});assert.equal(ctx.scheduleRoomsProblem(),'','new rooms use defaults');
doc.rooms[1].room_id=3;assert.equal(ctx.scheduleRoomsProblem(),t('app.schedule_rooms_review'));
doc.rooms[1].room_id=2;doc.map_context.map_id='17';assert.equal(ctx.scheduleRoomsProblem(),t('app.schedule_rooms_review'));
doc.map_context.map_id='16';doc.power_available=false;assert.equal(ctx.scheduleRoomsProblem(),t('app.schedule_rooms_review'));
delete ctx.app.scheduleRoomOverrides[0].fan_power;assert.equal(ctx.scheduleRoomsProblem(),'');
doc.rooms=Array.from({length:17},(_,room_id)=>({room_id}));assert.equal(ctx.scheduleRoomsAvailable(),false);
doc.rooms=[{room_id:0},{room_id:0}];assert.equal(ctx.scheduleRoomsAvailable(),false);doc.available=false;assert.equal(ctx.scheduleRoomsProblem(),t('app.schedule_rooms_unavailable'));
const full=plain(ctx.schedulePayload({...job,action:'clean'}));assert.equal(full.fan_power,2);assert.equal(full.room_overrides,undefined);assert.equal(full.room_map_id,undefined);
assert.match(html,/<option value="clean">Full clean<\/option><option value="clean_rooms"/);
console.log('Room scheduler web PASS: structured payload, current names, numeric-ID overrides, defaults, unsupported rooms and legacy full clean');
