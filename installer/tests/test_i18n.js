'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const web=path.join(__dirname,'../../src/web');
const english=JSON.parse(fs.readFileSync(path.join(web,'lang-en.json')));
const german=JSON.parse(fs.readFileSync(path.join(web,'lang-de.json')));
const spanish=JSON.parse(fs.readFileSync(path.join(web,'lang-es.json')));
const polish=JSON.parse(fs.readFileSync(path.join(web,'lang-pl.json')));
const russian=JSON.parse(fs.readFileSync(path.join(web,'lang-ru.json')));
const sources=JSON.parse(fs.readFileSync(path.join(web,'lang-sources.json')));
const engine=fs.readFileSync(path.join(web,'i18n.js'),'utf8').split('function translateStatic()')[0];
const context={};vm.createContext(context);vm.runInContext(engine,context);
const lookup=expression=>vm.runInContext(expression,context);
assert.equal(lookup('t("missing.key")'),'missing.key');
vm.runInContext('zigmaI18n.english={example:"English",blank:"English"};zigmaI18n.current={example:"Deutsch",blank:""}',context);
assert.equal(lookup('t("example")'),'Deutsch');
assert.equal(lookup('t("blank")'),'');
vm.runInContext('zigmaI18n.current={}',context);
assert.equal(lookup('t("blank")'),'English');
assert.equal(lookup('t("missing.key")'),'missing.key');
vm.runInContext('zigmaI18n.current={"missing.key":"Only German"}',context);
assert.equal(lookup('t("missing.key")'),'missing.key');
vm.runInContext('zigmaI18n.english={template:"Hello {0}"};zigmaI18n.current={}',context);
assert.equal(lookup('tf("template","Ada")'),'Hello Ada');
for(const name of ['app.js','nor.js','update.js']){
 const source=fs.readFileSync(path.join(web,name),'utf8');
 for(const [,quote,key] of source.matchAll(/\btf?\((['"])([^'"\n]+)\1\s*[,)]/g))assert.equal(typeof english[key],'string',`${name}: ${key}`);
}
for(const [source,key] of Object.entries(sources))assert.equal(english[key],source);
assert.deepEqual(Object.keys(german).sort(),Object.keys(english).sort());
assert.deepEqual(Object.keys(spanish).sort(),Object.keys(english).sort());
assert.deepEqual(Object.keys(polish).sort(),Object.keys(english).sort());
assert.deepEqual(Object.keys(russian).sort(),Object.keys(english).sort());
const html=fs.readFileSync(path.join(web,'index.html'),'utf8');
const app=fs.readFileSync(path.join(web,'app.js'),'utf8');
assert.doesNotMatch(html,/class="topbar"|id="breadcrumb-name"/);
assert.doesNotMatch(app,/\$\('breadcrumb-name'\)/);
const pageHeading=html.match(/<div class="page-heading">[\s\S]*?<div class="stats-row">/)?.[0];
assert.ok(pageHeading);
assert.match(pageHeading,/<div class="robot-summary">[\s\S]*?<span id="summary-state">Connecting<\/span><\/div><span class="page-heading-clock" id="clock"><\/span>/);
assert.doesNotMatch(html,/mode-badge/);
assert.doesNotMatch(app,/\$\('mode-badge'\)/);
assert.match(app,/\$\('clock'\)\.textContent=timeFormat\.format\(new Date\(s\.server_time\*1000\)\)/);
for(const [,key] of html.matchAll(/data-i18n="([^"]+)"/g))assert.equal(typeof english[key],'string',`index.html: ${key}`);
assert.match(html,/<button id="pause-command" data-i18n="html\.pause\.6d78e4"/);
const proxyHtml=html.match(/<form class="access-form" id="proxy-host-form">[\s\S]*?<\/form>/)?.[0];
assert.ok(proxyHtml);
for(const key of ['html.proxy_domain_title','html.proxy_domain_warning','html.proxy_domain_label','html.proxy_domain_help','html.proxy_domain_ack']){
 assert.ok(proxyHtml.includes(`data-i18n="${key}"`),key);
 assert.notEqual(russian[key],english[key],key);
}
const pauseNode={nodeValue:'Pause',parentElement:{closest:()=>null,getAttribute:name=>name==='data-i18n'?'html.pause.6d78e4':null}};
const iconNode={nodeValue:'',parentElement:{closest:()=>null,getAttribute:()=>null}};
const proxyNode={nodeValue:english['html.proxy_domain_warning'],parentElement:{closest:()=>null,getAttribute:name=>name==='data-i18n'?'html.proxy_domain_warning':null}};
const nodes=[iconNode,pauseNode,proxyNode];let nextNode;
const commandBox={value:english['html.help_show_help_status_robot_status_and_s.f20ca7']};
context.document={body:{},documentElement:{},createTreeWalker:()=>({nextNode(){nextNode=nodes.shift();return !!nextNode;},get currentNode(){return nextNode;}}),querySelectorAll:selector=>selector==='textarea[readonly]'?[commandBox]:[]};
context.NodeFilter={SHOW_TEXT:4};
vm.runInContext(fs.readFileSync(path.join(web,'i18n.js'),'utf8').match(/function translateStatic\(\)\{[\s\S]*?\n\}/)[0],context);
vm.runInContext(`zigmaI18n.language='ru';zigmaI18n.english=${JSON.stringify(english)};zigmaI18n.current=${JSON.stringify(russian)};zigmaI18n.sources=${JSON.stringify(sources)};translateStatic()`,context);
assert.equal(pauseNode.nodeValue,'Пауза');
assert.equal(iconNode.nodeValue,'');
assert.equal(proxyNode.nodeValue,russian['html.proxy_domain_warning']);
assert.equal(commandBox.value,russian['html.help_show_help_status_robot_status_and_s.f20ca7']);
for(const dictionary of [german,spanish,polish,russian])for(const [key,value] of Object.entries(dictionary)){
 assert.equal(typeof english[key],'string',key);
 const markers=s=>[...new Set([...s.matchAll(/\{\d+\}/g)].map(x=>x[0]))].sort();
 // Polish has no English plural suffix for cop{1}; the complete Polish noun is already present.
 const omitted=dictionary===polish&&key==='app.protected_cop_kb_of_mb_up_to_copies_incl.c1f41a'?['{1}']:[];
 assert.deepEqual(markers(value),markers(english[key]).filter(marker=>!omitted.includes(marker)),key);
 const tags=s=>[...s.matchAll(/<[^>]+>/g)].map(match=>match[0]);
 assert.deepEqual(tags(value),tags(english[key]),key);
}
const mapWarnings=[
 ['Cached shared-memory map; freshness unknown. Existing no-go zones are not shown. Grid interpretation is provisional.','app.map_warning_cached_shared_memory_map'],
 ['Recorded walls and forbidden polygons · read only; restriction classes and freshness unknown. Position follows recorded path; heading unavailable.','app.map_warning_recorded_walls_read_only'],
 ['No-go zones read from robot. Position is estimated from recent path updates; heading unavailable.','app.map_warning_no_go_zones_read_from_robot'],
 ['Partial received geometry; measurement time unknown. No floor raster.','app.map_warning_partial_geometry'],
 ['Native map and zones cache. Measurement time unknown; saved-map alignment remains unverified.','app.map_warning_native_map_and_zones_cache'],
];
for(const [source,key] of mapWarnings){
 assert.equal(sources[source],key,key);
 assert.equal(english[key],source,key);
 for(const dictionary of [german,spanish,polish,russian])assert.notEqual(dictionary[key],source,key);
}
assert.match(app,/systemText\(map\.warning\)/);
const historyEvents=[
 ['Robot reported the requested state after dispatch','app.event_robot_reported_the_requested_state_after_dispatch'],
 ['Robot reported an error after dispatch','app.event_robot_reported_an_error_after_dispatch'],
 ['Area cleaning reported after dispatch','app.event_area_cleaning_reported_after_dispatch'],
 ['Cleaning completion reported after area start','app.event_cleaning_completion_reported_after_area_start'],
 ['Fresh position observed at destination','app.event_fresh_position_observed_at_destination'],
 ['Cached position near destination; physical arrival unconfirmed','app.event_cached_position_near_destination_arrival_unconfirmed'],
 ['Command completion unconfirmed; no automatic retry','app.event_command_completion_unconfirmed_no_automatic_retry'],
 ['Area command dispatched; waiting for robot feedback','app.event_area_command_dispatched_waiting_for_robot_feedback'],
 ['Robot returned a changed room list','app.event_robot_returned_a_changed_room_list'],
 ['Updated room geometry was not observed after the request','app.event_updated_room_geometry_not_observed_after_request'],
 ['Robot kept the rooms unchanged; nothing saved','app.event_room_kept_unchanged_nothing_saved'],
 ['Rooms changed on the robot, but saving them was not confirmed','app.event_rooms_changed_on_robot_saving_unconfirmed'],
 ['Original voice restored','app.event_original_voice_restored'],
 ['Voice replaced; original preserved','app.event_voice_replaced_original_preserved'],
 ['Automatic update checks enabled','app.event_automatic_update_checks_enabled'],
 ['Automatic update checks disabled','app.event_automatic_update_checks_disabled'],
 ['HTTPS proxy host allowed','app.event_https_proxy_host_allowed'],
 ['HTTPS proxy host removed','app.event_https_proxy_host_removed'],
 ['Master restored: native success and new map publication observed','app.event_master_restored_native_success_and_new_map_observed'],
 ['New map observed after clear request','app.event_new_map_observed_after_clear_request'],
 ['Master restore dispatched; waiting for native confirmation. No cleaning started','app.event_master_restore_dispatched_waiting_for_native_confirmation'],
 ['Restore delivery uncertain. Do not retry automatically','app.event_restore_delivery_uncertain_do_not_retry_automatically'],
 ['Clear current map dispatched. Waiting for a new map; no cleaning started','app.event_clear_current_map_dispatched_waiting_for_new_map'],
 ['Map deletion dispatched. Refresh to confirm','app.event_map_deletion_dispatched_refresh_to_confirm'],
 ['Web reboot dispatch recorded','app.event_web_reboot_dispatch_recorded'],
 ['Scheduled action failed or its result is uncertain; no retry','app.event_scheduled_action_failed_or_uncertain_no_retry'],
 ['Cleaning resumed','app.event_cleaning_resumed'],
 ['Area cleaning','app.event_area_cleaning'],
 ['Cleaning started','app.event_cleaning_started'],
 ['Pause · simulation','app.event_pause_simulation'],
 ['Returning to dock · simulation','app.event_returning_to_dock_simulation'],
 ['Cleaning resumed · simulation','app.event_cleaning_resumed_simulation'],
 ['Area cleaning · simulation','app.event_area_cleaning_simulation'],
 ['Cleaning started · simulation','app.event_cleaning_started_simulation'],
 ['This schedule has already been processed today','app.event_schedule_already_processed_today'],
 ['Clock moved backwards; schedule not repeated','app.event_schedule_clock_moved_backwards'],
 ['Clock unconfirmed; schedule not executed','app.event_schedule_clock_unconfirmed'],
 ['Cleaning mode must be vacuum or mop','app.event_error_cleaning_mode_invalid'],
 ['Water flow must be 1, 2 or 3','app.event_error_water_flow_invalid'],
 ['Fan power must be 1, 2 or 3','app.event_error_fan_power_invalid'],
 ['This feature has no real adapter yet','app.event_error_feature_not_supported'],
 ['Local control failed or timed out','app.event_error_local_control_failed'],
 ['Pause','html.pause.6d78e4'],
 ['Returning to dock','app.returning_to_dock.0b8ea9'],
 ['Schedule disabled or outside its due minute','app.schedule_outside_due_minute'],
 ['Crontab installation pending','app.schedule_crontab_pending'],
];
for(const [source,key] of historyEvents){
 assert.equal(sources[source],key,key);
 assert.equal(english[key],source,key);
 for(const dictionary of [german,spanish,polish,russian])assert.notEqual(dictionary[key],source,key);
}
assert.match(app,/eventText\(event\.message\)/);
// Automatic restoration backups are distinguishable from clear and manual copies.
assert.match(app,/item\.kind==='restoration_backup'\?t\("app\.restoration_backup"\)/);
assert.match(app,/badge\.title=t\("app\.restoration_backup_retention"\)/);
for(const key of ['app.restoration_backup','app.restoration_backup_retention']){
 assert.equal(typeof english[key],'string');
 for(const dictionary of [german,spanish,polish,russian])assert.notEqual(dictionary[key],english[key],key);
}
console.log('i18n dictionaries and fallback PASS');
