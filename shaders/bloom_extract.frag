#version 330 core

in vec2 vTexCoord;
out vec4 fs_color;

uniform sampler2D SceneHDRTex;
uniform float BloomThreshold;

void main()
{
    vec3 col = texture(SceneHDRTex, vTexCoord).rgb;
    float brightness = dot(col, vec3(0.2126, 0.7152, 0.0722));
    float soft = clamp(brightness - BloomThreshold + 0.15, 0.0, 1.0);
    vec3 bright = (brightness > BloomThreshold) ? col : col * (soft * 0.25);
    fs_color = vec4(max(bright, vec3(0.0)), 1.0);
}
