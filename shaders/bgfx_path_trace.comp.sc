#include <bgfx_compute.sh>
#include "bgfx_path_color.sh"

IMAGE2D_RW(s_pathAccumulation, rgba32f, 0);
IMAGE2D_WO(s_pathOutput, rgba8, 1);
SAMPLER2D(s_pathGeometry, 2);
SAMPLER2D(s_pathEnvironment, 3);
SAMPLER2D(s_pathBackground, 4);
#if FORGECAD_TRACE_OIDN
SAMPLER2D(s_bodyTexture, 5);
IMAGE2D_RW(s_oidnAlbedo, rgba32f, 6);
IMAGE2D_RW(s_oidnNormal, rgba32f, 7);
#else
SAMPLER2D(s_bodyTexture, 6);
IMAGE2D_WO(s_pathGuide, rgba32f, 5);
#endif
#include "bgfx_render_texture.sh"
uniform vec4 u_path[20];

const float pi = 3.14159265359;
const float epsilon = 0.00002;

float random(inout uint state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float(((word >> 22u) ^ word) >> 8u) * (1.0 / 16777216.0);
}

vec4 entry(int index)
{
    int width = int(u_path[5].w);
    vec2 uv = (vec2(float(index % width), float(index / width)) + 0.5) / vec2(u_path[5].w, u_path[6].x);
    return texture2DLod(s_pathGeometry, uv, 0.0);
}

struct Hit
{
    float distance;
    int material;
    vec3 normal;
    vec3 geometric;
};

bool intersects(vec3 low, vec3 high, vec3 origin, vec3 invDirection, float distance)
{
    vec3 a = (low - origin) * invDirection;
    vec3 b = (high - origin) * invDirection;
    vec3 enter = min(a, b);
    vec3 leave = max(a, b);
    return max(max(enter.x, enter.y), max(enter.z, 0.0))
        <= min(min(leave.x, leave.y), min(leave.z, distance));
}

void intersectTriangle(int index, vec3 origin, vec3 direction, inout Hit hit)
{
    int base = int(u_path[5].y) + index * 6;
    vec4 vertex = entry(base);
    vec3 edgeA = entry(base + 1).xyz;
    vec3 edgeB = entry(base + 2).xyz;
    vec3 perpendicular = cross(direction, edgeB);
    float determinant = dot(edgeA, perpendicular);
    if (abs(determinant) < 1e-14)
        return;

    vec3 offset = origin - vertex.xyz;
    vec3 crossOffset = cross(offset, edgeA);
    float u = dot(offset, perpendicular) / determinant;
    float v = dot(direction, crossOffset) / determinant;
    float t = dot(edgeB, crossOffset) / determinant;
    if (u < 0.0 || v < 0.0 || u + v > 1.0 || t <= epsilon || t >= hit.distance)
        return;

    vec3 geometric = normalize(cross(edgeA, edgeB));
    vec3 normal = entry(base + 3).xyz * (1.0 - u - v) + entry(base + 4).xyz * u + entry(base + 5).xyz * v;
    hit.distance = t;
    hit.material = int(vertex.w);
    hit.normal = dot(normal, normal) < 1e-8 ? geometric : normalize(normal);
    hit.geometric = dot(geometric, hit.normal) < 0.0 ? -geometric : geometric;
}

Hit trace(vec3 origin, vec3 direction, float maximumDistance, bool floorEnabled)
{
    Hit hit;
    hit.distance = maximumDistance;
    hit.material = -1;
    hit.normal = vec3(0.0, 0.0, 1.0);
    hit.geometric = hit.normal;
    vec3 floorNormal = u_path[16].xyz;
    float floorDot = dot(floorNormal, direction);
    if (floorEnabled && abs(floorDot) > 1e-8)
    {
        float floorDistance = (u_path[16].w - dot(floorNormal, origin)) / floorDot;
        if (floorDistance > epsilon && floorDistance < hit.distance)
        {
            vec3 relativeHit = origin + floorDistance * direction - u_path[17].xyz;
            vec3 floorX = u_path[18].xyz;
            vec3 floorY = cross(floorNormal, floorX);
            float edge = max(abs(dot(relativeHit, floorX)), abs(dot(relativeHit, floorY)));
            if (u_path[17].w <= 0.0 || edge <= u_path[17].w)
            {
                hit.distance = floorDistance;
                hit.material = -2;
                hit.normal = floorNormal;
                hit.geometric = floorNormal;
            }
        }
    }

    vec3 invDirection = mix(vec3_splat(-1.0), vec3_splat(1.0), step(vec3_splat(0.0), direction))
        / max(abs(direction), vec3_splat(1e-15));
    int node = 0;
    int count = int(u_path[5].x);
    while (node < count)
    {
        vec4 low = entry(node * 2);
        vec4 high = entry(node * 2 + 1);
        int leaf = int(low.w);
        if (!intersects(low.xyz, high.xyz, origin, invDirection, hit.distance))
        {
            node = int(high.w);
        }
        else if (leaf > 0)
        {
            int first = leaf / 8;
            int size = leaf % 8;
            for (int i = 0; i < size; ++i)
                intersectTriangle(first + i, origin, direction, hit);
            node = int(high.w);
        }
        else
        {
            ++node;
        }
    }
    return hit;
}

vec3 fresnel(vec3 base, float cosine)
{
    float x = 1.0 - clamp(cosine, 0.0, 1.0);
    return base + (1.0 - base) * x * x * x * x * x;
}

float smithVisibility(float nv, float nl, float alpha2)
{
    float v = nl * sqrt(nv * nv * (1.0 - alpha2) + alpha2);
    float l = nv * sqrt(nl * nl * (1.0 - alpha2) + alpha2);
    return 0.5 / max(v + l, 1e-8);
}

float distribution(float nh, float alpha2)
{
    float denominator = (1.0 - nh * nh) + nh * nh * alpha2;
    return alpha2 / max(pi * denominator * denominator, 1e-15);
}

float greatest(vec3 v)
{
    return max(v.x, max(v.y, v.z));
}

float transmittance(vec3 origin, vec3 direction, float distance)
{
    float visibility = 1.0;
    for (int layer = 0; layer < 8; ++layer)
    {
        Hit blocker = trace(origin, direction, distance, false);
        if (blocker.material < 0)
            break;

        vec4 material = entry(int(u_path[5].z) + 3 * blocker.material + 1);
        visibility *= 1.0 - material.y;
        if (visibility < 0.001)
            return 0.0;

        float advance = blocker.distance + 2.0 * epsilon;
        origin += direction * advance;
        distance -= advance;
        if (distance <= epsilon)
            break;
    }
    return visibility;
}

vec3 sampleLamp(int index, inout uint state)
{
    vec4 position = u_path[10 + 2 * index];
    float horizontal = 2.0 * random(state) - 1.0;
    float vertical = 2.0 * random(state) - 1.0;
    return position.xyz + u_path[8].xyz * (position.w * horizontal)
        + u_path[9].xyz * (u_path[11 + 2 * index].w * vertical);
}

vec3 directLight(vec3 position, vec3 n, vec3 view, vec3 color, vec3 f0, vec3 diffuse,
                 float alpha2, float opacity, inout uint state)
{
    vec3 sum = vec3_splat(0.0);
    for (int i = 0; i < 2; ++i)
    {
        vec3 radiance = u_path[11 + 2 * i].rgb;
        if (greatest(radiance) <= 0.0)
            continue;

        vec3 delta = sampleLamp(i, state) - position;
        float distance = length(delta);
        vec3 light = delta / max(distance, epsilon);
        float nl = max(dot(n, light), 0.0);
        if (nl <= 0.0)
            continue;

        float visible = transmittance(position + n * (2.0 * epsilon), light, distance - 2.0 * epsilon);
        vec3 h = normalize(view + light);
        float nh = max(dot(n, h), 0.0);
        float nv = max(dot(n, view), epsilon);
        vec3 f = fresnel(f0, dot(view, h));
        vec3 specular = distribution(nh, alpha2) * smithVisibility(nv, nl, alpha2) * f;
        vec3 lambert = diffuse * color * (1.0 - f) * (opacity / pi);
        sum += visible * nl * (lambert + specular) * radiance / max(distance * distance, 0.1);
    }
    return sum;
}

float studioPanel(vec3 ray, vec3 center, vec2 extent)
{
    vec3 axis = normalize(center);
    vec3 x = normalize(cross(vec3(0.0, 0.0, 1.0), axis));
    vec3 y = cross(axis, x);
    float front = dot(ray, axis);
    vec2 uv = abs(vec2(dot(ray, x), dot(ray, y))) / max(front, 0.001);
    vec2 weight = 1.0 - smoothstep(extent - 0.018, extent + 0.018, uv);
    return weight.x * weight.y * step(0.001, front);
}

vec3 environment(vec3 direction)
{
    if (u_path[14].y > 0.5)
    {
        vec2 uv = vec2(0.5 + atan2(direction.y, direction.x) / (2.0 * pi),
                      acos(clamp(direction.z, -1.0, 1.0)) / pi);
        return max(texture2DLod(s_pathEnvironment, uv, 0.0).rgb, vec3_splat(0.0));
    }
    vec3 radiance = mix(vec3(0.068, 0.078, 0.10), vec3(0.23, 0.28, 0.37), smoothstep(-0.2, 0.9, direction.z));
    radiance += vec3(3.0, 2.72, 2.48) * studioPanel(direction, vec3(-0.58, -0.57, 0.59), vec2(0.16, 0.63));
    radiance += vec3(1.12, 1.58, 2.35) * studioPanel(direction, vec3(0.70, -0.12, 0.50), vec2(0.12, 0.57));
    radiance += vec3(1.26, 1.39, 1.64) * studioPanel(direction, vec3(0.15, 0.52, 1.0), vec2(0.59, 0.28));
    return radiance;
}

vec3 photoColor(vec2 uv)
{
    vec2 photoUv = (uv - 0.5) * u_path[14].zw + 0.5;
    return texture2DLod(s_pathBackground, photoUv, 0.0).rgb;
}

vec3 photoRadiance(vec2 uv)
{
    return pathPhotoRadiance(photoColor(uv));
}

vec3 hemisphere(vec3 n, float cosine, float azimuth)
{
    vec3 axis = abs(n.z) < 0.98 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(axis, n));
    float sine = sqrt(max(1.0 - cosine * cosine, 0.0));
    return normalize(n * cosine + sine * (cos(azimuth) * tangent + sin(azimuth) * cross(n, tangent)));
}

vec3 rayOrigin(vec2 uv)
{
    return u_path[1].xyz + u_path[2].xyz * (2.0 * uv.x - 1.0) + u_path[3].xyz * (1.0 - 2.0 * uv.y);
}

vec4 surfaceGuide(vec2 uv)
{
    vec3 direction = u_path[4].xyz;
    Hit hit = trace(rayOrigin(uv), direction, 1e10, u_path[6].z > 0.5);
    if (hit.material == -1)
        return vec4_splat(0.0);

    vec3 normal = hit.normal;
    vec3 n = vec3(dot(normal, u_path[8].xyz), dot(normal, u_path[9].xyz), dot(normal, direction));
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    vec2 signs = step(vec2_splat(0.0), n.xy) * 2.0 - 1.0;
    vec2 oct = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * signs;
    float roughness = hit.material == -2 ? 0.82 : entry(int(u_path[5].z) + 3 * hit.material + 1).x;
    float surface = hit.material == -2 ? 1.0 : float(hit.material + 2);
    return vec4(oct, hit.distance, surface + 0.25 * roughness);
}

vec3 integrate(vec2 uv, inout uint state
#if FORGECAD_TRACE_OIDN
    , out vec3 albedo, out vec3 normal
#endif
)
{
#if FORGECAD_TRACE_OIDN
    albedo = vec3_splat(0.0);
    normal = vec3_splat(0.0);
#endif
    vec3 origin = rayOrigin(uv);
    vec3 direction = u_path[4].xyz;
    vec3 throughput = vec3_splat(1.0);
    vec3 radiance = vec3_splat(0.0);
    bool floorEnabled = u_path[6].z > 0.5;
    bool photo = u_path[14].x > 0.5;
    int bounces = int(u_path[15].z);
    for (int bounce = 0; bounce < bounces; ++bounce)
    {
        Hit hit = trace(origin, direction, 1e10, floorEnabled);
        if (hit.material == -1)
        {
            if (photo && bounce == 0)
            {
                radiance += photoRadiance(uv);
#if FORGECAD_TRACE_OIDN
                albedo = photoColor(uv);
#endif
            }
            else if (u_path[6].w > 0.5 || bounce == 0)
                radiance += throughput * environment(direction);
            break;
        }

        vec3 position = origin + hit.distance * direction;
        bool front = dot(direction, hit.geometric) < 0.0;
        vec3 geometric = front ? hit.geometric : -hit.geometric;
        vec3 n = front ? hit.normal : -hit.normal;
        if (dot(n, -direction) <= epsilon)
            n = geometric;
        vec3 view = -direction;
#if FORGECAD_TRACE_OIDN
        if (bounce == 0)
            normal = vec3(dot(n, u_path[8].xyz), dot(n, u_path[9].xyz), dot(n, view));
#endif
        if (photo && bounce == 0 && hit.material == -2)
        {
#if FORGECAD_TRACE_OIDN
            albedo = photoColor(uv);
#endif
            float total = 0.0;
            float visible = 0.0;
            for (int i = 0; i < 2; ++i)
            {
                vec3 ray = sampleLamp(i, state) - position;
                float distance = length(ray);
                vec3 light = ray / max(distance, epsilon);
                float weight = greatest(u_path[11 + 2 * i].rgb) * max(dot(n, light), 0.0)
                    / max(distance * distance, 0.1);
                if (weight > 0.0)
                    visible += weight * transmittance(position + n * (epsilon * 2.0), light, distance - epsilon * 2.0);
                total += weight;
            }
            radiance += photoRadiance(uv) * (total > 0.0 ? mix(0.22, 1.0, visible / total) : 1.0);
            break;
        }

        vec4 appearance = vec4(u_path[7].rgb, 0.0);
        vec4 properties = vec4(0.82, 1.0, 0.0, 0.0);
        if (hit.material >= 0)
        {
            int base = int(u_path[5].z) + 3 * hit.material;
            appearance = entry(base);
            properties = entry(base + 1);
            if (properties.w > 0.0)
                appearance.rgb *= renderTextureColor(u_path[19].xyz + position * u_path[19].w, n, entry(base + 2), properties.w);
        }
        vec3 color = appearance.rgb;
        float metal = clamp(appearance.w, 0.0, 1.0);
        float opacity = clamp(properties.y, 0.0, 1.0);
#if FORGECAD_TRACE_OIDN
        if (bounce == 0)
            albedo = mix(vec3_splat(1.0), clamp(color, vec3_splat(0.0), vec3_splat(1.0)), opacity);
#endif
        float roughness = clamp(properties.x, 0.035, 1.0);
        float alpha2 = roughness * roughness * roughness * roughness;
        vec3 f0 = mix(vec3_splat(0.04), color, metal * opacity);
        vec3 diffuse = vec3_splat(1.0 - metal);
        radiance += throughput * directLight(position, n, view, color, f0, diffuse, alpha2, opacity, state);

        float nv = max(dot(n, view), epsilon);
        vec3 atView = fresnel(f0, nv);
        float specularWeight = greatest(atView);
        float diffuseWeight = greatest(diffuse * color * (1.0 - atView)) * opacity;
        float transmissionWeight = (1.0 - opacity) * (1.0 - greatest(atView));
        float totalWeight = specularWeight + diffuseWeight + transmissionWeight;
        if (totalWeight <= 0.0)
            break;

        float choice = random(state) * totalWeight;
        float x = random(state);
        float azimuth = 2.0 * pi * random(state);
        vec3 next;
        vec3 weight;
        if (choice < specularWeight)
        {
            float cosine = sqrt((1.0 - x) / ((1.0 - x) + alpha2 * x));
            vec3 h = hemisphere(n, cosine, azimuth);
            float vh = dot(view, h);
            next = reflect(direction, h);
            float nl = dot(n, next);
            if (vh <= 0.0 || nl <= 0.0 || dot(geometric, next) <= 0.0)
                break;

            float ratio = 4.0 * smithVisibility(nv, nl, alpha2) * nl * vh / max(dot(n, h), epsilon);
            weight = fresnel(f0, vh) * (ratio * totalWeight / specularWeight);
        }
        else if (choice < specularWeight + diffuseWeight)
        {
            next = hemisphere(n, sqrt(x), azimuth);
            if (dot(geometric, next) <= 0.0)
                break;

            vec3 h = normalize(view + next);
            weight = diffuse * color * (1.0 - fresnel(f0, dot(view, h))) * (opacity * totalWeight / diffuseWeight);
        }
        else
        {
            bool solid = properties.z > 0.5;
            next = solid ? refract(direction, n, front ? 1.0 / 1.5 : 1.5) : direction;
            if (dot(next, next) < 0.01 || dot(geometric, next) >= 0.0)
                next = solid ? reflect(direction, geometric) : direction;

            // Per il solido distribuisce la tinta sulle due interfacce.
            vec3 tint = mix(vec3_splat(1.0), max(color, vec3_splat(0.0)), 0.75);
            weight = (solid ? sqrt(tint) : tint) * (1.0 - atView) * ((1.0 - opacity) * totalWeight / transmissionWeight);
        }

        throughput *= weight;
        origin = position + geometric * (dot(geometric, next) >= 0.0 ? 2.0 * epsilon : -2.0 * epsilon);
        direction = next;
        if (bounce >= 2)
        {
            float survive = clamp(greatest(throughput), 0.05, 0.95);
            if (random(state) >= survive)
                break;
            throughput /= survive;
        }
    }
    return radiance;
}

NUM_THREADS(8, 8, 1)
void main()
{
    ivec2 local = ivec2(gl_GlobalInvocationID.xy);
    ivec2 pixel = ivec2(local.x, local.y + int(u_path[0].x));
    if (pixel.x >= int(u_path[15].x) || local.y >= int(u_path[0].y) || pixel.y >= int(u_path[15].y))
        return;

    int previous = int(u_path[0].z);
    int current = int(u_path[0].w);
    bool denoise = u_path[15].w > 0.5;
    vec4 sum = vec4_splat(0.0);
    if (previous != 0)
        sum = imageLoad(s_pathAccumulation, pixel);
#if FORGECAD_TRACE_OIDN
    vec4 albedoSum = vec4_splat(0.0);
    vec4 normalSum = vec4_splat(0.0);
    if (previous != 0)
    {
        albedoSum = imageLoad(s_oidnAlbedo, pixel);
        normalSum = imageLoad(s_oidnNormal, pixel);
    }
#else
    else if (denoise)
        imageStore(s_pathGuide, pixel, surfaceGuide((vec2(pixel) + 0.5) / u_path[15].xy));
#endif

    for (int i = 0; i < current; ++i)
    {
        uint state = uint(pixel.x) + 4099u * uint(pixel.y) + 16785407u * uint(previous + i + 1);
        float dx = random(state);
        float dy = random(state);
        vec2 uv = (vec2(pixel) + vec2(dx, dy)) / u_path[15].xy;
#if FORGECAD_TRACE_OIDN
        vec3 albedo, normal;
        vec3 radiance = integrate(uv, state, albedo, normal);
        albedoSum += vec4(albedo, 0.0);
        normalSum += vec4(normal, 0.0);
#else
        vec3 radiance = integrate(uv, state);
#endif
        float lum = pathLuminance(radiance);
        sum += vec4(radiance, denoise ? lum * lum : 0.0);
    }
#if FORGECAD_TRACE_OIDN
    imageStore(s_oidnAlbedo, pixel, albedoSum);
    imageStore(s_oidnNormal, pixel, normalSum);
#endif
    imageStore(s_pathAccumulation, pixel, sum);
    vec3 color = sum.rgb / float(previous + current);
    imageStore(s_pathOutput, pixel, vec4(pathDisplayColor(color), 1.0));
}
