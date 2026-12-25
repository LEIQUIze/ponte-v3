// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// loader.c: ld-ponte-v3.so, the loader the kernel uses in place of ld.so when a program marked as x86-64-v3 is started.
// The program is still itself (same process, arguments and /proc/self/exe). This code runs before everything else, without libc:
//   1. it maps the real ld.so, the one named inside the program;
//   2. it asks ld.so to load libponte_v3.so and tells glibc to keep its own native routines (through variables that exist only for this
//      startup: the library removes them before the program begins, so child processes inherit nothing);
//   3. it turns CPUID interception on and answers, during startup only, that the v3 level exists. That is true: ponte executes it.
// Anything unexpected (a processor that already has AVX2, a privileged program, a missing library, PONTE_V3=off) lets the program go on
// through the ordinary ld.so, as if ponte did not exist.
#include <asm/prctl.h>
#include <asm/unistd.h>
#include <elf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef LIBDIR
#define LIBDIR "/usr/lib/ponte-v3"
#endif
#define LIBNAME LIBDIR "/libponte_v3.so"
#define TUNABLES "glibc.cpu.hwcaps=-AVX2,-FMA,-BMI1,-BMI2,-LZCNT,-MOVBE,-AVX_Fast_Unaligned_Load"
#define USUAL_LD "/lib64/ld-linux-x86-64.so.2"
enum { RO = 1, RW = 3, PRIV = 2, FIXED = 0x10, ANON = 0x20, NO_RESERVE = 0x4000, PAG = 4096 };

static inline long sys_(long n, long a, long b, long c, long d, long e, long f) {
    register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f; long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
static size_t size_(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static bool begins(const char *s, const char *p) { while (*p) if (*s++ != *p++) return false; return true; }
static bool contains(const char *s, const char *p) { for (; *s; s++) if (begins(s, p)) return true; return false; }
static char *put(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static _Noreturn void die(const char *m) {
    sys_(__NR_write, 2, (long)"ponte-v3: ", 10, 0, 0, 0); sys_(__NR_write, 2, (long)m, size_(m), 0, 0, 0); sys_(__NR_write, 2, (long)"\n", 1, 0, 0, 0);
    for (;;) sys_(__NR_exit_group, 127, 0, 0, 0, 0, 0);
}
static inline void cpuid(unsigned f, unsigned s, unsigned *r) { __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(f), "c"(s)); }

// ------------------------------------------------ answers CPUID during startup
struct frame { uint64_t flags, link; struct { void *sp; int f; size_t n; } stack_; uint64_t r[23]; };  // the kernel's ucontext; r: r8..r15 rdi rsi rbp rbx rdx rax rcx rsp rip
enum { RBX = 11, RDX = 12, RAX = 13, RCX = 14, RIP = 16 };
struct action { void (*f)(int, void *, struct frame *); unsigned long flags; void (*back)(void); uint64_t bitmask; };
__attribute__((naked, used)) static void back(void) { __asm__("mov %0, %%eax\n syscall" ::"i"(__NR_rt_sigreturn)); }
static void on_signal(int s, void *info, struct frame *q) {
    (void)info; const uint8_t *p = (const uint8_t *)q->r[RIP];
    if (p[0] != 0x0f || p[1] != 0xa2) {  // a real fault: restore the default action and let it happen again
        struct action a = {0}; a.flags = 0x04000000; a.back = back; sys_(__NR_rt_sigaction, s, (long)&a, 0, 8, 0, 0); return;
    }
    unsigned r[4], f = q->r[RAX], c = q->r[RCX];
    sys_(__NR_arch_prctl, ARCH_SET_CPUID, 1, 0, 0, 0, 0); cpuid(f, c, r); sys_(__NR_arch_prctl, ARCH_SET_CPUID, 0, 0, 0, 0, 0);
    if (f == 1) r[2] |= 1u << 12 | 1u << 22;                        // FMA, MOVBE
    if (f == 7 && c == 0) r[1] |= 1u << 3 | 1u << 5 | 1u << 8;       // BMI1, AVX2, BMI2
    if (f == 0x80000001) r[2] |= 1u << 5;                            // LZCNT
    q->r[RAX] = r[0]; q->r[RBX] = r[1]; q->r[RCX] = r[2]; q->r[RDX] = r[3]; q->r[RIP] += 2;
}
static bool needed(void) { unsigned r[4]; cpuid(0, 0, r); if (r[0] < 7) return false; cpuid(1, 0, r); if (!(r[2] >> 28 & 1)) return false; cpuid(7, 0, r); return !(r[1] >> 5 & 1); }

// ------------------------------------------------ loads the real ld.so, as the kernel would
static uintptr_t load_image(const char *name_, uintptr_t *entry) {
    char hdr[1024]; long fd = sys_(__NR_open, (long)name_, 02000000, 0, 0, 0, 0); if (fd < 0) die("could not find this program's system loader (ld.so)");
    long n = sys_(__NR_pread64, fd, (long)hdr, sizeof hdr, 0, 0, 0); const Elf64_Ehdr *h = (void *)hdr; const Elf64_Phdr *p = (void *)(hdr + h->e_phoff);
    if (n < (long)sizeof *h || !begins(hdr, "\177ELF\2\1") || h->e_type != ET_DYN || h->e_phoff + h->e_phnum * sizeof *p > (size_t)n) die("the system loader is not a 64-bit ELF file");
    uintptr_t end_ = 0; for (int i = 0; i < h->e_phnum; i++) if (p[i].p_type == PT_LOAD && p[i].p_vaddr + p[i].p_memsz > end_) end_ = p[i].p_vaddr + p[i].p_memsz;
    long b = sys_(__NR_mmap, 0, (end_ + PAG - 1) & -PAG, 0, PRIV | ANON | NO_RESERVE, -1, 0); if (b < 0 && b > -4096) die("out of memory for the system loader");
    for (int i = 0; i < h->e_phnum; i++) {
        if (p[i].p_type != PT_LOAD) continue;
        long prot = (p[i].p_flags & PF_R ? 1 : 0) | (p[i].p_flags & PF_W ? 2 : 0) | (p[i].p_flags & PF_X ? 4 : 0);
        uintptr_t first_ = (b + p[i].p_vaddr) & -PAG, file_ = b + p[i].p_vaddr + p[i].p_filesz, mem = b + p[i].p_vaddr + p[i].p_memsz, middle = (file_ + PAG - 1) & -PAG, top = (mem + PAG - 1) & -PAG;
        if (p[i].p_filesz && sys_(__NR_mmap, first_, file_ - first_, prot, PRIV | FIXED, fd, p[i].p_offset & -PAG) != (long)first_) die("could not map the system loader");
        if (top > middle && sys_(__NR_mmap, middle, top - middle, prot, PRIV | FIXED | ANON, -1, 0) != (long)middle) die("could not map the system loader");
        if (mem > file_ && p[i].p_filesz) for (volatile char *z = (char *)file_; z < (char *)middle; z++) *z = 0;
    }
    sys_(__NR_close, fd, 0, 0, 0, 0, 0); *entry = b + h->e_entry; return b;
}

// takes the process's initial stack; returns the new stack and the entry point of ld.so
struct going { long *stack_; uintptr_t entry; };
__attribute__((used)) static struct going prepare(long *sp) {
    long argc = sp[0]; char **env = (char **)(sp + 1 + argc + 1), **e = env; while (*e) e++;
    Elf64_auxv_t *aux = (void *)(e + 1); const Elf64_Phdr *ph = 0; long np = 0; bool safe = false; Elf64_auxv_t *base = 0;
    for (Elf64_auxv_t *a = aux; a->a_type != AT_NULL; a++)
        switch (a->a_type) { case AT_PHDR: ph = (void *)a->a_un.a_val; break; case AT_PHNUM: np = a->a_un.a_val; break; case AT_SECURE: safe = a->a_un.a_val; break; case AT_BASE: base = a; break; }
    if (!ph || !base) die("this is ponte's loader; the kernel uses it, not the command line. Use: ponte-v3 program");
    uintptr_t detour = 0; const char *name_ = 0;
    for (int i = 0; i < np; i++) if (ph[i].p_type == PT_PHDR) detour = (uintptr_t)ph - ph[i].p_vaddr;
    for (int i = 0; i < np; i++) if (ph[i].p_type == PT_INTERP) name_ = (const char *)(detour + ph[i].p_vaddr);
    if (!name_ || contains(name_, "ld-ponte-v3")) name_ = USUAL_LD;
    struct going r; base->a_un.a_val = load_image(name_, &r.entry); r.stack_ = sp;

    const char *pre = 0, *sin = 0; int i_pre = -1, i_sin = -1; bool want = !safe;
    for (int i = 0; env[i]; i++) {
        if (begins(env[i], "PONTE_V3=off")) want = false;
        if (begins(env[i], "LD_PRELOAD=")) { pre = env[i] + 11; i_pre = i; if (contains(pre, "libponte_v3.so")) want = false; }  // already set by the ponte-v3 command
        if (begins(env[i], "GLIBC_TUNABLES=")) { sin = env[i] + 15; i_sin = i; }
    }
    if (!contains(name_, "ld-linux-x86-64")) want = false;  // another libc (musl): ponte's library is for glibc
    if (!want || sys_(__NR_arch_prctl, ARCH_GET_CPUID, 0, 0, 0, 0, 0) != 1 || !needed() || sys_(__NR_access, (long)LIBNAME, 4, 0, 0, 0, 0)) return r;
    size_t t = 2 * PAG + (pre ? size_(pre) : 0) + (sin ? size_(sin) : 0); char *m = (char *)sys_(__NR_mmap, 0, t, RW, PRIV | ANON, -1, 0); if ((long)m < 0 && (long)m > -4096) return r;
    unsigned long two = 1ul << 3 | 1ul << 10; sys_(__NR_rt_sigprocmask, 1, (long)&two, 0, 8, 0, 0);  // SIGILL and SIGSEGV may come blocked from the parent
    struct action a = {.f = on_signal, .flags = 4 | 0x04000000, .back = back};  // SA_SIGINFO | SA_RESTORER
    if (sys_(__NR_rt_sigaction, 11, (long)&a, 0, 8, 0, 0) || sys_(__NR_arch_prctl, ARCH_SET_CPUID, 0, 0, 0, 0, 0)) { a = (struct action){0}; sys_(__NR_rt_sigaction, 11, (long)&a, 0, 8, 0, 0); return r; }

    // the startup variables: libponte_v3.so (restore_environment) recognises and undoes exactly this
    char *s1 = m, *s2 = put(put(put(m, "LD_PRELOAD=" LIBNAME), pre && *pre ? ":" : ""), pre ? pre : "") + 1, *s3 = put(put(put(s2, "GLIBC_TUNABLES="), sin ? sin : ""), sin && *sin ? ":" : ""); s3 = put(s3, TUNABLES) + 1; put(s3, "PONTE_STARTUP=1");
    char *new_[3]; int k = 0; if (i_pre >= 0) env[i_pre] = s1; else new_[k++] = s1; if (i_sin >= 0) env[i_sin] = s2; else new_[k++] = s2; new_[k++] = s3;
    // makes room for k pointers at the start of the environment, moving argc and argv down; the stack stays 16-byte aligned
    int lower = (k + 1) & ~1; long *q = sp - lower; for (long i = 0; i <= argc + 1; i++) q[i] = sp[i];
    char **d = (char **)(q + argc + 2); for (int i = 0; i < lower; i++) d[i] = i < k ? new_[i] : (char *)"PONTE_SLOT=";
    r.stack_ = q; return r;
}
__asm__(".globl _start\n.type _start,@function\n_start:\n xor %ebp,%ebp\n mov %rsp,%rdi\n sub $8192,%rsp\n and $-16,%rsp\n call prepare\n mov %rax,%rsp\n mov %rdx,%rcx\n xor %edx,%edx\n jmp *%rcx\n");
