# Research preview: ordinary supervisor operations take a shared gate lease.
# The separate coordinator publishes a persistent pending journal under an
# exclusive lease. No hardware commands or privileged maintenance entry here.
map_gate_enter() {
 map_gate_dir=$base/data/map-switch-gate
 map_gate_lock=$map_gate_dir/gate.lock
 map_gate_pending=$map_gate_dir/pending.json
 [ -d "$map_gate_dir" ] && [ ! -L "$map_gate_dir" ] || return 1
 [ -f "$map_gate_lock" ] && [ ! -L "$map_gate_lock" ] || return 1
 exec 4<"$map_gate_lock" || return 1
 if ! flock -s -n 4;then exec 4<&-;return 1;fi
 # Any pending marker (including a broken symlink or corrupt file) blocks.
 if [ -e "$map_gate_pending" ] || [ -L "$map_gate_pending" ];then
  exec 4<&-;return 1
 fi
}
map_gate_leave() { exec 4<&-; }
