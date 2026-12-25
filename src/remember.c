// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-3.0-or-later
// remember.c: which programs the kernel should start through ponte, besides those that carry the compiler's x86-64-v3 mark.
//   ponte-v3 --remember program...    sets the mark (file attribute user.ponte-v3; the program's contents do not change)
//   ponte-v3 --forget program...      removes the mark
//   ponte-v3 --learn [core...]        looks at recent crashes (systemd-coredump): if the missing instruction is IN THE PROGRAM and ponte can do it,
//                                     remembers the program and notifies. The session's ponte-v3-learn.path calls this right after a crash
#define _GNU_SOURCE
#include "ponte.h"
#include <dirent.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

#define ATTRIBUTE "user.ponte-v3"
#define CRASH_DIR "/var/lib/systemd/coredump"

static const char *usable(const char *f) {  // NULL if the kernel can start it through ponte
    unsigned char b[4096]; int fd = open(f, O_RDONLY | O_CLOEXEC); if (fd < 0) return strerror(errno);
    ssize_t n = pread(fd, b, sizeof b, 0); close(fd); const Elf64_Ehdr *h = (void *)b;
    if (n >= 2 && b[0] == '#' && b[1] == '!') return "is a script; remember the program that runs it, or use: ponte-v3 script";
    if (n < (ssize_t)sizeof *h || memcmp(b, ELFMAG, SELFMAG) || h->e_ident[EI_CLASS] != ELFCLASS64 || h->e_machine != EM_X86_64) return "is not a 64-bit x86 program";
    const Elf64_Phdr *p = (void *)(b + h->e_phoff);
    for (int i = 0; i < h->e_phnum && h->e_phoff + (i + 1) * sizeof *p <= (size_t)n; i++) if (p[i].p_type == PT_INTERP) return NULL;
    return "is static (no ld.so): ponte has no way into it";
}
static int remember(const char *f) {
    char c[PATH_MAX]; if (!realpath(f, c)) { fprintf(stderr, "ponte-v3: %s: %s\n", f, strerror(errno)); return 1; }
    const char *m = usable(c); if (m) { fprintf(stderr, "ponte-v3: %s %s\n", c, m); return 1; }
    if (!setxattr(c, ATTRIBUTE, "1", 1, 0)) return 0;
    if (errno == EACCES || errno == EPERM) fprintf(stderr, "ponte-v3: %s belongs to someone else. Run: sudo ponte-v3 --remember '%s'\n", c, c);
    else if (errno == ENOTSUP) fprintf(stderr, "ponte-v3: the disk holding %s does not store attributes. Start it with: ponte-v3 '%s'\n", c, c);
    else fprintf(stderr, "ponte-v3: %s: %s\n", c, strerror(errno));
    return 1;
}
static int forget(const char *f) { if (!removexattr(f, ATTRIBUTE) || errno == ENODATA) return 0; fprintf(stderr, "ponte-v3: %s: %s\n", f, strerror(errno)); return 1; }

static void notify(const char *text_) {
    puts(text_); fflush(stdout); pid_t p = fork();
    if (!p) { int n = open("/dev/null", O_WRONLY); dup2(n, 2); execlp("notify-send", "notify-send", "-a", "Ponte v3", "-i", "cpu", "Ponte v3", text_, (char *)NULL); _exit(127); }
    if (p > 0) waitpid(p, NULL, 0);
}
static bool field(const char *core, const char *name_, char *v, size_t t) { char a[64]; snprintf(a, sizeof a, "user.coredump.%s", name_); ssize_t n = getxattr(core, a, v, t - 1); if (n < 0) return false; v[n] = 0; return true; }

// the notes (registers and file map) are at the start of the core: decompressing that part is enough
static unsigned char *start_(const char *core, size_t *n) {
    int p[2]; if (pipe2(p, O_CLOEXEC)) return NULL;
    pid_t f = fork(); if (f < 0) return NULL;
    if (!f) { dup2(p[1], 1); int z = open("/dev/null", O_WRONLY); dup2(z, 2); if (strstr(core, ".zst")) execlp("zstd", "zstd", "-dcq", "--", core, (char *)NULL); else execlp("cat", "cat", "--", core, (char *)NULL); _exit(127); }
    close(p[1]); size_t cap = 4 << 20; unsigned char *b = malloc(cap); ssize_t k; *n = 0;
    while (b && *n < cap && (k = read(p[0], b + *n, cap - *n)) > 0) *n += k;
    close(p[0]); waitpid(f, NULL, 0); return b;
}
// the instruction that failed: in which file and at what position in it
static bool where(const unsigned char *b, size_t n, char *file_, size_t t, uint64_t *pos) {
    const Elf64_Ehdr *h = (void *)b; if (n < sizeof *h || memcmp(b, ELFMAG, SELFMAG) || h->e_type != ET_CORE) return false;
    uint64_t rip = 0;
    for (int back = 0; back < 2; back++)
        for (int i = 0; i < h->e_phnum && h->e_phoff + (i + 1) * sizeof(Elf64_Phdr) <= n; i++) {
            const Elf64_Phdr *p = (void *)(b + h->e_phoff + i * sizeof *p); if (p->p_type != PT_NOTE) continue;
            for (uint64_t o = p->p_offset; o + 12 <= p->p_offset + p->p_filesz && o + 12 <= n;) {
                const Elf64_Nhdr *t0 = (void *)(b + o); uint64_t d = o + 12 + ((t0->n_namesz + 3) & ~3u), next_ = d + ((t0->n_descsz + 3) & ~3u); if (next_ > n) break;
                if (!back && !rip && t0->n_type == NT_PRSTATUS && t0->n_descsz >= 248) memcpy(&rip, b + d + 240, 8);  // pr_reg starts at 112; rip is the 17th
                if (back && t0->n_type == NT_FILE && t0->n_descsz >= 16) {
                    const uint64_t *v = (void *)(b + d); uint64_t c = v[0], pag = v[1]; if (c > 100000 || 16 + c * 24 > t0->n_descsz) return false;
                    const char *name_ = (const char *)(v + 2 + 3 * c), *end_ = (const char *)(b + d + t0->n_descsz);
                    for (uint64_t j = 0; j < c && name_ < end_; j++, name_ += strnlen(name_, end_ - name_) + 1)
                        if (rip >= v[2 + 3 * j] && rip < v[3 + 3 * j]) { snprintf(file_, t, "%.*s", (int)strnlen(name_, end_ - name_), name_); *pos = rip - v[2 + 3 * j] + v[4 + 3 * j] * pag; return true; }
                }
                o = next_;
            }
        }
    return false;
}
static int learn(const char *core) {
    char s[32], exe[PATH_MAX], file_[PATH_MAX], m[PATH_MAX + 300]; uint64_t pos; size_t n; unsigned char c[15]; Insn i;
    if (!field(core, "signal", s, sizeof s) || strcmp(s, "4") || !field(core, "exe", exe, sizeof exe)) return 0;
    if (getxattr(exe, ATTRIBUTE, s, sizeof s) > 0) return 0;  // already remembered: the crash has another cause
    unsigned char *b = start_(core, &n); bool found = b && where(b, n, file_, sizeof file_, &pos); free(b); if (!found) return 0;
    int fd = open(file_, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    ssize_t k = pread(fd, c, sizeof c, pos); close(fd);
    if (k < 4 || !decode(c, k, &i) || !is_v3(&i)) return 0;  // an instruction ponte does not do (AVX-512, AES...) or garbage: nothing to promise
    const char *name_ = strrchr(exe, '/'); name_ = name_ ? name_ + 1 : exe;
    if (strcmp(file_, exe)) {  // the instruction is in a library: the program itself is native and stays that way
        const char *l = strrchr(file_, '/'); snprintf(m, sizeof m, "%s crashed because the library %s uses instructions this processor lacks. To use it anyway, start it with: ponte-v3 %s", name_, l ? l + 1 : file_, name_); notify(m); return 0;
    }
    if (remember(exe)) { snprintf(m, sizeof m, "%s uses instructions this processor lacks. To let ponte handle it, run: sudo ponte-v3 --remember '%s'", name_, exe); notify(m); return 0; }
    snprintf(m, sizeof m, "%s uses instructions this processor lacks. The translation is ready: just start it again.", name_); notify(m); return 1;
}
static int learn_recent(void) {
    char f[PATH_MAX], v[32], path_[PATH_MAX]; const char *e = getenv("XDG_STATE_HOME"), *h = getenv("HOME"); if (!h) return 1;
    if (e && *e) snprintf(f, sizeof f, "%s/ponte-v3", e); else snprintf(f, sizeof f, "%s/.local/state/ponte-v3", h);
    char *b = strrchr(f, '/'); *b = 0; mkdir(f, 0700); *b = '/';
    struct stat s; time_t since = time(NULL) - 120; if (!stat(f, &s) && s.st_mtime > since) since = s.st_mtime;
    int fd = open(f, O_WRONLY | O_CREAT | O_CLOEXEC, 0600); if (fd >= 0) { futimens(fd, NULL); close(fd); }
    DIR *d = opendir(CRASH_DIR); if (!d) return 0;
    for (struct dirent *q; (q = readdir(d));) {
        if (strncmp(q->d_name, "core.", 5)) continue;
        snprintf(path_, sizeof path_, CRASH_DIR "/%s", q->d_name); if (stat(path_, &s) || s.st_mtime < since) continue;
        if (field(path_, "uid", v, sizeof v) && (uid_t)atoi(v) == getuid()) learn(path_);
    }
    closedir(d); return 0;
}
int verdicts(int n, char **a) {  // returns -1 if the option is not one of ours
    int r = 0; if (n < 2) return -1;
    if (!strcmp(a[1], "--remember") && n > 2) { for (int i = 2; i < n; i++) { int x = remember(a[i]); if (!x) printf("remembered: %s starts through ponte\n", a[i]); r |= x; } return r; }
    if (!strcmp(a[1], "--forget") && n > 2) { for (int i = 2; i < n; i++) r |= forget(a[i]); return r; }
    if (!strcmp(a[1], "--learn")) { if (n == 2) return learn_recent(); for (int i = 2; i < n; i++) learn(a[i]); return 0; }
    if (!strcmp(a[1], "--status")) { execl(LIBDIR "/kernel", "kernel", "status", (char *)NULL); perror(LIBDIR "/kernel"); return 1; }
    return -1;
}
