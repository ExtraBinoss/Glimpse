#pragma once
#include <math.h>

typedef struct {
    double yaw, pitch, x, y, zoom;
    gboolean wire;
} Camera;

static void camera_reset(Camera *c) {
    *c = (Camera){ .yaw = -.38, .pitch = .23, .zoom = 1 };
}

/* Distances are in logical pixels and time in seconds. Keep the unconsumed
 * distance rather than adding a fixed angle per frame. Exponential decay
 * then has the same integral at 60 Hz, 144 Hz and after a missed frame. */
typedef struct {
    double dx, dy, vx, vy, coast_x, coast_y;
    double zoom_target;
    guint32 sample_ms;
    gboolean panning, dragging;
} CameraMotion;

static void camera_sample(CameraMotion *m, double dx, double dy, guint32 now) {
    double dt = (now - m->sample_ms) * .001;
    m->sample_ms = now;
    /* Low-pass the pointer speed over 45 ms. Multiple motion events may
     * carry the same millisecond timestamp. */
    double decay = exp(-dt / .045);
    double gain = dt > 0 ? (1 - decay) / dt : 1 / .045;
    m->vx = m->vx * decay + dx * gain;
    m->vy = m->vy * decay + dy * gain;
    m->dx += dx;
    m->dy += dy;
}

static double coast_time(const CameraMotion *m) {
    return m->panning ? .155 : .265;
}

static void camera_release(CameraMotion *m, guint32 now) {
    m->dragging = FALSE;
    guint32 idle = now - m->sample_ms;
    double speed = hypot(m->vx, m->vy);
    if (idle >= 100 || speed < 35) return;
    double scale = coast_time(m) * exp(-(double)idle / 45.) * MIN(1., 1300. / speed);
    m->coast_x = m->vx * scale;
    m->coast_y = m->vy * scale;
}

static double consume(double *distance, double decay) {
    double old = *distance;
    *distance *= decay;
    if (fabs(*distance) < .04) *distance = 0;
    return old - *distance;
}

static gboolean camera_step(Camera *c, CameraMotion *m, double dt) {
    double follow = exp(-dt / .014);
    double coast = exp(-dt / coast_time(m));
    double dx = consume(&m->dx, follow) + consume(&m->coast_x, coast);
    double dy = consume(&m->dy, follow) + consume(&m->coast_y, coast);
    if (m->panning) {
        c->x += dx;
        c->y += dy;
    } else {
        c->yaw = remainder(c->yaw + dx*.009, 2*G_PI);
        c->pitch = CLAMP(c->pitch + dy*.009, -G_PI_2, G_PI_2);
        if (fabs(c->pitch) == G_PI_2) m->dy = m->coast_y = 0;
    }
    if (m->zoom_target != c->zoom) {
        double remaining = log(c->zoom / m->zoom_target) * exp(-dt / .07);
        c->zoom = fabs(remaining) < .00015 ? m->zoom_target :
                  m->zoom_target * exp(remaining);
    }
    return m->dx || m->dy || m->coast_x || m->coast_y || m->zoom_target != c->zoom;
}

/* GLSL column-major. Rotate around world Y followed by camera X. */
static void camera_rotation(const Camera *c, float m[9]) {
    const double cy = cos(c->yaw), sy = sin(c->yaw);
    const double cx = cos(c->pitch), sx = sin(c->pitch);
    m[0] = cy; m[1] = sx*sy; m[2] = -cx*sy;
    m[3] = 0;  m[4] = cx;    m[5] = sx;
    m[6] = sy; m[7] = -sx*cy; m[8] = cx*cy;
}

/* Bounding sphere normalized to unit radius, eye distance 3. Its apparent
 * radius on the unit focal plane is 1/sqrt(3² - 1). Keep the toolbar clear. */
static void camera_projection(const Camera *c, int width, int height, float v[4]) {
    double w = MAX(1, width), h = MAX(1, height);
    double bottom = MIN(74., h * .25);
    double scale = sqrt(8.) * .91 * MIN(w, h - bottom) * c->zoom;
    v[0] = scale / w;
    v[1] = scale / h;
    v[2] = 2 * c->x / w;
    v[3] = (bottom - 2 * c->y) / h;
}
