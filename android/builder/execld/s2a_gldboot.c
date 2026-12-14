/* libs2a_gldboot.so — bionic trampoline that starts the guest's glibc loader without execve (Android W^X).
 *
 * The app ships native code uncompressed inside the APK (useLegacyPackaging=false, #1482), so there is no
 * extracted file to execve; the system linker can still run an executable straight out of the APK:
 *     /system/bin/linker64 <sourceDir>!/lib/arm64-v8a/libs2a_gldboot.so <glibc ld.so> [ld.so args…]
 * glibc's ld.so cannot be started that way itself (vivo 12-05 T7: "Could not find a PHDR"): the kernel's
 * auxiliary vector describes linker64, not ld.so. This program maps ld.so (a static PIE, normally
 * files/rootfs/usr/lib/aarch64-linux-gnu/ld-linux-aarch64.so.1 — the data directory may be mapped
 * executable, only execve of it is refused), builds a fresh process stack whose auxv describes ld.so as
 * the main program (AT_PHDR / AT_PHNUM / AT_ENTRY of ld.so, AT_BASE 0), and jumps to its entry. ld.so then
 * runs exactly as `ld.so [args…]` would after a real execve.
 *
 * argv seen by ld.so = argv[1..] of this program (argv[1] = the ld.so path). envp is passed through, except that
 * S2A_GLD_PRELOAD / S2A_GLD_LIBPATH become LD_PRELOAD / LD_LIBRARY_PATH: linker64 honours the real names while it
 * links this program, so they must not name glibc libraries until ld.so takes over (libs2a_execld.c renames them
 * on the way in; vivo 12-06 T9: "libc.so has bad ELF magic"). Any real LD_PRELOAD / LD_LIBRARY_PATH reaching here
 * belonged to linker64 and is dropped.
 * S2A_GLD_SETSID=1 (set by the app only on the top process it starts, pack/GlibcProcess.java): call setsid() before
 * the jump, so the whole guest tree shares one process group whose id is this pid and the app can cancel it with
 * kill(-pid). The variable is consumed here, never passed on: children re-enter this trampoline through the execve
 * shim and must stay in the group.
 * Exit codes before the jump: 127 = cannot open / map ld.so, 126 = not a loadable AArch64 ELF.
 */
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <unistd.h>

extern char **environ;

#define STACK_SIZE (8u << 20)

static _Noreturn void fail(int code, const char *what, const char *path) {
    dprintf(2, "s2a_gldboot: %s: %s (%s)\n", what, path, strerror(errno));
    _exit(code);
}

/* Map every PT_LOAD of a static PIE at one random base; returns the base. */
static uintptr_t map_elf(int fd, const Elf64_Ehdr *eh, const Elf64_Phdr *ph, const char *path) {
    long pg = sysconf(_SC_PAGESIZE);
    uintptr_t lo = UINTPTR_MAX, hi = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        uintptr_t s = ph[i].p_vaddr & ~(uintptr_t)(pg - 1), e = ph[i].p_vaddr + ph[i].p_memsz;
        if (s < lo) lo = s;
        if (e > hi) hi = e;
    }
    if (lo == UINTPTR_MAX) { errno = ENOEXEC; fail(126, "no PT_LOAD", path); }
    size_t span = (hi - lo + pg - 1) & ~(size_t)(pg - 1);
    uint8_t *res = mmap(NULL, span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (res == MAP_FAILED) fail(127, "reserve", path);
    uintptr_t base = (uintptr_t)res - lo;
    for (int i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr *p = &ph[i];
        if (p->p_type != PT_LOAD) continue;
        int prot = (p->p_flags & PF_R ? PROT_READ : 0) | (p->p_flags & PF_W ? PROT_WRITE : 0) | (p->p_flags & PF_X ? PROT_EXEC : 0);
        uintptr_t seg = (base + p->p_vaddr) & ~(uintptr_t)(pg - 1);
        uintptr_t off = p->p_offset & ~(uintptr_t)(pg - 1);
        uintptr_t fend = base + p->p_vaddr + p->p_filesz, mend = base + p->p_vaddr + p->p_memsz;
        if (p->p_filesz) {
            size_t len = fend - seg;
            /* map writable first when the segment has bss sharing its last file page, so the tail can be zeroed */
            if (mmap((void *)seg, len, prot | (p->p_memsz > p->p_filesz ? PROT_WRITE : 0), MAP_PRIVATE | MAP_FIXED, fd, (off_t)off) == MAP_FAILED)
                fail(127, "map segment", path);
        }
        if (p->p_memsz > p->p_filesz) {
            uintptr_t zpage = (fend + pg - 1) & ~(uintptr_t)(pg - 1);
            if (p->p_filesz && fend < zpage) memset((void *)fend, 0, zpage - fend);
            if (p->p_filesz && !(prot & PROT_WRITE)) mprotect((void *)seg, zpage - seg, prot);
            if (mend > zpage && mmap((void *)zpage, mend - zpage, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0) == MAP_FAILED)
                fail(127, "map bss", path);
        }
    }
    return base;
}

int main(int argc, char **argv) {
    if (argc < 2) { dprintf(2, "usage: linker64 <apk>!/lib/arm64-v8a/libs2a_gldboot.so <glibc ld.so> [args…]\n"); return 2; }
    const char *path = argv[1];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) fail(127, "open", path);
    Elf64_Ehdr eh;
    if (pread(fd, &eh, sizeof eh, 0) != (ssize_t)sizeof eh || memcmp(eh.e_ident, ELFMAG, SELFMAG) ||
        eh.e_ident[EI_CLASS] != ELFCLASS64 || eh.e_machine != EM_AARCH64 || eh.e_type != ET_DYN ||
        eh.e_phentsize != sizeof(Elf64_Phdr) || eh.e_phnum == 0 || eh.e_phnum > 64) {
        errno = ENOEXEC; fail(126, "not an AArch64 static PIE", path);
    }
    Elf64_Phdr ph[64];
    size_t phsz = (size_t)eh.e_phnum * sizeof(Elf64_Phdr);
    if (pread(fd, ph, phsz, (off_t)eh.e_phoff) != (ssize_t)phsz) { errno = ENOEXEC; fail(126, "read phdrs", path); }
    for (int i = 0; i < eh.e_phnum; i++)
        if (ph[i].p_type == PT_INTERP) { errno = ENOEXEC; fail(126, "has PT_INTERP (want the loader itself)", path); }
    uintptr_t base = map_elf(fd, &eh, ph, path);
    close(fd);

    /* AT_PHDR: the program headers as mapped (PT_PHDR when present, else inside the first PT_LOAD at e_phoff). */
    uintptr_t at_phdr = 0;
    for (int i = 0; i < eh.e_phnum; i++) if (ph[i].p_type == PT_PHDR) at_phdr = base + ph[i].p_vaddr;
    if (!at_phdr)
        for (int i = 0; i < eh.e_phnum; i++)
            if (ph[i].p_type == PT_LOAD && eh.e_phoff >= ph[i].p_offset && eh.e_phoff + phsz <= ph[i].p_offset + ph[i].p_filesz) {
                at_phdr = base + ph[i].p_vaddr + (eh.e_phoff - ph[i].p_offset); break;
            }
    if (!at_phdr) { errno = ENOEXEC; fail(126, "program headers not mapped", path); }

    uint8_t *stk = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stk == MAP_FAILED) fail(127, "stack", path);
    uint8_t *top = stk + STACK_SIZE;

    /* strings and AT_RANDOM bytes at the top, then the vector block, 16-byte aligned */
    int nenv = 0;
    while (environ[nenv]) nenv++;
    char **sargv = (char **)alloca(sizeof(char *) * (size_t)argc), **senv = (char **)alloca(sizeof(char *) * (size_t)(nenv + 1));
    uint8_t *sp = top;
#define PUSH_STR(dst, s) do { size_t n_ = strlen(s) + 1; sp -= n_; memcpy(sp, (s), n_); (dst) = (char *)sp; } while (0)
    for (int i = 1; i < argc; i++) PUSH_STR(sargv[i - 1], argv[i]);
    int ne = 0, new_session = 0;
    for (int i = 0; i < nenv; i++) {
        const char *e = environ[i], *val = NULL, *key = NULL;
        if (!strncmp(e, "S2A_GLD_SETSID=", 15)) { new_session = !strcmp(e + 15, "1"); continue; }
        if (!strncmp(e, "LD_PRELOAD=", 11) || !strncmp(e, "LD_LIBRARY_PATH=", 16)) continue;
        if (!strncmp(e, "S2A_GLD_PRELOAD=", 16)) { key = "LD_PRELOAD="; val = e + 16; }
        else if (!strncmp(e, "S2A_GLD_LIBPATH=", 16)) { key = "LD_LIBRARY_PATH="; val = e + 16; }
        if (!key) { PUSH_STR(senv[ne++], e); continue; }
        size_t kl = strlen(key), vl = strlen(val) + 1;
        sp -= kl + vl; memcpy(sp, key, kl); memcpy(sp + kl, val, vl); senv[ne++] = (char *)sp;
    }
    nenv = ne;
    char *execfn = sargv[0];
    sp -= 16; uint8_t *rnd = sp;
    for (int i = 0; i < 16; i++) rnd[i] = (uint8_t)arc4random();
    sp = (uint8_t *)((uintptr_t)sp & ~(uintptr_t)15);

    Elf64_auxv_t aux[] = {
        {AT_PHDR, {at_phdr}}, {AT_PHENT, {sizeof(Elf64_Phdr)}}, {AT_PHNUM, {eh.e_phnum}},
        {AT_PAGESZ, {(uint64_t)sysconf(_SC_PAGESIZE)}}, {AT_BASE, {0}}, {AT_FLAGS, {0}},
        {AT_ENTRY, {base + eh.e_entry}},
        {AT_UID, {getauxval(AT_UID)}}, {AT_EUID, {getauxval(AT_EUID)}}, {AT_GID, {getauxval(AT_GID)}}, {AT_EGID, {getauxval(AT_EGID)}},
        {AT_SECURE, {0}}, {AT_RANDOM, {(uint64_t)(uintptr_t)rnd}},
        {AT_HWCAP, {getauxval(AT_HWCAP)}}, {AT_HWCAP2, {getauxval(AT_HWCAP2)}},
        {AT_CLKTCK, {getauxval(AT_CLKTCK)}}, {AT_EXECFN, {(uint64_t)(uintptr_t)execfn}},
        {AT_SYSINFO_EHDR, {getauxval(AT_SYSINFO_EHDR)}}, {AT_MINSIGSTKSZ, {getauxval(AT_MINSIGSTKSZ)}},
        {AT_NULL, {0}},
    };
    int nargs = argc - 1;
    size_t words = 1 + (size_t)nargs + 1 + (size_t)nenv + 1 + 2 * (sizeof aux / sizeof aux[0]);   /* 每项两个字 */
    sp -= words * sizeof(uint64_t);
    sp = (uint8_t *)((uintptr_t)sp & ~(uintptr_t)15);
    uint64_t *w = (uint64_t *)sp;
    *w++ = (uint64_t)nargs;
    for (int i = 0; i < nargs; i++) *w++ = (uint64_t)(uintptr_t)sargv[i];
    *w++ = 0;
    for (int i = 0; i < nenv; i++) *w++ = (uint64_t)(uintptr_t)senv[i];
    *w++ = 0;
    memcpy(w, aux, sizeof aux);

    if (new_session && setsid() < 0) dprintf(2, "s2a_gldboot: setsid: %s\n", strerror(errno));

    uintptr_t entry = base + eh.e_entry;
    /* AArch64 process entry: sp → argc, x0 = 0 (no rtld_fini). Never returns. */
    __asm__ volatile("mov sp, %0\n\tmov x0, #0\n\tmov x29, #0\n\tmov x30, #0\n\tbr %1\n" :: "r"(sp), "r"(entry) : "x0", "memory");
    __builtin_unreachable();
}
