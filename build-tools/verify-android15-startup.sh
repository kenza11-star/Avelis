#!/usr/bin/env bash
set -euo pipefail

adb_bin="${ADB:-adb}"
package=org.avelis.paint.debug
activity="$package/org.krita.android.MainActivity"
runs="${1:-10}"
output="${2:-./avelis-startup-results}"
mkdir -p "$output"

check_started() {
    local pid="$1" log="$2" deadline=$((SECONDS + 180))
    while (( SECONDS < deadline )); do
        "$adb_bin" logcat --pid="$pid" -d -v time -s AVELIS_STARTUP:I > "$log"
        if grep -q 'Qt event loop processing events' "$log"; then
            return
        fi
        local current
        current="$("$adb_bin" shell pidof -s "$package" | tr -d '\r')"
        if [[ "$current" != "$pid" ]]; then
            printf 'Avelis process %s exited or restarted before the event loop\n' "$pid" >&2
            return 1
        fi
        sleep 2
    done
    printf 'No event-loop milestone within 180 seconds for PID %s\n' "$pid" >&2
    return 1
}

printf 'run\tcold_pid\twarm_pid\n'
for ((run = 1; run <= runs; run++)); do
    "$adb_bin" shell am force-stop "$package"
    "$adb_bin" shell am start -W -n "$activity" > "$output/cold-$run.activity.txt"
    pid="$("$adb_bin" shell pidof -s "$package" | tr -d '\r')"
    if [[ -z "$pid" ]]; then
        printf 'Avelis did not retain a process on run %s\n' "$run" >&2
        exit 1
    fi
    check_started "$pid" "$output/cold-$run.milestones.txt"
    "$adb_bin" shell dumpsys meminfo "$pid" > "$output/cold-$run.meminfo.txt"

    "$adb_bin" shell input keyevent KEYCODE_HOME
    "$adb_bin" shell am start -W -n "$activity" > "$output/warm-$run.activity.txt"
    warm_pid="$("$adb_bin" shell pidof -s "$package" | tr -d '\r')"
    if [[ "$warm_pid" != "$pid" ]]; then
        printf 'Warm resume changed PID from %s to %s on run %s\n' "$pid" "$warm_pid" "$run" >&2
        exit 1
    fi
    printf '%s\t%s\t%s\n' "$run" "$pid" "$warm_pid"
done
