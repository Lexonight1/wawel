"""Broken versions of the tree's layering, for the build's own check of it: an inner
layer made to reach outward, in each of the ways the compiler would accept.

The target is no test but a step of every build (`make check-dependencies`,
tools/check_dependencies.py), and "caught" means that step refused the tree. The copies
are checked with the PC's include path, so the machine headers named here are the PC's.

Run it: python3 tests/broken_versions.py tests/broken_versions/dependencies.py"""
TARGET = "check-dependencies"
SAYS = r"break the dependency rule"
TEST = "python3 tools/check_dependencies.py"
BROKEN = [
    ('core/cap/cap.c', 'core includes a machine header',
     '#include "cap.h"\n', '#include "cap.h"\n#include "idt.h"\n'),
    ('core/cap/cap.c', 'core includes a machine header by its path',
     '#include "cap.h"\n', '#include "cap.h"\n#include "arch/x86_common/include/port_io.h"\n'),
    ('core/cap/cap.c', 'core includes a machine header in angle brackets',
     '#include "cap.h"\n', '#include "cap.h"\n#include <port_io.h>\n'),
    ('core/cap/cap.c', 'core includes a machine header under an #ifdef no build defines',
     '#include "cap.h"\n', '#include "cap.h"\n#ifdef EXO_NEVER_DEFINED\n#  include "idt.h"\n#endif\n'),
    ('core/mm/pmm.c', "core includes an architecture's constants without the port",
     '#include "pmm.h"\n', '#include "pmm.h"\n#include "memory_map_arch.h"\n'),
    ('core/mm/pmm.c', 'core includes the syscall frame port, whose half is no constant',
     '#include "pmm.h"\n', '#include "pmm.h"\n#include "syscall_frame.h"\n'),
    ('core/mm/pmm.c', 'core includes the user-access port, whose half is no constant',
     '#include "pmm.h"\n', '#include "pmm.h"\n#include "user_access.h"\n'),
    ('core/mm/pmm.c', 'core includes the syscall layer',
     '#include "pmm.h"\n', '#include "pmm.h"\n#include "syscall.h"\n'),
    ('core/sched/sched.h', 'a header of core includes the syscall layer',
     '#include "ipc_message.h"\n', '#include "ipc_message.h"\n#include "trap_policy.h"\n'),
    ('core/sched/sched.h', 'a header of core includes a user program\'s header',
     '#include "ipc_message.h"\n', '#include "ipc_message.h"\n#include "console_ring.h"\n'),
    ('core/mm/pmm.c', 'core includes a built-in driver\'s header',
     '#include "pmm.h"\n', '#include "pmm.h"\n#include "keymap.h"\n'),
    ('ports/outbound/clock.h', 'a port includes a machine header, and core reaches it through the port',
     '#include <stdint.h>\n', '#include <stdint.h>\n#include "pc/i8259.h"\n'),
    ('ports/outbound/clock.h', "a port includes another port's half",
     '#include <stdint.h>\n', '#include <stdint.h>\n#include "user_access_arch.h"\n'),
    ('ports/inbound/syscall_io.c', 'the syscall layer includes a machine header',
     '#include "devices.h"\n', '#include "devices.h"\n#include "port_io.h"\n'),
    ('ports/inbound/syscall_io.c', "the syscall layer includes a port's half without the port",
     '#include "devices.h"\n', '#include "devices.h"\n#include "syscall_frame_arch.h"\n'),
    ('ports/inbound/syscall_io.c', "the syscall layer includes the user programs' library",
     '#include "devices.h"\n', '#include "devices.h"\n#include "user/sdk/exo_user.h"\n'),
    ('kernel/main.c', 'the boot wiring includes a machine header',
     '#include "arch_init.h"\n', '#include "arch_init.h"\n#include "boot_info.h"\n'),
    ('kernel/main.c', 'the boot wiring names a device',
     '#include "arch_init.h"\n', '#include "arch_init.h"\n#include "pc/pc_devices.h"\n'),
]
