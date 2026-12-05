$input v_clip

#include <bgfx_shader.sh>

void main()
{
    if (v_clip.x < 0.0)
        discard;
}
