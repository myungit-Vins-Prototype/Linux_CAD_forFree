#version 440

layout(location = 2) in float clipDistance;
layout(location = 0) out vec4 fragmentColor;

void main() {
    if (clipDistance < 0.0)
        discard;
    fragmentColor = vec4(0.0);
}
