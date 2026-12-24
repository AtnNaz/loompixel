#version 440

layout(location = 1) in vec2 v_texCoord;
layout(location = 0) out vec4 fragColor;

layout(binding = 1) uniform sampler2D tileTexture;

void main()
{
    fragColor = texture(tileTexture, v_texCoord); // premultiplied
}
