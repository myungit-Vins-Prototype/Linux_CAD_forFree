#version 440

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 color;
layout(location = 3) in float clipped;
layout(location = 4) in float material;

layout(std140, binding = 0) uniform Frame {
    mat4 viewProjection;
    mat4 view;
    mat4 clipCorrection;
    vec4 clipPlane;
} frame;

layout(location = 0) out vec4 vertexColor;
layout(location = 1) out vec3 viewNormal;
layout(location = 2) out float clipDistance;
layout(location = 3) out vec3 viewPosition;
layout(location = 4) flat out float faceMaterial;

void main() {
    bool background = clipped < 0.0;
    gl_Position = (background ? frame.clipCorrection : frame.viewProjection) * vec4(position, 1.0);
    vertexColor = color;
    faceMaterial = material;
    viewNormal = mat3(frame.view) * normal;
    viewPosition = (frame.view * vec4(position, 1.0)).xyz;
    clipDistance = clipped > 0.0 ? dot(frame.clipPlane, vec4(position, 1.0)) : 1.0;
}
