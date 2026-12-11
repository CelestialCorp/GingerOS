#!/bin/sh
set -eu

qemu=${1:-qemu-system-i386}
kernel=${2:-build/kernel.elf}
disk=${3:-build/disk.img}
log=${4:-build/test-results.log}

status=0
timeout 60s "$qemu" -m 128M -kernel "$kernel" -append ring3-selftest \
    -drive "file=$disk,format=raw,if=ide,index=0,media=disk" \
    -display none -serial stdio -no-reboot -no-shutdown \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04 >"$log" 2>&1 || status=$?

tr -d '\r' <"$log" >"$log.cleaned"
mv "$log.cleaned" "$log"

if [ "$status" -ne 33 ]; then
    echo "QEMU failed or returned unexpected status $status; log: $log" >&2
    cat "$log"
    exit 1
fi

for marker in \
    "[PMM] Test alloc/free OK" \
    "[HEAP] kmalloc/kzalloc/kfree test OK" \
    "[TEST] Ring 3 user tasks created" \
    "[RING3] write/ticks/yield/validation OK" \
    "[RING3-SCHED] Task A PIT preemption OK" \
    "[RING3-SCHED] Task B PIT preemption OK" \
    "[RING3-SCHED] Task A timer preemptions verified: " \
    "[RING3-SCHED] Task B timer preemptions verified: " \
    "[PIT] Timer interrupts verified" \
    "[SCHED] Preemption without yield verified" \
    "[SCHED] Task A progress verified" \
    "[SCHED] Task B progress verified" \
    "[SCHED] Context preservation verified" \
    "[SCHED] Stress test passed" \
    "[PAGING] user/kernel and code/stack permissions OK" \
    "[PAGING] kernel supervisor fault trapped" \
    "[PAGING] user code write denied" \
    "[TSS] Ring 3 port I/O denied" \
    "[SCHED] Ring 3 PIT preemption verified" \
    "[SCHED] Ring 3 yield return verified" \
    "[TASK] Ring 3 exit and resource teardown OK" \
    "[PMM] Ring 3 frame reclamation OK" \
    "[TEST] ALL PASS"
do
    if ! grep -Fq "$marker" "$log"; then
        echo "Missing required test marker: $marker; log: $log" >&2
        cat "$log"
        exit 1
    fi
done

if grep -Eq '\[(TEST|RING3-SCHED)\].*FAIL|\[PANIC\]|PANIC:' "$log"; then
    echo "Failure marker found in QEMU log: $log" >&2
    cat "$log"
    exit 1
fi

echo "=== QEMU Ring 3 tests passed (exit status $status) ==="
cat "$log"
