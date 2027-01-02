#!/usr/bin/env bash
# The full regression: every host test target, the C host tests again under the
# sanitizers, each fuzz target for a minute, each host test against broken copies of the
# code it tests, the QEMU suites on the normal build and on each test-flag build, the same
# on the PC with its CPU in 32-bit mode, the RISC-V machine's suite and the PC's suites
# again on that machine, the same for the 32-bit RISC-V, for both ARM machines and for the
# MIPS board, and three boot loops (460 boots). More than an hour, 15 minutes of it the broken copies.
#
#   tests/regression.sh [log-directory] [part ...]   (default: build/regression, every part)
#
# The parts are host, broken, one for each machine by the name of its folder under
# adapters/arch (x86_64, x86_32, riscv_64, riscv_32, arm_64, arm_32, mips_64), boots and final,
# and they need nothing of one another but the tree they run in: in a copy of the tree each (git
# worktree), they can run at the same time. A machine's steps begin with its name.
# LISTS='[a-e]*' gives the part broken those lists only.
# STEPS='boot|router' runs the steps whose names match that expression and no others, which
# splits a part into several; how many were left out is said at the end.
#
# One PASS or FAIL line per step, a summary, and a non-zero exit status if anything
# failed. Each step's output is in <log-directory>/<step>.log. Run it at a milestone;
# in between, run only the tests a change affects.
# It rebuilds build/ several times with test flags and leaves the normal build in place.
#
# It needs KVM, and nothing else using build/ while it runs.
set -u
cd "$(dirname "$0")/.."

# An option is not a log directory: print the text above and run nothing.
case "${1:-}" in -*) sed -n '2,21p' "$0"; exit 2 ;; esac
LOGS=${1:-build/regression}
[ $# -eq 0 ] || shift
MACHINES='riscv_64 riscv_32 x86_64 x86_32 arm_64 arm_32 mips_64'
PARTS=${*:-host broken $MACHINES boots final}
for part in $PARTS; do
    case " host broken $MACHINES boots final " in *" $part "*) ;; *) echo "no such part: $part"; exit 2 ;; esac
done
mkdir -p "$LOGS" || exit 2
ROUTER="python3 tests/fs_router_qemu.py"
steps=0
failed=0
left_out=0

# report <PASS|FAIL> <seconds> <step> <detail>
report() {
    steps=$((steps + 1))
    [ "$1" = PASS ] || failed=$((failed + 1))
    printf '%-5s %4ss  %-27s %s\n' "$1" "$2" "$3" "$4"
}

# run <step> <command...>: a step passes when its command exits 0 within 400 seconds
# (STEP_SECONDS, for a step that is known to take longer).
run() {
    local step=$1 start=$SECONDS
    shift
    [[ $step =~ ${STEPS:-} ]] || { left_out=$((left_out + 1)); return; }
    if timeout "${STEP_SECONDS:-400}" "$@" > "$LOGS/$step.log" 2>&1; then
        report PASS $((SECONDS - start)) "$step" "$(tail -1 "$LOGS/$step.log" | cut -c1-70)"
    else
        report FAIL $((SECONDS - start)) "$step" "$(tail -1 "$LOGS/$step.log" | cut -c1-70)"
    fi
}

# build [flags]: the image with EXTRA_CFLAGS=<flags>; no flags is the normal build.
build() {
    local start=$SECONDS
    if make "EXTRA_CFLAGS=${1:-}" > "$LOGS/build.log" 2>&1; then
        echo "## build: ${1:-normal}"
    else
        report FAIL $((SECONDS - start)) "build" "${1:-normal}: see $LOGS/build.log"
    fi
}

part_host() {
echo "## host tests"
build
for target in $(grep -o '^test-[a-z0-9-]*' Makefile); do
    run "$target" make -j1 "$target"
done

# The targets that build a C program, with AddressSanitizer and UndefinedBehaviorSanitizer.
echo "## host tests under the sanitizers"
for target in $(awk -F: '/^test-[a-z0-9-]*:/ {t=$1} /^\t.*call host_test/ {print t}' Makefile | uniq); do
    run "san-${target#test-}" make -j1 "$target" SANITIZE=1
done

# The same as programs of 32 bits, the width of a 32-bit machine; not the ones that test
# the code of the 64-bit PC itself, nor those of the other machines that say their sizes themselves.
# The host needs the 32-bit C library and the 32-bit sanitizer libraries.
echo "## host tests in 32 bits"
for target in $(awk -F: '/^test-[a-z0-9-]*:/ {t=$1} /^\t.*call host_test/ {print t}' Makefile | uniq); do
    [[ $target = test-x86-* || $target = test-riscv-mmu || $target = test-riscv-syscall-frame || $target = test-arm-* ||
       $target = test-mips-mmu || $target = test-mips-syscall-frame ]] && continue
    run "b32-${target#test-}" make -j1 "$target" BITS=32
    run "b32-san-${target#test-}" make -j1 "$target" BITS=32 SANITIZE=1
done

# A report here is a fault in the kernel's code or in the fuzz target, never a flake:
# the input that caused it is in build/fuzz/<name>/.
echo "## fuzzing"
for target in $(grep -o '^fuzz-[a-z0-9-]*' Makefile); do
    run "$target" make -j1 "$target"
done
run "fuzz-spawn-32" make -j1 fuzz-spawn BITS=32

}

part_broken() {
# Each host test against broken copies of the code it tests (tests/broken_versions.py):
# a list goes out of date without a word when the code moves under it, or when a later
# change takes away what a test's case stood on, and only running it again shows that.
echo "## the tests against broken versions of their code"
for list in tests/broken_versions/${LISTS:-*}.py; do
    STEP_SECONDS=900 run "broken-$(basename "$list" .py)" python3 tests/broken_versions.py "$list"
done

}

# The suites below, on one machine: ARCH names it to them as it does to make
# (tests/qemu_board.py). All but the PC under TCG: this host cannot run such a guest under KVM.
# on <arch> <step> <command...>
on() {
    local arch=$1 step=$2
    shift 2
    ARCH=$arch run "$step" "$@"
}
# build_for <arch> [flags]: that machine's system with EXTRA_CFLAGS=<flags>; no flags is
# the normal build.
build_for() {
    local arch=$1 start=$SECONDS
    if make "ARCH=$arch" "EXTRA_CFLAGS=${2:-}" > "$LOGS/build.log" 2>&1; then
        echo "## $arch build: ${2:-normal}"
    else
        report FAIL $((SECONDS - start)) "build_$arch" "${2:-normal}: see $LOGS/build.log"
    fi
}
# The machine the steps below are for: pc_suites() and machine_suites() say which. Its steps
# begin with its name.
on_it() { local step=$1; shift; on "$MACHINE" "${MACHINE}_$step" "$@"; }
build_it() { build_for "$MACHINE" "${1:-}"; }

# machine_suites <machine> <its own suite>: a machine that is not a PC: first the suite that
# is about that machine, then the PC's on it, typed on a virtio keyboard with the display
# attached, or on the serial port of a machine that has neither. Its kernel is built in a
# directory of its own and does not disturb the PC's.
machine_suites() {
MACHINE=$1
local display=yes idle=()
# The MIPS board's own suite does not ask whether anything ticks at the prompt.
[[ $MACHINE != mips_* ]] || { display=; idle=(--max-wakeups 5); }
echo "## $MACHINE"
build_it
on_it boot           python3 "$2"
echo "## the suites on $MACHINE"
on_it router_1       $ROUTER --cpus 1 --normal-build
on_it router_4       $ROUTER --cpus 4 --normal-build
[ -z "$display" ] || on_it no_display $ROUTER --cpus 4 --normal-build --no-display
# What a program may set against the kernel: its stack pointer, the registers meant for the
# kernel, and on 32-bit ARM Thumb code and big-endian data. RISC-V has nothing of the kind.
if [[ $MACHINE != riscv_* ]]; then
on_it state_1        python3 tests/segment_qemu.py --cpus 1
on_it state_4        python3 tests/segment_qemu.py --cpus 4
fi
on_it user_fault_1   python3 tests/user_fault_qemu.py --cpus 1
on_it user_fault_4   python3 tests/user_fault_qemu.py --cpus 4
on_it srv_attack_1   python3 tests/server_attack_qemu.py --cpus 1
on_it srv_attack_4   python3 tests/server_attack_qemu.py --cpus 4
on_it exhaust_1      python3 tests/exhaust_qemu.py --cpus 1
on_it exhaust_4      python3 tests/exhaust_qemu.py --cpus 4
on_it time_slice_1   python3 tests/time_slice_qemu.py --cpus 1
on_it fpu_1          python3 tests/fpu_qemu.py --cpus 1
on_it large_1        python3 tests/large_qemu.py --cpus 1
on_it time_slice_4   python3 tests/time_slice_qemu.py --cpus 4
on_it fpu_4          python3 tests/fpu_qemu.py --cpus 4
on_it large_4        python3 tests/large_qemu.py --cpus 4
on_it pool_1         python3 tests/fs_pool_qemu.py --cpus 1
on_it pool_4         python3 tests/fs_pool_qemu.py --cpus 4
on_it sharded_1      python3 tests/exofs_sharded_qemu.py --cpus 1
on_it sharded_4      python3 tests/exofs_sharded_qemu.py --cpus 4
on_it sync_ipc_1     python3 tests/sync_ipc_qemu.py --cpus 1
on_it sync_ipc_4     python3 tests/sync_ipc_qemu.py --cpus 4
on_it notify         python3 tests/notification_qemu.py --cpus 4
on_it ipc_sender     python3 tests/ipc_sender_qemu.py --cpus 4
on_it idle_1         python3 tests/idle_qemu.py --cpus 1 "${idle[@]}"
on_it idle_4         python3 tests/idle_qemu.py --cpus 4 "${idle[@]}"
if [ -n "$display" ]; then
on_it console_switch_1 python3 tests/console_switch_qemu.py --cpus 1
on_it console_switch_4 python3 tests/console_switch_qemu.py --cpus 4
fi
# RAM reached through an alias only: a physical address taken for a pointer faults. 32
# bits of address have no room for that, and what it looks for is in shared code.
if [ "$MACHINE" = riscv_64 ]; then
build_it -DEXO_RAM_ALIAS_TEST
on_it alias_router   $ROUTER --cpus 4 --normal-build
on_it alias_fault    python3 tests/user_fault_qemu.py --cpus 4
on_it alias_pool     python3 tests/fs_pool_qemu.py --cpus 4
on_it alias_sharded  python3 tests/exofs_sharded_qemu.py --cpus 4
on_it alias_sync_ipc python3 tests/sync_ipc_qemu.py --cpus 1
on_it alias_notify   python3 tests/notification_qemu.py --cpus 4
fi
build_it -DEXO_FS_CRASH_TEST
on_it crash_1        python3 tests/fs_crash_qemu.py --cpus 1
on_it crash_4        python3 tests/fs_crash_qemu.py --cpus 4
build_it -DEXO_PRIVACY_TEST
on_it privacy_1      python3 tests/ipc_sender_qemu.py --privacy --cpus 1
on_it privacy_4      python3 tests/ipc_sender_qemu.py --privacy --cpus 4
build_it -DEXO_TRACE
on_it trace_1        python3 tests/trace_qemu.py --cpus 1
on_it trace_4        python3 tests/trace_qemu.py --cpus 4
# A task that drives a virtio device through the kernel: the Malta board has no such device.
if [[ $MACHINE != mips_* ]]; then
build_it -DEXO_QUEUE_ATTACK_TEST
on_it queue_attack_1 python3 tests/queue_attack_qemu.py --cpus 1
on_it queue_attack_4 python3 tests/queue_attack_qemu.py --cpus 4
fi
build_it -DEXO_CONSOLE_LOG_TEST
on_it console_log_1  python3 tests/console_log_qemu.py --cpus 1
on_it console_log_4  python3 tests/console_log_qemu.py --cpus 4
build_it -DEXO_DRIVER_RESTART_TEST=1
on_it restart_1      python3 tests/driver_restart_qemu.py --cpus 1
on_it restart_4      python3 tests/driver_restart_qemu.py --cpus 4
build_it -DEXO_DRIVER_RESTART_TEST=2
on_it restart_left   python3 tests/driver_restart_qemu.py --cpus 4
build_it
}

part_riscv_64() { machine_suites riscv_64 tests/riscv_boot_qemu.py; }
part_riscv_32() { machine_suites riscv_32 tests/riscv_boot_qemu.py; }
part_arm_64() { machine_suites arm_64 tests/arm_boot_qemu.py; }
part_arm_32() { machine_suites arm_32 tests/arm_boot_qemu.py; }
part_mips_64() { machine_suites mips_64 tests/mips_boot_qemu.py; }

# pc_suites <machine>: the PC with its CPU in 64-bit mode
# or in 32-bit mode, two systems of one machine, each in a build directory of its own.
pc_suites() {
MACHINE=$1
echo "## the PC: $MACHINE"
build_it
# The boot loader by itself: for the 64-bit PC it is the host part's test-boot-qemu.
[ "$MACHINE" = x86_64 ] || on_it boot_load python3 tests/boot_load_qemu.py
on_it idle_kvm_ahci    python3 tests/idle_qemu.py --cpus 4 --kvm --ahci --max-wakeups 5
on_it idle_kvm_ide     python3 tests/idle_qemu.py --cpus 4 --kvm --max-wakeups 5
on_it idle_kvm_2cpu    python3 tests/idle_qemu.py --cpus 2 --kvm --max-wakeups 5
on_it idle_tcg_4       python3 tests/idle_qemu.py --cpus 4
on_it idle_tcg_1       python3 tests/idle_qemu.py --cpus 1
on_it shell_exit       python3 tests/shell_exit_qemu.py
# The consoles on one display: F12 shows the console log, F10 the shell again.
on_it console_switch_kvm python3 tests/console_switch_qemu.py --cpus 4 --kvm
on_it console_switch_tcg python3 tests/console_switch_qemu.py --cpus 4
on_it console_switch_1   python3 tests/console_switch_qemu.py --cpus 1 --no-apic
on_it ide_1cpu         $ROUTER --cpus 1 --no-apic --normal-build
on_it ide_4cpu         $ROUTER --cpus 4 --normal-build
on_it ide_4cpu_kvm     $ROUTER --cpus 4 --normal-build --kvm
on_it ahci_polled      $ROUTER --cpus 1 --no-apic --normal-build --ahci
on_it ahci_ncq         $ROUTER --cpus 4 --normal-build --ahci --ahci-irq
on_it ahci_ncq_kvm     $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --kvm
on_it pool_ide         python3 tests/fs_pool_qemu.py --cpus 4
on_it pool_1cpu        python3 tests/fs_pool_qemu.py --cpus 1 --no-apic
on_it pool_ncq         python3 tests/fs_pool_qemu.py --cpus 4 --ahci --ahci-irq
on_it sharded_1cpu     python3 tests/exofs_sharded_qemu.py --cpus 1 --no-apic
on_it sharded_ncq      python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ide-scratch
on_it sharded_kvm      python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ide-scratch --kvm
on_it format_ide       python3 tests/exofs_format_qemu.py --cpus 1 --no-apic
on_it format_kvm       python3 tests/exofs_format_qemu.py --cpus 4 --kvm
on_it write_error      $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --ahci-write-error
on_it sync_ipc_4       python3 tests/sync_ipc_qemu.py --cpus 4
on_it sync_ipc_1       python3 tests/sync_ipc_qemu.py --cpus 1 --no-apic
on_it notify           python3 tests/notification_qemu.py --cpus 4
on_it ipc_sender       python3 tests/ipc_sender_qemu.py --cpus 4
on_it kernel_probe     python3 tests/ahci_kernel_probe_qemu.py --cpus 1
on_it boot_select      python3 tests/boot_select_qemu.py --cpus 1
on_it ack_timeout_kvm  python3 tests/ack_timeout_qemu.py --cpus 4 --kvm
on_it ack_timeout_tcg  python3 tests/ack_timeout_qemu.py --cpus 1
on_it user_fault_kvm   python3 tests/user_fault_qemu.py --cpus 4 --kvm
on_it user_fault_tcg   python3 tests/user_fault_qemu.py --cpus 1 --no-apic
on_it srv_attack_kvm   python3 tests/server_attack_qemu.py --cpus 4 --kvm
on_it srv_attack_tcg   python3 tests/server_attack_qemu.py --cpus 1 --no-apic
on_it exhaust_kvm      python3 tests/exhaust_qemu.py --cpus 4 --kvm
on_it exhaust_tcg      python3 tests/exhaust_qemu.py --cpus 1 --no-apic
on_it time_slice_kvm   python3 tests/time_slice_qemu.py --cpus 4 --kvm
on_it time_slice_tcg   python3 tests/time_slice_qemu.py --cpus 1 --no-apic
on_it time_slice_tcg4  python3 tests/time_slice_qemu.py --cpus 4
on_it fpu_kvm          python3 tests/fpu_qemu.py --cpus 4 --kvm
# What a program may set against the kernel: its segment registers and flags.
on_it segment_kvm      python3 tests/segment_qemu.py --cpus 4 --kvm
on_it segment_tcg      python3 tests/segment_qemu.py --cpus 1 --no-apic
on_it large_kvm        python3 tests/large_qemu.py --cpus 4 --kvm
on_it fpu_tcg          python3 tests/fpu_qemu.py --cpus 1 --no-apic
on_it large_tcg        python3 tests/large_qemu.py --cpus 1 --no-apic
on_it fpu_tcg4         python3 tests/fpu_qemu.py --cpus 4
on_it large_tcg4       python3 tests/large_qemu.py --cpus 4
# These three build with their own test flag and restore the normal build.
on_it kernel_fault     python3 tests/kernel_fault_qemu.py --cpus 4
on_it clock_kvm        python3 tests/clock_qemu.py --cpus 4 --kvm
on_it clock_tcg        python3 tests/clock_qemu.py --cpus 1
on_it ring3_probe      python3 tests/ahci_probe_qemu.py --cpus 1

build_it -DEXO_FS_ASYNC_PIPELINE_TEST
on_it async_pipeline   python3 tests/fs_pool_qemu.py --cpus 4 --ahci --ahci-irq --fs-async-test
build_it -DEXO_AHCI_NO_NCQ
on_it sharded_no_ncq   python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ahci-no-ncq --ide-scratch
build_it -DEXO_AHCI_MSI_TEST
on_it ahci_msi         python3 tests/ahci_kernel_probe_qemu.py --cpus 4 --msi-test
build_it -DEXO_AHCI_STAGING_TEST
on_it ahci_staging     $ROUTER --normal-build --cpus 4 --kvm --ahci --ahci-irq --ahci-staging-test
build_it -DEXO_FS_CRASH_TEST
on_it crash_kvm        python3 tests/fs_crash_qemu.py --cpus 4 --kvm
on_it crash_1cpu       python3 tests/fs_crash_qemu.py --cpus 1 --no-apic
build_it -DEXO_PRIVACY_TEST
on_it privacy          python3 tests/ipc_sender_qemu.py --privacy --cpus 1 --no-apic
# Every capability ID above 32 bits: a path that truncates one fails at once.
build_it -DEXO_CAP_FIRST_GENERATION=0x10000000000ULL
on_it high_ids_router  $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --kvm
on_it high_ids_idle    python3 tests/idle_qemu.py --cpus 4 --kvm --max-wakeups 5
build_it -DEXO_MAILBOX_TEST
on_it core_mailbox     $ROUTER --cpus 4 --normal-build --boot-only --mailbox-test
# The boot code hands over no display: the shell must come up on the console alone.
# The flight recorder: what it records must be a possible history on every machine.
build_it -DEXO_TRACE
on_it trace_kvm        python3 tests/trace_qemu.py --cpus 4 --kvm
on_it trace_tcg        python3 tests/trace_qemu.py --cpus 1 --no-apic
# The console log: what root reads back is what the console was given, on every machine.
build_it -DEXO_CONSOLE_LOG_TEST
on_it console_log_kvm  python3 tests/console_log_qemu.py --cpus 4 --kvm
on_it console_log_tcg  python3 tests/console_log_qemu.py --cpus 1 --no-apic
# A driver that ends is started again, as often as the first task keeps time for.
build_it -DEXO_DRIVER_RESTART_TEST=1
on_it restart_kvm      python3 tests/driver_restart_qemu.py --cpus 4 --kvm
on_it restart_tcg      python3 tests/driver_restart_qemu.py --cpus 1 --no-apic
build_it -DEXO_DRIVER_RESTART_TEST=2
on_it restart_left     python3 tests/driver_restart_qemu.py --cpus 4 --kvm
build_it -DEXO_NO_DISPLAY_TEST
on_it no_display_kvm   $ROUTER --cpus 4 --normal-build --no-display --ahci --ahci-irq --kvm
on_it no_display_tcg   $ROUTER --cpus 1 --no-apic --normal-build --no-display
build_it
}

part_x86_64() { pc_suites x86_64; }
part_x86_32() { pc_suites x86_32; }

part_boots() {
echo "## boot loops"
run boots_ahci_kvm   python3 tests/boot_loop_qemu.py 300 --ahci --ahci-irq --kvm
run boots_ide_kvm    python3 tests/boot_loop_qemu.py 100 --kvm
run boots_ahci_tcg   python3 tests/boot_loop_qemu.py 60 --ahci --ahci-irq
build
}

part_final() {
echo "## the normal build"
build
build_for riscv_64
build_for riscv_32
build_for x86_32
build_for arm_64
build_for arm_32
build_for mips_64
# A normal kernel has nothing of the flight recorder in it: not a function, not a byte of
# its ring. A hook that was not compiled out would show here as a symbol.
if readelf -sW build/kernel.elf build/{x86_32,riscv_64,riscv_32,arm_64,arm_32,mips_64}/kernel.elf | grep -q 'exo_trace\| ring$'; then
    report FAIL 0 trace_off "a normal kernel holds a symbol of the flight recorder"
else
    report PASS 0 trace_off "no kernel of a normal build holds anything of the flight recorder"
fi
if grep -q -- '-DEXO_' build/.cflags build/{x86_32,riscv_64,riscv_32,arm_64,arm_32,mips_64}/.cflags; then
    report FAIL 0 normal_build "a .cflags under build/ still has a test flag"
else
    report PASS 0 normal_build "restored, no test flag in any of the seven build directories"
fi

}

for part in $PARTS; do "part_$part"; done

echo "## $((steps - failed)) of $steps steps passed; logs in $LOGS"
[ "$left_out" -eq 0 ] || echo "## $left_out steps LEFT OUT: STEPS='$STEPS'"
# No step at all is no pass: an expression that matches nothing.
[ "$failed" -eq 0 ] && [ "$steps" -gt 0 ]
