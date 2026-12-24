#version 440

// Transparency checkerboard. periods.xy: size of a pair of cells;
// phases.xy: distance from the canvas edge at device position 0.

layout(location = 0) in vec4 v_deviceAndTexCoord;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Frame {
    mat4 deviceToClip;
    vec4 colorA;
    vec4 colorB;
    vec4 periods;
    vec4 phases;
} frame;

void main()
{
    vec2 position = mod(v_deviceAndTexCoord.xy + frame.phases.xy, frame.periods.xy);
    vec2 upper = step(frame.periods.xy * 0.5, position);
    fragColor = mix(frame.colorA, frame.colorB, abs(upper.x - upper.y));
}
