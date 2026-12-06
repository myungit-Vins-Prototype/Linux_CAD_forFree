$input v_uv

#include <bgfx_shader.sh>

SAMPLER2D(s_materialBackdrop, 0);
uniform vec4 u_materialBackdrop;

void main()
{
    vec2 uv = (v_uv - 0.5) * u_materialBackdrop.xy + 0.5;
    vec4 photo = texture2D(s_materialBackdrop, uv);
    vec3 studio = vec3(24.0, 32.0, 45.0) / 255.0;
    gl_FragColor = vec4(mix(studio, photo.rgb, photo.a), 1.0);
}
