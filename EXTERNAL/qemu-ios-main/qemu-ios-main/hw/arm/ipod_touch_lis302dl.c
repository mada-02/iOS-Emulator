#include "hw/arm/ipod_touch_lis302dl.h"
#include "migration/vmstate.h"
#include "hw/arm/ipod_touch_lcd.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/arm/ipod-attitude.h"
#include "hw/core/qdev-properties.h"
#include "trace.h"
#include "hw/trace-printf.h"

/*
 * The host-facing vector (attitude, QOM x/y/z, shake) is in 1/64 g. That is
 * the LIS331DLH's high byte at ±2 g (1 mg/digit, 12 bits left-justified), so it
 * passes through unchanged. The LIS302DL is 8-bit at 18 mg/digit (±2 g, FS=0)
 * or 72 mg/digit (±8 g, FS=1): 1 g reads 55.6 or 13.9 counts. 3.1.3's driver
 * converts with 18 mg (1187/65536 g per count), 1.0's with 1/128 g, so a part
 * lying flat reads -1.00 g on 3.x and -0.43 g on 1.0, as on a real device.
 * A state with no part identity (whoami 0, unit tests) passes through too.
 */

static int lis302dl_counts(const LIS302DLState *s, int v)
{
    if (s->whoami != ACCEL_WHOAMI_VALUE) {
        return v;
    }
    return lround(v * 1000.0 / (64 * (s->ctrl_reg1 & ACCEL_CTRL_REG1_FS ? 72 : 18)));
}

static bool lis302dl_debug(void)
{
    return trace_event_get_state_backends(TRACE_LIS302DL_LOG);
}

/* The mounted sensor's reading of a device vector g (in g), in 1/64 g. */
static void lis302dl_mounted(LIS302DLState *s, const double g[3], int out[3])
{
    if (s->dt_orientation && !s->axis[0]) {
        if (!ios_dt_mount(s->dt_orientation, true, s->axis)) {
            s->axis[0] = 0;
        } else if (s->flip_z) {
            for (int i = 0; i < 3; i++) {
                s->axis[i] = abs(s->axis[i]) == 3 ? -s->axis[i] : s->axis[i];
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        double v = g[i];
        if (s->axis[0]) {
            int a = (s->axis[i] < 0 ? -s->axis[i] : s->axis[i]) - 1;
            v = s->axis[i] < 0 ? -g[a] : g[a];
        }
        out[i] = lround(64 * v);
    }
}

/*
 * With motion set (a board whose gyro sees the turn), a new attitude is not a
 * jump: the device turns to it about one axis at 90 degrees per 350 ms, the
 * accelerometer reads the gravity of each moment, and lis302dl_motion_rate
 * gives the gyro the turn's rate. CoreMotion's sensor fusion trusts the gyro
 * over the accelerometer: fed a jump with no rotation, it took about 7 s to
 * follow a landscape flip and came round through the screen's axis.
 */
#define LIS_MOTION_NS_PER_RAD (350000000.0 / (M_PI / 2))

static bool lis302dl_moving(LIS302DLState *s, int64_t now)
{
    return s->motion_start_ns >= 0 && now >= s->motion_start_ns &&
           now < s->motion_start_ns + s->motion_ns;
}

/* The device's gravity vector (in g) at `now`: along the turn while moving. */
static void lis302dl_gravity(LIS302DLState *s, int64_t now, double g[3])
{
    if (!lis302dl_moving(s, now)) {
        ipod_attitude_gravity(s->pitch_mdeg / 1000.0, s->roll_mdeg / 1000.0, s->flat_pose, g);
        return;
    }
    const double *v = s->motion_from, *k = s->motion_axis;
    double t = s->motion_angle * (now - s->motion_start_ns) / s->motion_ns;
    double c = cos(t), sn = sin(t), kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
    double kxv[3] = { k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0] };

    for (int i = 0; i < 3; i++) {
        g[i] = v[i] * c + kxv[i] * sn + k[i] * kv * (1 - c);
    }
}

bool lis302dl_motion_rate(LIS302DLState *s, int64_t now, double w[3])
{
    if ((s->host_fields & 2) && now < s->host_gyro_until_ns) {
        memcpy(w, s->host_angular_velocity, sizeof(s->host_angular_velocity));
        return true;
    }
    bool moving = lis302dl_moving(s, now);
    /* Gravity turns by +angle about k in the device's frame: the device turns by -angle. */
    double r = moving ? -s->motion_angle * 1e9 / s->motion_ns : 0;

    for (int i = 0; i < 3; i++) {
        w[i] = r * s->motion_axis[i];
    }
    return moving;
}

/* Turn from gravity `from` to the current attitude's, about the axis between them. */
static void lis302dl_start_motion(LIS302DLState *s, const double from[3], int64_t now)
{
    double to[3], k[3], n, dot;

    ipod_attitude_gravity(s->pitch_mdeg / 1000.0, s->roll_mdeg / 1000.0, s->flat_pose, to);
    k[0] = from[1] * to[2] - from[2] * to[1];
    k[1] = from[2] * to[0] - from[0] * to[2];
    k[2] = from[0] * to[1] - from[1] * to[0];
    n = sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
    dot = from[0] * to[0] + from[1] * to[1] + from[2] * to[2];
    s->motion_angle = atan2(n, dot);
    s->motion_start_ns = -1;
    if (s->motion_angle < M_PI / 180) {
        return;
    }
    if (n < 1e-6) {
        /* Half a turn: about the screen's axis when upright, else the device's x. */
        double kv;
        k[0] = fabs(from[2]) < 0.7 ? 0 : 1;
        k[1] = 0;
        k[2] = fabs(from[2]) < 0.7 ? 1 : 0;
        kv = k[0] * from[0] + k[2] * from[2];
        for (int i = 0; i < 3; i++) {
            k[i] -= kv * from[i];
        }
        n = sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
    }
    for (int i = 0; i < 3; i++) {
        s->motion_axis[i] = k[i] / n;
        s->motion_from[i] = from[i];
    }
    s->motion_ns = s->motion_angle * LIS_MOTION_NS_PER_RAD;
    s->motion_start_ns = now;
}

bool lis302dl_apply_attitude(LIS302DLState *s, double pitch, double roll, bool flat)
{
    double g[3], from[3];
    int v[3];
    int64_t now = s->motion ? qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) : 0;

    if (!ipod_attitude_gravity(pitch, roll, flat, g)) {
        return false;
    }
    if (s->motion) {
        lis302dl_gravity(s, now, from);
    }
    s->pitch_mdeg = lround(pitch * 1000);
    s->roll_mdeg = lround(roll * 1000);
    s->flat_pose = flat;
    lis302dl_mounted(s, g, v);
    s->base_x = v[0];
    s->base_y = v[1];
    s->base_z = v[2];
    if (s->motion) {
        lis302dl_start_motion(s, from, now);
    }
    return true;
}

/* UIDeviceOrientation shares the same mounted attitude model. */
void lis302dl_apply_orientation(LIS302DLState *s, uint32_t o)
{
    double roll = 0;
    bool flat = o == 5 || o == 6;
    if (o == 2 || o == 6) roll = 180;
    else if (o == 3) roll = 90;
    else if (o == 4) roll = -90;
    lis302dl_apply_attitude(s, 0, roll, flat);
    s->orientation = o;
    it_display_set_orientation(o);
    if (lis302dl_debug()) {
        TRACE_PRINTF(trace_lis302dl_log, "lis302dl: orientation=%u -> x=%d y=%d z=%d\n",
               o, s->base_x, s->base_y, s->base_z);
    }
}

/* Generate only on a guest sample boundary. Repeated reads within one period
 * see the same triplet, regardless of the host input event rate. Lazy sampling
 * avoids an always-running timer on a part whose interrupt pin is not modeled. */
static void lis302dl_sample(LIS302DLState *s, int64_t now)
{
    uint32_t rate = s->rate_hz ? s->rate_hz : (s->ctrl_reg1 & 0x80 ? 400 : 100);
    int64_t period = 1000000000LL / rate;
    if (s->last_sample_ns >= 0 && now >= s->last_sample_ns &&
        now - s->last_sample_ns < period) return;
    s->last_sample_ns = now;
    int values[3] = { lis302dl_counts(s, s->base_x), lis302dl_counts(s, s->base_y),
                      lis302dl_counts(s, s->base_z) };
    if (lis302dl_moving(s, now)) {
        double g[3];
        lis302dl_gravity(s, now, g);
        lis302dl_mounted(s, g, values);
        for (int i = 0; i < 3; i++) {
            values[i] = lis302dl_counts(s, values[i]);
        }
    }
    if ((s->host_fields & 1) && now < s->host_accel_until_ns) {
        double g[3];
        for (int i = 0; i < 3; i++) g[i] = -s->host_acceleration[i] / 9.80665;
        lis302dl_mounted(s, g, values);
        for (int i = 0; i < 3; i++) values[i] = lis302dl_counts(s, values[i]);
    }
    int64_t elapsed = now - s->shake_start_ns;
    if (s->shake_start_ns >= 0 && elapsed >= 0 && elapsed < 200000000) {
        int impulse = lis302dl_counts(s, (elapsed / 20000000) & 1 ? -127 : 127);
        values[0] = impulse;
        values[1] = -impulse;
        values[2] = impulse / 2;
    } else {
        s->shake_start_ns = -1;
        if (values[0] || values[1] || values[2]) {
            for (int i = 0; i < 3; i++) {
                /* Device-local PRNG: migration is reproducible and motion does
                 * not consume guest entropy or depend on host wall time. */
                uint32_t x = s->noise_state ? s->noise_state : 0x302d1;
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                s->noise_state = x;
                values[i] += (int)(x % 3) - 1;
            }
        }
    }
    s->out_x = CLAMP(values[0], -128, 127);
    s->out_y = CLAMP(values[1], -128, 127);
    s->out_z = CLAMP(values[2], -128, 127);
}

static void lis302dl_trace_poll(LIS302DLState *s, int64_t now)
{
    if (!trace_event_get_state_backends(TRACE_LIS302DL_POLL_LOG)) {
        return;
    }
    if (s->trace_last_poll_ns >= 0 && now > s->trace_last_poll_ns) {
        s->trace_poll_sum_ns += now - s->trace_last_poll_ns;
        s->trace_polls++;
    }
    s->trace_last_poll_ns = now;
    if (now - s->trace_last_report_ns >= 1000000000LL && s->trace_polls) {
        TRACE_PRINTF(trace_lis302dl_poll_log, "[IT_ACCEL] OUT_X polls=%u mean_interval_ms=%.3f\n",
                s->trace_polls, s->trace_poll_sum_ns / (s->trace_polls * 1000000.0));
        s->trace_last_report_ns = now;
        s->trace_poll_sum_ns = 0;
        s->trace_polls = 0;
    }
}

void lis302dl_shake(LIS302DLState *s)
{
    s->shake_start_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

void lis302dl_set_axis_value(LIS302DLState *s, char axis, int v)
{
    if (v < -128) v = -128;
    if (v > 127) v = 127;
    switch (axis) {
        case 'x': s->base_x = (int8_t)v; break;
        case 'y': s->base_y = (int8_t)v; break;
        case 'z': s->base_z = (int8_t)v; break;
        default: break;
    }
}

static int lis302dl_event(I2CSlave *i2c, enum i2c_event event)
{
    LIS302DLState *s = LIS302DL(i2c);
    if (event == I2C_START_SEND) {
        /* the first byte of a write is the sub-address / register pointer */
        s->pointer_set = false;
    }
    return 0;
}

static uint8_t lis302dl_recv(I2CSlave *i2c)
{
    LIS302DLState *s = LIS302DL(i2c);
    uint8_t ret;

    /* Bit 7 of the pointer is the auto-increment flag on both parts; the
     * LIS331DLH driver sets it for its 16-bit OUT_X_L/H bursts. */
    uint8_t reg = s->cmd & 0x7f;

    if (reg == ACCEL_OUT_X || reg == ACCEL_OUT_Y || reg == ACCEL_OUT_Z) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        lis302dl_sample(s, now);
        if (reg == ACCEL_OUT_X) lis302dl_trace_poll(s, now);
    }
    switch(reg) {
        case ACCEL_WHOAMI:
            ret = s->whoami;
            break;
        case ACCEL_STATUS:
            /* All axes have fresh data available (ZYXDA + per-axis DA), no
             * overrun. A driver that polls STATUS for data-ready before
             * reading OUT_X/Y/Z needs this to be non-zero. */
            ret = 0x0F;
            break;
        /*
         * The iOS AppleLIS302DL driver only sets the PD (power, 0x40) bit in
         * CTRL_REG1 and then polls OUT_X/Y/Z -- it never sets the per-axis
         * enable bits, and CTRL_REG1 even reads back 0 between poll cycles.
         * Gating the outputs on per-axis (or even PD) bits therefore starves
         * the OS of samples and rotation never happens. Report the injected
         * acceleration whenever the sensor is not held in explicit power-down,
         * i.e. as long as CTRL_REG1 has ever been programmed non-zero.
         */
        /*
         * LIS331DLH: 12-bit left-justified 16-bit outputs, OUT_x_L at 0x28/
         * 0x2A/0x2C and OUT_x_H at the LIS302DL's 8-bit addresses. A zero low
         * byte makes the high byte the same 64-counts/g value; AppleLIS331DLH
         * then does (v + 15) >> 4 and applies the DT orientation matrix.
         */
        case ACCEL_OUT_X - 1:
        case ACCEL_OUT_Y - 1:
        case ACCEL_OUT_Z - 1:
            ret = 0;
            break;
        case ACCEL_OUT_X:
            ret = (uint8_t)s->out_x;
            break;
        case ACCEL_OUT_Y:
            ret = (uint8_t)s->out_y;
            break;
        case ACCEL_OUT_Z:
            ret = (uint8_t)s->out_z;
            break;
        case ACCEL_CTRL_REG1:
            ret = s->ctrl_reg1;
            break;
        case ACCEL_CTRL_REG2:
            ret = s->ctrl_reg2;
            break;
        case ACCEL_CTRL_REG3:
            ret = s->ctrl_reg3;
            break;
        default:
            if (lis302dl_debug()) {
                TRACE_PRINTF(trace_lis302dl_log, "%s: unknown register 0x%02x\n", __func__, reg);
            }
            ret = 0;
            break;
    }
    if (lis302dl_debug()) {
        TRACE_PRINTF(trace_lis302dl_log, "lis302dl: read reg 0x%02x -> 0x%02x\n", reg, ret);
    }
    /* honor the multi-byte / auto-increment read the driver uses to slurp
     * OUT_X/Y/Z in one burst */
    s->cmd++;
    return ret;
}

static int lis302dl_send(I2CSlave *i2c, uint8_t data)
{
    LIS302DLState *s = LIS302DL(i2c);

    if (!s->pointer_set) {
        s->cmd = data;
        s->pointer_set = true;
        return 0;
    }

    /* a data byte written to the current register */
    if (lis302dl_debug()) {
        TRACE_PRINTF(trace_lis302dl_log, "%s: write 0x%02x to reg 0x%02x\n", __func__, data, s->cmd);
    }
    switch (s->cmd & 0x7f) {
        case ACCEL_CTRL_REG1: s->ctrl_reg1 = data; break;
        case ACCEL_CTRL_REG2:
            /*
             * BOOT (bit 6) reloads the part's trimming registers and the
             * hardware clears it when that finishes. AppleLIS302DL sets it in
             * enableAccelerometer and polls for it to return to zero, and
             * panics the kernel outright if it has not cleared within 500 ms:
             *   "AppleLIS302DL::enableAccelerometer - Boot bit did not return
             *    to zero in 500 msecs. That is wrong."
             * Echoing the write back kept the bit set forever, so 3.1.3 panicked
             * as soon as SpringBoard brought the accelerometer up. Complete the
             * reboot immediately and clear the bit. The LIS331DLH (WHO_AM_I
             * 0x32, the iPad) keeps BOOT in bit 7 instead; 4.x's AppleLIS331DLH
             * polls it the same way and panics likewise.
             */
            s->ctrl_reg2 = data & ~(s->whoami == ACCEL_WHOAMI_LIS331DLH ?
                                    ACCEL_CTRL_REG2_BOOT_LIS331 : ACCEL_CTRL_REG2_BOOT);
            break;
        case ACCEL_CTRL_REG3: s->ctrl_reg3 = data; break;
        default: break;
    }
    s->cmd++;
    return 0;
}

/* --- QMP-drivable orientation / shake, exposed as QOM properties --- */

static void lis302dl_get_orientation(Object *obj, Visitor *v, const char *name,
                                     void *opaque, Error **errp)
{
    LIS302DLState *s = LIS302DL(obj);
    int64_t val = s->orientation;
    visit_type_int(v, name, &val, errp);
}

static void lis302dl_set_orientation(Object *obj, Visitor *v, const char *name,
                                     void *opaque, Error **errp)
{
    LIS302DLState *s = LIS302DL(obj);
    int64_t val;
    if (!visit_type_int(v, name, &val, errp)) {
        return;
    }
    lis302dl_apply_orientation(s, (uint32_t)val);
}

static void lis302dl_get_axis(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    LIS302DLState *s = LIS302DL(obj);
    /* QOM reports the requested raw vector; I2C reports sampled sensor data. */
    int8_t *axis = (name[0] == 'x') ? &s->base_x : (name[0] == 'y') ? &s->base_y : &s->base_z;
    int64_t val = *axis;
    visit_type_int(v, name, &val, errp);
}

static void lis302dl_set_axis(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    LIS302DLState *s = LIS302DL(obj);
    int64_t val;
    if (!visit_type_int(v, name, &val, errp)) {
        return;
    }
    lis302dl_set_axis_value(s, name[0], (int)CLAMP(val, -128, 127));
}

static void lis302dl_set_shake(Object *obj, Visitor *v, const char *name,
                               void *opaque, Error **errp)
{
    LIS302DLState *s = LIS302DL(obj);
    bool val;
    if (!visit_type_bool(v, name, &val, errp)) {
        return;
    }
    if (val) {
        lis302dl_shake(s);
    }
}

static void lis302dl_init(Object *obj)
{
    LIS302DLState *s = LIS302DL(obj);

    /* Power-on default: upright in portrait. */
    lis302dl_apply_orientation(s, 1);
    s->last_sample_ns = s->shake_start_ns = s->trace_last_poll_ns = -1;
    s->motion_start_ns = -1;
    s->noise_state = 0x302d1;
    s->out_x = s->base_x; s->out_y = s->base_y; s->out_z = s->base_z;

    object_property_add(obj, "orientation", "int",
                        lis302dl_get_orientation, lis302dl_set_orientation, NULL, NULL);
    object_property_add(obj, "x", "int", lis302dl_get_axis, lis302dl_set_axis, NULL, NULL);
    object_property_add(obj, "y", "int", lis302dl_get_axis, lis302dl_set_axis, NULL, NULL);
    object_property_add(obj, "z", "int", lis302dl_get_axis, lis302dl_set_axis, NULL, NULL);
    object_property_add(obj, "shake", "bool", NULL, lis302dl_set_shake, NULL, NULL);
}

static int lis302dl_post_load(void *opaque, int version)
{
    LIS302DLState *s = opaque;
    lis302dl_clear_host_motion(s);
    if (version < 2) {
        s->pitch_mdeg = 0;
        s->flat_pose = s->orientation == 5 || s->orientation == 6;
        s->roll_mdeg = s->orientation == 2 || s->orientation == 6 ? 180000 :
                      s->orientation == 3 ? 90000 : s->orientation == 4 ? -90000 : 0;
    }
    if (s->pitch_mdeg < -180000 || s->pitch_mdeg > 180000 ||
        s->roll_mdeg < -180000 || s->roll_mdeg > 180000) return -EINVAL;
    if (version < 3) { s->rate_hz = 0; s->noise_state = 0x302d1; }
    if (s->rate_hz > 400) return -EINVAL;
    s->last_sample_ns = s->shake_start_ns = s->trace_last_poll_ns = -1;
    s->motion_start_ns = -1;              /* a turn in progress lands where it was going */
    s->trace_last_report_ns = s->trace_poll_sum_ns = s->trace_polls = 0;
    s->out_x = s->base_x;
    s->out_y = s->base_y;
    s->out_z = s->base_z;
    return 0;
}

/* Shake is transient host input, not retained after restore: a restore
 * lands with the accelerometer at rest at its steady-state vector. */
static const VMStateDescription vmstate_lis302dl = {
    .name = "lis302dl",
    .version_id = 3,
    .minimum_version_id = 1,
    .post_load = lis302dl_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_I2C_SLAVE(i2c, LIS302DLState),
        VMSTATE_UINT32(cmd, LIS302DLState),
        VMSTATE_BOOL(pointer_set, LIS302DLState),
        VMSTATE_INT8(out_x, LIS302DLState),
        VMSTATE_INT8(out_y, LIS302DLState),
        VMSTATE_INT8(out_z, LIS302DLState),
        VMSTATE_INT8(base_x, LIS302DLState),
        VMSTATE_INT8(base_y, LIS302DLState),
        VMSTATE_INT8(base_z, LIS302DLState),
        VMSTATE_UINT32(orientation, LIS302DLState),
        VMSTATE_UINT16(ctrl_reg1, LIS302DLState),
        VMSTATE_UINT16(ctrl_reg2, LIS302DLState),
        VMSTATE_UINT16(ctrl_reg3, LIS302DLState),
        VMSTATE_INT32_V(pitch_mdeg, LIS302DLState, 2),
        VMSTATE_INT32_V(roll_mdeg, LIS302DLState, 2),
        VMSTATE_BOOL_V(flat_pose, LIS302DLState, 2),
        VMSTATE_UINT32_V(rate_hz, LIS302DLState, 3),
        VMSTATE_UINT32_V(noise_state, LIS302DLState, 3),
        VMSTATE_END_OF_LIST()
    }
};

static const Property lis302dl_properties[] = {
    DEFINE_PROP_UINT8("whoami", LIS302DLState, whoami, ACCEL_WHOAMI_VALUE),
    DEFINE_PROP_STRING("dt-orientation", LIS302DLState, dt_orientation),
    DEFINE_PROP_BOOL("flip-z", LIS302DLState, flip_z, false),
};

static void lis302dl_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->vmsd = &vmstate_lis302dl;
    device_class_set_props(dc, lis302dl_properties);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = lis302dl_event;
    k->recv = lis302dl_recv;
    k->send = lis302dl_send;
}

static const TypeInfo lis302dl_info = {
    .name          = TYPE_LIS302DL,
    .parent        = TYPE_I2C_SLAVE,
    .instance_init = lis302dl_init,
    .instance_size = sizeof(LIS302DLState),
    .class_init    = lis302dl_class_init,
};

/*
 * AP3DSH, as AppleAP3DSH drives it (n78 10B329, text 0x80b23c20). It starts in CTRL4 = 0x67 (100 Hz, three axes), CTRL3 =
 * 0x40 (INT1 active high), CTRL5 = 0xc0 | full scale, CTRL6 = 0x10 (addresses count up). Either it reads OUT now and
 * then, or CoreMotion streams: CTRL6 |= 0x46 turns on the FIFO and its watermark on INT1, CTRL3 |= 8 INT1 itself, and
 * the interrupt handler reads FIFO_SRC and, once more samples wait than the watermark, all of them in one burst.
 * INT2 is the state machines', which aren't modeled: it stays at rest. Left unwired it read as asserted, and the driver's
 * other handler, which reads 0x5f, took 260 interrupts a second.
 */
#define AP3_TEMP        0x0c            /* 36 C - the value */
#define AP3_CTRL4       0x20            /* data rate [7:4] (0 off), axes [2:0] */
#define AP3_CTRL3       0x23
#define AP3_CTRL3_INT1  0x08
#define AP3_CTRL3_HIGH  0x40            /* INT1 and INT2 active high */
#define AP3_CTRL5       0x24            /* full scale [5:3] */
#define AP3_CTRL6       0x25
#define AP3_CTRL6_BOOT  0x80            /* reloads the trimming, and clears itself */
#define AP3_CTRL6_FIFO  0x40
#define AP3_CTRL6_WTM   0x04            /* watermark, and overrun, on INT1 */
#define AP3_CTRL6_ORUN  0x02
#define AP3_STATUS      0x27
#define AP3_OUT_X_L     0x28
#define AP3_OUT_Z_H     0x2d
#define AP3_FIFO_CTRL   0x2e            /* mode [7:5], watermark [4:0] */
#define AP3_FIFO_SRC    0x2f            /* watermark, overrun, empty, samples [4:0] */
#define AP3_SLOTS       32

OBJECT_DECLARE_SIMPLE_TYPE(AP3DSHState, AP3DSH)

struct AP3DSHState {
    LIS302DLState parent_obj;
    uint8_t regs[0x80];
    int16_t fifo[AP3_SLOTS * 3];         /* sample i is fifo[3 * i ..], the oldest first */
    uint8_t level;
    bool overrun;
    QEMUTimer *timer;
    qemu_irq pin[2];                     /* INT1, INT2 */
};

static unsigned ap3_mode(AP3DSHState *s)
{
    return s->regs[AP3_CTRL6] & AP3_CTRL6_FIFO ? s->regs[AP3_FIFO_CTRL] >> 5 : 0;
}

static uint8_t ap3_fifo_src(AP3DSHState *s)
{
    return (s->level > (s->regs[AP3_FIFO_CTRL] & 0x1f) ? 0x80 : 0) | (s->overrun ? 0x40 : 0) |
           (s->level ? 0 : 0x20) | MIN(s->level, 0x1f);
}

static void ap3_update(AP3DSHState *s)
{
    bool high = s->regs[AP3_CTRL3] & AP3_CTRL3_HIGH;
    uint8_t c6 = s->regs[AP3_CTRL6], src = ap3_fifo_src(s);
    bool on = (s->regs[AP3_CTRL3] & AP3_CTRL3_INT1) && ap3_mode(s) &&
              (((c6 & AP3_CTRL6_WTM) && (src & 0x80)) || ((c6 & AP3_CTRL6_ORUN) && (src & 0x40)));

    qemu_set_irq(s->pin[0], on == high);
    qemu_set_irq(s->pin[1], !high);
}

/* What the part reads now, in counts at CTRL5's full scale. */
static void ap3_measure(AP3DSHState *s, int16_t out[3])
{
    static const double mg[8] = { 0.06, 0.12, 0.18, 0.24, 0.49, 0.49, 0.49, 0.49 };     /* per count: 2, 4, 6, 8, 16 g */
    LIS302DLState *accel = &s->parent_obj;
    double counts = 1000 / (64 * mg[(s->regs[AP3_CTRL5] >> 3) & 7]);

    lis302dl_sample(accel, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    out[0] = CLAMP(lround(accel->out_x * counts), INT16_MIN, INT16_MAX);
    out[1] = CLAMP(lround(accel->out_y * counts), INT16_MIN, INT16_MAX);
    out[2] = CLAMP(lround(accel->out_z * counts), INT16_MIN, INT16_MAX);
}

/* The FIFO fills only while it's on; without it a sample is taken as it's read. */
static void ap3_schedule(AP3DSHState *s)
{
    static const uint32_t period_us[10] = { 0, 320000, 160000, 80000, 40000, 20000, 10000, 2500, 1250, 625 };
    unsigned rate = MIN(s->regs[AP3_CTRL4] >> 4, 9);

    if (rate && ap3_mode(s)) {
        timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + period_us[rate] * 1000LL);
    } else {
        timer_del(s->timer);
    }
}

static void ap3_tick(void *opaque)
{
    AP3DSHState *s = opaque;

    if (s->level == AP3_SLOTS) {
        s->overrun = true;
        if (ap3_mode(s) != 1) {          /* a stream drops its oldest sample; FIFO mode stops */
            memmove(s->fifo, s->fifo + 3, 3 * sizeof(int16_t) * --s->level);
        }
    }
    if (s->level < AP3_SLOTS) {
        ap3_measure(s, s->fifo + 3 * s->level++);
    }
    ap3_update(s);
    ap3_schedule(s);
}

static uint8_t ap3_recv(I2CSlave *i2c)
{
    AP3DSHState *s = AP3DSH(i2c);
    LIS302DLState *accel = &s->parent_obj;
    uint8_t reg = accel->cmd & 0x7f, value;

    if (reg == AP3_OUT_X_L) {
        int16_t now[3];

        if (ap3_mode(s) && s->level) {
            memcpy(now, s->fifo, sizeof(now));
        } else {
            ap3_measure(s, now);
        }
        for (int i = 0; i < 3; i++) {
            stw_le_p(&s->regs[AP3_OUT_X_L + 2 * i], now[i]);
        }
    }
    value = reg == AP3_FIFO_SRC ? ap3_fifo_src(s) : s->regs[reg];
    accel->cmd = reg == AP3_OUT_Z_H ? AP3_OUT_X_L : reg + 1;    /* a burst goes on with the next sample */
    if (reg == AP3_OUT_Z_H && ap3_mode(s) && s->level) {
        memmove(s->fifo, s->fifo + 3, 3 * sizeof(int16_t) * --s->level);
        s->overrun = false;
        ap3_update(s);
    }
    return value;
}

static int ap3_send(I2CSlave *i2c, uint8_t data)
{
    AP3DSHState *s = AP3DSH(i2c);
    LIS302DLState *accel = &s->parent_obj;
    uint8_t reg = accel->cmd & 0x7f;

    if (!accel->pointer_set) {
        accel->cmd = data;
        accel->pointer_set = true;
        return 0;
    }
    accel->cmd = reg + 1;
    if (reg < AP3_CTRL4 || (reg >= AP3_STATUS && reg != AP3_FIFO_CTRL)) {
        return 0;                        /* offsets and state machines: not modeled */
    }
    s->regs[reg] = reg == AP3_CTRL6 ? data & ~AP3_CTRL6_BOOT : data;
    if (!ap3_mode(s)) {
        s->level = 0;
        s->overrun = false;
    }
    ap3_update(s);
    if (reg == AP3_CTRL4 || !ap3_mode(s) || !timer_pending(s->timer)) {
        ap3_schedule(s);
    }
    return 0;
}

static void ap3_reset(DeviceState *dev)
{
    AP3DSHState *s = AP3DSH(dev);

    timer_del(s->timer);
    memset(s->regs, 0, sizeof(s->regs));
    s->regs[ACCEL_WHOAMI] = ACCEL_WHOAMI_AP3DSH;
    s->regs[AP3_TEMP] = 11;              /* 25 C */
    s->regs[AP3_STATUS] = 0x0f;          /* a sample is always there */
    s->regs[AP3_CTRL3] = AP3_CTRL3_HIGH;
    s->level = 0;
    s->overrun = false;
    ap3_update(s);
}

static void ap3_init(Object *obj)
{
    AP3DSHState *s = AP3DSH(obj);

    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, ap3_tick, s);
    qdev_init_gpio_out(DEVICE(obj), s->pin, 2);
}

static int ap3_post_load(void *opaque, int version_id)
{
    ap3_schedule(opaque);
    return 0;
}

static const VMStateDescription vmstate_ap3 = {
    .name = TYPE_AP3DSH,
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = ap3_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_STRUCT(parent_obj, AP3DSHState, 0, vmstate_lis302dl, LIS302DLState),
        VMSTATE_UINT8_ARRAY(regs, AP3DSHState, 0x80),
        VMSTATE_INT16_ARRAY(fifo, AP3DSHState, AP3_SLOTS * 3),
        VMSTATE_UINT8(level, AP3DSHState),
        VMSTATE_BOOL(overrun, AP3DSHState),
        VMSTATE_END_OF_LIST()
    }
};

static void ap3_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->recv = ap3_recv;
    k->send = ap3_send;
    dc->vmsd = &vmstate_ap3;
    device_class_set_legacy_reset(dc, ap3_reset);
}

static const TypeInfo ap3dsh_info = {
    .name          = TYPE_AP3DSH,
    .parent        = TYPE_LIS302DL,
    .instance_size = sizeof(AP3DSHState),
    .instance_init = ap3_init,
    .class_init    = ap3_class_init,
};

static void lis302dl_register_types(void)
{
    type_register_static(&lis302dl_info);
    type_register_static(&ap3dsh_info);
}

type_init(lis302dl_register_types)

/* Host samples are transient, in device portrait axes; existing sensor mount
 * and CTRL full-scale conversion remain authoritative for guest registers. */
void lis302dl_clear_host_motion(LIS302DLState *s)
{
    s->host_fields = 0;
    s->host_accel_until_ns = s->host_gyro_until_ns = 0;
    memset(s->host_acceleration, 0, sizeof(s->host_acceleration));
    memset(s->host_angular_velocity, 0, sizeof(s->host_angular_velocity));
}
void lis302dl_set_host_motion(LIS302DLState *s, uint32_t fields, const double a[3], const double w[3])
{
    int64_t expires = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 250000000;
    if (fields & 1) { memcpy(s->host_acceleration, a, sizeof(s->host_acceleration)); s->host_accel_until_ns = expires; }
    if (fields & 2) { memcpy(s->host_angular_velocity, w, sizeof(s->host_angular_velocity)); s->host_gyro_until_ns = expires; }
    s->host_fields |= fields;
}
