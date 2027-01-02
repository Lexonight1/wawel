#!/usr/bin/env bash
# The full regression: every host test target, the C host tests again under the
# sanitizers, each fuzz target for a minute, each host test against broken copies of the
# code it tests, the QEMU suites on the normal build and on each test-flag build, the same
# on the PC with its CPU in 32-bit mode, the RISC-V machine's suite and the PC's suites
# again on that machine, the same for the 32-bit RISC-V and for both ARM machines, and three
# boot loops (460 boots). More than an hour, 15 minutes of it the broken copies.
#
#   tests/regression.sh [log-directory] [part ...]   (default: build/regression, every part)
#
# The parts are host, broken, one for each machine by the name of its folder under
# adapters/arch (x86_64, x86_32, riscv_64, riscv_32, arm_64, arm_32), boots and final, and
# they need nothing of one another but the tree they run in: in a copy of the tree each (git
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
MACHINES='riscv_64 riscv_32 x86_64 x86_32 arm_64 arm_32'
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
# the code of the 64-bit PC itself, nor the two of RISC-V's that build both sizes above.
# The host needs the 32-bit C library and the 32-bit sanitizer libraries.
echo "## host tests in 32 bits"
for target in $(awk -F: '/^test-[a-z0-9-]*:/ {t=$1} /^\t.*call host_test/ {print t}' Makefile | uniq); do
    [[ $target = test-x86-* || $target = test-riscv-mmu || $target = test-riscv-syscall-frame || $target = test-arm-* ]] && continue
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
# (tests/qemu_board.py). RISC-V and ARM under TCG: this host cannot run such a guest under KVM.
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
# The RISC-V machine the steps below are for: riscv_suites() says which.
rv() { local step=$1; shift; on "$RV_ARCH" "${RV_ARCH}_$step" "$@"; }
# The PC the steps below are for: pc_suites() says which.
pc() { local step=$1; shift; on "$PC_ARCH" "${PC_ARCH}_$step" "$@"; }
pc_build() { build_for "$PC_ARCH" "${1:-}"; }
rv_build() { build_for "$RV_ARCH" "${1:-}"; }
# The ARM machine the steps below are for: arm_suites() says which.
arm() { local step=$1; shift; on "$ARM_ARCH" "${ARM_ARCH}_$step" "$@"; }
arm_build() { build_for "$ARM_ARCH" "${1:-}"; }

# riscv_suites <machine>: its own suite, then the PC's
# on it. Its kernel is built in a directory of its own and does not disturb the PC's.
riscv_suites() {
RV_ARCH=$1
echo "## $RV_ARCH"
rv_build
rv boot           python3 tests/riscv_boot_qemu.py
echo "## the suites on $RV_ARCH"
rv router_1       $ROUTER --cpus 1 --normal-build
rv router_4       $ROUTER --cpus 4 --normal-build
rv no_display     $ROUTER --cpus 4 --normal-build --no-display
rv user_fault_1   python3 tests/user_fault_qemu.py --cpus 1
rv user_fault_4   python3 tests/user_fault_qemu.py --cpus 4
rv srv_attack_1   python3 tests/server_attack_qemu.py --cpus 1
rv srv_attack_4   python3 tests/server_attack_qemu.py --cpus 4
rv exhaust_1      python3 tests/exhaust_qemu.py --cpus 1
rv exhaust_4      python3 tests/exhaust_qemu.py --cpus 4
rv time_slice_1   python3 tests/time_slice_qemu.py --cpus 1
rv fpu_1          python3 tests/fpu_qemu.py --cpus 1
rv large_1        python3 tests/large_qemu.py --cpus 1
rv time_slice_4   python3 tests/time_slice_qemu.py --cpus 4
rv fpu_4          python3 tests/fpu_qemu.py --cpus 4
rv large_4        python3 tests/large_qemu.py --cpus 4
rv pool_1         python3 tests/fs_pool_qemu.py --cpus 1
rv pool_4         python3 tests/fs_pool_qemu.py --cpus 4
rv sharded_1      python3 tests/exofs_sharded_qemu.py --cpus 1
rv sharded_4      python3 tests/exofs_sharded_qemu.py --cpus 4
rv sync_ipc_1     python3 tests/sync_ipc_qemu.py --cpus 1
rv sync_ipc_4     python3 tests/sync_ipc_qemu.py --cpus 4
rv notify         python3 tests/notification_qemu.py --cpus 4
rv ipc_sender     python3 tests/ipc_sender_qemu.py --cpus 4
rv idle_1         python3 tests/idle_qemu.py --cpus 1
rv idle_4         python3 tests/idle_qemu.py --cpus 4
rv console_switch_1 python3 tests/console_switch_qemu.py --cpus 1
rv console_switch_4 python3 tests/console_switch_qemu.py --cpus 4
# RAM reached through an alias only: a physical address taken for a pointer faults. 32
# bits of address have no room for that, and what it looks for is in shared code.
if [ "$RV_ARCH" = riscv_64 ]; then
rv_build -DEXO_RAM_ALIAS_TEST
rv alias_router   $ROUTER --cpus 4 --normal-build
rv alias_fault    python3 tests/user_fault_qemu.py --cpus 4
rv alias_pool     python3 tests/fs_pool_qemu.py --cpus 4
rv alias_sharded  python3 tests/exofs_sharded_qemu.py --cpus 4
rv alias_sync_ipc python3 tests/sync_ipc_qemu.py --cpus 1
rv alias_notify   python3 tests/notification_qemu.py --cpus 4
fi
rv_build -DEXO_FS_CRASH_TEST
rv crash_1        python3 tests/fs_crash_qemu.py --cpus 1
rv crash_4        python3 tests/fs_crash_qemu.py --cpus 4
rv_build -DEXO_PRIVACY_TEST
rv privacy_1      python3 tests/ipc_sender_qemu.py --privacy --cpus 1
rv privacy_4      python3 tests/ipc_sender_qemu.py --privacy --cpus 4
rv_build -DEXO_TRACE
rv trace_1        python3 tests/trace_qemu.py --cpus 1
rv trace_4        python3 tests/trace_qemu.py --cpus 4
rv_build -DEXO_QUEUE_ATTACK_TEST
rv queue_attack_1 python3 tests/queue_attack_qemu.py --cpus 1
rv queue_attack_4 python3 tests/queue_attack_qemu.py --cpus 4
rv_build -DEXO_CONSOLE_LOG_TEST
rv console_log_1  python3 tests/console_log_qemu.py --cpus 1
rv console_log_4  python3 tests/console_log_qemu.py --cpus 4
rv_build -DEXO_DRIVER_RESTART_TEST=1
rv restart_1      python3 tests/driver_restart_qemu.py --cpus 1
rv restart_4      python3 tests/driver_restart_qemu.py --cpus 4
rv_build -DEXO_DRIVER_RESTART_TEST=2
rv restart_left   python3 tests/driver_restart_qemu.py --cpus 4
rv_build
}

part_riscv_64() { riscv_suites riscv_64; }
part_riscv_32() { riscv_suites riscv_32; }

# pc_suites <machine>: the PC with its CPU in 64-bit mode
# or in 32-bit mode, two systems of one machine, each in a build directory of its own.
pc_suites() {
PC_ARCH=$1
echo "## the PC: $PC_ARCH"
pc_build
# The boot loader by itself: for the 64-bit PC it is the host part's test-boot-qemu.
[ "$PC_ARCH" = x86_64 ] || pc boot_load python3 tests/boot_load_qemu.py
pc idle_kvm_ahci    python3 tests/idle_qemu.py --cpus 4 --kvm --ahci --max-wakeups 5
pc idle_kvm_ide     python3 tests/idle_qemu.py --cpus 4 --kvm --max-wakeups 5
pc idle_kvm_2cpu    python3 tests/idle_qemu.py --cpus 2 --kvm --max-wakeups 5
pc idle_tcg_4       python3 tests/idle_qemu.py --cpus 4
pc idle_tcg_1       python3 tests/idle_qemu.py --cpus 1
pc shell_exit       python3 tests/shell_exit_qemu.py
# The consoles on one display: F12 shows the console log, F10 the shell again.
pc console_switch_kvm python3 tests/console_switch_qemu.py --cpus 4 --kvm
pc console_switch_tcg python3 tests/console_switch_qemu.py --cpus 4
pc console_switch_1   python3 tests/console_switch_qemu.py --cpus 1 --no-apic
pc ide_1cpu         $ROUTER --cpus 1 --no-apic --normal-build
pc ide_4cpu         $ROUTER --cpus 4 --normal-build
pc ide_4cpu_kvm     $ROUTER --cpus 4 --normal-build --kvm
pc ahci_polled      $ROUTER --cpus 1 --no-apic --normal-build --ahci
pc ahci_ncq         $ROUTER --cpus 4 --normal-build --ahci --ahci-irq
pc ahci_ncq_kvm     $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --kvm
pc pool_ide         python3 tests/fs_pool_qemu.py --cpus 4
pc pool_1cpu        python3 tests/fs_pool_qemu.py --cpus 1 --no-apic
pc pool_ncq         python3 tests/fs_pool_qemu.py --cpus 4 --ahci --ahci-irq
pc sharded_1cpu     python3 tests/exofs_sharded_qemu.py --cpus 1 --no-apic
pc sharded_ncq      python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ide-scratch
pc sharded_kvm      python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ide-scratch --kvm
pc format_ide       python3 tests/exofs_format_qemu.py --cpus 1 --no-apic
pc format_kvm       python3 tests/exofs_format_qemu.py --cpus 4 --kvm
pc write_error      $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --ahci-write-error
pc sync_ipc_4       python3 tests/sync_ipc_qemu.py --cpus 4
pc sync_ipc_1       python3 tests/sync_ipc_qemu.py --cpus 1 --no-apic
pc notify           python3 tests/notification_qemu.py --cpus 4
pc ipc_sender       python3 tests/ipc_sender_qemu.py --cpus 4
pc kernel_probe     python3 tests/ahci_kernel_probe_qemu.py --cpus 1
pc boot_select      python3 tests/boot_select_qemu.py --cpus 1
pc ack_timeout_kvm  python3 tests/ack_timeout_qemu.py --cpus 4 --kvm
pc ack_timeout_tcg  python3 tests/ack_timeout_qemu.py --cpus 1
pc user_fault_kvm   python3 tests/user_fault_qemu.py --cpus 4 --kvm
pc user_fault_tcg   python3 tests/user_fault_qemu.py --cpus 1 --no-apic
pc srv_attack_kvm   python3 tests/server_attack_qemu.py --cpus 4 --kvm
pc srv_attack_tcg   python3 tests/server_attack_qemu.py --cpus 1 --no-apic
pc exhaust_kvm      python3 tests/exhaust_qemu.py --cpus 4 --kvm
pc exhaust_tcg      python3 tests/exhaust_qemu.py --cpus 1 --no-apic
pc time_slice_kvm   python3 tests/time_slice_qemu.py --cpus 4 --kvm
pc time_slice_tcg   python3 tests/time_slice_qemu.py --cpus 1 --no-apic
pc time_slice_tcg4  python3 tests/time_slice_qemu.py --cpus 4
pc fpu_kvm          python3 tests/fpu_qemu.py --cpus 4 --kvm
# What a program may set against the kernel: its segment registers and flags.
pc segment_kvm      python3 tests/segment_qemu.py --cpus 4 --kvm
pc segment_tcg      python3 tests/segment_qemu.py --cpus 1 --no-apic
pc large_kvm        python3 tests/large_qemu.py --cpus 4 --kvm
pc fpu_tcg          python3 tests/fpu_qemu.py --cpus 1 --no-apic
pc large_tcg        python3 tests/large_qemu.py --cpus 1 --no-apic
pc fpu_tcg4         python3 tests/fpu_qemu.py --cpus 4
pc large_tcg4       python3 tests/large_qemu.py --cpus 4
# These three build with their own test flag and restore the normal build.
pc kernel_fault     python3 tests/kernel_fault_qemu.py --cpus 4
pc clock_kvm        python3 tests/clock_qemu.py --cpus 4 --kvm
pc clock_tcg        python3 tests/clock_qemu.py --cpus 1
pc ring3_probe      python3 tests/ahci_probe_qemu.py --cpus 1

pc_build -DEXO_FS_ASYNC_PIPELINE_TEST
pc async_pipeline   python3 tests/fs_pool_qemu.py --cpus 4 --ahci --ahci-irq --fs-async-test
pc_build -DEXO_AHCI_NO_NCQ
pc sharded_no_ncq   python3 tests/exofs_sharded_qemu.py --cpus 4 --ahci --ahci-irq --ahci-no-ncq --ide-scratch
pc_build -DEXO_AHCI_MSI_TEST
pc ahci_msi         python3 tests/ahci_kernel_probe_qemu.py --cpus 4 --msi-test
pc_build -DEXO_AHCI_STAGING_TEST
pc ahci_staging     $ROUTER --normal-build --cpus 4 --kvm --ahci --ahci-irq --ahci-staging-test
pc_build -DEXO_FS_CRASH_TEST
pc crash_kvm        python3 tests/fs_crash_qemu.py --cpus 4 --kvm
pc crash_1cpu       python3 tests/fs_crash_qemu.py --cpus 1 --no-apic
pc_build -DEXO_PRIVACY_TEST
pc privacy          python3 tests/ipc_sender_qemu.py --privacy --cpus 1 --no-apic
# Every capability ID above 32 bits: a path that truncates one fails at once.
pc_build -DEXO_CAP_FIRST_GENERATION=0x10000000000ULL
pc high_ids_router  $ROUTER --cpus 4 --normal-build --ahci --ahci-irq --kvm
pc high_ids_idle    python3 tests/idle_qemu.py --cpus 4 --kvm --max-wakeups 5
pc_build -DEXO_MAILBOX_TEST
pc core_mailbox     $ROUTER --cpus 4 --normal-build --boot-only --mailbox-test
# The boot code hands over no display: the shell must come up on the console alone.
# The flight recorder: what it records must be a possible history on every machine.
pc_build -DEXO_TRACE
pc trace_kvm        python3 tests/trace_qemu.py --cpus 4 --kvm
pc trace_tcg        python3 tests/trace_qemu.py --cpus 1 --no-apic
# The console log: what root reads back is what the console was given, on every machine.
pc_build -DEXO_CONSOLE_LOG_TEST
pc console_log_kvm  python3 tests/console_log_qemu.py --cpus 4 --kvm
pc console_log_tcg  python3 tests/console_log_qemu.py --cpus 1 --no-apic
# A driver that ends is started again, as often as the first task keeps time for.
pc_build -DEXO_DRIVER_RESTART_TEST=1
pc restart_kvm      python3 tests/driver_restart_qemu.py --cpus 4 --kvm
pc restart_tcg      python3 tests/driver_restart_qemu.py --cpus 1 --no-apic
pc_build -DEXO_DRIVER_RESTART_TEST=2
pc restart_left     python3 tests/driver_restart_qemu.py --cpus 4 --kvm
pc_build -DEXO_NO_DISPLAY_TEST
pc no_display_kvm   $ROUTER --cpus 4 --normal-build --no-display --ahci --ahci-irq --kvm
pc no_display_tcg   $ROUTER --cpus 1 --no-apic --normal-build --no-display
pc_build
}

part_x86_64() { pc_suites x86_64; }
part_x86_32() { pc_suites x86_32; }

# The ARM system of one size ($1): its own suite, then the
# PC's suites on it as on the RISC-V machine, typed on a virtio keyboard with the display
# attached.
arm_suites() {
ARM_ARCH=$1
echo "## $ARM_ARCH"
arm_build
arm boot     python3 tests/arm_boot_qemu.py
echo "## the suites on $ARM_ARCH"
arm router_1     $ROUTER --cpus 1 --normal-build
arm router_4     $ROUTER --cpus 4 --normal-build
arm no_display   $ROUTER --cpus 4 --normal-build --no-display
# What a program may set against the kernel: its stack pointer, and in 32 bits Thumb and big-endian.
arm state_1      python3 tests/segment_qemu.py --cpus 1
arm state_4      python3 tests/segment_qemu.py --cpus 4
arm user_fault_1 python3 tests/user_fault_qemu.py --cpus 1
arm user_fault_4 python3 tests/user_fault_qemu.py --cpus 4
arm srv_attack_1 python3 tests/server_attack_qemu.py --cpus 1
arm srv_attack_4 python3 tests/server_attack_qemu.py --cpus 4
arm exhaust_1    python3 tests/exhaust_qemu.py --cpus 1
arm exhaust_4    python3 tests/exhaust_qemu.py --cpus 4
arm time_slice_1 python3 tests/time_slice_qemu.py --cpus 1
arm fpu_1        python3 tests/fpu_qemu.py --cpus 1
arm large_1      python3 tests/large_qemu.py --cpus 1
arm time_slice_4 python3 tests/time_slice_qemu.py --cpus 4
arm fpu_4        python3 tests/fpu_qemu.py --cpus 4
arm large_4      python3 tests/large_qemu.py --cpus 4
arm pool_1       python3 tests/fs_pool_qemu.py --cpus 1
arm pool_4       python3 tests/fs_pool_qemu.py --cpus 4
arm sharded_1    python3 tests/exofs_sharded_qemu.py --cpus 1
arm sharded_4    python3 tests/exofs_sharded_qemu.py --cpus 4
arm sync_ipc_1   python3 tests/sync_ipc_qemu.py --cpus 1
arm sync_ipc_4   python3 tests/sync_ipc_qemu.py --cpus 4
arm notify       python3 tests/notification_qemu.py --cpus 4
arm ipc_sender   python3 tests/ipc_sender_qemu.py --cpus 4
arm idle_1       python3 tests/idle_qemu.py --cpus 1
arm idle_4       python3 tests/idle_qemu.py --cpus 4
arm console_switch_1 python3 tests/console_switch_qemu.py --cpus 1
arm console_switch_4 python3 tests/console_switch_qemu.py --cpus 4
arm_build -DEXO_FS_CRASH_TEST
arm crash_1      python3 tests/fs_crash_qemu.py --cpus 1
arm crash_4      python3 tests/fs_crash_qemu.py --cpus 4
arm_build -DEXO_PRIVACY_TEST
arm privacy_1    python3 tests/ipc_sender_qemu.py --privacy --cpus 1
arm privacy_4    python3 tests/ipc_sender_qemu.py --privacy --cpus 4
arm_build -DEXO_TRACE
arm trace_1      python3 tests/trace_qemu.py --cpus 1
arm trace_4      python3 tests/trace_qemu.py --cpus 4
arm_build -DEXO_QUEUE_ATTACK_TEST
arm queue_attack_1 python3 tests/queue_attack_qemu.py --cpus 1
arm queue_attack_4 python3 tests/queue_attack_qemu.py --cpus 4
arm_build -DEXO_CONSOLE_LOG_TEST
arm console_log_1 python3 tests/console_log_qemu.py --cpus 1
arm console_log_4 python3 tests/console_log_qemu.py --cpus 4
arm_build -DEXO_DRIVER_RESTART_TEST=1
arm restart_1    python3 tests/driver_restart_qemu.py --cpus 1
arm restart_4    python3 tests/driver_restart_qemu.py --cpus 4
arm_build -DEXO_DRIVER_RESTART_TEST=2
arm restart_left python3 tests/driver_restart_qemu.py --cpus 4
arm_build
}

part_arm_64() { arm_suites arm_64; }
part_arm_32() { arm_suites arm_32; }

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
# A normal kernel has nothing of the flight recorder in it: not a function, not a byte of
# its ring. A hook that was not compiled out would show here as a symbol.
if readelf -sW build/kernel.elf build/{x86_32,riscv_64,riscv_32,arm_64,arm_32}/kernel.elf | grep -q 'exo_trace\| ring$'; then
    report FAIL 0 trace_off "a normal kernel holds a symbol of the flight recorder"
else
    report PASS 0 trace_off "no kernel of a normal build holds anything of the flight recorder"
fi
if grep -q -- '-DEXO_' build/.cflags build/{x86_32,riscv_64,riscv_32,arm_64,arm_32}/.cflags; then
    report FAIL 0 normal_build "a .cflags under build/ still has a test flag"
else
    report PASS 0 normal_build "restored, no test flag in any of the six build directories"
fi

}

for part in $PARTS; do "part_$part"; done

echo "## $((steps - failed)) of $steps steps passed; logs in $LOGS"
[ "$left_out" -eq 0 ] || echo "## $left_out steps LEFT OUT: STEPS='$STEPS'"
# No step at all is no pass: an expression that matches nothing.
[ "$failed" -eq 0 ] && [ "$steps" -gt 0 ]
