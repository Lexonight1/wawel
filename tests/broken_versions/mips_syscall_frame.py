"""Broken versions of the MIPS syscall convention, the kernel's half.

Run it: python3 tests/broken_versions.py tests/broken_versions/mips_syscall_frame.py"""
TARGET = "test-mips-syscall-frame"
S64 = 'adapters/arch/mips_64/include/syscall_frame_arch.h'
BROKEN = [
    (S64, 'the number is looked for in the first argument', 'return ((const uint64_t *)tf)[MIPS_RESULT];\n}\n\nstatic inline uint64_t arch_syscall_arg',
     'return ((const uint64_t *)tf)[MIPS_ARGUMENT];\n}\n\nstatic inline uint64_t arch_syscall_arg'),
    (S64, 'the arguments begin one register early', 'MIPS_ARGUMENT = 4', 'MIPS_ARGUMENT = 3'),
    (S64, 'the result is in another register', 'MIPS_RESULT = 2', 'MIPS_RESULT = 3'),
    (S64, 'an argument that does not exist is read', 'index < 4 ? ((const uint64_t *)tf)[MIPS_ARGUMENT + index] : 0',
     '((const uint64_t *)tf)[MIPS_ARGUMENT + (index & 7)]'),
    (S64, 'a fifth result is written', 'if (index >= 1 && index <= 3)', 'if (index >= 1)'),
    (S64, 'further result 0 overwrites the result', 'if (index >= 1 && index <= 3)', 'if (index <= 3)'),
    (S64, 'further results begin where the arguments do', '[MIPS_RESULT + index] = value', '[MIPS_ARGUMENT + index - 1] = value'),
]
