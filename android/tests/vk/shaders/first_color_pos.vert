// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#version 450
#if POS_WIDTH == 2
layout(location = 0) in vec2 position;
#elif POS_WIDTH == 3
layout(location = 0) in vec3 position;
#else
layout(location = 0) in vec4 position;
#endif
layout(location = 0) flat out int instance_id;
void main() {
    // 模拟 Ryujinx 的两级 Position 访问及标量重写。
    gl_PointSize = 1.0;
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_Position.x = position.x;
    gl_Position.y = position.y;
#if POS_WIDTH >= 3
    gl_Position.z = position.z;
#endif
#if DEPENDENT
    gl_Position.x += float(gl_VertexIndex);
#endif
    gl_Position.w = 1.0;
    instance_id = gl_InstanceIndex;
}
