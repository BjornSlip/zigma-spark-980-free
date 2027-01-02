"""Generate review-only integration diffs against exact upstream source anchors.

Never writes to the input directory, never invokes a robot or installs a script.
The returned source is for fixture testing and review, not distribution.
"""
from pathlib import Path
import difflib

HERE = Path(__file__).resolve().parent
SOURCES = ("zigma-mode", "zigma-mode-backend", "zigma-free-service")
GATE = (HERE / "maintenance_gate.sh").read_text()


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"source changed: {old[:80]!r}")
    return text.replace(old, new, 1)


def preview(name, text):
    # FD 4 is reserved for the shared gate; never retain it in spawned children.
    if "4>&-" in text or "4<&-" in text or "exec 4" in text:
        raise ValueError("FD4 is already in use")
    if name == "zigma-mode":
        text = text.replace("9>&-", "9>&- 4>&-")
        text = once(text, 'backend=$base/zigma-mode-backend\n',
                    'backend=$base/zigma-mode-backend\n' + GATE)
        # Watchdog can also change the mode selector: guard its mutations.
        text = once(text, '  sleep "$seconds"\n',
                    '  sleep "$seconds"\n  map_gate_enter || exit 75\n')
        # A normal trial must not create/remove the local-mode selector
        # while a map-switch transaction is pending.
        text = once(text, 'if [ "$action" = trial ];then\n absent || exit 1',
                    'if [ "$action" = trial ];then\n map_gate_enter || exit 75\n absent || exit 1')
        text = once(text, 'fi\nlocal_active=0\n', 'fi\nmap_gate_leave\nlocal_active=0\n')
        # cleanup can run after a signal or error while the loop holds the gate.
        # Release/reacquire: if a transaction has intervened, do no mode repair.
        text = once(text, " trap - EXIT HUP INT TERM\n if [ \"$owns_trial\"",
                    " trap - EXIT HUP INT TERM\n map_gate_leave\n if ! map_gate_enter;then\n  rm -f \"$runtime/coordinator.identity\"\n  return 0\n fi\n if [ \"$owns_trial\"")
        text = once(text, ' rm -f "$runtime/coordinator.identity"\n}\ntrap cleanup',
                    ' rm -f "$runtime/coordinator.identity"\n map_gate_leave\n}\ntrap cleanup')
        # One shared lease covers the ENTIRE normal iteration, including
        # in-process start_core/start_network and all decision/recovery paths.
        text = once(text, 'while :;do\n if selected;then',
                    'while :;do\n if ! map_gate_enter;then sleep 1 9>&- 4>&-;continue;fi\n if selected;then')
        text = once(text, 'selected || continue',
                    'selected || { map_gate_leave;continue; }')
        text = once(text, ' sleep 1 9>&- 4>&-\ndone\n',
                    ' map_gate_leave\n sleep 1 9>&- 4>&-\ndone\n')
        return text
    if name == "zigma-mode-backend":
        text = text.replace("8>&-", "8>&- 4>&-")
        return once(text, '# Kernel mutexes recover after abrupt death;',
                    GATE + 'map_gate_enter || exit 75\n# Kernel mutexes recover after abrupt death;')
    if name == "zigma-free-service":
        text = text.replace("6>&-", "6>&- 4>&-")
        # Logging remains usable; all actual service actions are gated.
        return once(text, 'case "${1:-}" in\n status)',
                    GATE + 'map_gate_enter || exit 75\ncase "${1:-}" in\n status)')
    raise ValueError(name)


def patch(source):
    out = []
    for name in SOURCES:
        path = f"installer/robot/src/{name}"
        old = (source/path).read_text()
        new = preview(name, old)
        out.extend(difflib.unified_diff(old.splitlines(True), new.splitlines(True),
                   fromfile="a/"+path, tofile="b/"+path))
    return "".join(out)


if __name__ == "__main__":
    # Output only; intentionally no apply/install function.
    print(patch(HERE.parents[2]), end="")
