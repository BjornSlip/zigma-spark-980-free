const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),path=require('node:path');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const helper=source.match(/^function updateWifiSignal\(wifi\)\{[\s\S]*?^\}/m)[0];
const bars=Array.from({length:4},()=>({classList:{toggle(name,value){this[name]=value;}}}));
const elements={'wifi-signal':{replaceChildren(...nodes){this.text=nodes.join('');}},'wifi-bars':{classList:{toggle(name,value){this[name]=value;}},querySelectorAll:()=>bars}};
const update=vm.runInNewContext(helper+'\nupdateWifiSignal',{$:id=>elements[id],document:{createTextNode:String},unit:text=>text,t:key=>key});
for(const [dbm,percent,lit] of [[-120,0,0],[-100,0,0],[-99,2,1],[-75,50,2],[-61,78,4],[-50,100,4],[-30,100,4],[-20,100,4]]){
 update({available:true,signal_dbm:dbm});assert.equal(elements['wifi-signal'].text,`${percent}% (${dbm} dBm)`);assert.equal(bars.filter(b=>b.classList.active).length,lit);assert(elements['wifi-signal'].title.includes(dbm+' dBm'));
}
for(const value of [undefined,{available:false,signal_dbm:-61},{available:true,signal_dbm:null},{available:true,signal_dbm:NaN},{available:true,signal_dbm:Infinity}]){
 update(value);assert.equal(elements['wifi-signal'].text,'—');assert.equal(bars.filter(b=>b.classList.active).length,0);assert(elements['wifi-bars'].classList.unavailable);
}
console.log('Wi-Fi strength PASS: bounded percentages, bars, visible raw RSSI, tooltip and unavailable readings');
