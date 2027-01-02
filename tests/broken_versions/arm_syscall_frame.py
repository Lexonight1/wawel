"""Broken versions of the ARM syscall convention, the kernel's half, of both widths.

Run it: python3 tests/broken_versions.py tests/broken_versions/arm_syscall_frame.py"""
TARGET = "test-arm-syscall-frame"
S32 = 'adapters/arch/arm_32/include/syscall_frame_arch.h'
S64 = 'adapters/arch/arm_64/include/syscall_frame_arch.h'
# That the slots are those registers' and the frame keeps the stack aligned, frame.h holds: a
# version that breaks either does not build.
BROKEN = [
    (S32, 'the high half of an argument is lost',
     'return (uint64_t)pair[1] << 32 | pair[0];', 'return pair[0];'),
    (S32, 'the halves of an argument are swapped',
     'return (uint64_t)pair[1] << 32 | pair[0];', 'return (uint64_t)pair[0] << 32 | pair[1];'),
    (S32, 'the high half of a result is lost',
     '    pair[1] = (uint32_t)(value >> 32);\n', ''),
    (S32, 'arguments are one register apart, as on the 64-bit CPU',
     'const uint32_t *pair = (const uint32_t *)tf + ARM_FRAME_R0 + 2 * index;',
     'const uint32_t *pair = (const uint32_t *)tf + ARM_FRAME_R0 + index;'),
    (S32, 'results are one register apart',
     '    uint32_t *pair = (uint32_t *)tf + ARM_FRAME_R0 + 2 * index;',
     '    uint32_t *pair = (uint32_t *)tf + ARM_FRAME_R0 + index;'),
    (S32, 'the number is looked for in the last argument',
     '[ARM_FRAME_R8];', '[ARM_FRAME_R0 + 7];'),
    (S32, 'an argument that does not exist is read',
     'index < 4 ? arm_pair_read(tf, index) : 0', 'arm_pair_read(tf, index & 7)'),
    (S32, 'a fifth result is written past the argument registers',
     'if (index >= 1 && index <= 3)', 'if (index >= 1)'),
    (S32, 'further result 0 overwrites the result',
     'if (index >= 1 && index <= 3)', 'if (index <= 3)'),
    (S64, 'a fifth result is written',
     'if (index >= 1 && index <= 3)', 'if (index >= 1)'),
    (S64, 'further result 0 overwrites the result',
     'if (index >= 1 && index <= 3)', 'if (index <= 3)'),
    (S64, 'an argument that does not exist is read',
     'index < 4 ? arm64_frame_read', 'index < 9 ? arm64_frame_read'),
]
