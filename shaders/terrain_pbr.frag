#version 330 core

in vec3 vs_position;
in vec3 vs_color;
in vec3 vs_normal;
in vec2 vs_texcoord;
in vec4 vs_lightSpacePos;

out vec4 fs_color;

uniform vec3 CameraPos;
uniform vec3 LightDir;
uniform vec3 LightColor;
uniform vec3 AmbientColor;
uniform float Time;

// Shadows
uniform sampler2D ShadowMap;
uniform int EnableShadows;
uniform float ShadowSoftness;
uniform float ShadowBias;

// Subsurface Scattering
uniform int EnableSSS;
uniform float SSSStrength;
uniform float SSSDistortion;
uniform float SSSPower;
uniform vec3 SSSColor;

// Animated Normal
uniform int EnableAnimatedNormal;
uniform float NormalAnimSpeed;
uniform float NormalScale;
uniform float NormalStrength;

// Emission
uniform int EnableEmission;
uniform float EmissionIntensity;
uniform vec3 EmissionColor;
uniform float EmissionThreshold;
uniform int IsObstaclePass;

// Rayleigh Aerial Perspective
uniform float RayleighStrength;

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

// Analytical animated normal perturbation
vec3 perturbNormalAnimated(vec3 N, vec3 worldPos)
{
    vec2 uv1 = worldPos.xz * NormalScale + vec2(Time * NormalAnimSpeed, Time * NormalAnimSpeed * 0.6);
    vec2 uv2 = worldPos.xz * (NormalScale * 2.1) - vec2(Time * NormalAnimSpeed * 0.7, Time * NormalAnimSpeed * 1.1);

    float eps = 0.05;
    float h0 = noise2D(uv1) * 0.6 + noise2D(uv2) * 0.4;
    float hx = noise2D(uv1 + vec2(eps, 0.0)) * 0.6 + noise2D(uv2 + vec2(eps, 0.0)) * 0.4;
    float hz = noise2D(uv1 + vec2(0.0, eps)) * 0.6 + noise2D(uv2 + vec2(0.0, eps)) * 0.4;

    vec3 bump = vec3((h0 - hx) / eps, 0.0, (h0 - hz) / eps) * NormalStrength * 0.15;
    return normalize(N + bump);
}

// 9-tap / 16-tap PCF Soft Shadows
float computeSoftShadow(vec4 lightSpacePos, vec3 N, vec3 L)
{
    if (EnableShadows == 0) return 0.0;

    vec3 projCoords = lightSpacePos.xyz / lightSpacePos.w;
    projCoords = projCoords * 0.5 + 0.5;
    if (projCoords.z > 1.0 || projCoords.x < 0.0 || projCoords.x > 1.0 || projCoords.y < 0.0 || projCoords.y > 1.0)
        return 0.0;

    float bias = max(ShadowBias * (1.0 - dot(N, L)), ShadowBias * 0.2);
    vec2 texelSize = (1.0 / textureSize(ShadowMap, 0)) * ShadowSoftness;

    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            float pcfDepth = texture(ShadowMap, projCoords.xy + vec2(x, y) * texelSize).r;
            shadow += (projCoords.z - bias > pcfDepth) ? 1.0 : 0.0;
        }
    }
    return shadow / 9.0;
}

void main()
{
    vec3 N = length(vs_normal) > 0.001 ? normalize(vs_normal) : vec3(0.0, 1.0, 0.0);
    if (EnableAnimatedNormal != 0)
    {
        N = perturbNormalAnimated(N, vs_position);
    }

    vec3 L = normalize(LightDir);
    vec3 V = normalize(CameraPos - vs_position);
    vec3 H = normalize(L + V);

    float shadow = computeSoftShadow(vs_lightSpacePos, N, L);
    float NdotL = max(dot(N, L), 0.0);

    // Diffuse + Blinn-Phong Specular
    vec3 diffuse = vs_color * LightColor * NdotL * (1.0 - shadow);
    float specPower = (IsObstaclePass != 0) ? 48.0 : 24.0;
    float specStrength = (IsObstaclePass != 0) ? 0.35 : 0.12;
    float spec = pow(max(dot(N, H), 0.0), specPower) * specStrength * (1.0 - shadow);
    vec3 specular = LightColor * spec;

    // Ambient
    vec3 ambient = vs_color * AmbientColor;

    // Subsurface Scattering (wrap + view-dependent back-translucency)
    vec3 sss = vec3(0.0);
    if (EnableSSS != 0)
    {
        vec3 sssH = normalize(L + N * SSSDistortion);
        float VdotH = pow(clamp(dot(V, -sssH), 0.0, 1.0), SSSPower);
        float wrap = clamp((dot(N, L) + 0.5) / 1.5, 0.0, 1.0);
        sss = SSSColor * LightColor * (VdotH + wrap * 0.25) * SSSStrength * (1.0 - shadow * 0.65);
    }

    vec3 color = ambient + diffuse + specular + sss;

    // Emission (glowing obstacle crystals or high-heat terrain veins)
    if (EnableEmission != 0)
    {
        if (IsObstaclePass != 0)
        {
            // Deterministic per-cube emissive check encoded in vs_color.r > threshold
            float lum = dot(vs_color, vec3(0.299, 0.587, 0.114));
            if (lum > EmissionThreshold)
            {
                color += EmissionColor * EmissionIntensity * (0.85 + 0.15 * sin(Time * 3.0 + vs_position.x));
            }
        }
        else
        {
            // Subtle glowing veins in deep valleys / cracks
            float veinMask = smoothstep(-2.5, -4.5, vs_position.y) * smoothstep(0.65, 0.85, noise2D(vs_position.xz * 0.35));
            color += EmissionColor * EmissionIntensity * 0.45 * veinMask;
        }
    }

    // Rayleigh aerial perspective for distant terrain
    float dist = length(CameraPos - vs_position);
    float scatterAmount = 1.0 - exp(-dist * 0.0018 * RayleighStrength);
    vec3 aerialTint = mix(AmbientColor * 1.4, LightColor * 0.65 + vec3(0.18, 0.32, 0.55), clamp(L.y * 0.5 + 0.5, 0.0, 1.0));
    color = mix(color, aerialTint, clamp(scatterAmount, 0.0, 0.65));

    fs_color = vec4(color, 1.0);
}
