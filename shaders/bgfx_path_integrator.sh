// Integratore condiviso tra il programma compute bgfx e il tracciatore CPU.
// I chiamanti forniscono la geometria, il campionamento delle texture e i tipi vettoriali.
// Costanti di compilazione anche in HLSL, fuori dal buffer dei parametri.
PT_CONST(float pi) = 3.14159265359;
PT_CONST(float epsilon) = 0.00002;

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

int materialBase(int index)
{
    return index == -2 ? int(u_path[7].w) : int(u_path[5].z) + 3 * index;
}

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
    if (floorEnabled && u_path[6].z < 1.5 && abs(floorDot) > 1e-8)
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

float dielectricFresnel(float cosine, float eta)
{
    if (abs(eta - 1.0) < 1e-6)
        return 0.0;
    float ct2 = 1.0 - eta * eta * (1.0 - cosine * cosine);
    if (ct2 <= 0.0)
        return 1.0;
    float ct = sqrt(ct2);
    float s = (eta * cosine - ct) / (eta * cosine + ct);
    float p = (cosine - eta * ct) / (cosine + eta * ct);
    return 0.5 * (s * s + p * p);
}

// Cauchy a due termini, vincolata da nd e Vd alle righe F, d e C.
// I pesi delle sette bande sommano a uno per ciascun canale lineare.
float spectralIor(float nd, int band)
{
    if (u_path[12].x <= 0.0 || nd <= 1.0)
        return nd;
    float wavelength = band == 0 ? 660.0 : band == 1 ? 610.0 : band == 2 ? 580.0
        : band == 3 ? 545.0 : band == 4 ? 505.0 : band == 5 ? 465.0 : 430.0;
    float offset = (1.0 / (wavelength * wavelength) - 1.0 / (587.6 * 587.6))
        / (1.0 / (486.1 * 486.1) - 1.0 / (656.3 * 656.3));
    return nd + (nd - 1.0) * u_path[12].x * offset;
}

vec3 spectralWeight(int band)
{
    vec3 rgb = band == 0 ? vec3(1.0, 0.0, 0.0) : band == 1 ? vec3(1.0, 0.38, 0.0)
        : band == 2 ? vec3(0.65, 1.0, 0.0) : band == 3 ? vec3(0.0, 1.0, 0.0)
        : band == 4 ? vec3(0.0, 0.62, 0.75) : band == 5 ? vec3(0.0, 0.0, 1.0)
        : vec3(0.15, 0.0, 1.0);
    return rgb / vec3(2.8, 3.0, 2.75);
}

float surfaceTransmission(vec4 properties)
{
    float transmission = 1.0 - clamp(properties.y, 0.0, 1.0);
    // Due interfacce di un solido condividono la trasparenza impostata.
    return properties.z > 0.0 ? sqrt(transmission) : transmission;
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
        if (blocker.material == -1)
            break;

        vec4 material = entry(materialBase(blocker.material) + 1);
        float ior = abs(material.z);
        // La faccia determina ingresso/uscita. L'angolo di Fresnel segue la
        // normale CAD interpolata, continua sulle superfici lisce.
        float side = dot(direction, blocker.geometric);
        float cosine = clamp(abs(dot(direction, blocker.normal)), 0.0, 1.0);
        float eta = material.z < 0.0 || side < 0.0 ? 1.0 / ior : ior;
        visibility *= surfaceTransmission(material) * (1.0 - dielectricFresnel(cosine, eta));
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
                 float alpha2, float coverage, float eta, PT_INOUT(uint) state)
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
        float vh = clamp(dot(view, h), 0.0, 1.0);
        vec3 f = fresnel(f0, vh);
        vec3 reflected = coverage * f + (1.0 - coverage) * dielectricFresnel(vh, eta);
        vec3 specular = distribution(nh, alpha2) * smithVisibility(nv, nl, alpha2) * reflected;
        vec3 lambert = diffuse * color * (1.0 - f) * (coverage / pi);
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

// Il nucleo 3(1 - d²/r²)²/(πr²) ha integrale unitario sul piano.
// La tolleranza normale rimane stretta anche quando si allarga il raggio.
vec3 causticIrradiance(vec3 position, vec3 normal, int receiver)
{
    vec4 mapInfo = u_path[11];
    if (mapInfo.y <= 0.0 || greatest(abs(position)) > 48.0)
        return vec3_splat(0.0);
    vec4 layoutInfo = entry(int(mapInfo.x));
    if (receiver == -2 && u_path[6].z < 1.5)
    {
        vec3 axisX = PT_XYZ(u_path[18]);
        vec3 axisY = cross(PT_XYZ(u_path[16]), axisX);
        vec2 uv = vec2(dot(position, axisX), dot(position, axisY)) * layoutInfo.z;
        int width = int(layoutInfo.y);
        int start = int(mapInfo.x) + 1;
        vec3 light = vec3_splat(0.0);
        for (int layer = 0; layer < int(layoutInfo.x); ++layer)
        {
            vec2 p = uv + 0.5 * layoutInfo.y;
            if (min(p.x, p.y) >= 0.0 && max(p.x, p.y) < layoutInfo.y - 1.0)
            {
                int i = start + int(p.x) + int(p.y) * width;
                float x = p.x - float(int(p.x));
                float y = p.y - float(int(p.y));
                vec3 a = mix(PT_XYZ(entry(i)), PT_XYZ(entry(i + 1)), x);
                vec3 b = mix(PT_XYZ(entry(i + width)), PT_XYZ(entry(i + width + 1)), x);
                light += mix(a, b, y);
            }
            start += width * width;
            uv = uv * 0.5;
        }
        return light * mapInfo.y;
    }
    float frequency = mapInfo.z;
    float depthLimit = 0.125 / frequency;
    int offset = int(layoutInfo.w);
    vec3 sum = vec3_splat(0.0);
    for (int level = 0; level <= int(mapInfo.w); ++level)
    {
        int side = level == 0 ? 64 : 32;
        vec3 p = position * frequency + 1024.0;
        int cell = (int(p.x) % side) + side * ((int(p.y) % side) + side * (int(p.z) % side));
        vec4 span = entry(offset + cell);
        offset += side * side * side;
        frequency *= 0.5;
        int samples = int(span.z);
        if (samples == 0) continue;
        vec3 localSum = vec3_splat(0.0);
        for (int i = 0; i < samples; ++i)
        {
            int base = int(span.x) + 2 * i;
            vec4 photon = entry(base);
            vec3 delta = PT_XYZ(photon) - position;
            if (int(photon.w) != receiver || abs(dot(delta, normal)) >= depthLimit) continue;
            vec4 flux = entry(base + 1);
            float weight = max(0.0, 1.0 - dot(delta, delta) * flux.w);
            localSum += PT_XYZ(flux) * (flux.w * weight * weight);
        }
        sum += localSum * (span.y / span.z);
    }
    return sum * (3.0 * mapInfo.y / pi);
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
    float roughness = entry(materialBase(hit.material) + 1).x;
    float surface = hit.material == -2 ? 1.0 : float(hit.material + 2);
    return vec4(oct, hit.distance, surface + 0.25 * roughness);
}

// Il raggio trasmesso prosegue subito. Le riflessioni in attesa sono
// sempre secondarie, quindi non vedono la foto di sfondo della camera.
struct ReflectedRay
{
    vec3 origin;
    vec3 direction;
    vec3 weight;
    int depth;
};

vec3 integrateBand(vec2 uv, Hit primary, PT_INOUT(uint) state, int band, PT_OUT(bool) dispersive
#if FORGECAD_TRACE_OIDN
    , PT_OUT(vec3) albedo, PT_OUT(vec3) normal
#endif
)
{
#if FORGECAD_TRACE_OIDN
    albedo = vec3_splat(0.0);
    normal = vec3_splat(0.0);
#endif
    dispersive = false;
    vec3 origin = rayOrigin(uv);
    vec3 direction = PT_XYZ(u_path[4]);
    vec3 throughput = vec3_splat(1.0);
    vec3 radiance = vec3_splat(0.0);
    bool floorEnabled = u_path[6].z > 0.5;
    bool photo = u_path[14].x > 0.5;
    bool showEnvironment = floorEnabled || u_path[14].y >= 0.0;
    int bounces = int(u_path[15].z);
    bool cameraPath = true;
    int bounce = 0;
    // Su GPU la variante è costante a compilazione: lo shader path tracing
    // non ha bisogno della pila. La CPU legge la scelta dallo snapshot.
    bool classic = PT_CLASSIC;
    ReflectedRay pending[8];
    int count = 0;
    bool resume = false;
    // Limiti separati per la trasmissione primaria e l'albero speculare.
    int limit = classic ? 48 : bounces + 8;
    for (int stepIndex = 0; stepIndex < limit; ++stepIndex)
    {
        if (classic)
        {
            if (resume)
            {
                if (count == 0)
                    break;
                --count;
                origin = pending[count].origin;
                direction = pending[count].direction;
                throughput = pending[count].weight;
                bounce = pending[count].depth;
                cameraPath = false;
            }
            resume = true;
        }
        else if (bounce >= bounces)
            break;

        Hit hit = primary;
        if (stepIndex != 0)
            hit = trace(origin, direction, 1e10, floorEnabled);
        if (hit.material == -1)
        {
            if (photo && cameraPath)
            {
                // Proietta il raggio uscito dal vetro su un fondale ortografico
                // posto oltre la sfera della scena. Conserva la foto diretta.
                vec2 photoPoint = uv;
                float forward = dot(direction, PT_XYZ(u_path[4]));
                if (dispersive && forward > epsilon)
                {
                    vec3 atPhoto = origin + direction * ((2.0 - dot(origin, PT_XYZ(u_path[4]))) / forward);
                    vec3 shift = atPhoto - rayOrigin(uv);
                    photoPoint = photoPoint + vec2(dot(shift, PT_XYZ(u_path[8])) / length(PT_XYZ(u_path[2])),
                                      -dot(shift, PT_XYZ(u_path[9])) / length(PT_XYZ(u_path[3]))) * 0.5;
                }
                radiance += throughput * photoRadiance(photoPoint);
#if FORGECAD_TRACE_OIDN
                if (stepIndex == 0)
                    albedo = photoColor(uv);
#endif
            }
            else if (cameraPath ? showEnvironment : u_path[6].w > 0.5)
                radiance += throughput * environment(direction, !cameraPath);
            if (classic)
                continue;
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
        if (stepIndex == 0)
            normal = vec3(dot(n, PT_XYZ(u_path[8])), dot(n, PT_XYZ(u_path[9])), dot(n, view));
#endif
        if (photo && cameraPath && hit.material == -2 && u_path[18].w < 0.5)
        {
#if FORGECAD_TRACE_OIDN
            if (stepIndex == 0)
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
            radiance += throughput * PT_XYZ(u_path[7]) * causticIrradiance(position, n, hit.material) / pi;
            radiance += throughput * photoRadiance(uv) * (total > 0.0 ? mix(0.22, 1.0, visible / total) : 1.0);
            if (classic)
                continue;
            break;
        }

        int base = materialBase(hit.material);
        vec4 appearance = entry(base);
        vec4 properties = entry(base + 1);
        vec3 color = PT_XYZ(appearance);
        if (properties.w > 0.0)
        {
            if (hit.material == -2)
            {
                vec3 relative = position - PT_XYZ(u_path[17]);
                vec3 axisX = PT_XYZ(u_path[18]);
                vec3 axisY = cross(PT_XYZ(u_path[16]), axisX);
                color *= floorTextureColor(vec2(dot(relative, axisX), dot(relative, axisY)), entry(base + 2), properties.w);
            }
            else
                color *= renderTextureColor(PT_XYZ(u_path[19]) + position * u_path[19].w, n, entry(base + 2), properties.w);
        }
        float metal = clamp(appearance.w, 0.0, 1.0);
        float passThrough = surfaceTransmission(properties);
        float coverage = 1.0 - passThrough;
        bool solid = properties.z > 0.0;
        float ior = abs(properties.z);
        if (solid && passThrough > 0.0 && ior > 1.0 && u_path[12].x > 0.0)
        {
            dispersive = true;
            ior = spectralIor(ior, band);
        }
        // Un solo guadagno sul primo ricevitore opaco. Nessuna correzione
        // su foto, cielo, vetro o sui singoli rimbalzi successivi.
        if (classic && cameraPath && passThrough == 0.0)
            throughput *= hit.material == -2 ? u_path[12].w : metal >= 0.5 ? u_path[12].z : u_path[12].y;
        float eta = !solid || front ? 1.0 / ior : ior;
        vec3 interfaceNormal = n;
        vec3 transmitted = direction;
        float interfaceF = 0.0;
        if (passThrough > 0.0)
        {
            if (solid)
            {
                transmitted = refract(direction, interfaceNormal, eta);
                if (dot(geometric, transmitted) > 0.0)
                {
                    interfaceNormal = geometric;
                    transmitted = refract(direction, interfaceNormal, eta);
                }
            }
            interfaceF = solid && dot(transmitted, transmitted) < 0.01 ? 1.0
                : dielectricFresnel(clamp(dot(interfaceNormal, view), 0.0, 1.0), eta);
        }
#if FORGECAD_TRACE_OIDN
        if (stepIndex == 0)
            albedo = mix(vec3_splat(1.0), clamp(color, vec3_splat(0.0), vec3_splat(1.0)), coverage);
#endif
        float roughness = clamp(properties.x, 0.035, 1.0);
        float alpha2 = roughness * roughness * roughness * roughness;
        float contrast = (ior - 1.0) / (ior + 1.0);
        vec3 f0 = mix(vec3_splat(contrast * contrast), color, metal);
        vec3 diffuse = vec3_splat(1.0 - metal);
        radiance += throughput * directLight(position, n, view, color, f0, diffuse, alpha2, coverage, eta, state);

        if (coverage > 0.0 && metal < 1.0)
            radiance += throughput * diffuse * color * (1.0 - f0) * (coverage / pi)
                * causticIrradiance(position, n, hit.material);

        float nv = max(dot(n, view), epsilon);
        vec3 atView = fresnel(f0, nv);
        if (classic)
        {
            if (bounce >= bounces)
                continue;

            // Somma i contributi speculari della parte opaca e del vetro.
            // La rugosità attenua lo specchio, il lobo diretto resta GGX.
            vec3 reflected = reflect(direction, interfaceNormal);
            if (dot(geometric, reflected) <= 0.0)
                reflected = reflect(direction, geometric);
            vec3 reflection = throughput * (coverage * (1.0 - roughness) * atView + passThrough * interfaceF);
            float transmission = passThrough * (1.0 - interfaceF);
            vec3 tint = mix(vec3_splat(1.0), clamp(color, vec3_splat(0.0), vec3_splat(1.0)), 0.75);
            vec3 through = throughput * transmission * (solid ? sqrt(tint) : tint);
            bool transmit = greatest(through) >= 0.001 && (!cameraPath || stepIndex < 8);
            if (greatest(reflection) >= 0.001 && (!transmit || count < 8))
            {
                vec3 start = position + geometric * (2.0 * epsilon);
                if (transmit)
                {
                    pending[count].origin = start;
                    pending[count].direction = reflected;
                    pending[count].weight = reflection;
                    pending[count].depth = bounce + 1;
                    ++count;
                }
                else
                {
                    origin = start;
                    direction = reflected;
                    throughput = reflection;
                    cameraPath = false;
                    ++bounce;
                    resume = false;
                }
            }
            if (transmit)
            {
                origin = position - geometric * (2.0 * epsilon);
                direction = transmitted;
                throughput = through;
                if (!cameraPath)
                    ++bounce;
                resume = false;
            }
            continue;
        }

        float specularWeight = coverage * greatest(atView);
        float diffuseWeight = coverage * greatest(diffuse * color * (1.0 - atView));
        float interfaceWeight = passThrough * interfaceF;
        float transmissionWeight = passThrough * (1.0 - interfaceF);
        float totalWeight = specularWeight + diffuseWeight + interfaceWeight + transmissionWeight;
        if (totalWeight <= 0.0)
            break;

        float choice = random(state) * totalWeight;
        float x = random(state);
        float azimuth = 2.0 * pi * random(state);
        vec3 next;
        vec3 weight;
        bool crosses = false;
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
            weight = fresnel(f0, vh) * (ratio * coverage * totalWeight / specularWeight);
        }
        else if (choice < specularWeight + diffuseWeight)
        {
            next = hemisphere(n, sqrt(x), azimuth);
            if (dot(geometric, next) <= 0.0)
                break;

            vec3 h = normalize(view + next);
            weight = diffuse * color * (1.0 - fresnel(f0, dot(view, h))) * (coverage * totalWeight / diffuseWeight);
        }
        else if (choice < specularWeight + diffuseWeight + interfaceWeight || transmissionWeight <= 0.0)
        {
            next = reflect(direction, interfaceNormal);
            if (dot(geometric, next) <= 0.0)
                next = reflect(direction, geometric);
            weight = vec3_splat(totalWeight);
        }
        else
        {
            crosses = true;
            next = transmitted;
            // Per il solido distribuisce la tinta sulle due interfacce.
            vec3 tint = mix(vec3_splat(1.0), clamp(color, vec3_splat(0.0), vec3_splat(1.0)), 0.75);
            weight = (solid ? sqrt(tint) : tint) * totalWeight;
        }

        throughput *= weight;
        origin = position + geometric * (dot(geometric, next) >= 0.0 ? 2.0 * epsilon : -2.0 * epsilon);
        direction = next;
        cameraPath = cameraPath && crosses;
        if (cameraPath)
            continue;
        ++bounce;
        if (bounce >= 3)
        {
            float survive = clamp(greatest(throughput), 0.05, 0.95);
            if (random(state) >= survive)
                break;
            throughput /= survive;
        }
    }
    return radiance;
}

vec3 integrate(vec2 uv, PT_INOUT(uint) state
#if FORGECAD_TRACE_OIDN
    , PT_OUT(vec3) albedo, PT_OUT(vec3) normal
#endif
)
{
    // La dispersione modifica i raggi solo dopo la prima intersezione.
    Hit primary = trace(rayOrigin(uv), PT_XYZ(u_path[4]), 1e10, u_path[6].z > 0.5);
    uint seed = state;
    vec3 sum = vec3_splat(0.0);
    for (int band = 0; band < 7; ++band)
    {
        // Stesso campione di camera e di lampada per tutte le bande.
        state = seed;
        bool dispersive;
        vec3 light = integrateBand(uv, primary, state, band, dispersive
#if FORGECAD_TRACE_OIDN
            , albedo, normal
#endif
        );
        if (band == 0 && !dispersive)
            return light;
        sum += spectralWeight(band) * light;
    }
    return sum;
}
