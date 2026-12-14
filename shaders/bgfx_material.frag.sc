$input v_normal, v_position, v_localXY

#include <bgfx_shader.sh>

SAMPLER2D(s_materialShadow, 0);
SAMPLER2D(s_materialEnvironment, 1);
SAMPLER2D(s_bodyTexture, 2);
SAMPLER2D(s_renderLights, 3);
#include "bgfx_render_texture.sh"
uniform vec4 u_bodyTextureRect;
uniform vec4 u_bodyTextureProjection;
uniform vec4 u_sceneImages;
uniform mat4 u_materialShadowMatrix;
uniform vec4 u_materialCamera;
uniform vec4 u_renderLightInfo;
uniform vec4 u_surfaceMaterial;
uniform vec4 u_surfaceProperties;
uniform vec4 u_materialStage;
uniform vec4 u_materialOptions;

// L'ambiente è definito da pannelli rettangolari nello spazio mondo. La
// rugosità allarga la risposta direzionale e ne abbassa il picco.
float studioPanel(vec3 ray, vec3 center, vec2 extent, float spread)
{
    vec3 axis = normalize(center);
    vec3 x = normalize(cross(vec3(0.0, 0.0, 1.0), axis));
    vec3 y = cross(axis, x);
    float front = dot(ray, axis);
    vec2 uv = abs(vec2(dot(ray, x), dot(ray, y))) / max(front, 0.001);
    vec2 filterWidth = vec2_splat(spread) + min(fwidth(uv) * 0.65, vec2_splat(0.06));
    vec2 weight = 1.0 - smoothstep(max(vec2_splat(0.0), extent - filterWidth), extent + filterWidth, uv);
    vec2 energy = extent / (extent + vec2_splat(0.65 * spread));
    return weight.x * weight.y * energy.x * energy.y * step(0.001, front);
}

vec3 studioEnvironment(vec3 ray, float roughness)
{
    float spread = 0.018 + roughness * roughness * 1.2;
    vec3 radiance = mix(vec3(0.068, 0.078, 0.10), vec3(0.23, 0.28, 0.37), smoothstep(-0.2, 0.9, ray.z));
    radiance += vec3(3.0, 2.72, 2.48) * studioPanel(ray, vec3(-0.58, -0.57, 0.59), vec2(0.16, 0.63), spread);
    radiance += vec3(1.12, 1.58, 2.35) * studioPanel(ray, vec3(0.70, -0.12, 0.50), vec2(0.12, 0.57), spread);
    radiance += vec3(1.26, 1.39, 1.64) * studioPanel(ray, vec3(0.15, 0.52, 1.0), vec2(0.59, 0.28), spread);
    return radiance;
}

// In HLSL un const globale senza static occupa uno slot del buffer uniform.
CONST(float pi) = 3.14159265359;

vec3 hdrRadiance(vec3 direction, float lod)
{
    vec2 uv = vec2(0.5 + atan2(direction.y, direction.x) / (2.0 * pi),
                   acos(clamp(direction.z, -1.0, 1.0)) / pi);
    return u_sceneImages.x * texture2DLod(s_materialEnvironment, uv, lod).rgb;
}

vec3 fresnelSchlick(vec3 f0, float cosine)
{
    float x = 1.0 - clamp(cosine, 0.0, 1.0);
    return f0 + (1.0 - f0) * (x * x * x * x * x);
}

float distributionGGX(float nh, float alpha2)
{
    float d = nh * nh * (alpha2 - 1.0) + 1.0;
    return alpha2 / max(pi * d * d, 0.0000001);
}

float visibilitySmith(float nv, float nl, float alpha2)
{
    float v = nl * sqrt(nv * nv * (1.0 - alpha2) + alpha2);
    float l = nv * sqrt(nl * nl * (1.0 - alpha2) + alpha2);
    return 0.5 / max(v + l, 0.00001);
}

// Campionamento deterministico della BRDF sull'HDRI in spazio lineare.
// Il livello mip deriva dall'angolo solido rappresentato da ciascun campione.
vec3 integrateReflection(vec3 n, vec3 view, vec3 f0, float alpha2)
{
    const int samples = 32;
    const float invSamples = 1.0 / 32.0;
    float nv = max(dot(n, view), 0.001);
    vec3 up = abs(n.z) < 0.98 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, n));
    vec3 bitangent = cross(n, tangent);
    float texelAngle = 4.0 * pi * exp2(-2.0 * u_sceneImages.y);
    vec3 sum = vec3_splat(0.0);
    for (int i = 0; i < samples; ++i) {
        float u = (float(i) + 0.5) * invSamples;
        float phi = 2.0 * pi * fract(float(i) * 0.61803398875);
        float c = sqrt((1.0 - u) / (1.0 + (alpha2 - 1.0) * u));
        float s = sqrt(max(1.0 - c * c, 0.0));
        vec3 h = normalize(c * n + s * (cos(phi) * tangent + sin(phi) * bitangent));
        float vh = dot(view, h);
        vec3 direction = reflect(-view, h);
        float nl = dot(n, direction);
        if (nl <= 0.0 || vh <= 0.0) continue;
        float pdf = distributionGGX(c, alpha2) * c / max(4.0 * vh, 0.0001);
        float lod = clamp(0.5 * log2(invSamples / max(pdf * texelAngle, 0.000001)), 0.0, u_sceneImages.y);
        float weight = 4.0 * nl * visibilitySmith(nv, nl, alpha2) * vh / max(c, 0.001);
        sum += hdrRadiance(direction, lod) * fresnelSchlick(f0, vh) * weight;
    }
    return sum * invSamples;
}

vec3 diffuseEnvironment(vec3 n)
{
    if (u_sceneImages.x < 0.0)
        return mix(vec3(0.09, 0.095, 0.11), vec3(0.26, 0.28, 0.31), clamp(0.5 + 0.5 * n.z, 0.0, 1.0));
    const int samples = 12;
    vec3 up = abs(n.z) < 0.98 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, n));
    vec3 bitangent = cross(n, tangent);
    vec3 sum = vec3_splat(0.0);
    for (int i = 0; i < samples; ++i) {
        float u = (float(i) + 0.5) / float(samples);
        float phi = 2.0 * pi * fract(float(i) * 0.61803398875);
        vec3 direction = sqrt(1.0 - u) * n + sqrt(u) * (cos(phi) * tangent + sin(phi) * bitangent);
        sum += hdrRadiance(direction, max(0.0, u_sceneImages.y - 3.5));
    }
    return sum / float(samples);
}

float shadowVisibility(vec3 position, float bias)
{
    if (u_materialOptions.y < 0.5) return 1.0;
    vec4 clip = mul(u_materialShadowMatrix, vec4(position, 1.0));
    vec3 projected = clip.xyz / clip.w;
    vec2 uv = vec2(projected.x, projected.y * u_materialOptions.z) * 0.5 + 0.5;
    if (any(lessThan(uv, vec2_splat(0.0))) || any(greaterThan(uv, vec2_splat(1.0)))) return 1.0;
    if (abs(projected.z) > 1.0) return 1.0;
    float depth = projected.z * 0.5 + 0.5 - bias;
    float visible = 0.0;
    // PCF gaussiano. La sfocatura si allarga lontano dal contatto.
    float distance = abs(position.y - u_materialStage.y) / u_materialStage.w;
    float width = u_materialOptions.w * mix(1.4, 5.5, smoothstep(0.05, 0.6, distance));
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec3 stored = texture2D(s_materialShadow, uv + vec2(float(x), float(y)) * width).rgb;
            float sampleDepth = dot(stored.rg, vec2(1.0, 1.0 / 255.0));
            float transmission = 1.0 - (1.0 - step(depth, sampleDepth)) * stored.b;
            visible += transmission * float((3 - abs(x)) * (3 - abs(y)));
        }
    }
    return visible / 81.0;
}

vec3 displayColor(vec3 rgb)
{
    vec3 mapped = rgb * (2.51 * rgb + 0.03) / (rgb * (2.43 * rgb + 0.59) + 0.14);
    return pow(clamp(mapped, 0.0, 1.0), vec3_splat(1.0 / 2.2));
}

vec4 renderLamp(int index)
{
    int width = int(u_renderLightInfo.y);
    vec2 uv = (vec2(float(index % width), float(index / width)) + 0.5) / u_renderLightInfo.yz;
    // La tabella delle luci ha un solo livello. Il LOD esplicito evita
    // derivate implicite nel ciclo a lunghezza variabile su Direct3D 11.
    return texture2DLod(s_renderLights, uv, 0.0);
}

vec3 illuminate(vec3 position, vec3 n, vec3 view, vec3 color, float roughness, float metallic, vec3 f0, float shadow)
{
    vec3 result = vec3_splat(0.0);
    float nv = max(dot(n, view), 0.001);
    for (int i = 0; i < int(u_renderLightInfo.x); ++i) {
        vec4 lamp = renderLamp(2 * i);
        vec4 flux = renderLamp(2 * i + 1);
        if (dot(flux.rgb, flux.rgb) <= 0.000001) continue;
        vec3 direction = lamp.xyz - position;
        float d2 = max(dot(direction, direction), 0.0000001);
        vec3 l = direction * inversesqrt(d2);
        float nl = max(dot(n, l), 0.0);
        if (nl <= 0.0) continue;
        vec3 h = normalize(view + l);
        float nh = max(dot(n, h), 0.0);
        vec3 f = fresnelSchlick(f0, dot(view, h));
        // Le sorgenti estese allargano il lobo speculare secondo il loro
        // raggio angolare, limitando i picchi delle lampade puntiformi.
        float alpha = max(roughness * roughness, min(0.6, flux.w * inversesqrt(d2)));
        float alpha2 = alpha * alpha;
        float specular = distributionGGX(nh, alpha2) * visibilitySmith(nv, nl, alpha2);
        vec3 diffuse = (1.0 - f) * (1.0 - metallic) * color / pi;
        float attenuation = min(8.0, lamp.w / d2);
        float visibility = float(i) == u_sceneImages.w ? shadow : 1.0;
        result += (diffuse + f * specular) * flux.rgb * (nl * attenuation * visibility * 1.7);
    }
    return result;
}

void main()
{
    bool floor = u_surfaceProperties.w < 0.0;
    float ior = abs(u_surfaceProperties.w);
    float contrast = (ior - 1.0) / (ior + 1.0);
    vec3 n = normalize(v_normal);
    vec3 view = normalize(u_materialCamera.xyz);
    if (dot(n, view) < 0.0) n = -n;
    float roughness = clamp(u_surfaceProperties.y, 0.065, 1.0);
    float metallic = u_surfaceProperties.x;
    vec3 color = u_surfaceMaterial.rgb;
    if (u_surfaceMaterial.a > 0.0)
    {
        if (floor)
            color *= floorTextureColor(v_localXY, u_bodyTextureRect, u_surfaceMaterial.a);
        else
            color *= renderTextureColor((v_position - u_bodyTextureProjection.xyz) / u_bodyTextureProjection.w,
                                        n, u_bodyTextureRect, u_surfaceMaterial.a);
    }
    vec3 dielectric = vec3_splat(contrast * contrast);
    vec3 f0 = mix(dielectric, color, metallic);
    float shadow = shadowVisibility(v_position + (floor ? vec3_splat(0.0) : n * u_materialStage.w * 0.003),
                                    floor ? 0.0014 : 0.0025);
    if (floor && u_sceneImages.z > 0.5) {
        gl_FragColor = vec4(displayColor(color * 0.07), (1.0 - shadow) * 0.55);
        return;
    }
    vec3 f = fresnelSchlick(f0, max(dot(n, view), 0.0));
    vec3 direct = illuminate(v_position, n, view, color, roughness, metallic, f0, shadow);
    vec3 ambient = vec3_splat(0.065) * color * (1.0 - metallic);
    if (u_materialOptions.x > 0.5) {
        vec3 diffuse = diffuseEnvironment(n) * color * (1.0 - metallic) * (1.0 - f);
        vec3 specular;
        if (u_sceneImages.x >= 0.0) {
            float alpha = roughness * roughness;
            specular = integrateReflection(n, view, f0, alpha * alpha);
        } else {
            specular = studioEnvironment(reflect(-view, n), roughness) * f * mix(1.0, 0.5, roughness);
        }
        ambient += diffuse + specular;
    }
    vec3 rgb = direct + ambient;
    if (floor) {
        vec2 ground = (v_position.xy - u_materialStage.xy) / u_materialStage.w;
        rgb *= mix(1.0, 0.59, smoothstep(0.45, 3.2, length(ground * vec2(0.82, 0.62))));
    }
    float opacity = u_surfaceProperties.z;
    // Il raster miscela il fondale e conserva il riflesso del vetro.
    // La deviazione dei raggi attraverso la geometria è nel path tracing.
    float reflection = (1.0 - opacity) * (ior > 1.0 ? fresnelSchlick(dielectric, max(dot(n, view), 0.0)).x : 0.0);
    vec3 result = opacity * displayColor(rgb);
    if (reflection > 0.0 && u_materialOptions.x > 0.5) {
        vec3 ray = reflect(-view, n);
        vec3 reflected = u_sceneImages.x >= 0.0
            ? hdrRadiance(ray, roughness * u_sceneImages.y) : studioEnvironment(ray, roughness);
        result += reflection * displayColor(reflected);
    }
    float alpha = opacity + reflection;
    gl_FragColor = vec4(result / max(alpha, 0.00001), alpha);
}
