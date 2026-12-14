#include <bgfx_compute.sh>
#include "bgfx_path_color.sh"

SAMPLER2D(s_denoiseInput, 0);
SAMPLER2D(s_denoiseGuide, 1);
IMAGE2D_WO(s_denoiseScratch, rgba16f, 2);
IMAGE2D_WO(s_denoiseOutput, rgba8, 3);
SAMPLER2D(s_denoiseRaw, 4);
SAMPLER2D(s_denoisePhoto, 5);
uniform vec4 u_denoise[3];

// Valori esatti anche in RGBA16F. I pixel antialias dei contorni saltano la sfocatura.
CONST(float rawBorder) = -1.0;
CONST(float correctedBorder) = -2.0;

vec2 pixelUv(ivec2 pixel)
{
    return (vec2(pixel) + 0.5) / u_denoise[0].xy;
}

vec3 photoAt(ivec2 pixel)
{
    vec2 uv = (pixelUv(pixel) - 0.5) * u_denoise[2].xy + 0.5;
    return pathPhotoRadiance(texture2DLod(s_denoisePhoto, uv, 0.0).rgb);
}

int surfaceId(vec4 guide)
{
    return int(guide.w);
}

vec4 guideAt(ivec2 pixel)
{
    return texture2DLod(s_denoiseGuide, pixelUv(pixel), 0.0);
}

vec3 decodeNormal(vec2 oct)
{
    vec3 n = vec3(oct, 1.0 - abs(oct.x) - abs(oct.y));
    vec2 signs = step(vec2_splat(0.0), n.xy) * 2.0 - 1.0;
    n.xy -= signs * max(-n.z, 0.0);
    return normalize(n);
}

vec4 readAccumulation(ivec2 pixel, bool shadowCatcher)
{
    float samples = u_denoise[1].y;
    vec4 signal = texture2DLod(s_denoiseInput, pixelUv(pixel), 0.0) / samples;
    float lum = pathLuminance(signal.rgb);
    float variance = max(signal.a - lum * lum, 0.0) / max(samples - 1.0, 1.0);
    float sigma = sqrt(variance);
    if (shadowCatcher)
    {
        // Filtra l’ombra e ricompone ciascun pixel con la foto originale.
        vec3 photo = photoAt(pixel);
        float light = clamp(dot(signal.rgb, photo) / max(dot(photo, photo), 1e-8), 0.0, 1.0);
        return vec4(vec3_splat(light), sigma / max(pathLuminance(photo), 0.025));
    }
    float scale = 1.0 / (1.0 + lum);
    return vec4(signal.rgb * scale, sigma * scale * scale);
}

vec3 guideOffset(ivec2 offset, float centerDepth, float neighborDepth)
{
    return vec3(float(offset.x), float(-offset.y), (neighborDepth - centerDepth) / u_denoise[2].z);
}

bool compatibleSurface(vec4 guide, vec4 neighborGuide, vec3 normal, ivec2 offset)
{
    return surfaceId(neighborGuide) == surfaceId(guide)
        && dot(normal, decodeNormal(neighborGuide.xy)) >= 0.93
        && abs(dot(normal, guideOffset(offset, guide.z, neighborGuide.z))) <= 1.15;
}

bool readCompatibleNeighbor(ivec2 pixel, ivec2 limit, vec4 guide, vec3 normal,
                            ivec2 offset, out vec4 signal)
{
    signal = vec4_splat(0.0);
    ivec2 other = pixel + offset;
    if (min(other.x, other.y) < 0 || other.x > limit.x || other.y > limit.y)
        return false;

    if (!compatibleSurface(guide, guideAt(other), normal, offset))
        return false;

    signal = readAccumulation(other, false);
    return true;
}

bool suppressFirefly(ivec2 pixel, ivec2 limit, vec4 guide, float roughness, inout vec4 signal)
{
    float lum = pathLuminance(signal.rgb);
    // sigma è espresso nella luminanza compressa Y/(1+Y). Il criterio
    // equivale a richiedere un errore relativo elevato nella luminanza lineare.
    if (signal.a <= mix(0.19, 0.09, roughness) * lum * (1.0 - lum))
        return false;

    vec3 normal = decodeNormal(guide.xy);
    float neighborPeak = 0.0;
    float directionalPeak = 0.0;
    float neighborUncertainty = 0.0;
    int support = 0;
    int pairs = 0;
    for (int axis = 0; axis < 4; ++axis)
    {
        // Orizzontale, verticale e le due diagonali, campionate su entrambi i lati.
        ivec2 offset = axis == 3 ? ivec2(0, 1) : ivec2(1, axis - 1);
        vec4 a, b;
        bool validA = readCompatibleNeighbor(pixel, limit, guide, normal, offset, a);
        bool validB = readCompatibleNeighbor(pixel, limit, guide, normal, -offset, b);
        float lumA = pathLuminance(a.rgb);
        float lumB = pathLuminance(b.rgb);
        neighborPeak = max(neighborPeak, max(lumA, lumB));
        neighborUncertainty = max(neighborUncertainty, max(a.a, b.a));
        support += int(validA) + int(validB);
        if (validA && validB)
        {
            // Conserva una cresta di riflesso sostenuta lungo una direzione.
            // La pendenza limitata impedisce a un secondo picco su un solo lato
            // di trascinare il valore interpolato.
            float lower = min(lumA, lumB);
            float slope = 0.010 + 0.065 * lower * (1.0 - lower);
            float predicted = lower + min(0.5 * abs(lumA - lumB), slope);
            directionalPeak = max(directionalPeak, predicted);
            ++pairs;
        }
    }

    // Sui dettagli sottili privi di coppie valide conserva il criterio prudente.
    float reference = pairs > 0 ? directionalPeak : neighborPeak;
    float relativeMargin = pairs > 0 ? mix(0.24, 0.12, roughness) : mix(0.40, 0.20, roughness);
    float margin = max(pairs > 0 ? 0.009 : 0.014, relativeMargin * reference * (1.0 - reference));
    float ceiling = reference + margin;
    if (support < 4 || lum <= ceiling)
        return false;

    signal.rgb *= ceiling / lum;
    signal.a = min(signal.a, neighborUncertainty + 0.008);
    return true;
}

float estimateReflectionGain(ivec2 pixel, ivec2 limit, vec4 guide, float lum)
{
    float localRange = lum * (1.0 - lum);
    if (localRange <= 0.0001)
        return 0.0;

    vec3 normal = decodeNormal(guide.xy);
    float samples = u_denoise[1].y;
    float residualSum = 0.0;
    float supportWeight = 0.0;
    float totalWeight = 0.0;
    for (int y = -3; y <= 3; ++y)
    {
        for (int x = -3; x <= 3; ++x)
        {
            // Un pixel grezzo non può contribuire alla propria correzione.
            if (x == 0 && y == 0)
                continue;
            ivec2 offset = ivec2(x, y);
            ivec2 other = pixel + offset;
            if (min(other.x, other.y) < 0 || other.x > limit.x || other.y > limit.y
                || !compatibleSurface(guide, guideAt(other), normal, offset))
                continue;

            vec2 uv = pixelUv(other);
            vec4 clean = texture2DLod(s_denoiseInput, uv, 0.0);
            if (clean.a < 0.0)
                continue;

            float cleanLum = pathLuminance(clean.rgb);
            float rawLum = pathLuminance(texture2DLod(s_denoiseRaw, uv, 0.0).rgb) / samples;
            float residual = rawLum / (1.0 + rawLum) - cleanLum;
            float neighborRange = max(cleanLum * (1.0 - cleanLum), 0.0);
            float weight = exp(-float(x * x + y * y) / 9.0);
            // Limita il contributo di ciascun picco e conserva il residuo
            // negativo, così il recupero richiede energia diffusa nel vicinato.
            residualSum += weight * min(residual, 0.9 * neighborRange);
            supportWeight += residual > 0.20 * neighborRange ? weight : 0.0;
            totalWeight += weight;
        }
    }

    if (totalWeight < 4.0)
        return 0.0;

    float confidence = smoothstep(0.10, 0.24, supportWeight / totalWeight);
    return confidence * clamp(residualSum / (totalWeight * localRange), 0.0, 0.18);
}

float smoothReflectionGain(ivec2 pixel, ivec2 limit, vec4 guide, float lum)
{
    vec3 normal = decodeNormal(guide.xy);
    float sum = 0.0;
    float totalWeight = 0.0;
    // Regolarizza solo il guadagno prima di applicarlo al colore denoised.
    // Una correzione locale molto concentrata non diventa una chiazza.
    for (int y = -4; y <= 4; ++y)
    {
        for (int x = -4; x <= 4; ++x)
        {
            ivec2 offset = ivec2(x, y) * 3;
            ivec2 other = pixel + offset;
            if (min(other.x, other.y) < 0 || other.x > limit.x || other.y > limit.y)
                continue;

            vec4 neighborGuide = guideAt(other);
            if (surfaceId(neighborGuide) != surfaceId(guide))
                continue;
            vec4 neighbor = texture2DLod(s_denoiseInput, pixelUv(other), 0.0);
            if (neighbor.a < 0.0)
                continue;

            float neighborLum = pathLuminance(neighbor.rgb);
            float distance2 = float(9 * (x * x + y * y));
            float plane = abs(dot(normal, guideOffset(offset, guide.z, neighborGuide.z)));
            float normalChange = max(1.0 - dot(normal, decodeNormal(neighborGuide.xy)), 0.0);
            float contrast = abs(neighborLum - lum) / (0.02 + 0.20 * max(neighborLum, lum));
            float weight = exp(-distance2 / 72.0 - plane / (1.0 + 0.025 * distance2)
                               - normalChange / 0.07 - contrast);
            sum += weight * neighbor.a;
            totalWeight += weight;
        }
    }

    return sum / max(totalWeight, 1.0);
}

float kernel(int offset)
{
    int distance = abs(offset);
    return distance == 0 ? 6.0 : (distance == 1 ? 4.0 : 1.0);
}

bool bordersSurface(ivec2 pixel, int surface, ivec2 limit)
{
    return surfaceId(guideAt(max(pixel - ivec2(1, 0), ivec2(0, 0)))) != surface
        || surfaceId(guideAt(min(pixel + ivec2(1, 0), limit))) != surface
        || surfaceId(guideAt(max(pixel - ivec2(0, 1), ivec2(0, 0)))) != surface
        || surfaceId(guideAt(min(pixel + ivec2(0, 1), limit))) != surface;
}

NUM_THREADS(8, 8, 1)
void main()
{
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy) + ivec2(0, int(u_denoise[0].z));
    ivec2 limit = ivec2(u_denoise[0].xy) - 1;
    if (pixel.x > limit.x || pixel.y > limit.y || pixel.y >= int(u_denoise[0].w))
        return;

    vec4 guide = guideAt(pixel);
    int surface = surfaceId(guide);
    bool finalPass = u_denoise[1].w > 0.5;
    bool shadowCatcher = surface == 1 && u_denoise[2].w > 0.5;
    float roughness = clamp(fract(guide.w) * 4.0, 0.035, 1.0);
    if (u_denoise[1].z == 1.0)
    {
        vec4 signal = vec4_splat(0.0);
        if (surface != 0)
        {
            signal = readAccumulation(pixel, shadowCatcher);
            bool corrected = false;
            if (!shadowCatcher)
                corrected = suppressFirefly(pixel, limit, guide, roughness, signal);
            if (bordersSurface(pixel, surface, limit))
                signal.a = corrected ? correctedBorder : rawBorder;
        }
        imageStore(s_denoiseScratch, pixel, signal);
        return;
    }

    vec4 center = texture2DLod(s_denoiseInput, pixelUv(pixel), 0.0);
    if (surface == 0 || center.a < 0.0)
    {
        if (finalPass)
        {
            vec3 radiance = center.a == correctedBorder
                ? center.rgb / max(1.0 - pathLuminance(center.rgb), 0.0001)
                : texture2DLod(s_denoiseRaw, pixelUv(pixel), 0.0).rgb / u_denoise[1].y;
            imageStore(s_denoiseOutput, pixel, vec4(pathDisplayColor(radiance), 1.0));
        }
        else
            imageStore(s_denoiseScratch, pixel, center);
        return;
    }

    if (u_denoise[1].z == 2.0)
    {
        float gain = surface > 1 ? estimateReflectionGain(pixel, limit, guide, pathLuminance(center.rgb)) : 0.0;
        imageStore(s_denoiseScratch, pixel, vec4(center.rgb, gain));
        return;
    }

    if (finalPass)
    {
        vec3 color = center.rgb;
        if (surface > 1)
        {
            float lum = pathLuminance(color);
            color *= 1.0 + max(1.0 - lum, 0.0) * smoothReflectionGain(pixel, limit, guide, lum);
        }
        vec3 radiance = shadowCatcher ? color.r * photoAt(pixel)
            : color / max(1.0 - pathLuminance(color), 0.0001);
        imageStore(s_denoiseOutput, pixel, vec4(pathDisplayColor(radiance), 1.0));
        return;
    }

    int stride = int(u_denoise[1].x);
    vec3 normal = decodeNormal(guide.xy);
    vec4 total = center * 36.0;
    float totalWeight = 36.0;
    // À-trous 5×5 con passo crescente. Le guide geometriche restano a risoluzione piena.
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            if (x == 0 && y == 0)
                continue;
            ivec2 other = pixel + ivec2(x, y) * stride;
            if (min(other.x, other.y) < 0 || other.x > limit.x || other.y > limit.y)
                continue;
            vec4 neighborGuide = guideAt(other);
            if (surfaceId(neighborGuide) != surface)
                continue;

            vec3 offset = guideOffset(ivec2(x, y) * stride, guide.z, neighborGuide.z);
            float planeDistance = abs(dot(normal, offset));
            float normalDifference = max(1.0 - dot(normal, decodeNormal(neighborGuide.xy)), 0.0);
            float geometryWeight = exp(-planeDistance / max(1.0, 0.65 * float(stride))
                                       -normalDifference / (0.012 + 0.035 * roughness));
            vec4 neighbor = texture2DLod(s_denoiseInput, pixelUv(other), 0.0);
            neighbor.a = max(neighbor.a, 0.0);
            float difference = pathLuminance(abs(center.rgb - neighbor.rgb));
            float uncertainty = 2.5 * max(center.a, neighbor.a);
            float range = 0.009 + 0.02 * roughness + min(uncertainty, 0.06 + 0.15 * roughness);
            float weight = kernel(x) * kernel(y) * geometryWeight * exp(-difference / range);
            total += neighbor * weight;
            totalWeight += weight;
        }
    }

    vec4 filtered = total / totalWeight;
    imageStore(s_denoiseScratch, pixel, vec4(filtered.rgb, filtered.a * 0.65));
}
