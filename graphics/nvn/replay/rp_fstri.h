// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Fullscreen 3-vertex triangle 4-corner coverage check for safe color LOAD_OP_DONT_CARE.
#pragma once
#include <stdint.h>
#include <string.h>

static inline int rp_fstri_isfinite(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    return ((u >> 52) & 0x7ffu) != 0x7ffu;
}

static inline double rp_fstri_fabs(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    u &= 0x7fffffffffffffffu;
    memcpy(&x, &u, sizeof x);
    return x;
}

static inline float rp_fstri_f16_to_f32(uint16_t h) {
    const uint32_t s = (uint32_t)(h & 0x8000u) << 16;
    const uint32_t e = (uint32_t)(h >> 10) & 0x1fu;
    const uint32_t m = (uint32_t)(h & 0x03ffu);
    uint32_t u;
    if (e == 0) {
        if (m == 0) u = s;
        else {
            uint32_t m2 = m, e2 = 127u - 14u;
            while (!(m2 & 0x0400u)) { m2 <<= 1; e2--; }
            m2 &= 0x03ffu;
            u = s | (e2 << 23) | (m2 << 13);
        }
    } else if (e == 31u) {
        u = s | 0x7f800000u | (m << 13);
    } else {
        u = s | ((e + (127u - 15u)) << 23) | (m << 13);
    }
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static inline int rp_fstri_pt_in(double x0, double y0, double x1, double y1, double x2, double y2,
                                 double area2, double eps, double px, double py) {
    const double s0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
    const double s1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
    const double s2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
    if (area2 > 0.0) return s0 >= -eps && s1 >= -eps && s2 >= -eps;
    return s0 <= eps && s1 <= eps && s2 <= eps;
}

static inline int rp_fstri_covers_rect(const double p[3][2], double rx0, double ry0, double rx1, double ry1) {
    for (int k = 0; k < 3; k++)
        if (!rp_fstri_isfinite(p[k][0]) || !rp_fstri_isfinite(p[k][1])) return 0;
    const double a2 = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]);
    const double abs_a2 = rp_fstri_fabs(a2);
    if (!rp_fstri_isfinite(abs_a2) || abs_a2 < 1e-6) return 0;
    const double eps = 1e-4 * abs_a2;
    return rp_fstri_pt_in(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], a2, eps, rx0, ry0) &&
           rp_fstri_pt_in(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], a2, eps, rx1, ry0) &&
           rp_fstri_pt_in(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], a2, eps, rx0, ry1) &&
           rp_fstri_pt_in(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], a2, eps, rx1, ry1);
}

// Covers full screen in NDC [-1,1]x[-1,1], UV [0,1]x[0,1], or pixel [0,w]x[0,h].
// If has_z: requires constant Z across all 3 vertices (rejects 3D world geometry).
// If has_w: requires constant positive W (e.g. 1.0).
static inline int rp_fstri_covers_screen(const double xy[3][2], const double z[3], int has_z,
                                         const double w[3], int has_w, uint32_t rt_w, uint32_t rt_h) {
    if (has_z) {
        if (!rp_fstri_isfinite(z[0]) || !rp_fstri_isfinite(z[1]) || !rp_fstri_isfinite(z[2])) return 0;
        if (rp_fstri_fabs(z[1] - z[0]) > 1e-3 || rp_fstri_fabs(z[2] - z[0]) > 1e-3) return 0;
    }
    if (has_w) {
        if (!rp_fstri_isfinite(w[0]) || !rp_fstri_isfinite(w[1]) || !rp_fstri_isfinite(w[2])) return 0;
        if (w[0] <= 0.0 || rp_fstri_fabs(w[1] - w[0]) > 1e-3 || rp_fstri_fabs(w[2] - w[0]) > 1e-3) return 0;
    }
    double minx = xy[0][0], miny = xy[0][1];
    for (int k = 1; k < 3; k++) {
        if (xy[k][0] < minx) minx = xy[k][0];
        if (xy[k][1] < miny) miny = xy[k][1];
    }
    if (rp_fstri_covers_rect(xy, -1.0, -1.0, 1.0, 1.0)) return 1;
    // UV [0,1] and pixel [0,W]x[0,H] triangles live in the non-negative quadrant; never confuse a clipped NDC tri with UV/pixel.
    if (minx >= -1e-3 && miny >= -1e-3) {
        if (rp_fstri_covers_rect(xy, 0.0, 0.0, 1.0, 1.0)) return 1;
        if (rt_w > 1 && rt_h > 1 && rp_fstri_covers_rect(xy, 0.0, 0.0, (double)rt_w, (double)rt_h)) return 1;
    }
    return 0;
}
