#version 440

// Varyings: Direct3D 11 links shader stages by register order, not by name. A
// fragment shader must therefore declare every varying up to the last one it
// uses. Metal and OpenGL do not notice a mismatch.

layout(location = 0) in vec2 position; // device pixels, origin at the top left
layout(location = 1) in vec2 texCoord;
layout(location = 2) in vec2 texCoordMax;

layout(location = 0) out vec4 v_deviceAndTexCoord;
layout(location = 1) out vec2 v_texCoordMax;

layout(std140, binding = 0) uniform Frame {
    mat4 deviceToClip;
    vec4 colorA;
    vec4 colorB;
    vec4 periods;
    vec4 phases;
} frame;

void main()
{
    v_deviceAndTexCoord = vec4(position, texCoord);
    v_texCoordMax = texCoordMax;
    gl_Position = frame.deviceToClip * vec4(position, 0.0, 1.0);
}
