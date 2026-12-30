# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# silent.S: very long functions full of LZCNT and TZCNT, the two instructions an old processor executes wrong in silence. No other instruction here is
# foreign to it, so nothing faults by itself: if ponte misses one, only the result tells. Among them there are decoys, the same bytes inside the
# constant of an ordinary instruction: if ponte takes one for an instruction, it damages the constant, and the result tells that too.
# test-silent.c has the same calculation in C. Build with -DN=repetitions -DSALT=number.
    .text
    .macro body
    mov %rsi, %rax
    .set k, 0
    .rept N
    lea k * 0x9e37 + SALT(%rax, %rdi), %rcx
    shr $(k % 61), %rcx
    lzcnt %rcx, %rdx
    add %rdx, %rax
    rol $7, %rax
    mov $0xc8bd0ff3, %edx           # decoy: f3 0f bd c8 is "lzcnt %eax, %ecx"
    add %rdx, %rax
    and $0x7ff0, %ecx
    tzcnt %rcx, %rdx
    xor %rdx, %rax
    movabs $0xd2bc0f49f3000000, %r8 # decoy: f3 49 0f bc d2 is "tzcnt %r10, %rdx"
    add %r8, %rax
    .set k, k + 1
    .endr
    ret
    .endm

    .globl silent_big, silent_bare, silent_n, silent_salt, silent_late, silent_late_end, silent_late_count
    .type silent_big, @function
silent_big:                         # with unwinding information: the search knows where the function starts
    .cfi_startproc
    body
    .cfi_endproc
    .size silent_big, . - silent_big
    .p2align 4
    .type silent_bare, @function
silent_bare:                        # without it, like code written by hand
    body
    .size silent_bare, . - silent_bare
    .section .rodata
    .p2align 6
silent_late:                        # a model to copy, so it is data. pdep faults; only then does ponte learn about that memory, and it must find the
                                    # lzcnt ahead. (Code copied from a library would carry ponte's patches along)
    pdep %rsi, %rdi, %rax
    test %rax, %rax
    jz 1f
    call 2f
1:  ret
    .p2align 6
2:
silent_late_count:                  # where the lzcnt of the model is, so a test can look at that byte and see whether the search replaced it
    lzcnt %rax, %rcx
    shl $32, %rcx
    or %rcx, %rax
    ret
silent_late_end:
    .p2align 2
silent_n: .long N
silent_salt: .long SALT
    .section .note.GNU-stack, "", @progbits
