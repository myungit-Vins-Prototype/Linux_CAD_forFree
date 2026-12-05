$input v_uv

#include <bgfx_shader.sh>

SAMPLER2D(s_forgeGlass, 0);

uniform vec4 u_forgeGlassParams;
uniform vec4 u_forgeGlassRect;

void main()
{
    vec2 uv = vec2(v_uv.x, u_forgeGlassParams.w > 0.0 ? 1.0 - v_uv.y : v_uv.y);
    float radius = u_forgeGlassParams.z;
    if (radius < 0.0) {
        gl_FragColor = vec4(texture2D(s_forgeGlass, uv).rgb, 1.0);
        return;
    }
    vec2 stepUv = u_forgeGlassParams.xy;
    if (stepUv.x > 0.0 && stepUv.y > 0.0) {
        vec2 q = abs(v_uv * stepUv - u_forgeGlassRect.xy) - u_forgeGlassRect.zw + radius;
        float d = length(max(q, vec2_splat(0.0))) + min(max(q.x, q.y), 0.0) - radius;
        float aa = max(fwidth(d), 0.0001);
        float coverage = 1.0 - smoothstep(-0.5 * aa, 0.5 * aa, d);
        gl_FragColor = vec4(texture2D(s_forgeGlass, uv).rgb, coverage);
        return;
    }
    const float weights[7] = {0.137022816, 0.129618031, 0.109719294, 0.083108539,
                              0.056331764, 0.034166942, 0.018544022};
    vec3 rgb = texture2D(s_forgeGlass, uv).rgb * weights[0];
    for (int i = 1; i < 7; ++i) {
        vec2 offset = stepUv * float(i);
        rgb += (texture2D(s_forgeGlass, uv + offset).rgb + texture2D(s_forgeGlass, uv - offset).rgb) * weights[i];
    }
    gl_FragColor = vec4(rgb, 1.0);
}
