$input a_position, a_normal, a_color0, a_texcoord0
$output v_color, v_normal, v_position, v_clip

#include <bgfx_shader.sh>

uniform vec4 u_forgeClip;
uniform vec4 u_forgeStrokeScale;

void main()
{
    vec4 world = mul(u_model[0], vec4(a_position, 1.0));
    float clipped = a_texcoord0.x;
    gl_Position = clipped < 0.0 ? world : mul(u_viewProj, world);
    v_color = a_color0;
    vec4 normal = mul(u_model[0], vec4(a_normal, 0.0));
    v_normal = mul(u_view, normal).xyz;
    v_position = mul(u_view, world).xyz;
    v_clip = vec2(clipped > 0.0 ? dot(u_forgeClip, world) : 1.0, a_texcoord0.y);
    // Material::FaceEdge e Material::SketchStroke. Un semispessore per lato.
    if (a_texcoord0.y == 5.0 || a_texcoord0.y == 6.0)
    {
        vec2 direction = mul(u_viewProj, normal).xy / u_forgeStrokeScale.xy;
        vec2 across = vec2(-direction.y, direction.x) * inversesqrt(max(dot(direction, direction), 1e-12));
        float widthScale = a_texcoord0.y == 6.0 ? u_forgeStrokeScale.w : 1.0;
        gl_Position.xy += across * u_forgeStrokeScale.xy * (widthScale * gl_Position.w);
        gl_Position.z -= u_forgeStrokeScale.z * gl_Position.w;
        v_normal = vec3_splat(0.0);
    }
}
