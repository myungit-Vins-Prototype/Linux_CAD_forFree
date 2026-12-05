$input a_position, a_normal, a_color0, a_texcoord0
$output v_color, v_normal, v_position, v_clip

#include <bgfx_shader.sh>

uniform vec4 u_forgeClip;

void main()
{
    vec4 world = vec4(a_position, 1.0);
    float clipped = a_texcoord0.x;
    gl_Position = clipped < 0.0 ? world : mul(u_viewProj, world);
    v_color = a_color0;
    v_normal = mul(u_view, vec4(a_normal, 0.0)).xyz;
    v_position = mul(u_view, world).xyz;
    v_clip = vec2(clipped > 0.0 ? dot(u_forgeClip, world) : 1.0, a_texcoord0.y);
}
