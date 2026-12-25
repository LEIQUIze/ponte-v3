// SPDX-FileCopyrightText: 2026 LEIQUIze
// SPDX-License-Identifier: GPL-2.0-or-later
// ponte.bpf.c: the kernel asks "recognise" about every program that is started (binfmt_misc, type B entry, kernel 7.x with CONFIG_BINFMT_MISC_BPF).
// If the executable requires x86-64-v3, "choose" has it started with ld-ponte-v3.so in place of ld.so. Nothing else changes: the kernel itself
// loads the program, with the same arguments, credentials and /proc/self/exe. All other programs go on as always.
// It recognises two marks:
//   - the one the compiler puts in the ELF file (GNU property "x86 ISA needed: x86-64-v3"), the same that makes ld.so refuse the program;
//   - the file attribute user.ponte-v3, for programs that use v3 without carrying the mark (Rust, C++ with -march): it is set by
//     "ponte-v3 --remember program", or by the learning step after the first crash (remember.c).
// clang -O2 -g -target bpf -c ponte.bpf.c -o ponte.bpf.o
#include <linux/bpf.h>
#include <stdbool.h>
#include <stddef.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

struct super_block { __u32 s_dev; } __attribute__((preserve_access_index));
struct inode { struct super_block *i_sb; __u64 i_ino; __s64 i_ctime_sec; __u32 i_ctime_nsec, i_generation; } __attribute__((preserve_access_index));
struct file { struct inode *f_inode; } __attribute__((preserve_access_index));  // declared in full: the kernel checks the types of the functions called here
struct linux_binprm { struct file *file; char buf[256]; } __attribute__((preserve_access_index));
struct binfmt_misc_ops { bool (*match)(struct linux_binprm *); int (*load)(struct linux_binprm *); char name[16]; };
enum bpf_binprm_flags { BPF_BINPRM_LOADER = 16 };
extern int bpf_dynptr_from_file(struct file *file, __u32 flags, struct bpf_dynptr *ptr__uninit) __ksym;
extern int bpf_dynptr_file_discard(struct bpf_dynptr *dynptr) __ksym;
extern int bpf_get_file_xattr(struct file *file, const char *name__str, struct bpf_dynptr *value_p) __ksym;
extern int bpf_binprm_select_interp(struct linux_binprm *bprm, const char *name, size_t name__sz) __ksym;
extern int bpf_binprm_set_flags(struct linux_binprm *bprm, enum bpf_binprm_flags flags) __ksym;

struct segment { __u32 kind, marks; __u64 pos, vaddr, paddr, file_size, mem_size, align_up; };
enum { PT_GNU_PROPERTY = 0x6474e553, ISA_NEEDED = 0xc0008002, V3 = 4, V4 = 8 };

struct { __uint(type, BPF_MAP_TYPE_ARRAY); __uint(max_entries, 1); __type(key, __u32); __type(value, char[8]); } val_ SEC(".maps");
// the verdict for each file, so the disk is read only the first time. Changing the contents or the mark changes ctime, and the key with it
struct file_key { __u64 ino; __s64 seg; __u32 nseg, disk, generation, zero; };
struct { __uint(type, BPF_MAP_TYPE_LRU_HASH); __uint(max_entries, 4096); __type(key, struct file_key); __type(value, __u32); } seen SEC(".maps");

// the GNU note: name size, data size, type 5, "GNU\0"; then properties (type, size, value), aligned to 8
static __always_inline bool note_needs_v3(struct bpf_dynptr *d, __u32 pos, bool *sure) {
    __u32 n[4]; if (bpf_dynptr_read(n, sizeof n, d, pos, 0)) { *sure = false; return false; }
    if (n[0] != 4 || n[2] != 5 || n[3] != 0x00554e47) return false;
    __u32 p = pos + 16, end_ = p + n[1];
    for (int i = 0; i < 8 && p + 12 <= end_; i++) {
        __u32 v[3]; if (bpf_dynptr_read(v, sizeof v, d, p, 0)) { *sure = false; return false; }
        if (v[0] == ISA_NEEDED) return (v[2] & V3) && !(v[2] & V4);  // ponte does not do v4 (AVX-512): ld.so refuses it with its own message
        if (v[1] > 4096) return false;
        p += 8 + ((v[1] + 7) & ~7u);
    }
    return false;
}

SEC("struct_ops.s/match")
bool BPF_PROG(recognise, struct linux_binprm *b) {
    // the start of the file is already in buf: anything that is not an x86-64 ELF leaves here, without reading at all
    if (b->buf[0] != 0x7f || b->buf[1] != 'E' || b->buf[2] != 'L' || b->buf[3] != 'F' || b->buf[4] != 2 || b->buf[18] != 62 || b->buf[19] != 0 || b->buf[54] != 56) return false;
    struct inode *f = b->file->f_inode; struct file_key a = {f->i_ino, f->i_ctime_sec, f->i_ctime_nsec, f->i_sb->s_dev, f->i_generation, 0};
    __u32 *v = bpf_map_lookup_elem(&seen, &a), new_; if (v) return *v;
    __u32 n = (__u8)b->buf[56], tab = (__u8)b->buf[32] | (__u8)b->buf[33] << 8; bool yes = false, sure = true;
    struct bpf_dynptr d; if (bpf_dynptr_from_file(b->file, 0, &d)) { bpf_dynptr_file_discard(&d); return false; }
    for (__u32 i = 0; i < 24 && i < n; i++) {
        struct segment s; if (bpf_dynptr_read(&s, sizeof s, &d, tab + i * sizeof s, 0)) { sure = false; break; }  // a read error may be temporary
        if (s.kind == PT_GNU_PROPERTY) { yes = note_needs_v3(&d, s.pos, &sure); break; }
    }
    bpf_dynptr_file_discard(&d);
    if (!yes) {
        __u32 k = 0; char *v = bpf_map_lookup_elem(&val_, &k); struct bpf_dynptr x;
        if (v) { bpf_dynptr_from_mem(v, 8, 0, &x); if (bpf_get_file_xattr(b->file, "user.ponte-v3", &x) > 0) yes = true; }
    }
    new_ = yes; if (sure || yes) bpf_map_update_elem(&seen, &a, &new_, BPF_ANY); return yes;
}

SEC("struct_ops.s/load")
int BPF_PROG(choose, struct linux_binprm *b) {
    // the loader was opened once, at registration (kernel.sh), so this also works inside sandboxes where its path does not exist. There, with
    // the library out of reach, it hands the program to the ordinary ld.so, which gives its usual message
    char name_[] = "ld"; int r = bpf_binprm_select_interp(b, name_, sizeof name_);
    return r ? r : bpf_binprm_set_flags(b, BPF_BINPRM_LOADER);
}

SEC(".struct_ops.link")
struct binfmt_misc_ops ponte_v3 = {.match = (void *)recognise, .load = (void *)choose, .name = "ponte_v3"};
char _license[] SEC("license") = "GPL";
