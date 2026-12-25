// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// launch.c: the ponte-v3 command. Usage: ponte-v3 [--fast-fma] [--cpuid auto|app|all|off] [--log] program [arguments]
// With ponte-v3.service enabled it is hardly ever needed: the kernel itself starts v3 programs through ponte (ponte.bpf.c). It is for what the
// kernel cannot reach (AppImages, Windows programs, v3 libraries inside an interpreter) and for remembering unmarked programs (remember.c).
// The program becomes this very process (same pid, terminal and exit code). If the executable or its loader requires x86-64-v3, a helper
// grandchild follows the startup only: it turns CPUID interception on after exec, tells ld.so that the v3 level exists (it does: ponte
// executes it) and detaches as soon as the library is in place.
#define _GNU_SOURCE
#include <cpuid.h>
#include <asm/prctl.h>
#include <elf.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAGIC 0x33567450u  // "PtV3": the library announces that it took over
// features glibc must not use in its own routines: its AVX1 versions are faster than translating the AVX2 ones
#define TUNABLES "glibc.cpu.hwcaps=-AVX2,-FMA,-BMI1,-BMI2,-LZCNT,-MOVBE,-AVX_Fast_Unaligned_Load"

static void die(const char *m) { fprintf(stderr, "ponte-v3: %s: %s\n", m, strerror(errno)); _exit(127); }

static void helper(pid_t target, int ready) {
    int attempt = 0;
    while (ptrace(PTRACE_SEIZE, target, 0, PTRACE_O_TRACEEXEC)) { if (++attempt > 200) _exit(1); usleep(500); }
    if (write(ready, "", 1) != 1) _exit(1);
    close(ready);
    for (int fd = 0; fd < 3; fd++) close(fd);
    int st;
    while (waitpid(target, &st, __WALL) == target) {
        if (!WIFSTOPPED(st)) _exit(0);
        int s = WSTOPSIG(st); struct user_regs_struct r;
        if (st >> 8 == (SIGTRAP | PTRACE_EVENT_EXEC << 8)) {  // new program in memory: runs arch_prctl(ARCH_SET_CPUID, 0) inside it
            if (ptrace(PTRACE_SINGLESTEP, target, 0, 0) || waitpid(target, &st, __WALL) != target || !WIFSTOPPED(st) || ptrace(PTRACE_GETREGS, target, 0, &r)) break;
            errno = 0; long orig = ptrace(PTRACE_PEEKTEXT, target, r.rip, 0); if (errno) break;
            struct user_regs_struct q = r; q.rax = SYS_arch_prctl; q.rdi = ARCH_SET_CPUID; q.rsi = 0; q.orig_rax = -1;
            ptrace(PTRACE_POKETEXT, target, r.rip, (orig & ~0xffffl) | 0x050f);
            ptrace(PTRACE_SETREGS, target, 0, &q); ptrace(PTRACE_SINGLESTEP, target, 0, 0); waitpid(target, &st, __WALL);
            ptrace(PTRACE_POKETEXT, target, r.rip, orig); r.orig_rax = -1; ptrace(PTRACE_SETREGS, target, 0, &r);
            ptrace(PTRACE_CONT, target, 0, 0); continue;
        }
        if (s == SIGSEGV && !ptrace(PTRACE_GETREGS, target, 0, &r)) {
            errno = 0; long b = ptrace(PTRACE_PEEKTEXT, target, r.rip, 0);
            if (!errno && (b & 0xffff) == 0xa20f) {
                unsigned f = r.rax, c0 = r.rcx, a, bx, c, d; bool end_ = f == MAGIC;
                if (end_) a = MAGIC, bx = c = d = 0;
                else {
                    __cpuid_count(f, c0, a, bx, c, d);
                    if (f == 1) c |= bit_FMA | bit_MOVBE;
                    if (f == 7 && c0 == 0) bx |= bit_BMI | bit_AVX2 | bit_BMI2;
                    if (f == 0x80000001) c |= bit_LZCNT;
                }
                r.rax = a; r.rbx = bx; r.rcx = c; r.rdx = d; r.rip += 2;
                ptrace(PTRACE_SETREGS, target, 0, &r);
                if (end_) { ptrace(PTRACE_DETACH, target, 0, 0); _exit(0); }
                ptrace(PTRACE_CONT, target, 0, 0); continue;
            }
        }
        ptrace(PTRACE_CONT, target, 0, st >> 16 ? 0 : s);
    }
    ptrace(PTRACE_DETACH, target, 0, 0);
    _exit(0);
}

// exec straight through the system call: libc may be diverted by ponte itself (launcher called from inside another program)
static void execute(const char *f, char **a) {
    extern char **environ; char b[PATH_MAX]; const char *p = getenv("PATH");
    if (strchr(f, '/')) { syscall(SYS_execve, f, a, environ); return; }
    int e = ENOENT;
    for (p = p ? p : "/usr/bin:/bin"; *p;) {
        const char *q = strchrnul(p, ':');
        if (snprintf(b, sizeof b, "%.*s/%s", (int)(q - p), p, f) < (int)sizeof b) { syscall(SYS_execve, b, a, environ); if (errno != ENOENT && errno != ENOTDIR) e = errno; }
        p = *q ? q + 1 : q;
    }
    errno = e;
}

int verdicts(int n, char **a);
static int usage(void) {
    fputs("usage: ponte-v3 [--fast-fma] [--cpuid auto|app|all|off] [--log] program [arguments]\n"
          "       ponte-v3 --remember program...   always start this program through ponte, with no special command\n"
          "       ponte-v3 --forget program...     go back to starting it the ordinary way\n"
          "       ponte-v3 --status                tell whether automatic starting is on\n", stderr);
    return 2;
}
int main(int argc, char **argv) {
    int l = verdicts(argc, argv); if (l >= 0) return l;
    char eu[PATH_MAX], so[PATH_MAX + 32]; ssize_t n = readlink("/proc/self/exe", eu, sizeof eu - 1);
    if (n <= 0) die("/proc/self/exe");
    eu[n] = 0; *strrchr(eu, '/') = 0; snprintf(so, sizeof so, "%s/libponte_v3.so", eu); if (access(so, R_OK)) strcpy(so, LIBDIR "/libponte_v3.so");
    int k = 1; char *arg0 = NULL;
    for (; k < argc && argv[k][0] == '-'; k++) {
        if (!strcmp(argv[k], "--fast-fma")) setenv("PONTE_FMA", "fast", 1);
        else if (!strcmp(argv[k], "--log")) setenv("PONTE_LOG", "on", 1);
        else if (!strcmp(argv[k], "--cpuid") && k + 1 < argc) setenv("PONTE_CPUID", argv[++k], 1);
        else if (!strcmp(argv[k], "--arg0") && k + 1 < argc) arg0 = argv[++k];
        else if (!strcmp(argv[k], "--")) { k++; break; }
        else return usage();
    }
    if (k >= argc) return usage();
    const char *v = getenv("LD_PRELOAD"); char *new_;
    if (!v || !strstr(v, "libponte_v3.so")) { if (asprintf(&new_, "%s%s%s", so, v && *v ? ":" : "", v ? v : "") < 0) return 1; setenv("LD_PRELOAD", new_, 1); }
    // the program's own tunables stay, ours come after them: without ours glibc would pick routines that this processor lacks
    const char *g = getenv("GLIBC_TUNABLES");
    if (!g || !strstr(g, TUNABLES)) { if (asprintf(&new_, "%s%s%s", g ? g : "", g && *g ? ":" : "", TUNABLES) < 0) return 1; setenv("GLIBC_TUNABLES", new_, 1); }
    int p[2]; if (pipe(p)) die("pipe");
    pid_t my_pid = getpid(), f = fork();
    if (f < 0) die("fork");
    if (!f) {
        close(p[0]); if (fork()) _exit(0);  // grandchild: it does not show up as a child of the program
        helper(my_pid, p[1]);
    }
    waitpid(f, NULL, 0); close(p[1]);
    prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
    // the helper can only attach after the permission above: it keeps trying until it works
    char b; if (read(p[0], &b, 1) != 1) fprintf(stderr, "ponte-v3: no startup helper; ld.so may refuse programs marked as v3\n");
    close(p[0]);
    char *prog = argv[k]; if (arg0) argv[k] = arg0;
    execute(prog, argv + k);
    die(prog);
}
