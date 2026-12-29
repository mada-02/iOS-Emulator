/* crashcat DIR WORD : lists DIR, then prints the last file whose name holds WORD (crash reports sort by date).
 * Built by mkcat.py; no library, only system calls: read 3, write 4, open 5, exit 1, getdirentries64 344. */
static long sys(long n, long a, long b, long c, long d) {
    register long r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c, r3 __asm__("r3") = d, r12 __asm__("r12") = n;
    __asm__ volatile("svc #0x80\n movcs r0, #-1" : "+r"(r0), "+r"(r1) : "r"(r2), "r"(r3), "r"(r12) : "memory", "cc");
    return r0;
}
static unsigned len(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static void out(const char *s, unsigned n) { while (n) { long w = sys(4, 1, (long)s, n, 0); if (w <= 0) return; s += w; n -= w; } }
static int has(const char *s, const char *w) {
    for (; *s; s++) { unsigned i = 0; while (w[i] && s[i] == w[i]) i++; if (!w[i]) return 1; }
    return 0;
}
__attribute__((used)) void run(long *stack) {
    char buf[8192], last[1024]; long pos[2] = {0, 0}, n; char **argv = (char **)(stack + 1);
    long fd = sys(5, (long)argv[1], 0, 0, 0); last[0] = 0;
    if (fd < 0) { out("no directory\n", 13); sys(1, 1, 0, 0, 0); }
    while ((n = sys(344, fd, (long)buf, sizeof buf, (long)pos)) > 0)
        for (long o = 0; o < n;) {      /* dirent: inode 8, offset 8, length 2, name length 2, type 1, name */
            unsigned short *h = (unsigned short *)(buf + o + 16); const char *name = buf + o + 21;
            out(name, len(name)); out("\n", 1);
            if (has(name, argv[2])) {
                unsigned d = len(argv[1]), i;
                for (i = 0; i < d; i++) last[i] = argv[1][i];
                last[d] = '/';
                for (i = 0; (last[d + 1 + i] = name[i]); i++) {}
            }
            o += h[0];
        }
    if (last[0]) {
        long total = 0;
        out("=== ", 4); out(last, len(last)); out("\n", 1); fd = sys(5, (long)last, 0, 0, 0);
        while (total < 60000 && (n = sys(3, fd, (long)buf, sizeof buf, 0)) > 0) { out(buf, n); total += n; }
    }
    sys(1, 0, 0, 0, 0);
}
__attribute__((naked, section(".text.start"))) void _start(void) { __asm__("mov r0, sp\n bic sp, sp, #7\n b run"); }
