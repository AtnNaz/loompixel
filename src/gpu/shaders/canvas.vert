#version 440

layout(location = 0) in vec2 position; // device pixels, origin at the top left
layout(location = 1) in vec2 texCoord;

layout(location = 0) out vec2 v_device;
layout(location = 1) out vec2 v_texCoord;

layout(std140, binding = 0) uniform Frame {
    mat4 deviceToClip;
    vec4 colorA;
    vec4 colorB;
    vec4 periods;
    vec4 phases;
} frame;

void main()
{
    v_device = position;
    v_texCoord = texCoord;
    gl_Position = frame.deviceToClip * vec4(position, 0.0, 1.0);
}
