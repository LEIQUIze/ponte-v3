# SPDX-FileCopyrightText: 2026 LEIQUIze
# SPDX-License-Identifier: GPL-3.0-or-later
# tables.S: a library with tables of constants in the middle of its code, between functions with and without unwinding information. check-decode.sh uses
# it to make sure that test-decode leaves out the tables and none of the functions.
    .text
    .macro name n
    .type \n, @function             # local symbols: nm lists them, and the linker needs no relocation
\n:
    .endm
    name tables_known               # in the unwinding table
    .cfi_startproc
    lea tables_constants(%rip), %rax
    mov (%rax), %rax
    mov tables_read(%rip), %rcx
    lea tables_by_pointer(%rip), %rdx
    call 1f
    .byte 0x67                      # a prefix that linkers add: "addr32 call"
    call 2f
    ret
    .cfi_endproc
    .p2align 4
    name tables_orphan              # written by hand, and nobody mentions it: it could be a mistake of the decoder, so it has to be compared
    nop
    nop
    ret
    .p2align 6
    name tables_constants           # only its address is taken, but objdump finds bytes that are no instruction (newer versions list others as APX)
    .byte 0xd5, 0xd5, 0x64, 0x9c, 0x4e, 0x4e, 0xd2, 0x9c, 0x4e, 0xd5, 0x5e, 0x1c, 0xab, 0xd6, 0xd5, 0x00, 0x4e, 0xf2, 0xf2, 0x42, 0x44, 0x37, 0x62, 0x2e
    .fill 40, 1, 0xd5
    .byte 0x06, 0x06, 0x06, 0x06
1:  name tables_by_hand             # written by hand, right after the table, and called: code again
    xor %edx, %edx
    ret
    .p2align 4
    name tables_by_pointer          # written by hand, and only its address is taken, as for the constants: but everything in it is an instruction
    lzcnt %rdi, %rax
    ret
    .p2align 4
    name tables_read                # read directly: a table, even if its bytes look like instructions
    .quad 0x1122334455667788, 0x99aabbccddeeff00
2:  name tables_by_prefix           # written by hand, after a table, and called with a prefix
    tzcnt %rdi, %rax
    ret
    .p2align 4
    .ascii "text>"                  # without symbols, objdump reads ">", the zero and the first bytes of the function as one instruction
    .byte 0
    .byte 0x90, 0x66, 0x90
    name tables_after_text
    .cfi_startproc
    sub %rdx, %rsi
    sub %rdx, %rdi
    mov %rcx, %r10
    ret
    .cfi_endproc
    .p2align 4
    .byte 0x48, 0xb8                # the same, but for much longer: these two take the next eight bytes with them, which are eight instructions here
    name tables_run_over
    .cfi_startproc
    push %rbx
    push %rbp
    nop
    nop
    nop
    nop
    pop %rbp
    pop %rbx
    lzcnt %rdi, %rax
    ret
    .cfi_endproc
    .p2align 4
    name tables_last
    .cfi_startproc
    nop
    ret
    .cfi_endproc
    .section .note.GNU-stack, "", @progbits
