#include <bgfx_shader.sh>

uniform vec4 u_surfaceProperties;

void main()
{
    // Profondità codificata su due canali per usare lo stesso target RGBA8
    // su Vulkan, Metal, D3D11 ed EGL.
    vec2 depth = fract(gl_FragCoord.z * vec2(1.0, 255.0));
    depth.x -= depth.y / 255.0;
    gl_FragColor = vec4(depth, u_surfaceProperties.z, 1.0);
}
