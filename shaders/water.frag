#version 330 core

in vec3 vs_position;
in vec4 vs_clipSpace;

out vec4 fs_color;

uniform sampler2D ReflectionTex;
uniform sampler2D SceneDepthTex;
uniform vec3 CameraPos;
uniform vec3 LightDir;
uniform vec3 LightColor;
uniform vec3 AmbientColor;
uniform float Time;

uniform int EnablePlanarReflection;
uniform float ReflectionDistortion;
uniform float WaterClarity;

uniform int EnableAnimatedNormal;
uniform float NormalAnimSpeed;
uniform float NormalScale;
uniform float NormalStrength;

float hash21(vec2 p)
{
    p = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}

float noise2D(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

vec3 computeWaterNormal(vec2 xz)
{
    if (EnableAnimatedNormal == 0)
        return vec3(0.0, 1.0, 0.0);

    vec2 uv1 = xz * NormalScale + vec2(Time * NormalAnimSpeed * 0.8, Time * NormalAnimSpeed * 0.45);
    vec2 uv2 = xz * (NormalScale * 1.85) - vec2(Time * NormalAnimSpeed * 0.55, Time * NormalAnimSpeed * 0.9);

    float eps = 0.06;
    float h0 = noise2D(uv1) * 0.6 + noise2D(uv2) * 0.4;
    float hx = noise2D(uv1 + vec2(eps, 0.0)) * 0.6 + noise2D(uv2 + vec2(eps, 0.0)) * 0.4;
    float hz = noise2D(uv1 + vec2(0.0, eps)) * 0.6 + noise2D(uv2 + vec2(0.0, eps)) * 0.4;

    return normalize(vec3((h0 - hx) / eps * NormalStrength * 0.25, 1.0, (h0 - hz) / eps * NormalStrength * 0.25));
}

void main()
{
    vec2 ndc = (vs_clipSpace.xy / vs_clipSpace.w) * 0.5 + 0.5;
    vec3 N = computeWaterNormal(vs_position.xz);
    vec3 V = normalize(CameraPos - vs_position);
    vec3 L = normalize(LightDir);

    vec2 reflectUV = vec2(ndc.x, 1.0 - ndc.y);
    reflectUV += N.xz * ReflectionDistortion;
    reflectUV = clamp(reflectUV, vec2(0.002), vec2(0.998));

    vec3 reflColor = (EnablePlanarReflection != 0)
        ? texture(ReflectionTex, reflectUV).rgb
        : (AmbientColor * 1.5 + LightColor * 0.25);

    // Schlick Fresnel
    float cosTheta = clamp(dot(V, N), 0.0, 1.0);
    float F0 = 0.04;
    float fresnel = F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
    fresnel = clamp(fresnel * 1.25, 0.08, 0.95);

    vec3 deepWater = vec3(0.02, 0.10, 0.16) * (AmbientColor * 2.2 + LightColor * 0.4);
    vec3 waterCol = mix(deepWater, reflColor, fresnel);

    // Specular sun/moon glint
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 180.0) * 2.2;
    waterCol += LightColor * spec;

    float alpha = clamp(1.0 - WaterClarity * (1.0 - fresnel), 0.35, 0.96);
    fs_color = vec4(waterCol, alpha);
}
