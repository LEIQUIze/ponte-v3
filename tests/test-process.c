// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// test-process.c LIBRARY_A LIBRARY_B: what happens around the translations: fork, signals at bad moments, threads running code while it is patched, and
// loops too large for one trace. Each case once broke ponte. The functions are written in assembly, 16 bytes apart, and each is first run where it matters.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
__asm__(".text\n.balign 4096\n"
        // shift_k(x, s) = (x << s) + k; zeros_k(x) = lzcnt(x) + k
        "shifts: .set k, 0\n.rept 1024\n.balign 16\nshlx %rsi, %rdi, %rax\nadd $k, %rax\nret\n.set k, k + 1\n.endr\n"
        ".balign 16\nzeros: .set k, 0\n.rept 256\n.balign 16\nlzcnt %rdi, %rax\nadd $k, %rax\nret\n.set k, k + 1\n.endr\n"
        // pair_k: an instruction of 4 bytes that needs a jump, then one that is swapped in place; the second can also be entered alone, 4 bytes further
        ".balign 16\npairs: .rept 256\n.balign 16\nvpaddd %ymm1, %ymm0, %ymm0\nvpand %ymm2, %ymm0, %ymm0\nret\n.endr\n"
        // a loop with 60 ways out: more than fit in one trace
        "exits: xor %eax, %eax\n1: .set k, 0\n.rept 60\ncmp $1000 + k, %rdi\nje 2f\n.set k, k + 1\n.endr\nshlx %rsi, %rdi, %rdx\nadd %rdx, %rax\ndec %rdi\njnz 1b\n2: ret\n");
extern const char shifts[], zeros[], pairs[], exits[];
typedef uint64_t F(uint64_t, uint64_t);
#define SHIFT(k) (((F *)(shifts + 16 * (k)))(0x1234, 8) == 0x123400 + (uint64_t)(k))
#define ZEROS(k) (((F *)(zeros + 16 * (k)))(256, 0) == 55 + (uint64_t)(k))
static int bad;
static void say(const char *what, int wrong) { printf("%-66s %s\n", what, wrong ? "WRONG" : "right"); bad += wrong != 0; }

static volatile int next_, wrong_in_handler, ticks;
static void fresh(int s) { (void)s; ticks++; if (next_ < 1024) { int k = next_++; wrong_in_handler += !SHIFT(k); } }
static void vectors(int s) {  // spoils what a translation borrows
    (void)s; ticks++; uint64_t r = 0x5555, m = 0xf0f0;
    __asm__ volatile("vpcmpeqd %%ymm3, %%ymm3, %%ymm3\n\tvpsubd %%ymm3, %%ymm3, %%ymm4\n\tvpaddd %%ymm3, %%ymm4, %%ymm5\n\tpext %1, %0, %0" : "+r"(r) : "r"(m) : "xmm3", "xmm4", "xmm5");
}
static void timer(void (*f)(int), int us) {
    struct sigaction a = {.sa_handler = f, .sa_flags = SA_RESTART}; sigaction(SIGALRM, &a, NULL);
    struct itimerval t = {{0, us}, {0, us}}; setitimer(ITIMER_REAL, &t, NULL);
}

static int forks(void) {
    int wrong = 0;
    for (int i = 0; i < 8; i++) {
        pid_t p = fork(); if (p < 0) return 1;
        if (!p) { int w = 0; for (int k = i * 16; k < i * 16 + 8; k++) w += !SHIFT(k) + !ZEROS(k); _exit(w); }
        int s; for (int t = 0; waitpid(p, &s, WNOHANG) == 0; t++) { if (t == 5000) { kill(p, SIGKILL); waitpid(p, &s, 0); return 1; } usleep(1000); }
        wrong += !WIFEXITED(s) || WEXITSTATUS(s);
        for (int k = i * 16 + 15; k >= i * 16; k--) wrong += !SHIFT(k) + !ZEROS(k);  // the parent, in another order
    }
    return wrong;
}
static int stop_;
static void *run_pairs(void *a) {
    int32_t o[8], *w = a;
    for (int k = 0; !__atomic_load_n(&stop_, __ATOMIC_ACQUIRE); k = __atomic_load_n(&next_, __ATOMIC_ACQUIRE))
        for (int n = 0; n < 200; n++) {
            __asm__ volatile("vpxor %%xmm0, %%xmm0, %%xmm0\n\tvpcmpeqd %%xmm1, %%xmm1, %%xmm1\n\tvinsertf128 $1, %%xmm1, %%ymm1, %%ymm1\n\tvmovaps %%ymm1, %%ymm2\n\tcall *%1\n\tvmovups %%ymm0, %0"
                             : "=m"(o) : "r"(pairs + 16 * k) : "xmm0", "xmm1", "xmm2", "memory");
            for (int j = 0; j < 8; j++) *w += o[j] != -1;
        }
    return NULL;
}
static int threads(void) {
    pthread_t t; int w = 0; next_ = 0; pthread_create(&t, NULL, run_pairs, &w);
    for (int k = 0; k < 256; k++) {
        __atomic_store_n(&next_, k, __ATOMIC_RELEASE); usleep(150);
        __asm__ volatile("call *%0" :: "r"(pairs + 16 * k + 4) : "xmm0", "memory");  // the second instruction, while the thread runs both
    }
    __atomic_store_n(&stop_, 1, __ATOMIC_RELEASE); pthread_join(t, NULL); return w;
}
static int slow_path(void) {  // vectors kept across an instruction that goes through the C routine
    int wrong = 0;
    for (int r = 0; r < 40; r++) {
        int32_t o[8]; uint64_t n = 20000, sum = 0;
        __asm__ volatile("vpxor %%xmm0, %%xmm0, %%xmm0\n\tvpcmpeqd %%xmm1, %%xmm1, %%xmm1\n\tvinsertf128 $1, %%xmm1, %%ymm1, %%ymm1\n"
                         "1: vpsubd %%ymm1, %%ymm0, %%ymm0\n\tpext %3, %4, %%rax\n\tadd %%rax, %1\n\tvpsubd %%ymm1, %%ymm0, %%ymm0\n\tdec %0\n\tjnz 1b\n\tvmovups %%ymm0, %2"
                         : "+r"(n), "+r"(sum), "=m"(o) : "r"(0xf0f0ull), "r"(0x0123456789abcdefull) : "rax", "cc", "xmm0", "xmm1");
        for (int j = 0; j < 8; j++) wrong += o[j] != 40000;
        wrong += sum != 20000ull * 0xce;
    }
    return wrong;
}
static void *annoy(void *t) { while (!__atomic_load_n(&stop_, __ATOMIC_ACQUIRE)) { pthread_kill(*(pthread_t *)t, SIGFPE); usleep(200); } return NULL; }
static int kept_signal(void) {  // the same, with one of the signals that ponte handles itself, sent by another thread
    struct sigaction a = {.sa_handler = vectors, .sa_flags = SA_RESTART}; sigaction(SIGFPE, &a, NULL);
    pthread_t me = pthread_self(), t; stop_ = 0; pthread_create(&t, NULL, annoy, &me); int w = slow_path();
    __atomic_store_n(&stop_, 1, __ATOMIC_RELEASE); pthread_join(t, NULL); return w;
}
int main(int c, char **v) {
    if (c < 3) return 2;
    setvbuf(stdout, NULL, _IOLBF, 0); alarm(0);
    say("fork: parent and children translate on their own", forks());
    next_ = 128; timer(fresh, 700); int w = 0;
    for (int i = 0; i < 12; i++) { void *a = dlopen(v[1], RTLD_NOW), *b = dlopen(v[2], RTLD_NOW); w += !a || !b; if (a) dlclose(a); if (b) dlclose(b); }
    timer(SIG_IGN, 0); say("signals that need a translation while libraries come and go", w + wrong_in_handler + (ticks < 5));
    sigset_t all, old; sigfillset(&all); sigprocmask(SIG_BLOCK, &all, &old); sigdelset(&all, SIGALRM); next_ = 1000; ticks = wrong_in_handler = 0;
    timer(fresh, 3000); sigsuspend(&all); timer(SIG_IGN, 0); sigprocmask(SIG_SETMASK, &old, NULL); say("a translation in a handler, with every other signal blocked", wrong_in_handler + (ticks != 1));
    ticks = 0; timer(vectors, 200); w = slow_path(); timer(SIG_IGN, 0); say("signals in the middle of the slow path", w + (ticks < 5));
    ticks = 0; w = kept_signal(); say("the same, with a signal that ponte keeps for itself", w + (ticks < 5));
    stop_ = 0; say("a thread running code while its neighbour is patched", threads());
    say("a loop with more exits than a trace holds", ((F *)exits)(500, 2) != 501000);
    printf("%s\n", bad ? "FAIL" : "OK"); return bad != 0;
}
