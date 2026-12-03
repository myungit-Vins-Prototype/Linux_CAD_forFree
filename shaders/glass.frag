#version 440

layout(location = 0) in vec2 uv;
layout(location = 1) in vec2 panelOffset;
layout(location = 2) flat in vec3 panel;

layout(std140, binding = 0) uniform GlassParams {
    vec4 options;
} glass;
layout(binding = 1) uniform sampler2D sourceTexture;
layout(location = 0) out vec4 fragmentColor;

void main() {
    vec2 stepUv = glass.options.xy;
    if (stepUv == vec2(0.0)) {
        if (panel.z < 0.0) {
            fragmentColor = vec4(texture(sourceTexture, uv).rgb, 1.0);
            return;
        }
        vec2 q = abs(panelOffset) - panel.xy + panel.z;
        float distance = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - panel.z;
        float aa = max(fwidth(distance), 0.0001);
        float coverage = 1.0 - smoothstep(-0.5 * aa, 0.5 * aa, distance);
        fragmentColor = vec4(texture(sourceTexture, uv).rgb, coverage);
        return;
    }
    // Same Gaussian weights as the OpenGL compositor, sampled at half size.
    const float weights[7] = float[7](0.137022816, 0.129618031, 0.109719294, 0.083108539,
                                      0.056331764, 0.034166942, 0.018544022);
    vec3 color = texture(sourceTexture, uv).rgb * weights[0];
    for (int i = 1; i < 7; ++i) {
        vec2 delta = float(i) * stepUv;
        color += (texture(sourceTexture, uv + delta).rgb + texture(sourceTexture, uv - delta).rgb) * weights[i];
    }
    fragmentColor = vec4(color, 1.0);
}
