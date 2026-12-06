float pathLuminance(vec3 color)
{
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

vec3 pathDisplayColor(vec3 color)
{
    vec3 mapped = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
    return pow(clamp(mapped, 0.0, 1.0), vec3_splat(1.0 / 2.2));
}

vec3 pathPhotoRadiance(vec3 rgb)
{
    // Inverte la curva di esposizione perché una foto di sfondo è già in RGB display.
    vec3 y = pow(rgb, vec3_splat(2.2));
    vec3 a = 2.51 - 2.43 * y;
    vec3 b = 0.59 * y - 0.03;
    return (b + sqrt(b * b + 0.56 * a * y)) / (2.0 * a);
}
