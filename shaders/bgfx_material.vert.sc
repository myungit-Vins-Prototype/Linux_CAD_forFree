$input a_position, a_normal
$output v_normal, v_position, v_localXY

#include <bgfx_shader.sh>

void main()
{
    vec4 world = mul(u_model[0], vec4(a_position, 1.0));
    gl_Position = mul(u_viewProj, world);
    v_normal = mul(u_model[0], vec4(a_normal, 0.0)).xyz;
    v_position = world.xyz;
    v_localXY = a_position.xy;
}
