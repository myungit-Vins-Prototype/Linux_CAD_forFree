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
uniform vec4 u_path[29];

vec4 entry(int index)
{
    int x = index & (int(u_path[5].w) - 1);
    int y = index >> int(u_path[10].w);
    return texelFetch(s_pathGeometry, ivec2(x, y), 0);
}

#define PT_CONST(declaration) CONST(declaration)
#define PT_CLASSIC (FORGECAD_RAY_TRACE != 0)
#define PT_XYZ(v) ((v).xyz)
#define PT_XY(v) ((v).xy)
#define PT_ZW(v) ((v).zw)
#define PT_YX(v) ((v).yx)
#define PT_INOUT(type) inout type
#define PT_OUT(type) out type
#define PT_ENVIRONMENT(uv) texture2DLod(s_pathEnvironment, uv, 0.0)
#define PT_BACKGROUND(uv) texture2DLod(s_pathBackground, uv, 0.0)
#include "bgfx_path_integrator.sh"

NUM_THREADS(8, 8, 1)
void main()
{
    ivec2 local = ivec2(gl_GlobalInvocationID.xy);
    int row = local.y + int(u_path[0].x);
    if (local.x >= int(u_path[15].x) || local.y >= int(u_path[0].y) || row >= int(u_path[15].y))
        return;

    int imageRow = row;
    for (int band = 0; band < int(u_path[6].y); ++band)
    {
        vec4 range = u_path[20 + band];
        if (row < int(range.x))
            break;
        imageRow = row + int(range.y);
    }
    ivec2 pixel = ivec2(local.x, imageRow);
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
