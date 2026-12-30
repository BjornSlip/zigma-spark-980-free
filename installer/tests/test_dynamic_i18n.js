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
 for(const message of ['Settings updated','Schedules saved','Local agent started','SSH public key added; existing keys preserved','Cron is not connected on this instance','Check the room schedule map, passes and power','Scheduled rooms are unavailable or changed; review this schedule','Room power setup or dispatch failed or is uncertain; do not retry automatically']){
  assert.equal(c.systemText(message),words[sources[message]]);
  if(language!=='en')assert.notEqual(c.systemText(message),message);
 }
 for(const result of ['rejected','dispatched','attempt_recorded','skipped_robot_busy','skipped_state_stale','restore_dispatched_awaiting_confirmation','failed_or_uncertain'])assert.equal(c.scheduleResultLabel(result),words['app.schedule_result_'+result]);
 assert(c.scheduleResultLabel('future_result_code').includes('future_result_code'));
 assert.equal(c.scheduleEventActionLabel('clean_rooms'),words['app.schedule_rooms_title']);
 assert.equal(c.scheduleResultLabel('skipped_rooms_unavailable'),words['app.schedule_result_skipped_rooms_unavailable']);
 assert.equal(c.systemText('User-written schedule name'),'User-written schedule name');
 const fill=(key,...values)=>words[key].replace(/\{(\d+)\}/g,(_,n)=>values[n]);
 const reported=[
  ['Schedules saved','app.event_schedules_saved'],
  ['Settings updated','app.event_settings_updated'],
  ['Robot option dispatched; confirmation pending','app.event_robot_option_dispatched_confirmation_pending'],
  ['Fan power dispatched without starting or resuming cleaning','app.event_fan_power_dispatched_without_starting_or_resuming_cleaning'],
  ['Command dispatched to local control; waiting for robot feedback','app.event_command_dispatched_to_local_control_waiting_for_robot_feedback'],
  ['Scheduled master restore skipped: copy or native identity unavailable','app.event_scheduled_master_restore_skipped_copy_or_native_identity_unavailable'],
  ['Access password changed','app.event_access_password_changed'],
  ['Zone update dispatched; waiting for robot map feedback','app.event_zone_update_dispatched_waiting_for_robot_map_feedback'],
  ['Map deletion confirmed: file absent from robot catalog','app.event_map_deletion_confirmed_file_absent_from_robot_catalog'],
  ['Map deletion dispatched. Refresh to confirm','app.event_map_deletion_dispatched_refresh_to_confirm'],
  ['Web reboot dispatch recorded','app.event_web_reboot_dispatch_recorded'],
  ['Master restored: native success and new map publication observed','app.event_master_restored_native_success_and_new_map_observed'],
  ['Master restore dispatched; waiting for native confirmation. No cleaning started','app.event_master_restore_dispatched_waiting_for_native_confirmation'],
  ['Restore delivery uncertain. Do not retry automatically','app.event_restore_delivery_uncertain_do_not_retry_automatically'],
  ['Automatic update checks enabled','app.event_automatic_update_checks_enabled'],
  ['Automatic update checks disabled','app.event_automatic_update_checks_disabled'],
  ['Robot reported the requested state after dispatch','app.event_robot_reported_the_requested_state_after_dispatch'],
  ['Robot reported an error after dispatch','app.event_robot_reported_an_error_after_dispatch'],
  ['Area cleaning reported after dispatch','app.event_area_cleaning_reported_after_dispatch'],
  ['Cleaning completion reported after area start','app.event_cleaning_completion_reported_after_area_start'],
  ['Fresh position observed at destination','app.event_fresh_position_observed_at_destination'],
  ['Cached position near destination; physical arrival unconfirmed','app.event_cached_position_near_destination_arrival_unconfirmed'],
  ['Command completion unconfirmed; no automatic retry','app.event_command_completion_unconfirmed_no_automatic_retry'],
  ['Area command dispatched; waiting for robot feedback','app.event_area_command_dispatched_waiting_for_robot_feedback'],
  ['Pause · simulation','app.event_pause_simulation'],
  ['Returning to dock · simulation','app.event_returning_to_dock_simulation'],
  ['Cleaning resumed · simulation','app.event_cleaning_resumed_simulation'],
  ['Area cleaning · simulation','app.event_area_cleaning_simulation'],
  ['Cleaning started · simulation','app.event_cleaning_started_simulation'],
  ['Pause','html.pause.6d78e4'],
  ['Returning to dock','app.returning_to_dock.0b8ea9'],
  ['Cleaning resumed','app.event_cleaning_resumed'],
  ['Area cleaning','app.event_area_cleaning'],
  ['Cleaning started','app.event_cleaning_started'],
 ];
 for(const [message,key] of reported){
  assert.equal(c.eventText(message),words[key],`${language}: ${message}`);
  if(language!=='en')assert.notEqual(c.eventText(message),message,`${language}: ${message}`);
 }
 for(const [message,detailKey] of [
  ['Schedule 2: This schedule has already been processed today','app.event_schedule_already_processed_today'],
  ['Schedule 2: Schedule disabled or outside its due minute','app.schedule_outside_due_minute'],
  ['Schedule 2: Crontab installation pending','app.schedule_crontab_pending'],
  ['Schedule 2: update_busy','app.event_schedule_update_busy'],
  ['Schedule 2: Clock moved backwards; schedule not repeated','app.event_schedule_clock_moved_backwards'],
  ['Schedule 2: Clock unconfirmed; schedule not executed','app.event_schedule_clock_unconfirmed'],
 ]){
  assert.equal(c.eventText(message),fill('app.event_schedule_detail','2',words[detailKey]),`${language}: ${message}`);
  if(language!=='en')assert.notEqual(c.eventText(message),message,`${language}: ${message}`);
 }
 assert.equal(c.eventText('Area command for 3 areas dispatched; waiting for robot feedback'),fill('app.event_area_command_for_areas_dispatched_waiting_for_robot_feedback','3'));
 if(language!=='en')assert.notEqual(c.eventText('Area command for 3 areas dispatched; waiting for robot feedback'),'Area command for 3 areas dispatched; waiting for robot feedback');
 for(const action of ['clean','dock','reboot','restore_master'])for(const reason of ['skipped_map_transition','skipped_robot_error','skipped_robot_busy','skipped_state_stale','skipped_master_unavailable']){
  const message=`Schedule 2 (${action}): ${reason}; no retry today`;
  const expected=fill('app.event_schedule_skipped','2',words['app.event_schedule_action_'+action],words['app.event_schedule_skip_'+reason]);
  assert.equal(c.eventText(message),expected,`${language}: ${message}`);
  assert.ok(!c.eventText(message).includes('_'),`${language}: ${message}`);
  if(language!=='en')assert.notEqual(c.eventText(message),message,`${language}: ${message}`);
 }
 for(const [message,key] of [
  ['update_busy','app.event_schedule_update_busy'],
  ['Cleaning mode must be vacuum or mop','app.event_error_cleaning_mode_invalid'],
  ['Water flow must be 1, 2 or 3','app.event_error_water_flow_invalid'],
  ['Fan power must be 1, 2 or 3','app.event_error_fan_power_invalid'],
  ['This feature has no real adapter yet','app.event_error_feature_not_supported'],
  ['Local control failed or timed out','app.event_error_local_control_failed'],
 ]){
  assert.equal(c.eventText(message),words[key],`${language}: ${message}`);
  if(language!=='en')assert.notEqual(c.eventText(message),message,`${language}: ${message}`);
 }
 assert.equal(c.eventText('Schedule 2: User text'),fill('app.event_schedule_detail','2','User text'));
 assert.equal(c.eventText('User-written schedule name'),'User-written schedule name');
 assert.equal(c.eventText(''),'');
}
console.log('Dynamic i18n PASS: activity history, schedule templates and errors, cron messages, result codes, unknown diagnostics and user text in five languages');
