/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * The panel's own surfaces, copied back once a frame (LT_SCANOUT_DEFER=off copies at every flush).
 *
 * CoreAnimation renders into the surface the display scans out, and a glFlush has to leave what was drawn in guest
 * memory. But it flushes many times a frame, 14 on 9.3.6, and each time the whole 640x960 surface came back from the
 * GPU: nearly half of the wall time. Only the copy the panel shows matters. So the display says which surfaces it
 * scans (gles_scanout_hook, at each latch, without the BQL), a flush leaves those on the GPU, and the latch that shows
 * one waits for its copy, made on the GL thread behind the frame's last calls.
 *
 * Until then the surface is `dirty`, as between a draw and its flush, which every path that samples or rebinds it
 * already handles. What would drop it (its texture or context deleted, a surface bound) copies it back first, and so
 * does stopping the VM, for a snapshot. One that no latch shows is copied after SCANOUT_LATE of them.
 */

#define SCANOUT_BASES 8         /* the double or triple buffers of two layers */
#define SCANOUT_LATE  3

extern GMutex gles_call_lock;   /* guest-gles.c: the queue takes calls from one thread at a time */

static struct {
    int on;
    uint64_t base[SCANOUT_BASES];       /* RAM offsets (| 1) of the last surfaces scanned; the display writes them */
    unsigned next;
    unsigned n;                         /* the surfaces waiting: the GL thread's, but `n` is read anywhere */
    struct {
        GLESHost *host;
        GLuint texture;
        GLESSurface *s;
        unsigned age;                   /* latches that showed something else */
    } wait[4];
} scanout = { .on = -1 };

typedef struct {
    uint64_t base[2];                   /* what the latch shows; none: copy everything */
    unsigned n;
} ScanoutLatch;

static int gles_surface_writeback(CPUState *cpu, GLuint texture, GLESSurface *s);

static uint64_t scanout_key(ram_addr_t ram)
{
    return (ram & TARGET_PAGE_MASK) | 1;
}

/* On the GL thread: copies back the surfaces the latch (or anyone, with a NULL one) is about to read. */
static void scanout_settle(void *opaque)
{
    const ScanoutLatch *latch = opaque;
    GLESHost *was = gh_current;
    unsigned kept = 0;

    for (unsigned i = 0; i < scanout.n; i++) {
        typeof(scanout.wait[0]) w = scanout.wait[i];
        bool now = !latch || ++w.age > SCANOUT_LATE;

        for (unsigned j = 0; latch && j < latch->n; j++) {
            now |= latch->base[j] == scanout_key(w.s->pages[0]);
        }
        if (!now) {
            scanout.wait[kept++] = w;
            continue;
        }
        gh_current = w.host;
        if (w.s->dirty && gles_platform_make_current()) {
            gles_surface_writeback(NULL, w.texture, w.s);   /* its pages are known: no guest access */
        }
    }
    gh_current = was;                   /* every call makes its context current itself */
    qatomic_set(&scanout.n, kept);
}

/* The display is about to read the layers that start at these physical addresses. */
static void scanout_latch(const uint64_t *pa, unsigned n)
{
    ScanoutLatch latch = { .n = MIN(n, ARRAY_SIZE(latch.base)) };

    WITH_RCU_READ_LOCK_GUARD() {
        for (unsigned i = 0; i < latch.n; i++) {
            hwaddr xlat, len = TARGET_PAGE_SIZE;
            MemoryRegion *mr = address_space_translate(&address_space_memory, pa[i], &xlat, &len, false,
                                                       MEMTXATTRS_UNSPECIFIED);
            unsigned known = 0;

            latch.base[i] = memory_region_is_ram(mr) ? scanout_key(memory_region_get_ram_addr(mr) + xlat) : 0;
            while (known < SCANOUT_BASES && scanout.base[known] != latch.base[i]) {
                known++;
            }
            if (known == SCANOUT_BASES && latch.base[i]) {
                qatomic_set(&scanout.base[scanout.next++ % SCANOUT_BASES], latch.base[i]);
            }
        }
    }
    if (qatomic_read(&scanout.n)) {
        g_mutex_lock(&gles_call_lock);
        gles_queue_run(scanout_settle, &latch);
        g_mutex_unlock(&gles_call_lock);
    }
}

static void scanout_vm_state(void *opaque, bool running, RunState state)
{
    if (!running && qatomic_read(&scanout.n)) {     /* the CPUs are stopped: nobody holds gles_call_lock */
        gles_queue_run(scanout_settle, NULL);
    }
}

/* At this flush the memory is still the surface's: only a page written later has another owner (gles_surface_page_lost). */
static void scanout_stamp(GLESSurface *s)
{
    gles_surface_changed(s);
    s->gen = gles_gen;
}

/* Whether a flush may leave the rendered surface `s` on the GPU until the panel shows it. */
static bool scanout_defer(GLuint texture, GLESSurface *s)
{
    if (scanout.on < 0) {
        const char *v = getenv("LT_SCANOUT_DEFER"), *thread = getenv("LT_GL_THREAD");
        bool off = v && (!strcmp(v, "off") || !strcmp(v, "0"));

        /* Without the GL thread the contexts are the vCPU's, and the display can't use them. */
        scanout.on = !off && !(thread && (!strcmp(thread, "off") || !strcmp(thread, "0")));
        if (scanout.on) {
            BQL_LOCK_GUARD();
            qemu_add_vm_change_state_handler(scanout_vm_state, NULL);
            qatomic_set(&gles_scanout_hook, scanout_latch);
        }
    }
    if (!scanout.on || !s->npages) {
        return false;
    }
    for (unsigned i = 0; i < scanout.n; i++) {
        if (scanout.wait[i].s == s) {
            scanout_stamp(s);
            return true;
        }
    }
    for (unsigned i = 0; i < SCANOUT_BASES && scanout.n < ARRAY_SIZE(scanout.wait); i++) {
        if (qatomic_read(&scanout.base[i]) == scanout_key(s->pages[0])) {
            scanout_stamp(s);
            scanout.wait[scanout.n] = (typeof(scanout.wait[0])){ gh_current, texture, s, 0 };
            qatomic_set(&scanout.n, scanout.n + 1);
            return true;
        }
    }
    return false;
}

/* Before a call that may free a surface, its texture or its context, or read a surface's memory. */
static void scanout_before_call(uint32_t slot)
{
    if (scanout.n && (slot == GLES_ID_glDeleteTextures ||
                      (slot >= GLES_OP_BASE && slot != GLES_OP_PRESENT_SURFACE && slot != GLES_OP_LOG))) {
        scanout_settle(NULL);
    }
}
