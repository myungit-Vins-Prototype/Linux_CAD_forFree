$input v_color, v_normal, v_position, v_clip

#include <bgfx_shader.sh>

uniform vec4 u_forgeLighting[11];

void main()
{
    if (v_clip.x < 0.0)
        discard;

    float material = v_clip.y;
    if (material == 3.0) {
        int stripe = (int(floor(gl_FragCoord.x)) - int(floor(gl_FragCoord.y))) & 7;
        gl_FragColor = stripe < 3 ? vec4(0.45, 0.14, 0.12, 1.0) : v_color;
        return;
    }
    if (dot(v_normal, v_normal) <= 0.0001) {
        gl_FragColor = v_color;
        return;
    }
    vec3 n = normalize(v_normal);
    if (!gl_FrontFacing)
        n = -n;
    if (material == 1.0) {
        vec3 reflected = reflect(vec3(0.0, 0.0, -1.0), n);
        vec4 zebra = u_forgeLighting[10];
        float phase = dot(reflected.xy, zebra.xy) * zebra.z * 3.14159265;
        float aa = max(fwidth(phase), 0.002);
        float value = mix(0.035, 0.97, smoothstep(-aa, aa, sin(phase)));
        gl_FragColor = vec4(vec3_splat(value), v_color.a);
        return;
    }
    vec4 specular = u_forgeLighting[1];
    vec3 rgb = u_forgeLighting[0].rgb * v_color.rgb;
    if (material == 2.0)
        rgb += 0.25 * v_color.rgb;
    for (int i = 0; i < 4; ++i) {
        vec4 lightColor = u_forgeLighting[6 + i];
        if (lightColor.a == 0.0)
            continue;
        vec4 source = u_forgeLighting[2 + i];
        vec3 direction = normalize(source.xyz - source.w * v_position);
        float diffuse = max(dot(n, direction), 0.0);
        rgb += diffuse * lightColor.rgb * v_color.rgb;
        if (diffuse > 0.0 && specular.w > 0.0) {
            float gloss = pow(max(reflect(-direction, n).z, 0.0), specular.w);
            rgb += gloss * lightColor.rgb * specular.rgb;
        }
    }
    gl_FragColor = vec4(rgb, v_color.a);
}
