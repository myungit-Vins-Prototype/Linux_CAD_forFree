vec3 textureLinear(vec3 rgb)
{
    return mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3_splat(2.4)),
               step(vec3_splat(0.04045), rgb));
}

vec3 floorTextureColor(vec2 position, vec4 rect, float repeat)
{
    vec2 uv = fract(position * (0.5 * repeat) + vec2_splat(0.5));
    return textureLinear(texture2DLod(s_bodyTexture, rect.xy + uv * rect.zw, 0.0).rgb);
}

vec3 renderTextureColor(vec3 position, vec3 normal, vec4 rect, float repeat)
{
    vec3 uvw = position * (0.5 * repeat) + vec3_splat(0.5);
    vec3 weight = abs(normal);
    weight *= weight;
    weight *= weight;
    weight /= max(weight.x + weight.y + weight.z, 1e-8);
    vec3 x = textureLinear(texture2DLod(s_bodyTexture, rect.xy + fract(uvw.yz) * rect.zw, 0.0).rgb);
    vec3 y = textureLinear(texture2DLod(s_bodyTexture, rect.xy + fract(uvw.xz) * rect.zw, 0.0).rgb);
    vec3 z = textureLinear(texture2DLod(s_bodyTexture, rect.xy + fract(uvw.xy) * rect.zw, 0.0).rgb);
    return x * weight.x + y * weight.y + z * weight.z;
}
