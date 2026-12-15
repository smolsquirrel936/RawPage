#!/usr/bin/env bash
# tests/fuzz/soak-watchdog.sh -- runs one libFuzzer soak under a bound that keeps its evidence. Stage 8 guide I-31
# (`Stage8-SaveExport-Testing-Guide.md` §8): run 48857835188's `fuzz_assembly` ran 40 minutes past its 600 s, neither
# `-max_total_time` nor `-timeout=30` ended it, the job's limit ended it instead, and GitHub kept no log and no input.
#
#   tests/fuzz/soak-watchdog.sh <bound-seconds> <stacks-file> <fuzzer> [fuzzer arguments...]
#
# The fuzzer runs in the background, its output on this script's. Past <bound-seconds> it is a hang, and before anything
# signals it, `gdb` writes EVERY THREAD'S STACK to <stacks-file> -- the one record that tells the hangs apart which
# `-timeout` cannot see:
#   * a hang outside the input's run -- libFuzzer's leak check, its mutation, its exit -- where its alarm returns at once,
#     because it acts only while the target's callback runs;
#   * a DEADLOCK IN ITS OWN TIMEOUT HANDLER: the alarm's handler allocates (the input's SHA-1, its dump), which is not
#     async-signal-safe, so an alarm landing inside the allocator can wait forever on the allocator's own lock -- and a
#     later SIGABRT then finds the crash state already taken and returns, so libFuzzer's own crash report never comes;
#   * a target that is simply still computing, which the stack shows as ordinary frames.
# Then SIGABRT, which libFuzzer answers as a crash (its stack, and the input written under -artifact_prefix) when it can,
# and SIGKILL 30 s later. Exits with the fuzzer's code; 124 when the bound fired, as `timeout` does, so the step fails.
#
# gdb is attached as root (`sudo`) where the runner's Yama ptrace_scope forbids a non-parent attach. A runner without gdb
# or sudo still gets the signals: the stack file then says why it is empty.

set -u
if [ "$#" -lt 3 ]; then
    echo "usage: $0 <bound-seconds> <stacks-file> <fuzzer> [arguments...]" >&2
    exit 2
fi
bound="$1"
stacks="$2"
shift 2

"$@" &
pid=$!
start=$(date +%s)
while kill -0 "$pid" 2>/dev/null; do
    if [ $(( $(date +%s) - start )) -ge "$bound" ]; then
        echo "soak-watchdog: pid $pid still running after ${bound} s -- every thread's stack to $stacks, then SIGABRT (Stage 8 guide I-31)" >&2
        {
            echo "pid $pid, ${bound} s, $(date -u +%FT%TZ)"
            ps -o pid,stat,etime,time,rss,vsz,wchan:32,cmd -p "$pid" 2>&1 || true
            echo "--- threads"
            ls "/proc/$pid/task" 2>&1 | while read -r tid; do
                printf '%s %s %s\n' "$tid" "$(cat "/proc/$pid/task/$tid/stat" 2>/dev/null | awk '{print $3}')" \
                    "$(cat "/proc/$pid/task/$tid/wchan" 2>/dev/null)"
            done
            echo "--- gdb"
            gdb_cmd=(gdb -p "$pid" -batch -nx -ex "set pagination off" -ex "info threads" -ex "thread apply all bt")
            if ! command -v gdb >/dev/null; then
                echo "no gdb on this machine"
            elif [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null; then
                timeout 120 sudo -n "${gdb_cmd[@]}" 2>&1 || echo "gdb under sudo failed: $?"
            else
                timeout 120 "${gdb_cmd[@]}" 2>&1 || echo "gdb failed: $?"
            fi
        } > "$stacks" 2>&1
        echo "soak-watchdog: ---- $stacks ----" >&2
        cat "$stacks" >&2
        echo "soak-watchdog: ---- end of $stacks ----" >&2
        kill -ABRT "$pid" 2>/dev/null
        for _ in $(seq 30); do
            kill -0 "$pid" 2>/dev/null || break
            sleep 1
        done
        if kill -0 "$pid" 2>/dev/null; then
            echo "soak-watchdog: pid $pid outlived SIGABRT by 30 s -- SIGKILL" >&2
            kill -KILL "$pid" 2>/dev/null
        fi
        wait "$pid" 2>/dev/null
        exit 124
    fi
    sleep 5
done
wait "$pid"
exit $?
