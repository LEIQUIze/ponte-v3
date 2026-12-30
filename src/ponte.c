// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// ponte.c: the part that lives inside the program (LD_PRELOAD). The first time an x86-64-v3 instruction fails, it translates the sequence and
// replaces the instruction with a jump; from then on the program goes through the translation with no exception at all. It also answers CPUID
// (Ivy Bridge can intercept that instruction) and finds LZCNT/TZCNT, which this processor silently executes wrong.
#define _GNU_SOURCE
#include "translate.h"
#include "find.h"
#include <cpuid.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <poll.h>
#include <pthread.h>
#include <linux/membarrier.h>
#include <asm/prctl.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>

#define MAGIC 0x33567450u  // see launch.c
extern void gate(void);
__thread Area area __attribute__((tls_model("initial-exec"), aligned(64)));

typedef struct Step { uint64_t rip; Insn i; uint8_t n_x, x[8]; long times; struct Step *next_; } Step;
static Step *steps;
enum { T_JMP = 1, T_PUN, T_TWIN, T_MARK, T_NOJUMP };  // T_NOJUMP: translated, but with no room for the jump
typedef struct { const uint8_t *end; uint8_t *host; Trace *t; uint8_t kind, n, orig[15], now[15]; } Patch;  // now: what we left in the program; kind 0: free

static struct { long traces, twins, slow_runs, punned, no_jump, marks, unsure, cpuid, bytes; } count_;
static int op_log, op_cpuid = 1, op_sweep = 1, op_mem = 1, mem_fd = -1;  // op_cpuid and op_sweep: 0 never, 1 only outside the system, 2 always
static bool barrier, ready_one;
static Context cx;

// ---------------------------------------------------------------- memory and lock
static int lock_word;
static void lock_(void) { while (__atomic_exchange_n(&lock_word, 1, __ATOMIC_ACQUIRE)) syscall(SYS_sched_yield); }
// /proc/self/mem is open only while the lock is held (see put). An open one would keep pointing to this process after a fork: the child would patch its
// parent's code, and could read its parent's memory
static void release(void) { if (mem_fd >= 0) { syscall(SYS_close, mem_fd); mem_fd = -1; } __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE); }
// The same outside a signal handler: no signal may arrive in between, because its handler could need a translation and wait for this very thread
static unsigned long lock_quiet(void) { unsigned long all = ~0ul, old = 0; syscall(SYS_rt_sigprocmask, SIG_BLOCK, &all, &old, 8); lock_(); return old; }
static void release_quiet(unsigned long old) { release(); syscall(SYS_rt_sigprocmask, SIG_SETMASK, &old, 0, 8); }
static unsigned long fork_mask;  // fork waits for the lock: the child must not inherit it taken by a thread it does not have
static void before_fork(void) { unsigned long m = lock_quiet(); fork_mask = m; }
static void after_fork(void) { release_quiet(fork_mask); }

static void *map_memory(void *where, size_t n, int prot, int fl) {
    void *p = (void *)syscall(SYS_mmap, where, n, prot, MAP_PRIVATE | MAP_ANONYMOUS | fl, -1, 0);
    return p == MAP_FAILED || (where && (fl & MAP_FIXED_NOREPLACE) && p != where) ? NULL : p;
}
static void *get(size_t n) {  // memory is never given back: everything here lives until the process ends
    static uint8_t *p, *end_;
    n = (n + 15) & ~15ul;
    if (p + n > end_) { size_t t = n > 1 << 20 ? n : 1 << 20; p = map_memory(NULL, t, PROT_READ | PROT_WRITE, 0); if (!p) { end_ = NULL; return NULL; } end_ = p + t; }
    void *r = p; p += n; return r;
}

typedef struct { uint8_t *first_, *p, *end_; } Arena;
static Arena arenas[64]; static int n_arenas;
static Arena *arena_near(const uint8_t *g, bool fresh) {
    for (int k = n_arenas - 1; k >= 0; k--) {
        int64_t d = arenas[k].first_ - g;
        if (!fresh && d > -(1300ll << 20) && d < 1300ll << 20 && arenas[k].end_ - arenas[k].p > 48 << 10) return &arenas[k];
    }
    if (n_arenas == 64) return NULL;
    uintptr_t b = (uintptr_t)g & ~0xfffffull; const size_t T = 2 << 20;
    for (uintptr_t d = 32ul << 20; d < 1200ul << 20; d += 16ul << 20) for (int s = 0; s < 2; s++) {
        if (!s && b < d + (1 << 20)) continue;
        uint8_t *p = map_memory((void *)(s ? b + d : b - d), T, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED_NOREPLACE);
        if (!p) continue;
        build_consts(p, gate);
        arenas[n_arenas] = (Arena){p, p + K_SIZE, p + T};
        return &arenas[n_arenas++];
    }
    return NULL;
}

// ---------------------------------------------------------------- patch table (open addressing)
static Patch *tab; static uint32_t tab_cap, tab_n;
static uint32_t mix(const uint8_t *p) { return (uint32_t)(((uintptr_t)p * 0x9e3779b97f4a7c15ull) >> 32); }
static Patch *search(const uint8_t *e) {
    if (!tab_cap) return NULL;
    for (uint32_t h = mix(e) & (tab_cap - 1);; h = (h + 1) & (tab_cap - 1)) { if (tab[h].end == e) return tab[h].kind ? &tab[h] : NULL; if (!tab[h].end) return NULL; }
}
static void forget_patches(uint64_t i, uint64_t f) { for (uint32_t k = 0; k < tab_cap; k++) if ((uintptr_t)tab[k].end >= i && (uintptr_t)tab[k].end < f) tab[k].kind = tab[k].n = 0; }
static uint8_t page_filter[1 << 13];  // pages that hold a patch (one bit per page hash)
static bool maybe(uintptr_t pag) { uint32_t h = mix((uint8_t *)pag) & 0xffff; return page_filter[h >> 3] >> (h & 7) & 1; }
static Patch *insert_(const uint8_t *e) {
    if ((tab_n + 1) * 2 > tab_cap) {
        uint32_t nc = tab_cap ? tab_cap * 2 : 4096; Patch *v = tab, *n = map_memory(NULL, nc * sizeof *n, PROT_READ | PROT_WRITE, 0); uint32_t vc = tab_cap;
        if (!n) return NULL;
        tab = n; tab_cap = nc;
        for (uint32_t k = 0; k < vc; k++) if (v[k].end) { uint32_t h = mix(v[k].end) & (nc - 1); while (n[h].end) h = (h + 1) & (nc - 1); n[h] = v[k]; }
        if (v) syscall(SYS_munmap, v, vc * sizeof *v);
    }
    uint32_t h = mix(e) & (tab_cap - 1); while (tab[h].end && tab[h].end != e) h = (h + 1) & (tab_cap - 1);
    if (!tab[h].end) { tab[h].end = e; tab_n++; uint32_t f = mix((uint8_t *)((uintptr_t)e >> 12)) & 0xffff; page_filter[f >> 3] |= 1 << (f & 7); }
    return &tab[h];
}

// ---------------------------------------------------------------- reading and writing the program's code
static uintptr_t good[16];  // pages known to be readable; valid only while the lock is held, because the program may unmap them later
static bool page_ok(uintptr_t pag) {
    static int j;
    for (int k = 0; k < 16; k++) if (good[k] == pag) return true;
    // with an invalid "how" this call changes nothing, but it reads the mask first: EFAULT means the page cannot be read. Every sandbox allows it
    if (syscall(SYS_rt_sigprocmask, ~0, pag << 12, NULL, 8) && errno == EFAULT) return false;
    good[j++ & 15] = pag; return true;
}
// false: the program itself wrote something else there after us, or unmapped it (code made at run time, another library at the same address)
static bool intact(const Patch *r) { uintptr_t a = (uintptr_t)r->end; return page_ok(a >> 12) && page_ok((a + r->n - 1) >> 12) && !memcmp(r->end, r->now, r->n); }
static int read_code(const uint8_t *e, uint8_t *d, int n) {
    uintptr_t p0 = (uintptr_t)e >> 12, p1 = ((uintptr_t)e + n - 1) >> 12; int saved = errno;
    if (!page_ok(p0)) { errno = saved; return 0; }
    if (p1 != p0 && !page_ok(p1)) n = 4096 - ((uintptr_t)e & 4095);
    errno = saved;
    memcpy(d, e, n);
    if (!maybe(p0) && !maybe(p1) && !maybe(((uintptr_t)e - 14) >> 12)) return n;
    int k = ((uintptr_t)e - 14) >> 12 == p0 || page_ok(p0 - 1) ? -14 : -(int)((uintptr_t)e & 4095); errno = saved;
    for (; k < n; k++) {  // undoes what was patched. The first byte tells where it is worth looking: every patch starts with one of these
        uint8_t c = e[k]; if (c != 0x06 && c != 0xe9 && c != 0xc4 && c != 0xc5) continue;
        Patch *r = search(e + k); if (r && intact(r)) for (int b = 0; b < r->n; b++) if (k + b >= 0 && k + b < n) d[k + b] = r->orig[b];
    }
    return n;
}
static void put(const uint8_t *e, const uint8_t *b, int n) {
    if (op_mem && mem_fd < 0) mem_fd = syscall(SYS_openat, AT_FDCWD, "/proc/self/mem", O_RDWR | O_CLOEXEC);  // release() closes it
    if (mem_fd >= 0 && syscall(SYS_pwrite64, mem_fd, b, n, e) == n) return;
    uintptr_t a = (uintptr_t)e & ~4095ul, f = ((uintptr_t)e + n + 4095) & ~4095ul;
    syscall(SYS_mprotect, a, f - a, PROT_READ | PROT_WRITE | PROT_EXEC);
    memcpy((void *)e, b, n);
    syscall(SYS_mprotect, a, f - a, PROT_READ | PROT_EXEC);
}
static void synchronise(void) { if (barrier) syscall(SYS_membarrier, MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0); }

// Writes n bytes at e so that no other thread can execute a mixture: first an invalid byte (whoever arrives falls into the
// handler and waits for the lock), then the middle, and the first byte last.
static void write_code(const uint8_t *e, const uint8_t *b, int n) {
    uint8_t bad = 0x06;
    put(e, &bad, 1); synchronise();
    if (n > 1) { put(e + 1, b + 1, n - 1); synchronise(); }
    put(e, b, 1); synchronise();
}

// "Stub": absolute jump inside the 16 MB window selected by the fifth byte, which already exists in the program.
typedef struct { uint8_t *first_, *p, *end_; } Page;
static Page stubs[512]; static int n_stubs;
static uint8_t *stub(const uint8_t *jump_end, uint8_t top, const uint8_t *host) {
    int64_t w = (int64_t)(uintptr_t)jump_end + (int32_t)((uint32_t)top << 24), we = w + (1 << 24);
    if (we < 1 << 16) return NULL;
    Page *g = NULL;
    for (int k = 0; k < n_stubs && !g; k++) if ((int64_t)(uintptr_t)stubs[k].p >= w && (int64_t)(uintptr_t)stubs[k].p + 14 <= we && stubs[k].p + 14 <= stubs[k].end_) g = &stubs[k];
    if (!g) {
        if (n_stubs == 512) return NULL;
        for (int64_t a = (w + 4095) & ~4095ll; a + 65536 <= we && !g; a += 1 << 19) {
            if (a < 1 << 16) continue;
            uint8_t *p = map_memory((void *)a, 65536, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_FIXED_NOREPLACE);
            if (p) { stubs[n_stubs] = (Page){p, p, p + 65536}; g = &stubs[n_stubs++]; }
        }
        if (!g) return NULL;
    }
    uint8_t *s = g->p; g->p += 16;
    s[0] = 0xff; s[1] = 0x25; memset(s + 2, 0, 4); memcpy(s + 6, &host, 8);
    return s;
}

static void jump(uint8_t *b, const uint8_t *de, const uint8_t *dest_) { int32_t d = dest_ - (de + 5); b[0] = 0xe9; memcpy(b + 1, &d, 4); }

// The patch at X changes the first byte of X; if the jump at X-4 uses that byte, it needs another stub.
static bool install(const uint8_t *e, int n, const uint8_t *orig, Trace *t) {
    uint8_t b[5]; int kind = T_JMP, nb = 5;
    if (n >= 5) jump(b, e, t->host);
    else {
        uint8_t top; memcpy(&top, e + 4, 1);
        uint8_t *s = stub(e + 5, top, t->host);
        if (s) { jump(b, e, s); nb = 4; kind = T_PUN; if (b[4] != top) s = NULL; }
        if (!s) kind = T_NOJUMP;
    }
    Patch *r = insert_(e); if (!r) return false;      // first: it may move the table
    Patch *neighbour = search(e - 4); uint8_t vb[5], *vs = NULL;
    if (kind != T_NOJUMP && neighbour && neighbour->kind == T_PUN && intact(neighbour)) {
        vs = stub(e + 1, 0xe9, neighbour->host);
        if (vs) jump(vb, e - 4, vs); else kind = T_NOJUMP;
    }
    if (r->kind != T_MARK) { r->n = nb > n ? n : nb; memcpy(r->orig, orig, r->n); } else if (r->n < nb) { memcpy(r->orig, orig, nb); r->n = nb; }
    r->kind = kind; r->host = t->host; r->t = t;
    if (kind == T_NOJUMP) { memcpy(r->now, e, r->n); count_.no_jump++; return true; }
    memcpy(r->now, e, r->n); memcpy(r->now, b, nb); if (vs) memcpy(neighbour->now, vb, neighbour->n < 4 ? neighbour->n : 4);
    count_.punned += kind == T_PUN;
    if (vs) {
        uint8_t bad = 0x06;
        put(e - 4, &bad, 1); synchronise(); put(e, &bad, 1); synchronise();
        put(e - 3, vb + 1, 3); put(e + 1, b + 1, nb - 1); synchronise();
        put(e, b, 1); synchronise(); put(e - 4, vb, 1); synchronise();
    } else write_code(e, b, nb);
    return true;
}

// ---------------------------------------------------------------- slow path
static uint64_t keep_step(const uint8_t *g, const Insn *i, int n_x, const uint8_t *x) {
    Step *p = get(sizeof *p); if (!p) return 0;
    p->rip = (uintptr_t)g; p->i = *i; p->n_x = n_x; memcpy(p->x, x, sizeof p->x); p->next_ = steps; steps = p;
    return (uintptr_t)p;
}
__thread const Step *current_step __attribute__((tls_model("initial-exec")));
__attribute__((visibility("hidden"))) void gate_c(State *e, Step *p) {
    e->rip = p->rip; current_step = p; area.st_ = e;
    __asm__ volatile("" ::: "memory");
    if (!emulate(e, &p->i)) abort();
    __asm__ volatile("" ::: "memory");
    area.st_ = NULL;
    if (op_log) { __atomic_fetch_add(&count_.slow_runs, 1, __ATOMIC_RELAXED); p->times++; }
}

// ---------------------------------------------------------------- SIGILL: translate
static Trace **traces; static int n_traces, trace_cap;
static bool register_range(Trace *t) {
    if (n_traces == trace_cap) {
        int nc = trace_cap ? trace_cap * 2 : 1024; Trace **n = get(nc * sizeof *n); if (!n) return false;
        if (traces) memcpy(n, traces, n_traces * sizeof *n); 
        __atomic_store_n(&traces, n, __ATOMIC_RELEASE); trace_cap = nc;
    }
    traces[n_traces] = t; __atomic_store_n(&n_traces, n_traces + 1, __ATOMIC_RELEASE); return true;
}

// The translator uses more stack than the signal stack some programs install (8 KB in Rust). It only runs with the lock held, so a
// single stack of its own is enough for all threads.
static _Alignas(64) uint8_t stack_[256 << 10];
void on_stack(void (*f)(void *), void *a, void *top) __attribute__((visibility("hidden")));
static bool resolve(uint64_t *rip);
typedef struct { uint64_t rip; bool ok; } Request;
static void resolve_here(void *v) { Request *p = v; memset(good, 0, sizeof good); p->ok = resolve(&p->rip); }
static void suspect(const uint8_t *g);
static bool resolve(uint64_t *rip) {  // with the lock held
    const uint8_t *g = (const uint8_t *)*rip; uint8_t b[16]; Insn i;
    Patch *r = search(g); if (r && !intact(r)) { r->kind = r->n = 0; r = NULL; }
    if (r && r->kind != T_MARK) { if (r->kind == T_NOJUMP) *rip = (uintptr_t)r->host; return true; }  // another thread already did it: retry
    int n = read_code(g, b, 15);
    if (!decode(b, n, &i) || !is_v3(&i)) return false;
    suspect(g);
    uint8_t fresh[16];
    Patch *before = search(g - 4);  // a punned jump there uses our first byte: only install() knows how to change it with other threads running
    if (!cx.slow_only && !(before && before->kind == T_PUN && intact(before)) && twin(&i, b, fresh)) {
        r = insert_(g); if (!r) return false;
        r->kind = T_TWIN; r->n = i.len; memcpy(r->orig, b, i.len); memcpy(r->now, fresh, i.len);
        write_code(g, fresh, i.len); count_.twins++; return true;
    }
    static Mark marks[MAX_INS + 1];
    Trace *t = get(sizeof *t); if (!t) return false;
    Arena *a = NULL; Cod c; uint8_t *first_ = NULL; bool done = false;
    for (int attempt = 0; attempt < 3 && !done; attempt++) {  // no room: another arena; still too much: this instruction alone
        if (!(a = arena_near(g, attempt == 1 && a->end_ - a->p < 1 << 18)) && !(a = arena_near(g, false))) return false;
        c = (Cod){(uint8_t *)(((uintptr_t)a->p + 15) & ~15ul), a->end_, false}; first_ = c.p;
        cx.consts = a->first_; cx.limit = attempt < 2 ? MAX_INS / 2 : 1;
        done = translate(&cx, g, &c, t, marks);
    }
    if (!done) return false;
    Mark *m = get((t->n + 1) * sizeof *m); if (!m) return false;
    memcpy(m, marks, (t->n + 1) * sizeof *m); t->m = m;
    a->p = c.p; count_.traces++; count_.bytes += c.p - first_;
    if (!register_range(t) || !install(g, i.len, b, t)) return false;
    *rip = (uintptr_t)t->host;
    return true;
}

// ---------------------------------------------------------------- original state in the middle of a translation
static const Trace *trace_of(uint64_t pc) {
    int n = __atomic_load_n(&n_traces, __ATOMIC_ACQUIRE); Trace **v = __atomic_load_n(&traces, __ATOMIC_ACQUIRE);
    for (int k = 0; k < n; k++) if (pc >= (uintptr_t)v[k]->host && pc < (uintptr_t)v[k]->host_end) return v[k];
    return NULL;
}
static const uint8_t reg_uc[16] = {REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI, REG_R8, REG_R9, REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15};
static void put_ymm(ucontext_t *uc, int r, const Ymm *v) {
    uint8_t *fp = (uint8_t *)uc->uc_mcontext.fpregs; if (!fp) return;
    uint32_t magic_; memcpy(&magic_, fp + 464, 4);
    memcpy(fp + 160 + 16 * r, v, 16);
    if (magic_ == 0x46505853) { uint64_t bv; memcpy(&bv, fp + 512, 8); bv |= 6; memcpy(fp + 512, &bv, 8); memcpy(fp + 576 + 16 * r, (uint8_t *)v + 16, 16); }
}
// Fault inside a translation: gives the context back what the original program would have in the registers.
static bool back_to_original(ucontext_t *uc) {
    greg_t *g = uc->uc_mcontext.gregs; State *e = area.st_;
    if (e) {
        area.st_ = NULL;
        for (int r = 0; r < 16; r++) { g[reg_uc[r]] = e->g[r]; put_ymm(uc, r, &e->y[r]); }
        for (int k = 0; k < current_step->n_x; k++) put_ymm(uc, current_step->x[k], &area.x[k]);
        g[REG_EFL] = e->flags; g[REG_RIP] = e->rip; return true;
    }
    const Trace *t = trace_of(g[REG_RIP]); if (!t) return false;
    uint32_t h = g[REG_RIP] - (uintptr_t)t->host; int k = 0;
    if (h < t->m[0].host) { g[REG_RIP] = (uintptr_t)t->guest; return true; }  // still saving the borrowed ones
    while (k + 1 < t->n && t->m[k + 1].host <= h) k++;
    for (int j = 0; j < 4; j++) if (t->m[k].gpr[j] != 0xff) g[reg_uc[t->m[k].gpr[j]]] = area.g[j];
    for (int j = 0; j < t->n_x; j++) put_ymm(uc, t->x[j], &area.x[j]);
    const Mark *m = &t->m[k]; h -= m->host;
    if (m->fl_on && h >= m->fl_on && h < m->fl_off) g[REG_EFL] = (g[REG_EFL] & ~(greg_t)F_ARIT) | (area.fl >> 8 & (F_ARIT & 0xff)) | (area.fl & 1) * F_OF;  // lahf in ah, seto in al
    g[REG_RIP] = (uintptr_t)(t->guest + t->m[k].guest);
    return true;
}

// ---------------------------------------------------------------- whose code is this?
static bool from_system(const char *c) {
    static const char *const s[] = {"/usr/lib", "/lib", "/usr/lib32", "/usr/lib64", "/lib64", "/run/host/usr/lib", "[vdso]"};
    for (unsigned k = 0; k < sizeof s / sizeof *s; k++) if (!strncmp(c, s[k], strlen(s[k])) && (c[strlen(s[k])] == '/' || c[0] == '[')) return true;
    return false;
}
typedef struct { uint64_t i, f; bool x, w, system; } Mapping;
static bool mapping_of(uint64_t a, Mapping *m) {  // reads /proc/self/maps with system calls only (safe in a handler). With the lock held
    int fd = syscall(SYS_openat, AT_FDCWD, "/proc/self/maps", O_RDONLY | O_CLOEXEC); if (fd < 0) return false;
    static char b[8192]; int has = 0; bool found_ = false;
    for (long n; !found_ && (n = syscall(SYS_read, fd, b + has, sizeof b - 1 - has)) > 0;) {
        has += n; b[has] = 0; char *l = b, *q;
        while ((q = strchr(l, '\n'))) {
            *q = 0; char *p; m->i = strtoull(l, &p, 16); m->f = strtoull(p + 1, &p, 16);
            if (a >= m->i && a < m->f) { m->w = p[2] == 'w'; m->x = p[3] == 'x'; char *c = strchr(p, '/'); if (!c) c = strchr(p, '['); m->system = c && from_system(c); found_ = true; break; }
            l = q + 1;
        }
        has -= l - b; if (has < 0) has = 0; memmove(b, l, has);
    }
    syscall(SYS_close, fd); return found_;
}
static Mapping memo[32]; static int n_memo;
static bool system_address(uint64_t a) {
    lock_(); bool s = false; int k = 0;
    while (k < 32 && !(a >= memo[k].i && a < memo[k].f)) k++;
    if (k < 32) s = memo[k].system; else { Mapping m; if (mapping_of(a, &m)) { memo[n_memo++ & 31] = m; s = m.system; } }
    release(); return s;
}

// ---------------------------------------------------------------- CPUID
// What refuses an old processor is usually the executable; what merely picks the fastest routine is the library, and for a library the true
// answer pays off more (the native AVX1/SSE4 version beats the translated AVX2 one). Hence the modes: auto = only the executable and code
// outside the process's libraries; app = everything outside the system; all = everything.
static struct { ElfW(Addr) base; const void *ph; uint64_t i, f; uint32_t name_; bool lib, alive; } loaded[1024]; static int n_loaded;  // what ld.so has loaded; ph NULL: free
static bool main_exe(uint64_t a) { for (int k = 0; k < n_loaded; k++) if (a >= loaded[k].i && a < loaded[k].f) return !loaded[k].lib; return !system_address(a); }
static void answer_cpuid(ucontext_t *uc) {
    greg_t *g = uc->uc_mcontext.gregs; unsigned a, b, c, d, f = g[REG_RAX], s = g[REG_RCX];
    syscall(SYS_arch_prctl, ARCH_SET_CPUID, 1);
    __cpuid_count(f, s, a, b, c, d);
    syscall(SYS_arch_prctl, ARCH_SET_CPUID, 0);
    if (op_cpuid == 2 ? !system_address(g[REG_RIP]) : op_cpuid == 3 || main_exe(g[REG_RIP])) {
        if (f == 1) c |= bit_FMA | bit_MOVBE;
        if (f == 7 && s == 0) b |= bit_BMI | bit_AVX2 | bit_BMI2;
        if (f == 0x80000001) c |= bit_LZCNT;
        count_.cpuid++;
    }
    g[REG_RAX] = a; g[REG_RBX] = b; g[REG_RCX] = c; g[REG_RDX] = d; g[REG_RIP] += 2;
}

// ---------------------------------------------------------------- signals
static struct sigaction from_app[65];  // what the program asked for, signal by signal
static bool ours(int s) { return s == SIGILL || s == SIGSEGV || s == SIGBUS || s == SIGFPE; }
typedef struct { void *h; unsigned long fl; void (*rest)(void); unsigned long mask; } KAct;
static void unlock_(sigset_t *s) { if (s) { sigdelset(s, SIGILL); sigdelset(s, SIGSEGV); } }

static void call_app(int sig, siginfo_t *si, void *uc) {
    struct sigaction a = from_app[sig];
    if (a.sa_flags & SA_RESETHAND) { from_app[sig].sa_handler = SIG_DFL; from_app[sig].sa_flags = 0; }
    Area c = area; const Step *p = current_step; area.st_ = NULL;  // always saved: the signal may have come with gate.S on its way in or out
    if (a.sa_flags & SA_SIGINFO) a.sa_sigaction(sig, si, uc); else a.sa_handler(sig);
    area = c; current_step = p;
}
static void chain(int sig, siginfo_t *si, ucontext_t *uc) {
    if (from_app[sig].sa_handler == SIG_IGN && si->si_code <= 0) return;  // sent by somebody, and the program ignores it
    if (from_app[sig].sa_handler == SIG_DFL || from_app[sig].sa_handler == SIG_IGN) {
        KAct k = {0}; syscall(SYS_rt_sigaction, sig, &k, 0, 8);  // back to the default action: the instruction fails again and the kernel ends the process
        if (si->si_code <= 0) syscall(SYS_tgkill, syscall(SYS_getpid), syscall(SYS_gettid), sig);
        return;
    }
    sigset_t m = from_app[sig].sa_mask; unlock_(&m);
    unsigned long mk = *(unsigned long *)&m | *(unsigned long *)&uc->uc_sigmask;
    if (!(from_app[sig].sa_flags & SA_NODEFER) && sig != SIGILL && sig != SIGSEGV) mk |= 1ul << (sig - 1);
    syscall(SYS_rt_sigprocmask, SIG_SETMASK, &mk, 0, 8);
    call_app(sig, si, uc);
}
static bool open_block(const uint8_t *a);
static int n_zones;
static void on_signal(int sig, siginfo_t *si, void *v) {
    ucontext_t *uc = v; greg_t *g = uc->uc_mcontext.gregs; int saved = errno;
    if (sig == SIGSEGV && si->si_code == SI_KERNEL && op_cpuid && !area.st_) {
        const uint8_t *p = (const uint8_t *)g[REG_RIP];
        if (p[0] == 0x0f && p[1] == 0xa2) { answer_cpuid(uc); errno = saved; return; }
    }
    if (sig == SIGSEGV && si->si_code == SEGV_ACCERR && n_zones) {  // instruction fetch in a block that is still closed
        uint64_t a = (uintptr_t)si->si_addr, pc = g[REG_RIP];
        if (a >= pc && a < pc + 15 && open_block((const uint8_t *)a)) { errno = saved; return; }
    }
    if (sig == SIGILL && si->si_code > 0) {
        uint64_t rip = g[REG_RIP];
        Request q = {rip, false}; lock_(); on_stack(resolve_here, &q, stack_ + sizeof stack_); release(); bool ok = q.ok; rip = q.rip;
        if (ok) { g[REG_RIP] = rip; errno = saved; return; }
    }
    if (si->si_code > 0) back_to_original(uc);
    errno = saved;
    chain(sig, si, uc);
}
static void route(int sig, siginfo_t *si, void *uc) {  // ordinary signals: the handler may run translations, so protect the scratch space
    call_app(sig, si, uc);
}

#pragma GCC visibility push(default)
static int (*r_sigaction)(int, const struct sigaction *, struct sigaction *);
static int (*r_mask)(int, const sigset_t *, sigset_t *);
static int (*r_pmask)(int, const sigset_t *, sigset_t *);
static void find_real(void) {
    if (!r_sigaction) r_sigaction = dlsym(RTLD_NEXT, "sigaction");
    if (!r_mask) r_mask = dlsym(RTLD_NEXT, "sigprocmask");
    if (!r_pmask) r_pmask = dlsym(RTLD_NEXT, "pthread_sigmask");
}
int sigaction(int s, const struct sigaction *n, struct sigaction *v) {
    find_real();
    if (!ready_one || s < 1 || s > 64) return r_sigaction(s, n, v);
    struct sigaction ant = from_app[s];
    if (ours(s)) { if (n) from_app[s] = *n; if (v) *v = ant; return 0; }
    struct sigaction k, kv; int r;
    if (n) {
        k = *n; unlock_(&k.sa_mask);
        bool fn = n->sa_handler != SIG_DFL && n->sa_handler != SIG_IGN;
        if (fn) { from_app[s] = *n; k.sa_sigaction = route; k.sa_flags |= SA_SIGINFO; }
        r = r_sigaction(s, &k, &kv); if (r) { from_app[s] = ant; return r; }
        if (!fn) from_app[s] = *n;
    } else { r = r_sigaction(s, NULL, &kv); if (r) return r; }
    if (v) *v = kv.sa_sigaction == route ? ant : kv;
    return 0;
}
static __sighandler_t set_handler(int s, __sighandler_t h, int fl) {
    struct sigaction n = {.sa_handler = h, .sa_flags = fl}, v; sigemptyset(&n.sa_mask);
    return sigaction(s, &n, &v) ? SIG_ERR : v.sa_handler;
}
__sighandler_t signal(int s, __sighandler_t h) { return set_handler(s, h, SA_RESTART); }
__sighandler_t bsd_signal(int s, __sighandler_t h) { return set_handler(s, h, SA_RESTART); }
__sighandler_t ssignal(int s, __sighandler_t h) { return set_handler(s, h, SA_RESTART); }
__sighandler_t __sysv_signal(int s, __sighandler_t h) { return set_handler(s, h, SA_RESETHAND | SA_NODEFER); }
__sighandler_t sysv_signal(int s, __sighandler_t h) { return set_handler(s, h, SA_RESETHAND | SA_NODEFER); }
static int bitmask(int (*f)(int, const sigset_t *, sigset_t *), int c, const sigset_t *n, sigset_t *v) {
    if (!ready_one || !n || c == SIG_UNBLOCK) return f(c, n, v);
    sigset_t m = *n; unlock_(&m); return f(c, &m, v);
}
int sigprocmask(int c, const sigset_t *n, sigset_t *v) { find_real(); return bitmask(r_mask, c, n, v); }
int pthread_sigmask(int c, const sigset_t *n, sigset_t *v) { find_real(); return bitmask(r_pmask, c, n, v); }
// calls that install a mask while they wait: a handler that runs meanwhile may need a translation too
#define REAL(name_) static __typeof__(&name_) real; if (!real) real = (__typeof__(&name_))dlsym(RTLD_NEXT, #name_)
#define OPEN_MASK sigset_t m; if (n) { m = *n; unlock_(&m); n = &m; }
int sigsuspend(const sigset_t *n) { REAL(sigsuspend); sigset_t m = *n; unlock_(&m); return real(&m); }
int ppoll(struct pollfd *f, nfds_t c, const struct timespec *t, const sigset_t *n) { REAL(ppoll); OPEN_MASK return real(f, c, t, n); }
int pselect(int c, fd_set *r, fd_set *w, fd_set *e, const struct timespec *t, const sigset_t *n) { REAL(pselect); OPEN_MASK return real(c, r, w, e, t, n); }
int __ppoll_chk(struct pollfd *f, nfds_t c, const struct timespec *t, const sigset_t *n, size_t s) { if (s / sizeof *f < c) abort(); return ppoll(f, c, t, n); }
int epoll_pwait2(int f, struct epoll_event *e, int c, const struct timespec *t, const sigset_t *n) { REAL(epoll_pwait2); OPEN_MASK return real(f, e, c, t, n); }
int epoll_pwait(int f, struct epoll_event *e, int c, int t, const sigset_t *n) { REAL(epoll_pwait); OPEN_MASK return real(f, e, c, t, n); }
#pragma GCC visibility pop

// ---------------------------------------------------------------- LZCNT and TZCNT do not fault here: they must be found beforehand (find.c)
// Every range of code is searched before it runs. Ranges of the program and of its own libraries are searched for both. In the system's libraries,
// normally built for older processors, TZCNT is common and harmless ("rep bsf"), so there the search starts with LZCNT alone; the first instruction
// that this processor lacks proves that the library was built for v3, and then it is searched for both.
// Large ranges start without execute permission, and each block is searched when the program reaches it.
enum { BLOCK = 65536 };
typedef struct { const uint8_t *first_, *end_; Functions f; uint8_t *done; bool full, module_; } Zone;  // module_: loaded by ld.so
static Zone zones[2048]; static int n_zones;  // end_ NULL: free
static const uint8_t *view(const uint8_t *s, uint8_t *b) {  // the original code, beneath what was already patched
    if (!maybe((uintptr_t)s >> 12) && !maybe(((uintptr_t)s - 14) >> 12) && !maybe(((uintptr_t)s + 14) >> 12)) return s;
    memset(b, 0x06, 15); read_code(s, b, 15); return b;
}
static void mark_count(const uint8_t *pc, const Insn *i) {  // an invalid byte in its place: it falls into the handler and is translated on first execution
    uint8_t x = 0x06, b[5]; Patch *r = search(pc); if (r && intact(r)) return;
    if (!(r = insert_(pc))) return;
    r->kind = T_MARK; r->n = i->len; memcpy(r->orig, pc, i->len); memcpy(r->now, pc, i->len); r->now[0] = x; count_.marks++;
    Patch *before = search(pc - 4);
    if (before && before->kind == T_PUN && intact(before)) {  // the last byte of the jump before is the byte about to change: it needs another stub
        uint8_t *s = stub(pc + 1, x, before->host);
        put(pc - 4, &x, 1); before->now[0] = x; synchronise(); put(pc, &x, 1); synchronise();
        if (!s) { before->kind = T_NOJUMP; return; }      // no room: from now on it goes through the handler
        jump(b, pc - 4, s); put(pc - 3, b + 1, 3); synchronise(); put(pc - 4, b, 1); synchronise(); memcpy(before->now, b, 4);
    } else put(pc, &x, 1);
}
typedef struct { Zone *z; const uint8_t *from, *until; } Scan;
static void search_zone(Zone *z, const uint8_t *from, const uint8_t *until) {  // with the lock held
    if (from < z->first_) from = z->first_;
    if (until > z->end_) until = z->end_;
    memset(good, 0, sizeof good);
    if (from < until) count_.unsure += find_counts(&z->f, z->first_, z->end_, from, until, z->full, view, mark_count);
}
static void search_here(void *v) { Scan *x = v; search_zone(x->z, x->from, x->until); }
static const uint8_t *page_down(const uint8_t *p) { return (const uint8_t *)((uintptr_t)p & ~4095ul); }
static Zone *new_zone(const uint8_t *first_, const uint8_t *end_, Functions f, bool full) {  // with the lock held
    int k = 0; while (k < n_zones && zones[k].end_) k++;
    if (k == (int)(sizeof zones / sizeof *zones)) return NULL;
    zones[k] = (Zone){first_, end_, f, NULL, full, false}; if (k == n_zones) __atomic_store_n(&n_zones, n_zones + 1, __ATOMIC_RELEASE);
    return &zones[k];
}
static bool open_block(const uint8_t *a) {
    lock_();
    for (int k = 0; k < n_zones; k++) {
        Zone *z = &zones[k]; if (!z->end_ || !z->done) continue;
        const uint8_t *b0 = page_down(z->first_), *f0 = page_down(z->end_ + 4095);
        if (a < b0 || a >= f0) continue;
        size_t j = (a - b0) / BLOCK; const uint8_t *b = b0 + j * BLOCK, *f = b + BLOCK < f0 ? b + BLOCK : f0;
        if (!(z->done[j >> 3] >> (j & 7) & 1)) { Scan x = {z, b, f}; on_stack(search_here, &x, stack_ + sizeof stack_); z->done[j >> 3] |= 1 << (j & 7); }
        bool fine = !syscall(SYS_mprotect, b, f - b, PROT_READ | PROT_EXEC);
        release(); return fine;
    }
    release(); return false;
}
static const uint8_t *last_i, *last_f;  // the range where the last missing instruction was: nothing more to do there
static void suspect(const uint8_t *g) {  // with the lock held, on ponte's stack: at g there is an instruction this processor lacks
    if ((g >= last_i && g < last_f) || !op_sweep) return;
    Zone *z = NULL; for (int k = 0; k < n_zones && !z; k++) if (g >= zones[k].first_ && g < zones[k].end_) z = &zones[k];
    if (z && !z->full) {
        z->full = true; const uint8_t *b0 = page_down(z->first_);
        if (!z->done) search_zone(z, z->first_, z->end_);
        else for (size_t j = 0; b0 + j * BLOCK < z->end_; j++) if (z->done[j >> 3] >> (j & 7) & 1) search_zone(z, b0 + j * BLOCK, b0 + (j + 1) * BLOCK);
    }
    Mapping m;
    if (!z && mapping_of((uintptr_t)g, &m)) {  // ld.so did not load it: a Windows program under Wine, or code written at run time (then only the surroundings)
        uint64_t i = m.i, f = m.f, c = (uintptr_t)g & ~(uint64_t)(BLOCK - 1);
        if (m.w) { if (i < c) i = c; if (f > c + BLOCK) f = c + BLOCK; }
        if ((z = new_zone((uint8_t *)i, (uint8_t *)f, (Functions){0}, true))) search_zone(z, z->first_, z->end_);
    }
    if (z) { last_i = z->first_; last_f = z->end_; }
}
static void sweep(const struct dl_phdr_info *m, bool searched, bool full) {
    Functions fn = {0}; for (int k = 0; k < m->dlpi_phnum; k++) if (m->dlpi_phdr[k].p_type == PT_GNU_EH_FRAME) fn = functions_of((const uint8_t *)m->dlpi_addr + m->dlpi_phdr[k].p_vaddr, m->dlpi_phdr[k].p_memsz);
    for (int k = 0; k < m->dlpi_phnum; k++) {
        const ElfW(Phdr) *h = &m->dlpi_phdr[k]; if (h->p_type != PT_LOAD || !(h->p_flags & PF_X)) continue;
        const uint8_t *first_ = (const uint8_t *)m->dlpi_addr + h->p_vaddr, *end_ = first_ + h->p_filesz, *b0 = page_down(first_), *f0 = page_down(end_ + 4095);
        unsigned long q = lock_quiet();
        Zone *z = new_zone(first_, end_, fn, full), alone = {first_, end_, fn, NULL, full, true};
        if (z) z->module_ = true;
        if (searched && z && f0 - b0 > (full ? 4 : 32) * BLOCK && !(h->p_flags & PF_W)) z->done = get((f0 - b0) / BLOCK / 8 + 1);
        if (z && z->done && syscall(SYS_mprotect, b0, f0 - b0, PROT_READ)) { z->done = NULL; syscall(SYS_mprotect, b0, f0 - b0, PROT_READ | PROT_EXEC); }  // refused (sealed memory): search it all now
        if (searched && !(z && z->done)) search_zone(z ? z : &alone, first_, end_);
        release_quiet(q);
    }
}
// ponte's own handler runs code of these, so nothing is patched in them. They choose their routines by CPUID, and are told the truth
static bool untouchable(const char *c) {
    const char *b = strrchr(c, '/'); b = b ? b + 1 : c;
    static const char *const n[] = {"ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so", "libponte_v3", "linux-vdso"};
    for (unsigned k = 0; k < sizeof n / sizeof *n; k++) if (!strncmp(b, n[k], strlen(n[k]))) return true;
    return false;
}
static uint32_t name_hash(const char *c) { uint32_t h = 5381; while (c && *c) h = h * 33 ^ (uint8_t)*c++; return h; }
static int find_loaded(const struct dl_phdr_info *m) { for (int k = 0; k < n_loaded; k++) if (loaded[k].ph == m->dlpi_phdr && loaded[k].base == m->dlpi_addr && loaded[k].name_ == name_hash(m->dlpi_name)) return k; return -1; }
static int still_there(struct dl_phdr_info *m, size_t t, void *d) { (void)t; (void)d; int k = find_loaded(m); if (k >= 0) loaded[k].alive = true; return 0; }
static void forget_unloaded(void) {  // another library may come to the same addresses: whatever we know about the old one would be wrong there
    for (int k = 0; k < n_loaded; k++) loaded[k].alive = false;
    dl_iterate_phdr(still_there, NULL);
    unsigned long q = lock_quiet();
    for (int k = 0; k < n_loaded; k++) {
        if (!loaded[k].ph || loaded[k].alive) continue;
        forget_patches(loaded[k].i, loaded[k].f);
        for (int j = 0; j < n_zones; j++) if ((uintptr_t)zones[j].first_ >= loaded[k].i && (uintptr_t)zones[j].first_ < loaded[k].f) zones[j] = (Zone){0};
        loaded[k].ph = NULL; loaded[k].i = loaded[k].f = 0;
    }
    last_i = last_f = NULL; memset(memo, 0, sizeof memo);
    release_quiet(q);
}
static int module_(struct dl_phdr_info *m, size_t t, void *d) {  // ld.so calls this for each module, one thread at a time
    static unsigned long long unloaded; (void)d;
    if (t >= offsetof(struct dl_phdr_info, dlpi_subs) + sizeof m->dlpi_subs && m->dlpi_subs != unloaded) { unloaded = m->dlpi_subs; forget_unloaded(); }
    if (find_loaded(m) >= 0) return 0;
    const char *c = m->dlpi_name; char exe[4096]; bool lib = c && *c;
    if (!lib) { if (n_loaded) return 0; long n = readlink("/proc/self/exe", exe, sizeof exe - 1); if (n <= 0) return 0; exe[n] = 0; c = exe; }
    uint64_t i = ~0ull, f = 0; int k = 0;
    for (int j = 0; j < m->dlpi_phnum; j++) if (m->dlpi_phdr[j].p_type == PT_LOAD) { uint64_t v = m->dlpi_addr + m->dlpi_phdr[j].p_vaddr; if (v < i) i = v; if (v + m->dlpi_phdr[j].p_memsz > f) f = v + m->dlpi_phdr[j].p_memsz; }
    while (k < n_loaded && loaded[k].ph) k++;
    if (k < (int)(sizeof loaded / sizeof *loaded)) {
        loaded[k].base = m->dlpi_addr; loaded[k].i = i; loaded[k].f = f; loaded[k].name_ = name_hash(m->dlpi_name); loaded[k].lib = lib; loaded[k].ph = m->dlpi_phdr;
        if (k == n_loaded) n_loaded++;
    }
    sweep(m, op_sweep && !untouchable(c), op_sweep == 2 || !lib || !from_system(c) || untouchable(c));
    return 0;
}
// For glibc the caller of dlopen is now ponte. The folders that the real caller lists for its own libraries (RUNPATH), and its $ORIGIN, are tried here,
// before the system's, as glibc would
static int dlclose_real(void *h) { static int (*r)(void *); if (!r) r = dlsym(RTLD_NEXT, "dlclose"); return r(h); }
__attribute__((visibility("default"))) void *dlopen(const char *f, int fl) {
    static void *(*real)(const char *, int); if (!real) real = dlsym(RTLD_NEXT, "dlopen");
    void *who = __builtin_return_address(0), *l, *h = NULL; Dl_info d; Dl_serinfo c, *q; char p[4096];
    if (f && *f && dladdr1(who, &d, &l, RTLD_DL_LINKMAP) && l) {
        if (!strchr(f, '/')) {
            if ((h = real(f, (fl & ~RTLD_GLOBAL) | RTLD_NOLOAD))) { dlclose_real(h); h = NULL; }   // loaded already: the ordinary way finds it by name
            else if (!dlinfo(l, RTLD_DI_SERINFOSIZE, &c) && (q = malloc(c.dls_size))) {
                if (!dlinfo(l, RTLD_DI_SERINFOSIZE, q) && !dlinfo(l, RTLD_DI_SERINFO, q))
                    for (unsigned k = 0; k < q->dls_cnt && !h; k++) {
                        const char *n = q->dls_serpath[k].dls_name; if (!strcmp(n, "/lib") || !strcmp(n, "/lib64") || !strcmp(n, "/usr/lib") || !strcmp(n, "/usr/lib64")) continue;
                        if (snprintf(p, sizeof p, "%s/%s", n, f) < (int)sizeof p && !access(p, F_OK)) h = real(p, fl);
                    }
                free(q);
            }
        } else if (!strncmp(f, "$ORIGIN/", 8) && !dlinfo(l, RTLD_DI_ORIGIN, p) && strlen(p) + strlen(f) < sizeof p) { strcat(p, f + 7); h = real(p, fl); }
    }
    if (!h) h = real(f, fl);
    if (h && ready_one) dl_iterate_phdr(module_, NULL);
    return h;
}
// A program that makes code executable by itself (hooking libraries do) would open blocks that were not searched yet
__attribute__((visibility("default"))) int mprotect(void *a, size_t n, int prot) {
    const uint8_t *i = a, *f = i + n;
    if (ready_one && prot & PROT_EXEC && n_zones) {
        unsigned long q = lock_quiet();
        for (int k = 0; k < n_zones; k++) {
            Zone *z = &zones[k]; if (!z->end_ || f <= z->first_ || i >= z->end_) continue;
            // Code written at run time, made executable again: a JIT that reuses its buffer has put other instructions here. Nothing faults for an
            // LZCNT or a TZCNT, and suspect() would not look again (the range is the one it recorded last, and the zone is already full).
            // Searching once more is enough and changes nothing else: what was found before either still stands, and its f3 is gone, so the search
            // steps over it, or the program wrote over it, and then intact() already refuses the record. Dropping the records here instead would
            // orphan the marks that are still in place, and each of those is an instruction that no longer faults into anything.
            if (!z->module_) { search_zone(z, i, f); continue; }
            if (!z->done) continue;
            const uint8_t *b0 = page_down(z->first_);
            for (size_t j = i > b0 ? (i - b0) / BLOCK : 0; b0 + j * BLOCK < f && b0 + j * BLOCK < z->end_; j++)
                if (!(z->done[j >> 3] >> (j & 7) & 1)) { const uint8_t *e = page_down(z->end_ + 4095), *x = b0 + (j + 1) * BLOCK; search_zone(z, b0 + j * BLOCK, x); z->done[j >> 3] |= 1 << (j & 7); syscall(SYS_mprotect, b0 + j * BLOCK, (x < e ? x : e) - (b0 + j * BLOCK), PROT_READ | PROT_EXEC); }
        }
        release_quiet(q);
    }
    return syscall(SYS_mprotect, a, n, prot);
}
// Code that ld.so did not load (a Windows library under Wine) is unmapped or replaced: what we know about it would be wrong for what comes next
static void gone(void *a, size_t n) {
    uint64_t i = (uintptr_t)a, f = i + n;
    if (ready_one && n_zones) {
        unsigned long q = lock_quiet(); bool any = false;
        for (int k = 0; k < n_zones; k++) if (zones[k].end_ && !zones[k].module_ && (uintptr_t)zones[k].first_ < f && (uintptr_t)zones[k].end_ > i) { zones[k] = (Zone){0}; any = true; }
        if (any) { forget_patches(i, f); last_i = last_f = NULL; memset(memo, 0, sizeof memo); }
        release_quiet(q);
    }
}
#define OUT __attribute__((visibility("default")))
OUT int munmap(void *a, size_t n) { gone(a, n); return syscall(SYS_munmap, a, n); }
OUT void *mmap(void *a, size_t n, int prot, int fl, int fd, off_t o) { if (fl & MAP_FIXED) gone(a, n); return (void *)syscall(SYS_mmap, a, n, prot, fl, fd, o); }
OUT void *mmap64(void *a, size_t n, int prot, int fl, int fd, off_t o) { return mmap(a, n, prot, fl, fd, o); }
__attribute__((visibility("default"))) int dlclose(void *h) {
    static int (*real)(void *); if (!real) real = dlsym(RTLD_NEXT, "dlclose");
    int r = real(h); if (ready_one) dl_iterate_phdr(module_, NULL);
    return r;
}

// ---------------------------------------------------------------- sampling profile (PONTE_PROFILE=on)
static long outside, in_routine; static bool op_profile;
static void sample(int s, siginfo_t *si, void *v) {
    (void)s; (void)si; uint64_t pc = ((ucontext_t *)v)->uc_mcontext.gregs[REG_RIP];
    if (area.st_) { in_routine++; return; }
    Trace *t = (Trace *)trace_of(pc); if (t) t->samples++; else outside++;
}
static void show_profile(void) {
    long tot = outside + in_routine; for (int k = 0; k < n_traces; k++) tot += traces[k]->samples;
    dprintf(2, "profile: %ld samples, %ld outside translations, %ld in the C routine\n", tot, outside, in_routine);
    for (int v = 0; v < 12; v++) {
        Trace *m = NULL; for (int k = 0; k < n_traces; k++) if (!m || traces[k]->samples > m->samples) m = traces[k];
        if (!m || !m->samples) break;
        Dl_info d; const char *n = "?"; uint64_t b = 0; if (dladdr(m->guest, &d)) { n = strrchr(d.dli_fname, '/') ? strrchr(d.dli_fname, '/') + 1 : d.dli_fname; b = (uintptr_t)d.dli_fbase; }
        dprintf(2, "  %5.1f%%  %s+0x%lx  %d instructions, %ld bytes, %d borrowed%s\n", 100.0 * m->samples / tot, n, (uintptr_t)m->guest - b, m->n, (long)(m->host_end - m->host), m->n_x, m->loop_ ? ", loop" : "");
        m->samples = 0;
    }
}

// ---------------------------------------------------------------- child programs
// ld.so would refuse a child marked "x86 ISA needed: v3" before ponte could get in: it goes through the launcher.
static char launcher[4096];
static bool needs_v3(const char *c) {
    int fd = open(c, O_RDONLY | O_CLOEXEC); if (fd < 0) return false;
    ElfW(Ehdr) h; bool yes = false;
    if (pread(fd, &h, sizeof h, 0) == sizeof h && !memcmp(h.e_ident, ELFMAG, SELFMAG) && h.e_ident[EI_CLASS] == ELFCLASS64 && h.e_machine == EM_X86_64)
        for (int k = 0; k < h.e_phnum && !yes; k++) {
            ElfW(Phdr) f; uint32_t n[256]; if (pread(fd, &f, sizeof f, h.e_phoff + k * h.e_phentsize) != sizeof f) break;
            if (f.p_type != PT_GNU_PROPERTY || f.p_filesz > sizeof n || pread(fd, n, f.p_filesz, f.p_offset) != (ssize_t)f.p_filesz) continue;
            for (unsigned j = 4; j + 2 < f.p_filesz / 4; j += 2 + ((n[j + 1] + 7) / 8) * 2) if (n[j] == 0xc0008002 && (n[j + 2] & 0xc)) yes = true;
        }
    close(fd); return yes;
}
static const char *no_path(const char *f, char *b, size_t t) {
    if (strchr(f, '/')) return f;
    const char *p = getenv("PATH"); if (!p) p = "/usr/bin:/bin";
    while (*p) { const char *q = strchrnul(p, ':'); if (snprintf(b, t, "%.*s/%s", (int)(q - p), p, f) < (int)t && !access(b, X_OK)) return b; p = *q ? q + 1 : q; }
    return f;
}
static char **divert(const char **c, char *const *a, char *b, size_t t, bool lookup, char **v, int max) {
    const char *r = lookup ? no_path(*c, b, t) : *c;
    if (!ready_one || !*launcher || !needs_v3(r)) return NULL;
    int n = 0; while (a[n]) n++;
    if (n + 5 > max) return NULL;
    v[0] = launcher; v[1] = "--arg0"; v[2] = a[0] ? a[0] : (char *)r; v[3] = "--"; v[4] = (char *)r;
    for (int k = 1; k < n; k++) v[4 + k] = a[k];
    v[4 + (n ? n : 1)] = NULL; *c = launcher; return v;
}
#pragma GCC visibility push(default)
#define SWAP(lookup) char _b[4096]; char *_v[4096]; const char *_c = c; char **_n = divert(&_c, a, _b, sizeof _b, lookup, _v, 4096); if (_n) a = _n;
int execve(const char *c, char *const *a, char *const *e) { static int (*r)(const char *, char *const *, char *const *); if (!r) r = dlsym(RTLD_NEXT, "execve"); SWAP(false) return r(_c, a, e); }
int execv(const char *c, char *const *a) { return execve(c, a, environ); }
int execvpe(const char *c, char *const *a, char *const *e) { static int (*r)(const char *, char *const *, char *const *); if (!r) r = dlsym(RTLD_NEXT, "execvpe"); SWAP(true) return r(_c, a, e); }
int execvp(const char *c, char *const *a) { return execvpe(c, a, environ); }
#define LIST char *a[1024]; int n = 0; va_list l; va_start(l, p); a[n++] = (char *)p; while (n < 1023 && a[n - 1] && (a[n] = va_arg(l, char *))) n++; a[n] = NULL;
int execl(const char *c, const char *p, ...) { LIST va_end(l); return execve(c, a, environ); }
int execlp(const char *c, const char *p, ...) { LIST va_end(l); return execvpe(c, a, environ); }
int execle(const char *c, const char *p, ...) { LIST char *const *e = va_arg(l, char *const *); va_end(l); return execve(c, a, e); }
typedef int (*Spawn)(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const *, char *const *);
int posix_spawn(pid_t *p, const char *c, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *t, char *const *a, char *const *e) { static Spawn r; if (!r) r = (Spawn)dlsym(RTLD_NEXT, "posix_spawn"); SWAP(false) return r(p, _c, f, t, a, e); }
int posix_spawnp(pid_t *p, const char *c, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *t, char *const *a, char *const *e) { static Spawn r; if (!r) r = (Spawn)dlsym(RTLD_NEXT, "posix_spawnp"); SWAP(true) return r(p, _c, f, t, a, e); }
#pragma GCC visibility pop

// ---------------------------------------------------------------- start and end
static char **environment;  // the constructor runs before libc sets environ up: use the envp it receives
static const char *var(const char *n) { size_t t = strlen(n); for (char **e = environment; e && *e; e++) if (!strncmp(*e, n, t) && (*e)[t] == '=') return *e + t + 1; return NULL; }
static int option(const char *n, int otherwise) { const char *v = var(n); return !v ? otherwise : !strcmp(v, "off") ? 0 : !strcmp(v, "auto") ? 1 : !strcmp(v, "app") || !strcmp(v, "on") ? 2 : !strcmp(v, "all") ? 3 : otherwise; }
// started by the kernel through ld-ponte-v3.so (loader.c): the startup variables leave here, before the program begins, and children inherit
// nothing; whoever needs ponte goes through the kernel again. Returns true if that was the way in.
static bool restore_environment(char **e) {
    bool yes = false; for (char **p = e; *p; p++) if (!strcmp(*p, "PONTE_STARTUP=1")) yes = true;
    if (!yes) return false;
    char **d = e, **p = e;
    for (; *p; p++) {
        char *v = *p, *c;
        if (!strncmp(v, "PONTE_STARTUP=", 14) || !strncmp(v, "PONTE_SLOT=", 11)) continue;
        if (!strncmp(v, "LD_PRELOAD=", 11) && (c = strstr(v, "/libponte_v3.so"))) { c += 15; if (*c != ':') continue; memmove(v + 11, c + 1, strlen(c + 1) + 1); }
        if (!strncmp(v, "GLIBC_TUNABLES=", 15) && (c = strstr(v, "glibc.cpu.hwcaps=-AVX2,-FMA,"))) { if (c == v + 15) continue; c[-1] = 0; }
        *d++ = v;
    }
    while (d < p) *d++ = NULL;
    return true;
}
// launched by ponte-v3: CPUID interception is already on and a helper answers; this special CPUID dismisses it. The permission that let the helper attach
// (launch.c) ends here too: without this, other processes of the user could go on reading the program's memory
static void dismiss(void) { unsigned a = MAGIC, b, c = 0, d; __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d)); prctl(PR_SET_PTRACER, 0, 0, 0, 0); }
__attribute__((constructor(101))) static void enable(int argc, char **argv, char **envp) {
    (void)argc; (void)argv; environment = envp; bool started_by_kernel = restore_environment(envp);
    // what the processor really has (under the launcher CPUID is intercepted and the helper answers v3 to everyone)
    bool watched = syscall(SYS_arch_prctl, ARCH_GET_CPUID, 0) == 0; unsigned a, bx, c, d, c1;
    if (watched) syscall(SYS_arch_prctl, ARCH_SET_CPUID, 1);
    __cpuid(1, a, bx, c1, d); __cpuid_count(7, 0, a, bx, c, d);
    if (watched) syscall(SYS_arch_prctl, ARCH_SET_CPUID, 0);
    bool usable = (c1 & bit_AVX) && (!(bx & bit_AVX2) || var("PONTE_FORCE"));
    if (!usable) { if (watched) { dismiss(); syscall(SYS_arch_prctl, ARCH_SET_CPUID, 1); } return; }
    find_real();
    op_log = option("PONTE_LOG", 0); op_cpuid = option("PONTE_CPUID", !started_by_kernel); op_sweep = option("PONTE_SWEEP", 1);
    const char *f = var("PONTE_FMA"); cx.fast_fma = f && !strcmp(f, "fast");
    cx.slow_only = option("PONTE_SLOW", 0);  // testing: everything through the C emulator
    cx.le = read_code; cx.save = keep_step;
    cx.area_off = (int32_t)((char *)&area - (char *)__builtin_thread_pointer());
    op_mem = option("PONTE_MEM", 1);  // off: patch through mprotect, the only way QEMU notices
    barrier = !syscall(SYS_membarrier, MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED_SYNC_CORE, 0, 0);
    struct sigaction s = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART}; sigfillset(&s.sa_mask);
    static const int q[] = {SIGILL, SIGSEGV, SIGBUS, SIGFPE};
    for (int k = 0; k < 4; k++) r_sigaction(q[k], &s, &from_app[q[k]]);
    if (started_by_kernel) from_app[SIGSEGV].sa_handler = SIG_DFL;  // that one was loader.c's, not the program's
    unsigned long two = 1ul << (SIGILL - 1) | 1ul << (SIGSEGV - 1); syscall(SYS_rt_sigprocmask, SIG_UNBLOCK, &two, NULL, 8);
    ready_one = true; pthread_atfork(before_fork, after_fork, after_fork);
    Dl_info di; if (!started_by_kernel && dladdr((void *)enable, &di) && di.dli_fname && strlen(di.dli_fname) < sizeof launcher - 16) {
        strcpy(launcher, di.dli_fname); char *b = strrchr(launcher, '/'); if (b) strcpy(b + 1, "ponte-v3"); if (!b || access(launcher, X_OK)) *launcher = 0;
    }
    dl_iterate_phdr(module_, NULL);
    if ((op_profile = option("PONTE_PROFILE", 0))) {
        struct sigaction q = {.sa_sigaction = sample, .sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK}; r_sigaction(SIGPROF, &q, NULL);
        struct itimerval t = {{0, 1000}, {0, 1000}}; setitimer(ITIMER_PROF, &t, NULL);
    }
    if (watched && !started_by_kernel) dismiss();  // the kernel's way has no helper to dismiss
    if (syscall(SYS_arch_prctl, ARCH_SET_CPUID, op_cpuid ? 0 : 1)) op_cpuid = 0;
}
__attribute__((destructor)) static void report(void) {
    if (op_profile) { struct itimerval z = {0}; setitimer(ITIMER_PROF, &z, NULL); show_profile(); }
    if (op_log) dprintf(2, "ponte-v3: %ld traces (%ld bytes), %ld swapped in place, %ld punned jumps, %ld without a jump, %ld lzcnt/tzcnt found (%ld uncertain), %ld cpuid, %ld on the slow path\n",
                        count_.traces, count_.bytes, count_.twins, count_.punned, count_.no_jump, count_.marks, count_.unsure, count_.cpuid, count_.slow_runs);
    if (op_log) for (int v = 0; v < 6; v++) {
        Step *m = NULL; for (Step *q = steps; q; q = q->next_) if (!m || q->times > m->times) m = q;
        if (!m || m->times < 1000) break;
        dprintf(2, "  slow %10ld x  map %d op %02x pp %d W%d L%d at %lx\n", m->times, m->i.opmap, m->i.op, m->i.pp, m->i.W, m->i.L, m->rip); m->times = 0;
    }
}
