#pragma once
#include <glib.h>
#include <math.h>

// Underdamped unit-mass spring. Time is in seconds, velocity in units/s.
// Solve the constant-target interval analytically so 60, 100 and 144 Hz
// share the same trajectory, including velocity when the target reverses.
static inline gboolean lg_spring_response(float *x, float *speed, float target, float dt,
                                          float response, float damping) {
    const float omega = 2.f * G_PI / response;
    const float decay = damping * omega, frequency = omega * sqrtf(1.f - damping*damping);
    float delta = *x - target;
    float envelope = expf(-decay * dt);
    float c = cosf(frequency * dt), s = sinf(frequency * dt);
    float b = (*speed + decay * delta) / frequency;
    float position = envelope * (delta * c + b * s);
    *speed = envelope * frequency * (b * c - delta * s) - decay * position;
    *x = target + position;
    if (fabsf(position) > .0005f || fabsf(*speed) > .01f) return TRUE;
    *x = target;
    *speed = 0;
    return FALSE;
}

static inline gboolean lg_spring_step(float *x, float *speed, float target, float dt) {
    return lg_spring_response(x, speed, target, dt, .20f, .68f);
}
