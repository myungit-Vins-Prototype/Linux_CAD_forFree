#version 440

layout(location = 0) in vec2 logicalUv;
layout(location = 1) in vec2 offset;
layout(location = 2) in vec2 halfSize;
layout(location = 3) in float radius;

layout(std140, binding = 0) uniform GlassParams {
    vec4 options; // Gaussian step in UV, NDC Y sign, framebuffer Y up
} glass;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec2 panelOffset;
layout(location = 2) flat out vec3 panel;

void main() {
    gl_Position = vec4(2.0 * logicalUv.x - 1.0, glass.options.z * (1.0 - 2.0 * logicalUv.y), 0.0, 1.0);
    uv = vec2(logicalUv.x, glass.options.w > 0.0 ? 1.0 - logicalUv.y : logicalUv.y);
    panelOffset = offset;
    panel = vec3(halfSize, radius);
}
