'use strict';
// Language packs are data files. English is the canonical source for every key.
const zigmaI18n={language:'en',english:{},current:{},sources:{},languages:[{code:'en',name:'English'}]};
function t(key){
 const current=zigmaI18n.current[key],english=zigmaI18n.english[key];
 if(typeof english!=='string'||english==='')return key;
 return typeof current==='string'?current:english;
}
function tf(key,...values){return t(key).replace(/\{(\d+)\}/g,(part,index)=>index<values.length?String(values[index]):part);}
function languageName(code){
 try{const name=new Intl.DisplayNames([code],{type:'language'}).of(code)||code;return name[0].toLocaleUpperCase(code)+name.slice(1);}
 catch{return code;}
}
function translateStatic(){
 const walker=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);
 const nodes=[];while(walker.nextNode())nodes.push(walker.currentNode);
 for(const node of nodes){
  if(node.parentElement?.closest('script,style,textarea,[contenteditable]'))continue;
  const raw=node.nodeValue,source=raw.trim(),key=node.parentElement?.getAttribute('data-i18n')||zigmaI18n.sources[source];
  if(key)node.nodeValue=raw.slice(0,raw.indexOf(source))+t(key)+raw.slice(raw.indexOf(source)+source.length);
 }
 for(const element of document.querySelectorAll('[title],[aria-label],[placeholder]')){
  for(const name of ['title','aria-label','placeholder']){
   const value=element.getAttribute(name),key=zigmaI18n.sources[value]||element.getAttribute(`data-i18n-${name==='aria-label'?'aria':name}`);if(key)element.setAttribute(name,t(key));
  }
 }
 for(const element of document.querySelectorAll('textarea[readonly]')){
  const key=zigmaI18n.sources[element.value.trim()];if(key)element.value=t(key);
 }
 document.documentElement.lang=zigmaI18n.language;
}
// Runs synchronously from <head> before style.css and the page body render.
// Kept in this external same-origin file because the robot CSP blocks inline scripts.
(function bootTheme(){
 const root=document.documentElement;
 if(!root)return;
 let theme=null;
 try{const stored=localStorage.getItem('zigma-theme');if(stored==='dark'||stored==='light')theme=stored;}catch{}
 if(!theme){try{const match=document.cookie.match(/(?:^|;\s*)zigma-theme=(dark|light)(?:;|$)/);if(match)theme=match[1];}catch{}}
 if(!theme&&window.matchMedia&&window.matchMedia('(prefers-color-scheme: dark)').matches)theme='dark';
 const dark=theme==='dark';
 root.classList.add('theme-boot');
 root.style.backgroundColor='var(--bg,'+(dark?'#111214':'#f3f6f2')+')';
 if(theme){
  root.dataset.theme=theme;
  root.style.colorScheme=theme;
  const meta=document.querySelector('meta[name="theme-color"]');
  if(meta)meta.setAttribute('content',dark?'#1a1b1e':'#f4f6f1');
 }
 const clear=()=>root.classList.remove('theme-boot');
 if(typeof requestAnimationFrame==='function')requestAnimationFrame(()=>requestAnimationFrame(clear));
 else setTimeout(clear,0);
})();
async function loadJson(path){const result=await fetch(path);if(!result.ok)throw new Error(`Language file ${path}: ${result.status}`);return result.json();}
function loadScript(path){return new Promise((resolve,reject)=>{const script=document.createElement('script');script.src=path;script.async=false;script.onload=resolve;script.onerror=()=>reject(new Error(`Unable to load ${path}`));document.head.append(script);});}
function readStorage(storage,key){try{return storage.getItem(key)||'';}catch{return '';}}
async function loadRobotLanguage(){
 const controller=typeof AbortController==='function'?new AbortController():null;
 const timer=controller?setTimeout(()=>controller.abort(),2500):0;
 try{
  const key=readStorage(sessionStorage,'zigma-key');
  const response=await fetch('/api/settings',{headers:key?{Authorization:`Bearer ${key}`}:{},...(controller?{signal:controller.signal}:{})});
  if(!response.ok)return '';
  const settings=await response.json();
  return typeof settings.language==='string'?settings.language:'';
 }catch(error){
  if(error.name!=='AbortError')console.warn(error);
  return '';
 }finally{if(timer)clearTimeout(timer);}
}
let i18nBootTimer=0;
function revealI18n(){
 if(i18nBootTimer){clearTimeout(i18nBootTimer);i18nBootTimer=0;}
 document.documentElement?.classList.remove('i18n-boot');
}
// Hide the page until the selected language is applied, so the English source
// markup never flashes before translation. The timer reveals the page if a
// network request or script stalls.
(function bootI18n(){
 const root=document.documentElement;if(!root)return;
 root.classList.add('i18n-boot');
 i18nBootTimer=setTimeout(revealI18n,5000);
})();
async function startI18n(){
 const stored=readStorage(localStorage,'zigma-language');
 const packs=new Map();
 const pack=code=>{
  if(code==='en')return Promise.resolve({});
  if(!packs.has(code))packs.set(code,loadJson(`/lang-${code}.json`).catch(error=>{console.warn(error);return null;}));
  return packs.get(code);
 };
 if(/^[a-z]{2}$/.test(stored)&&stored!=='en')pack(stored);
 const english=loadJson('/lang-en.json').catch(error=>{console.warn(error);return {};});
 const sources=loadJson('/lang-sources.json').catch(error=>{console.warn(error);return {};});
 const catalog=loadJson('/languages.json').catch(error=>{console.warn(error);return [];});
 const robot=loadRobotLanguage();
 try{
  const [englishData,sourcesData,codes,robotLanguage]=await Promise.all([english,sources,catalog,robot]);
  zigmaI18n.english=englishData&&typeof englishData==='object'&&!Array.isArray(englishData)?englishData:{};
  zigmaI18n.sources=sourcesData&&typeof sourcesData==='object'&&!Array.isArray(sourcesData)?sourcesData:{};
  if(Array.isArray(codes)&&codes.includes('en'))zigmaI18n.languages=[...new Set(codes.filter(code=>typeof code==='string'&&/^[a-z]{2}$/.test(code)))].map(code=>({code,name:languageName(code)})).sort((a,b)=>a.code==='en'?-1:b.code==='en'?1:a.name.localeCompare(b.name));
  const supported=code=>zigmaI18n.languages.some(item=>item.code===code);
  const requested=supported(robotLanguage)?robotLanguage:stored||'en';
  zigmaI18n.language=supported(requested)?requested:'en';
  if(robotLanguage&&supported(robotLanguage)&&stored!==robotLanguage){try{localStorage.setItem('zigma-language',robotLanguage);}catch{}}
  if(zigmaI18n.language!=='en'){
   const current=await pack(zigmaI18n.language);
   if(current&&typeof current==='object'&&!Array.isArray(current))zigmaI18n.current=current;
  }
  if(document.readyState==='loading')await new Promise(resolve=>document.addEventListener('DOMContentLoaded',resolve,{once:true}));
  translateStatic();
  const select=document.getElementById('settings-language');
  if(select){
   select.replaceChildren();
   for(const item of zigmaI18n.languages){const option=document.createElement('option');option.value=item.code;option.textContent=item.name;select.append(option);}
   select.value=zigmaI18n.language;
   select.addEventListener('change',async()=>{
    const language=select.value;
    select.disabled=true;
    try{
     const key=readStorage(sessionStorage,'zigma-key');
     const response=await fetch('/api/settings',{method:'PUT',headers:{'Content-Type':'application/json','X-Zigma-Request':'1',...(key?{Authorization:`Bearer ${key}`}:{})},body:JSON.stringify({action:'language',value:language})});
     if(!response.ok)throw new Error(`Language setting: ${response.status}`);
     localStorage.setItem('zigma-language',language);location.reload();
    }catch(error){
     select.disabled=false;select.value=zigmaI18n.language;console.error(error);
     const result=document.getElementById('settings-result');
     if(result){result.textContent={en:'Could not save the robot language. Check access and try again.',es:'No se pudo guardar el idioma del robot. Comprueba el acceso e inténtalo de nuevo.',de:'Die Robotersprache konnte nicht gespeichert werden. Prüfe den Zugriff und versuche es erneut.',ru:'Не удалось сохранить язык робота. Проверьте доступ и попробуйте снова.'}[zigmaI18n.language]||'Could not save the robot language.';result.classList.remove('hidden');}
    }
   });
  }
 }catch(error){console.error(error);}
 const results=await Promise.allSettled([loadScript('/nor.js'),loadScript('/app.js'),loadScript('/update.js')]);
 for(const result of results)if(result.status==='rejected')console.warn(result.reason);
 revealI18n();
}
startI18n().catch(error=>{console.error(error);revealI18n();});
