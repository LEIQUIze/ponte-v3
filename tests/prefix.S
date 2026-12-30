# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# prefix.S: the same LZCNT written twice. The second carries a CS override between the f3 and the 0f, which the processor ignores: it is still an
# LZCNT, and an old one still runs it as BSR. find.c steps only over 66, 64, 65, 67 and one REX there, so its search never looks at that one. Both
# functions have unwinding information and start on a known address, so nothing else can explain a miss.
    .text
    .globl prefix_plain, prefix_seg, prefix_plain_at, prefix_seg_at
    .type prefix_plain, @function
prefix_plain:                           # the control: the search has to find this one
    .cfi_startproc
    mov %edi, %eax
prefix_plain_at:
    .byte 0xf3, 0x0f, 0xbd, 0xc0        # lzcnt %eax, %eax
    ret
    .cfi_endproc
    .size prefix_plain, . - prefix_plain
    .p2align 4
    .type prefix_seg, @function
prefix_seg:                             # the same instruction, with one prefix more
    .cfi_startproc
    mov %edi, %eax
prefix_seg_at:
    .byte 0xf3, 0x2e, 0x0f, 0xbd, 0xc0  # cs lzcnt %eax, %eax
    ret
    .cfi_endproc
    .size prefix_seg, . - prefix_seg
    .section .note.GNU-stack, "", @progbits
