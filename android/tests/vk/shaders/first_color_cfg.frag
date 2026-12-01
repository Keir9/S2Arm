// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
layout(early_fragment_tests) in;
layout(location = 0) flat in int instance_id;
layout(location = 0) out vec4 color;
#if USE_BINDINGS
layout(std140, set = 0, binding = 0) uniform Support {
    layout(offset = 1408) float point_scale;
};
layout(std140, set = 0, binding = 1) uniform Driver {
    layout(offset = 1552) float max_point_size;
    layout(offset = 1604) uint base_instance;
};
layout(std140, set = 0, binding = 2) uniform User {
    vec4 rgba;
};
layout(std140, set = 0, binding = 3) uniform C1 {
    vec4 program_constant;
};
layout(std140, set = 0, binding = 4) uniform DriverHandles {
    layout(offset = 1392) uint sampler_handle;
};
#endif
void main() {
#if USE_BINDINGS
    color = point_scale == 1.0 && max_point_size == 2047.0 && base_instance == 7u &&
            program_constant.r == 1.0 && sampler_handle == 3145728u
            ? rgba : vec4(1.0, 0.0, 0.0, 1.0);
#else
    if (gl_FragCoord.x + float(instance_id) < 8.0) {
        color = vec4(0.0, 1.0, 0.0, 1.0);
    } else {
        color.r = 0.0;
        color.g = 1.0;
        color.b = 0.0;
#if !MISSING_ALPHA
        color.a = 1.0;
#endif
    }
#endif
#if WRITE_SAMPLE_MASK
    gl_SampleMask[0] = 0;
#endif
#if WRITE_DEPTH
    gl_FragDepth = 0.5;
#endif
}
