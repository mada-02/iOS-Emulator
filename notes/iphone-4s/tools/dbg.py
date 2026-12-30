"""dbg.py on|off : the flight recorder and random stalls around the M2M DMA pair and the AIC. `off` puts back the files as they were at `on`:
run it right after the build, and never commit in between. Then race.ps1 with an app made from that build."""
import os,re,shutil,sys
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","..","..")); os.makedirs("EXTERNAL/build/a5-work/log/orig",exist_ok=True)
Q="EXTERNAL/qemu-ios-main/qemu-ios-main/hw/arm/"; O="EXTERNAL/build/a5-work/log/orig/"; F=("s5l8930_cdma.c","s5l8940_aic.c")
if sys.argv[1]=="off":
    for f in F: shutil.copy(O+f,Q+f)
    sys.exit(print("clean"))
def sub(f,pairs):
    raw=open(Q+f,"rb").read(); crlf=b"\r\n" in raw; t=raw.decode("utf-8").replace("\r\n","\n")
    assert "TEMPDBG" not in t; shutil.copy(Q+f,O+f)
    for a,b in pairs: assert t.count(a)==1,(f,t.count(a),a[:60]); t=t.replace(a,b)
    var={"s5l8930_cdma.c":"cdma_mem","s5l8940_aic.c":"iomem"}[f]
    m=re.search(r"    memory_region_init_io\(&s->%s,.*?;\n"%var,t,re.S); t=t[:m.end()]+"    s->%s.disable_reentrancy_guard = true;   /* TEMPDBG */\n"%var+t[m.end():]
    open(Q+f,"wb").write((t.replace("\n","\r\n") if crlf else t).encode("utf-8"))
sub(F[0],[("static uint64_t cdma_read(void *opaque, hwaddr offset, unsigned size)\n{",'''/* TEMPDBG */
#include "hw/core/cpu.h"
#include "qemu/main-loop.h"
typedef struct { int64_t t; int cpu; char k; uint32_t a, b, c; } DbgEv;
static DbgEv dbg_ring[512]; static unsigned dbg_n; static int dbg_dumps;
void dbg_note(char k, uint32_t a, uint32_t b, uint32_t c)
{
    DbgEv *e = &dbg_ring[dbg_n++ % 512];
    *e = (DbgEv){ qemu_clock_get_ns(QEMU_CLOCK_REALTIME), current_cpu ? current_cpu->cpu_index : -1, k, a, b, c };
    if (k != 'n' && k != 'L' && k != 'U' && current_cpu && bql_locked() && g_random_int_range(0, 8) == 0) {
        bql_unlock();
        g_usleep(g_random_int_range(0, 3000));
        bql_lock();
    }
}
static void dbg_dump(void)
{
    if (dbg_dumps++ > 3) return;
    for (unsigned i = dbg_n > 160 ? dbg_n - 160 : 0; i < dbg_n; i++) {
        DbgEv *e = &dbg_ring[i % 512];
        fprintf(stderr, "DBG %u %lld cpu%d %c %x %x %x\\n", i, (long long)(e->t / 1000), e->cpu, e->k, e->a, e->b, e->c);
    }
    fprintf(stderr, "DBG ---- end\\n");
}

static uint64_t cdma_read(void *opaque, hwaddr offset, unsigned size)
{'''),
("        case CH_CTRL:\n            return c->ctrl;","        case CH_CTRL:\n            if (ch <= 2) dbg_note('r', ch, c->ctrl, s->enabled[0]);\n            return c->ctrl;"),
("    uint32_t v = value;\n\n    if (ch == 0) {\n","    uint32_t v = value;\n\n    if (ch == 0 && (reg == 0 || reg == 8) && (v & 6)) dbg_note(reg ? 'D' : 'E', v, s->ch[1].ctrl, s->ch[2].ctrl);\n    if (ch == 0) {\n"),
("    case CH_CTRL:\n        if (v & CTRL_RESET) {","    case CH_CTRL:\n        if (ch <= 2) {\n            dbg_note('w', ch, v, c->ctrl);\n            if (v && v == c->ctrl && !(v & (ST_W1C | CTRL_GO | CTRL_RESET | CTRL_ABORT))) dbg_dump();\n        }\n        if (v & CTRL_RESET) {")])
sub(F[1],[("static uint32_t aic_iack(S5L8940AICState *s, unsigned c)\n{","void dbg_note(char k, uint32_t a, uint32_t b, uint32_t c);   /* TEMPDBG */\nstatic uint32_t aic_iack(S5L8940AICState *s, unsigned c)\n{"),
("        return (IACK_TYPE_IRQ << IACK_TYPE_SHIFT) | n;","        if (n == 51 || n == 52) dbg_note('i', n, s->hw_state[1], s->reported[1]);\n        return (IACK_TYPE_IRQ << IACK_TYPE_SHIFT) | n;"),
("    ipi = aic_pending_ipi(cpu);\n    if (!ipi) {","    ipi = aic_pending_ipi(cpu);\n    dbg_note('n', ipi, 0, 0);\n    if (!ipi) {"),
("        s->mask[(off - AIC_MASK_CLR) / 4] &= ~val;\n","        s->mask[(off - AIC_MASK_CLR) / 4] &= ~val;\n        if ((off - AIC_MASK_CLR) / 4 == 1 && (val & 0x180000)) dbg_note('U', val, s->hw_state[1], s->reported[1]);\n"),
("        s->mask[(off - AIC_MASK_SET) / 4] |= val;\n","        s->mask[(off - AIC_MASK_SET) / 4] |= val;\n        if ((off - AIC_MASK_SET) / 4 == 1 && (val & 0x180000)) dbg_note('M', val, s->hw_state[1], s->reported[1]);\n")])
print("on")