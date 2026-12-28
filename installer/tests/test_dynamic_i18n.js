const fs=require('fs'),path=require('path'),vm=require('vm'),assert=require('assert');
const root=path.join(__dirname,'../../src/web');
const code=fs.readFileSync(path.join(root,'app.js'),'utf8');
const helpers=code.slice(code.indexOf('function systemText('),code.indexOf('function eventElement('));
const english=JSON.parse(fs.readFileSync(path.join(root,'lang-en.json'),'utf8'));
const sources=JSON.parse(fs.readFileSync(path.join(root,'lang-sources.json'),'utf8'));
for(const language of ['en','es','de','pl','ru']){
 const words=JSON.parse(fs.readFileSync(path.join(root,'lang-'+language+'.json'),'utf8'));
 const c={zigmaI18n:{english,sources},t:key=>{assert(key in words,key);return words[key];},tf:(key,...values)=>words[key].replace(/\{(\d+)\}/g,(_,n)=>values[n])};
 vm.createContext(c);vm.runInContext(helpers,c);
 for(const message of ['Settings updated','Schedules saved','Local agent started','SSH public key added; existing keys preserved','Cron is not connected on this instance']){
  assert.equal(c.systemText(message),words[sources[message]]);
  if(language!=='en')assert.notEqual(c.systemText(message),message);
 }
 for(const result of ['rejected','dispatched','attempt_recorded','skipped_robot_busy','skipped_state_stale','restore_dispatched_awaiting_confirmation','failed_or_uncertain'])assert.equal(c.scheduleResultLabel(result),words['app.schedule_result_'+result]);
 assert(c.scheduleResultLabel('future_result_code').includes('future_result_code'));
 assert.equal(c.systemText('User-written schedule name'),'User-written schedule name');
}
console.log('Dynamic i18n PASS: activity, cron messages, schedule result codes, unknown diagnostics and user text in five languages');
