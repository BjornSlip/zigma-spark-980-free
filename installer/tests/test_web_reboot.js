require('./i18n_test_helper').install(require('node:vm'));
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),path=require('node:path');
const source=fs.readFileSync(path.join(__dirname,'../../src/web/app.js'),'utf8');
const html=fs.readFileSync(path.join(__dirname,'../../src/web/index.html'),'utf8');
assert(html.indexOf('id="robot-reboot"')>html.indexOf('id="nor-files"'));
const button={disabled:false},result={},calls=[];
let confirm=false,fail=false;
const context={window:{confirm:()=>confirm},$:id=>id==='robot-reboot'?button:result,
 api:async(url,options)=>{calls.push({url,options});if(fail)throw Error('Network failed');return {result:'reboot_dispatch_recorded'};}};
vm.createContext(context);
vm.runInContext(source.slice(source.indexOf('async function rebootRobot('),source.indexOf("$('robot-reboot').addEventListener")),context);
(async()=>{
 await context.rebootRobot();assert.equal(calls.length,0);assert.equal(button.disabled,false);
 confirm=true;await context.rebootRobot();assert.equal(calls.length,1);
 assert.equal(calls[0].url,'/api/system/reboot');
 assert.deepEqual(JSON.parse(calls[0].options.body),{confirm_action:true});
 await context.rebootRobot();assert.equal(calls.length,1);
 button.disabled=false;fail=true;await context.rebootRobot();
 assert.equal(calls.length,2);assert.equal(button.disabled,true);
 assert.match(result.textContent,/Network failed/);
 await context.rebootRobot();assert.equal(calls.length,2);
 for(const lang of ['en','es','de','ru','pl']){
  const dict=require(`../../src/web/lang-${lang}.json`);
  assert.match(dict['html.reboot_warning'],/MCU/);
  assert.match(dict['app.reboot_confirm'],/MCU/);
 }
 console.log('web reboot client PASS: cancel, confirm, double click, uncertain failure without retry, MCU warning');
})().catch(error=>{console.error(error);process.exitCode=1;});
