const fs=require('fs'),path=require('path'),vm=require('vm'),assert=require('assert');
const root=path.join(__dirname,'../../src/web');
const text=fs.readFileSync(path.join(root,'app.js'),'utf8');
const fn=text.slice(text.indexOf('function renderActivityHistory('),text.indexOf('async function loadEvents()'));
class Element {
 constructor(tag){this.tagName=tag;this.children=[];this.dataset={};this.textContent='';}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 addEventListener(){}
 setAttribute(){}
 querySelector(){return null;}
}
(async()=>{
for(const lang of ['en','es','de','ru','pl']){
 const words=JSON.parse(fs.readFileSync(path.join(root,'lang-'+lang+'.json'),'utf8'));
 const host=new Element('div');
 const rows=['combined_report','native_report','local_report'].map((source,i)=>({id:String(i),source,started:'2026-12-27 10:25',ended:'2026-12-27 10:58',outcome:'finished_reported',clean_area_m2:37,clean_time_s:1980,map_available:true}));
 rows[2].completion_disagreement=true;
 const context={app:{status:{area_unit:'m2'}},document:{createElement:tag=>new Element(tag)},$:()=>host,t:key=>{assert(key in words,key);return words[key];},api:async()=>({available:true,items:rows}),showError:e=>{throw e;}};
 vm.createContext(context);vm.runInContext(fn,context);await context.loadCleaningReports();
 const cards=host.children.filter(n=>n.tagName==='article');assert.equal(cards.length,3);
 assert.deepEqual(cards.map(c=>c.children[0].children[0].textContent),[words['app.report_title'],words['app.report_title']+' · by zigma',words['app.report_title']+' · by zigma-free']);
 assert(cards[0].className.includes('report-combined'));assert(cards[1].className.includes('report-native'));assert(cards[2].className.includes('report-local'));
 assert(cards[2].children[0].children[2].textContent.includes(words['app.report_conflicting']));
 assert(cards.every(c=>c.children[0].children.some(n=>n.tagName==='button')));
 context.app.status.area_unit='ft2';await context.loadCleaningReports();
 assert(host.children.filter(n=>n.tagName==='article').every(c=>c.children[0].children[1].textContent.includes('ft²')));
}
console.log('History presentation PASS: shared/local/native names and classes, five languages, conflict text, map controls, units');
})().catch(error=>{console.error(error);process.exit(1);});
