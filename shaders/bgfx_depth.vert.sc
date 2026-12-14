$input a_position, a_texcoord0
$output v_clip

#include <bgfx_shader.sh>

uniform vec4 u_forgeClip;

void main()
{
    vec4 world = mul(u_model[0], vec4(a_position, 1.0));
    float clipped = a_texcoord0.x;
    gl_Position = clipped < 0.0 ? world : mul(u_viewProj, world);
    v_clip = vec2(clipped > 0.0 ? dot(u_forgeClip, world) : 1.0, 0.0);
}
