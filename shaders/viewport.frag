#version 440

layout(location = 0) in vec4 vertexColor;
layout(location = 1) in vec3 viewNormal;
layout(location = 2) in float clipDistance;
layout(location = 3) in vec3 viewPosition;
layout(location = 4) flat in float faceMaterial;

layout(std140, binding = 1) uniform Lighting {
    vec4 ambient;
    vec4 specularShininess;
    vec4 positions[4];
    vec4 colors[4];
    vec4 zebraDirectionFrequency;
    vec4 rectangles[4];
} lighting;

layout(location = 0) out vec4 fragmentColor;

float rectangleReflection(vec3 position, vec3 ray, vec3 center, vec2 halfExtent) {
    float z = max(abs(ray.z), 0.0001);
    float t = (center.z - position.z) * (ray.z < 0.0 ? -1.0 : 1.0) / z;
    vec2 uv = abs((position.xy + t * ray.xy - center.xy) / halfExtent);
    float edge = max(uv.x, uv.y);
    float aa = clamp(fwidth(edge), 0.002, 0.10);
    return (1.0 - smoothstep(1.0 - aa, 1.0 + aa, edge))
        * step(0.0001, t) * step(0.0001, abs(ray.z));
}

void main() {
    if (clipDistance < 0.0)
        discard;

    if (faceMaterial == 3.0) {
        // Passo in pixel fisici, a prescindere dallo zoom del modello.
        int stripe = (int(floor(gl_FragCoord.x)) - int(floor(gl_FragCoord.y))) & 7;
        fragmentColor = stripe < 3 ? vec4(0.45, 0.14, 0.12, 1.0) : vertexColor;
        return;
    }
    if (dot(viewNormal, viewNormal) <= 0.0001) {
        fragmentColor = vertexColor;
        return;
    }
    vec3 n = normalize(viewNormal);
    if (!gl_FrontFacing)
        n = -n;
    if (faceMaterial == 1.0) {
        vec3 reflected = reflect(vec3(0.0, 0.0, -1.0), n);
        vec3 zebra = lighting.zebraDirectionFrequency.xyz;
        float phase = dot(reflected.xy, zebra.xy) * zebra.z * 3.14159265;
        float aa = max(fwidth(phase), 0.002);
        float value = mix(0.035, 0.97, smoothstep(-aa, aa, sin(phase)));
        fragmentColor = vec4(vec3(value), vertexColor.a);
        return;
    }
    vec3 rgb = lighting.ambient.rgb * vertexColor.rgb;
    if (faceMaterial == 2.0)
        rgb += 0.25 * vertexColor.rgb;
    for (int i = 0; i < 4; ++i) {
        if (lighting.colors[i].a == 0.0)
            continue;
        vec4 source = lighting.positions[i];
        vec3 toLight = source.xyz - source.w * viewPosition;
        vec3 direction = toLight * inversesqrt(max(dot(toLight, toLight), 1e-12));
        float diffuse = max(dot(n, direction), 0.0);
        vec2 halfExtent = lighting.rectangles[i].xy;
        bool rectangle = halfExtent.x > 0.0;
        rgb += diffuse * lighting.colors[i].rgb * vertexColor.rgb * (rectangle ? 0.32 : 1.0);
        if (rectangle) {
            float gloss = rectangleReflection(viewPosition, reflect(vec3(0.0, 0.0, -1.0), n), source.xyz, halfExtent);
            rgb += gloss * lighting.colors[i].rgb * lighting.specularShininess.rgb;
        } else if (diffuse > 0.0 && lighting.specularShininess.w > 0.0) {
            // In proiezione ortografica la direzione verso l'osservatore è +Z.
            float specular = pow(max(reflect(-direction, n).z, 0.0), lighting.specularShininess.w);
            rgb += specular * lighting.colors[i].rgb * lighting.specularShininess.rgb;
        }
    }
    fragmentColor = vec4(rgb, vertexColor.a);
}
