// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// gate.S: entry of the slow path. Generated code arrives here with rax = Step*, the original rax right above the return address and the
// 128-byte red zone already skipped. Saves the whole state, calls gate_c(State*, Step*) and puts it back.
    .text
    .globl gate
    .hidden gate
    .type gate, @function
gate:
    pushfq
    push %rbp
    mov %rsp, %rbp                 // [rbp] rbp, +8 flags, +16 return address, +24 original rax, +32+128 = the program's rsp
    lea -704(%rsp), %rsp
    and $-64, %rsp                 // State: g[16] 0, flags 128, rip 136, mxcsr 144, y[16] from 192 on
    mov %rcx, 8(%rsp)
    mov %rdx, 16(%rsp)
    mov %rbx, 24(%rsp)
    mov 24(%rbp), %rcx
    mov %rcx, 0(%rsp)
    lea 160(%rbp), %rcx
    mov %rcx, 32(%rsp)
    mov 0(%rbp), %rcx
    mov %rcx, 40(%rsp)
    mov %rsi, 48(%rsp)
    mov %rdi, 56(%rsp)
    mov %r8, 64(%rsp)
    mov %r9, 72(%rsp)
    mov %r10, 80(%rsp)
    mov %r11, 88(%rsp)
    mov %r12, 96(%rsp)
    mov %r13, 104(%rsp)
    mov %r14, 112(%rsp)
    mov %r15, 120(%rsp)
    mov 8(%rbp), %rcx
    mov %rcx, 128(%rsp)
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vmovaps %ymm\n, 192+32*\n(%rsp)
    .endr
    stmxcsr 144(%rsp)
    cld
    vzeroupper
    mov %rsp, %rdi
    mov %rax, %rsi
    call gate_c
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vmovaps 192+32*\n(%rsp), %ymm\n
    .endr
    mov 0(%rsp), %rcx
    mov %rcx, 24(%rbp)
    mov 40(%rsp), %rcx
    mov %rcx, 0(%rbp)
    mov 128(%rsp), %rcx
    mov %rcx, 8(%rbp)
    mov 8(%rsp), %rcx
    mov 16(%rsp), %rdx
    mov 24(%rsp), %rbx
    mov 48(%rsp), %rsi
    mov 56(%rsp), %rdi
    mov 64(%rsp), %r8
    mov 72(%rsp), %r9
    mov 80(%rsp), %r10
    mov 88(%rsp), %r11
    mov 96(%rsp), %r12
    mov 104(%rsp), %r13
    mov 112(%rsp), %r14
    mov 120(%rsp), %r15
    mov %rbp, %rsp
    pop %rbp
    popfq
    ret
    .size gate, .-gate
// on_stack(f, a, top): calls f(a) with the stack at top and goes back to the previous one
    .globl on_stack
    .hidden on_stack
    .type on_stack, @function
on_stack:
    push %rbp
    mov %rsp, %rbp
    mov %rdx, %rsp
    mov %rdi, %rax
    mov %rsi, %rdi
    call *%rax
    mov %rbp, %rsp
    pop %rbp
    ret
    .size on_stack, .-on_stack
    .section .note.GNU-stack,"",@progbits
