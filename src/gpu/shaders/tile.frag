#version 440

layout(location = 0) in vec4 v_deviceAndTexCoord;
layout(location = 1) in vec2 v_texCoordMax;
layout(location = 0) out vec4 fragColor;

layout(binding = 1) uniform sampler2D tileTexture;

void main()
{
    // The clamp stops filtering from reaching the unused part of tiles at the
    // right and bottom edge of the canvas. The texture is premultiplied.
    fragColor = texture(tileTexture, min(v_deviceAndTexCoord.zw, v_texCoordMax));
}
