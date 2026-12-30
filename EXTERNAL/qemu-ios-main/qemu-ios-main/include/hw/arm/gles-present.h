/*
 * Waiting for a GL present whose copy into guest memory is still running (gles-host's
 * present worker), before a device reads the frame: the scaler and the display.
 */
#ifndef HW_ARM_GLES_PRESENT_H
#define HW_ARM_GLES_PRESENT_H

#include "qemu/atomic.h"

/* Set by the GL host once it copies presents on a worker; NULL until then. */
extern void (*gles_present_wait_hook)(void);

static inline void gles_present_wait(void)
{
    void (*hook)(void) = qatomic_read(&gles_present_wait_hook);

    if (hook) {
        hook();
    }
}

/*
 * The display is about to read the layers starting at these physical addresses: a rendered frame may still be on the
 * GPU (gles-host-scanout.c.inc). Called without the BQL. Set by the GL host at its first flush; NULL until then.
 */
extern void (*gles_scanout_hook)(const uint64_t *pa, unsigned n);

static inline void gles_scanout(const uint64_t *pa, unsigned n)
{
    void (*hook)(const uint64_t *, unsigned) = qatomic_read(&gles_scanout_hook);

    if (hook) {
        hook(pa, n);
    }
}

#endif