#version 330 core

in vec2 vTexCoord;
out vec4 fs_color;

uniform sampler2D SceneHDRTex;
uniform sampler2D VolumetricFogTex;
uniform sampler2D BloomTex;

uniform int EnableVolumetrics;
uniform int EnableBloom;
uniform float BloomIntensity;
uniform float Exposure;

vec3 acesToneMap(vec3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main()
{
    vec3 hdr = texture(SceneHDRTex, vTexCoord).rgb;

    if (EnableVolumetrics != 0)
    {
        vec4 fog = texture(VolumetricFogTex, vTexCoord);
        hdr = hdr * fog.a + fog.rgb;
    }

    if (EnableBloom != 0)
    {
        vec3 bloom = texture(BloomTex, vTexCoord).rgb;
        hdr += bloom * BloomIntensity;
    }

    vec3 mapped = acesToneMap(hdr * Exposure);
    mapped = pow(mapped, vec3(1.0 / 2.2));
    fs_color = vec4(mapped, 1.0);
}
