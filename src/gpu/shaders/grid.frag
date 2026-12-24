#version 440

// Pixel grid (xy, colorA) and major grid (zw, colorB). A line covers the first
// device pixel of each cell. A period of zero disables that grid.

layout(location = 0) in vec4 v_deviceAndTexCoord;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Frame {
    mat4 deviceToClip;
    vec4 colorA;
    vec4 colorB;
    vec4 periods;
    vec4 phases;
} frame;

bool onLine(vec2 periods, vec2 phases)
{
    if (periods.x <= 0.0)
        return false;
    vec2 position = mod(v_deviceAndTexCoord.xy + phases, periods);
    return position.x < 1.0 || position.y < 1.0;
}

void main()
{
    if (onLine(frame.periods.zw, frame.phases.zw))
        fragColor = frame.colorB;
    else if (onLine(frame.periods.xy, frame.phases.xy))
        fragColor = frame.colorA;
    else
        fragColor = vec4(0.0);
}
