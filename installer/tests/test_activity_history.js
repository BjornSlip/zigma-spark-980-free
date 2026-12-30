'use strict';
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm'),assert=require('node:assert/strict');
const web=path.join(__dirname,'../../src/web'),source=fs.readFileSync(path.join(web,'app.js'),'utf8');
const functions=source.slice(source.indexOf('function renderActivityHistory('),source.indexOf('function daySummary('));
class Element {
 constructor(tag){this.tagName=tag;this.children=[];this.dataset={};this.attrs={};this.handlers={};this.open=false;this.scrollTop=0;this.textContent='';}
 append(...nodes){this.children.push(...nodes);}
 replaceChildren(...nodes){this.children=nodes;}
 addEventListener(name,fn){this.handlers[name]=fn;}
 setAttribute(name,value){this.attrs[name]=value;}
 querySelector(selector){return this.all().find(n=>selector.startsWith('.')&&(n.className||'').split(' ').includes(selector.slice(1)))||null;}
 all(){return this.children.flatMap(n=>[n,...n.all()]);}
 toggle(open){this.open=open;this.handlers.toggle?.();}
}
(async()=>{
for(const lang of ['en','es','de','ru','pl']){
 const words=JSON.parse(fs.readFileSync(path.join(web,`lang-${lang}.json`),'utf8'));
 const hosts=Object.fromEntries(['cleaning-reports','activity-list','recent-events'].map(id=>[id,new Element('div')]));
 let events=Array.from({length:365},(_,i)=>({id:i,timestamp:i+1000}));
 let reports=Array.from({length:365},(_,i)=>({id:String(i),source:'combined_report',started:new Date(Date.UTC(2025,0,1+i)).toISOString(),ended:new Date(Date.UTC(2025,0,1+i,1)).toISOString(),outcome:'finished_reported',clean_area_m2:20,clean_time_s:1200,map_available:true}));
 let available=true,integrity=false,mapReads=0;
 const t=key=>{assert.equal(typeof words[key],'string',key);return words[key];},tf=(key,...values)=>t(key).replace(/\{(\d+)\}/g,(_,n)=>values[n]);
 const context={app:{status:{area_unit:'m2'},page:'activity'},manualHolding:false,Date,document:{createElement:tag=>new Element(tag)},$:id=>hosts[id],t,tf,showError:error=>{throw error;},eventElement:(event,compact=false)=>{const row=new Element('div');row.className=compact?'recent-event':'activity-row';row.textContent=String(event.id);return row;},api:async url=>{if(url==='/api/events')return {items:events};if(url==='/api/sessions')return {available,items:reports,integrity_errors:integrity};mapReads++;throw Error('Maps must stay lazy');}};
 vm.createContext(context);vm.runInContext(functions,context);await context.loadEvents();
 const e=hosts['activity-list'],r=hosts['cleaning-reports'];
 assert.equal(e.children.filter(n=>n.className==='activity-row').length,5);
 assert.deepEqual(e.children.slice(0,5).map(n=>n.textContent),['364','363','362','361','360']);
 assert.equal(hosts['recent-events'].children.length,2);
 assert(hosts['recent-events'].children.every(n=>n.className==='recent-event'));
 assert.equal(r.children.filter(n=>n.tagName==='article').length,5);
 assert(r.children[1].children[0].children[1].textContent.includes(reports[364].started));
 for(const host of [e,r]){
  const disclosure=host.querySelector('.activity-history'),list=disclosure.querySelector('.activity-history-list');
  assert.equal(disclosure.open,false);assert.equal(list.children.length,0,'older DOM is lazy');assert.equal(list.attrs.role,'region');assert.equal(list.tabIndex,0);
  assert.equal(disclosure.children[0].textContent,tf('app.activity_older_count',360));
  disclosure.toggle(true);assert.equal(list.children.length,360);disclosure.toggle(false);disclosure.toggle(true);assert.equal(list.children.length,360,'no duplicates after reopening');
 }
 assert.equal(mapReads,0,'old maps are not fetched when opening the history');
 const oldEventDisclosure=e.querySelector('.activity-history'),oldReportDisclosure=r.querySelector('.activity-history');
 await context.loadEvents();assert.equal(e.querySelector('.activity-history'),oldEventDisclosure);assert.equal(r.querySelector('.activity-history'),oldReportDisclosure,'unchanged polling preserves nodes/maps');
 oldEventDisclosure.querySelector('.activity-history-list').scrollTop=123;oldReportDisclosure.querySelector('.activity-history-list').scrollTop=456;
 events=[...events,{id:365,timestamp:2000}];reports=[...reports,{...reports[364],id:'365',started:'2026-01-01T00:00:00Z'}];
 await context.loadEvents();
 assert.equal(e.querySelector('.activity-history').open,true);assert.equal(e.querySelector('.activity-history-list').scrollTop,123);assert.equal(e.querySelector('.activity-history-list').children.length,361);
 assert.equal(r.querySelector('.activity-history').open,true);assert.equal(r.querySelector('.activity-history-list').scrollTop,456);
 e.querySelector('.activity-history').toggle(false);r.querySelector('.activity-history').toggle(false);
 context.app.status.area_unit='ft2';events=[...events,{id:366,timestamp:2001}];await context.loadEvents();
 assert.equal(e.querySelector('.activity-history').open,false);assert.equal(e.querySelector('.activity-history-list').children.length,0);assert.equal(r.querySelector('.activity-history').open,false);
 reports=reports.slice(0,5);events=events.slice(0,5);await context.loadEvents();assert.equal(r.querySelector('.activity-history'),null);assert.equal(e.querySelector('.activity-history'),null);
 reports=[];events=[];integrity=true;await context.loadEvents();assert.equal(r.children.length,1);assert.equal(e.children.length,0);
 available=false;await context.loadCleaningReports();assert.equal(r.children.length,0);
}
console.log('Activity history PASS: five latest per section, 365-day lazy expansion, order, no duplicate rows/map reads, polling and scroll preservation, collapsed updates, small/empty histories and five languages');
})().catch(error=>{console.error(error);process.exit(1);});
