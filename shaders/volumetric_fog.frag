#version 330 core

in vec2 vTexCoord;
out vec4 fs_color;

uniform sampler2D SceneDepthTex;
uniform sampler2D ShadowMap;
uniform mat4 InvViewProj;
uniform mat4 LightSpaceMatrix;

uniform vec3 CameraPos;
uniform vec3 LightDir;
uniform vec3 LightColor;
uniform vec3 FogColor;

uniform int EnableVolumetrics;
uniform float FogDensity;
uniform float FogHeightFalloff;
uniform float FogAnisotropy;
uniform int FogSteps;
uniform int EnableShadows;

const float PI = 3.14159265359;

// Interleaved gradient noise for banding-free low-step raymarching
float interleavedGradientNoise(vec2 pixel)
{
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return fract(magic.z * fract(dot(pixel, magic.xy)));
}

float henyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(0.001, 1.0 + g2 - 2.0 * g * cosTheta), 1.5));
}

float sampleShadowAt(vec3 worldPos)
{
    if (EnableShadows == 0) return 1.0;
    vec4 lsPos = LightSpaceMatrix * vec4(worldPos, 1.0);
    vec3 proj = lsPos.xyz / lsPos.w;
    proj = proj * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0)
        return 1.0;
    float depth = texture(ShadowMap, proj.xy).r;
    return (proj.z - 0.003 <= depth) ? 1.0 : 0.0;
}

void main()
{
    if (EnableVolumetrics == 0 || FogDensity <= 0.0001)
    {
        fs_color = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float depth = texture(SceneDepthTex, vTexCoord).r;
    vec2 ndc = vTexCoord * 2.0 - 1.0;
    vec4 worldH = InvViewProj * vec4(ndc, depth * 2.0 - 1.0, 1.0);
    vec3 worldEnd = worldH.xyz / worldH.w;

    vec3 rayVec = worldEnd - CameraPos;
    float maxDist = min(length(rayVec), 220.0);
    vec3 rayDir = rayVec / max(length(rayVec), 0.0001);

    int steps = clamp(FogSteps, 8, 48);
    float stepSize = maxDist / float(steps);
    float jitter = interleavedGradientNoise(gl_FragCoord.xy);

    float cosTheta = dot(rayDir, normalize(LightDir));
    float phase = henyeyGreenstein(cosTheta, FogAnisotropy);

    vec3 accumLight = vec3(0.0);
    float transmittance = 1.0;

    for (int i = 0; i < steps; ++i)
    {
        float t = (float(i) + jitter) * stepSize;
        vec3 pos = CameraPos + rayDir * t;

        float heightFactor = exp(-max(pos.y + 4.0, 0.0) * FogHeightFalloff);
        float density = FogDensity * heightFactor;

        if (density > 0.0001)
        {
            float vis = sampleShadowAt(pos);
            vec3 inScatter = FogColor * (0.35 + LightColor * phase * vis * 2.2);
            float stepTrans = exp(-density * stepSize);
            accumLight += transmittance * inScatter * (1.0 - stepTrans);
            transmittance *= stepTrans;
            if (transmittance < 0.02) break;
        }
    }

    fs_color = vec4(accumLight, transmittance);
}
