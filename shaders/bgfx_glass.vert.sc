$input a_position
$output v_uv

#include <bgfx_shader.sh>

void main()
{
    v_uv = a_position;
    gl_Position = vec4(2.0 * v_uv.x - 1.0, 1.0 - 2.0 * v_uv.y, 0.0, 1.0);
}
