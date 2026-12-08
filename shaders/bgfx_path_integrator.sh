// Integratore condiviso tra il programma compute bgfx e il tracciatore CPU.
// I chiamanti forniscono la geometria, il campionamento delle texture e i tipi vettoriali.
const float pi = 3.14159265359;
const float epsilon = 0.00002;

float random(PT_INOUT(uint) state)
{
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float(((word >> 22u) ^ word) >> 8u) * (1.0 / 16777216.0);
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

void intersectTriangle(int index, vec3 origin, vec3 direction, PT_INOUT(Hit) hit)
{
    int base = int(u_path[5].y) + index * 6;
    vec4 vertex = entry(base);
    vec3 edgeA = PT_XYZ(entry(base + 1));
    vec3 edgeB = PT_XYZ(entry(base + 2));
    vec3 perpendicular = cross(direction, edgeB);
    float determinant = dot(edgeA, perpendicular);
    if (abs(determinant) < 1e-14)
        return;

    vec3 offset = origin - PT_XYZ(vertex);
    vec3 crossOffset = cross(offset, edgeA);
    float u = dot(offset, perpendicular) / determinant;
    float v = dot(direction, crossOffset) / determinant;
    float t = dot(edgeB, crossOffset) / determinant;
    if (u < 0.0 || v < 0.0 || u + v > 1.0 || t <= epsilon || t >= hit.distance)
        return;

    vec3 geometric = normalize(cross(edgeA, edgeB));
    vec3 normal = PT_XYZ(entry(base + 3)) * (1.0 - u - v) + PT_XYZ(entry(base + 4)) * u + PT_XYZ(entry(base + 5)) * v;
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
    vec3 floorNormal = PT_XYZ(u_path[16]);
    float floorDot = dot(floorNormal, direction);
    if (floorEnabled && abs(floorDot) > 1e-8)
    {
        float floorDistance = (u_path[16].w - dot(floorNormal, origin)) / floorDot;
        if (floorDistance > epsilon && floorDistance < hit.distance)
        {
            vec3 relativeHit = origin + floorDistance * direction - PT_XYZ(u_path[17]);
            vec3 floorX = PT_XYZ(u_path[18]);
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
        if (!intersects(PT_XYZ(low), PT_XYZ(high), origin, invDirection, hit.distance))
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

vec3 sampleLamp(int base, float halfHeight, PT_INOUT(uint) state)
{
    vec4 position = entry(base);
    float horizontal = 2.0 * random(state) - 1.0;
    float vertical = 2.0 * random(state) - 1.0;
    if (position.w <= 0.0)
        return PT_XYZ(position);
    return PT_XYZ(position) + PT_XYZ(entry(base + 2)) * (position.w * horizontal)
        + PT_XYZ(entry(base + 3)) * (halfHeight * vertical);
}

vec3 directLight(vec3 position, vec3 n, vec3 view, vec3 color, vec3 f0, vec3 diffuse,
                 float alpha2, float opacity, PT_INOUT(uint) state)
{
    vec3 sum = vec3_splat(0.0);
    for (int i = 0; i < int(u_path[10].y); ++i)
    {
        int base = int(u_path[10].x) + 4 * i;
        vec4 flux = entry(base + 1);
        vec3 radiance = PT_XYZ(flux);
        if (greatest(radiance) <= 0.0)
            continue;

        vec3 delta = sampleLamp(base, flux.w, state) - position;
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

vec3 environment(vec3 direction, bool indirect)
{
    if (u_path[14].y >= 0.0)
    {
        vec2 uv = vec2(0.5 + atan2(direction.y, direction.x) / (2.0 * pi),
                      acos(clamp(direction.z, -1.0, 1.0)) / pi);
        float intensity = indirect ? u_path[14].y : 1.0;
        return intensity * max(PT_XYZ(PT_ENVIRONMENT(uv)), vec3_splat(0.0));
    }
    vec3 radiance = mix(vec3(0.068, 0.078, 0.10), vec3(0.23, 0.28, 0.37), smoothstep(-0.2, 0.9, direction.z));
    radiance += vec3(3.0, 2.72, 2.48) * studioPanel(direction, vec3(-0.58, -0.57, 0.59), vec2(0.16, 0.63));
    radiance += vec3(1.12, 1.58, 2.35) * studioPanel(direction, vec3(0.70, -0.12, 0.50), vec2(0.12, 0.57));
    radiance += vec3(1.26, 1.39, 1.64) * studioPanel(direction, vec3(0.15, 0.52, 1.0), vec2(0.59, 0.28));
    return radiance;
}

vec3 photoColor(vec2 uv)
{
    vec2 photoUv = (uv - 0.5) * PT_ZW(u_path[14]) + 0.5;
    return PT_XYZ(PT_BACKGROUND(photoUv));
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
    return PT_XYZ(u_path[1]) + PT_XYZ(u_path[2]) * (2.0 * uv.x - 1.0) + PT_XYZ(u_path[3]) * (1.0 - 2.0 * uv.y);
}

vec4 surfaceGuide(vec2 uv)
{
    vec3 direction = PT_XYZ(u_path[4]);
    Hit hit = trace(rayOrigin(uv), direction, 1e10, u_path[6].z > 0.5);
    if (hit.material == -1)
        return vec4_splat(0.0);

    vec3 normal = hit.normal;
    vec3 n = vec3(dot(normal, PT_XYZ(u_path[8])), dot(normal, PT_XYZ(u_path[9])), dot(normal, direction));
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    vec2 signs = step(vec2_splat(0.0), PT_XY(n)) * 2.0 - 1.0;
    vec2 oct = n.z >= 0.0 ? PT_XY(n) : (1.0 - abs(PT_YX(n))) * signs;
    float roughness = hit.material == -2 ? 0.82 : entry(int(u_path[5].z) + 3 * hit.material + 1).x;
    float surface = hit.material == -2 ? 1.0 : float(hit.material + 2);
    return vec4(oct, hit.distance, surface + 0.25 * roughness);
}

vec3 integrate(vec2 uv, PT_INOUT(uint) state
#if FORGECAD_TRACE_OIDN
    , PT_OUT(vec3) albedo, PT_OUT(vec3) normal
#endif
)
{
#if FORGECAD_TRACE_OIDN
    albedo = vec3_splat(0.0);
    normal = vec3_splat(0.0);
#endif
    vec3 origin = rayOrigin(uv);
    vec3 direction = PT_XYZ(u_path[4]);
    vec3 throughput = vec3_splat(1.0);
    vec3 radiance = vec3_splat(0.0);
    bool floorEnabled = u_path[6].z > 0.5;
    bool photo = u_path[14].x > 0.5;
    bool showEnvironment = floorEnabled || u_path[14].y >= 0.0;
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
            else if (bounce == 0 ? showEnvironment : u_path[6].w > 0.5)
                radiance += throughput * environment(direction, bounce > 0);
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
            normal = vec3(dot(n, PT_XYZ(u_path[8])), dot(n, PT_XYZ(u_path[9])), dot(n, view));
#endif
        if (photo && bounce == 0 && hit.material == -2)
        {
#if FORGECAD_TRACE_OIDN
            albedo = photoColor(uv);
#endif
            float total = 0.0;
            float visible = 0.0;
            for (int i = 0; i < int(u_path[10].y); ++i)
            {
                int base = int(u_path[10].x) + 4 * i;
                vec4 flux = entry(base + 1);
                vec3 ray = sampleLamp(base, flux.w, state) - position;
                float distance = length(ray);
                vec3 light = ray / max(distance, epsilon);
                float weight = greatest(PT_XYZ(flux)) * max(dot(n, light), 0.0)
                    / max(distance * distance, 0.1);
                if (weight > 0.0)
                    visible += weight * transmittance(position + n * (epsilon * 2.0), light, distance - epsilon * 2.0);
                total += weight;
            }
            radiance += photoRadiance(uv) * (total > 0.0 ? mix(0.22, 1.0, visible / total) : 1.0);
            break;
        }

        vec4 appearance = vec4(PT_XYZ(u_path[7]), 0.0);
        vec4 properties = vec4(0.82, 1.0, 0.0, 0.0);
        vec3 color = PT_XYZ(appearance);
        if (hit.material >= 0)
        {
            int base = int(u_path[5].z) + 3 * hit.material;
            appearance = entry(base);
            properties = entry(base + 1);
            color = PT_XYZ(appearance);
            if (properties.w > 0.0)
                color *= renderTextureColor(PT_XYZ(u_path[19]) + position * u_path[19].w, n, entry(base + 2), properties.w);
        }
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
