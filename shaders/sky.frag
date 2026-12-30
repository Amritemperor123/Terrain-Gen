#version 330 core

in vec2 vTexCoord;
out vec4 fs_color;

uniform mat4 InvViewProj;
uniform vec3 CameraPos;
uniform vec3 SunDir;
uniform vec3 MoonDir;
uniform float Time;

uniform float SunSize;
uniform float SunIntensity;
uniform float MoonSize;
uniform float MoonIntensity;
uniform float StarIntensity;
uniform float CloudCoverage;

uniform float RayleighStrength;
uniform float MieStrength;
uniform float MieG;
uniform float AtmosphereExposure;

const float PI = 3.14159265359;

float hash21(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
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

float fbmClouds(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        v += a * noise2D(p);
        p *= 2.05;
        a *= 0.5;
    }
    return v;
}

float rayleighPhase(float cosTheta)
{
    return 0.75 * (1.0 + cosTheta * cosTheta);
}

float miePhase(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(0.001, pow(1.0 + g2 - 2.0 * g * cosTheta, 1.5));
    return (1.0 - g2) / (4.0 * PI * denom);
}

vec3 computeAtmosphere(vec3 dir, vec3 sunDir)
{
    float zenith = max(dir.y, 0.03);
    float sunHeight = sunDir.y;

    // Optical depth approximation
    float opticalDepth = 1.0 / (zenith + 0.15 * pow(93.885 - degrees(acos(zenith)), -1.253 + 0.0));
    opticalDepth = clamp(1.0 / (zenith + 0.12), 0.5, 12.0);

    vec3 betaR = vec3(0.0058, 0.0135, 0.0331) * RayleighStrength;
    float betaM = 0.0021 * MieStrength;

    // Sun optical depth based on sun elevation
    float sunZenith = max(sunHeight, 0.02);
    float sunOptDepth = clamp(1.0 / (sunZenith + 0.15), 0.8, 14.0);

    vec3 sunTransmittance = exp(-(betaR * sunOptDepth * 18.0 + vec3(betaM * sunOptDepth * 12.0)));
    vec3 viewTransmittance = exp(-(betaR * opticalDepth * 14.0));

    float cosTheta = dot(dir, sunDir);
    float rPhase = rayleighPhase(cosTheta);
    float mPhase = miePhase(cosTheta, MieG);

    float dayFactor = smoothstep(-0.18, 0.15, sunHeight);
    vec3 scatter = (betaR * rPhase * 28.0 + vec3(betaM * mPhase * 18.0)) * sunTransmittance * (1.0 - viewTransmittance * 0.45);
    scatter *= dayFactor * SunIntensity * 0.35;

    // Horizon warm glow at sunrise/sunset
    float sunsetFactor = exp(-abs(sunHeight) * 6.0) * smoothstep(-0.2, 0.3, cosTheta);
    scatter += vec3(0.9, 0.35, 0.12) * sunsetFactor * 0.35 * (1.0 - zenith * 0.7);

    // Night sky ambient
    float nightFactor = 1.0 - smoothstep(-0.15, 0.10, sunHeight);
    vec3 nightSky = mix(vec3(0.015, 0.025, 0.055), vec3(0.005, 0.008, 0.022), clamp(dir.y * 1.5, 0.0, 1.0));
    scatter += nightSky * nightFactor;

    // Moonlight scattering
    float moonCos = dot(dir, MoonDir);
    float moonUp = smoothstep(-0.1, 0.2, MoonDir.y);
    scatter += vec3(0.06, 0.09, 0.16) * (0.4 + 0.6 * max(moonCos, 0.0)) * moonUp * nightFactor * (MoonIntensity * 0.25);

    return scatter * AtmosphereExposure;
}

void main()
{
    vec2 ndc = vTexCoord * 2.0 - 1.0;
    vec4 farPos = InvViewProj * vec4(ndc, 1.0, 1.0);
    vec3 rayDir = normalize(farPos.xyz / farPos.w - CameraPos);

    vec3 col = computeAtmosphere(rayDir, normalize(SunDir));

    // Sun disc + corona
    vec3 sDir = normalize(SunDir);
    float sunCos = dot(rayDir, sDir);
    float sunRadius = radians(SunSize);
    float sunDisc = smoothstep(cos(sunRadius * 1.15), cos(sunRadius * 0.85), sunCos);
    float sunGlow = pow(max(sunCos, 0.0), 120.0) * 0.8 + pow(max(sunCos, 0.0), 16.0) * 0.15;
    float sunVisible = smoothstep(-0.08, 0.02, sDir.y);
    vec3 sunColor = mix(vec3(1.0, 0.45, 0.15), vec3(1.0, 0.96, 0.88), smoothstep(0.0, 0.35, sDir.y));
    col += sunColor * (sunDisc * 8.0 + sunGlow) * SunIntensity * sunVisible;

    // Moon disc + procedural craters + glow
    vec3 mDir = normalize(MoonDir);
    float moonCos = dot(rayDir, mDir);
    float moonRadius = radians(MoonSize);
    float moonDisc = smoothstep(cos(moonRadius * 1.08), cos(moonRadius * 0.92), moonCos);
    float moonGlow = pow(max(moonCos, 0.0), 80.0) * 0.25;
    float moonVisible = smoothstep(-0.08, 0.02, mDir.y);
    if (moonDisc > 0.001 && moonVisible > 0.001)
    {
        vec3 upRef = abs(mDir.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 mRight = normalize(cross(upRef, mDir));
        vec3 mUp = cross(mDir, mRight);
        vec2 moonUV = vec2(dot(rayDir, mRight), dot(rayDir, mUp)) / max(sin(moonRadius), 0.001);
        float craters = noise2D(moonUV * 4.5) * 0.35 + noise2D(moonUV * 11.0) * 0.15;
        vec3 moonCol = mix(vec3(0.68, 0.74, 0.84), vec3(0.95, 0.97, 1.0), 1.0 - craters);
        col = mix(col, moonCol * MoonIntensity * 1.8, moonDisc * moonVisible);
    }
    col += vec3(0.55, 0.68, 0.92) * moonGlow * MoonIntensity * moonVisible;

    // Stars at night
    float nightFactor = 1.0 - smoothstep(-0.12, 0.12, sDir.y);
    if (rayDir.y > 0.0 && nightFactor > 0.01 && StarIntensity > 0.01)
    {
        vec2 starUV = rayDir.xz / (rayDir.y + 0.35) * 90.0;
        vec2 grid = floor(starUV);
        float rnd = hash21(grid);
        if (rnd > 0.986)
        {
            vec2 f = fract(starUV) - 0.5;
            float d = length(f);
            float twinkle = 0.65 + 0.35 * sin(Time * 2.5 + rnd * 100.0);
            float star = smoothstep(0.28, 0.0, d) * twinkle;
            col += vec3(0.85, 0.90, 1.0) * star * nightFactor * StarIntensity * 1.8 * smoothstep(0.0, 0.25, rayDir.y);
        }
    }

    // Procedural clouds
    if (rayDir.y > 0.02 && CloudCoverage > 0.01)
    {
        vec2 cloudUV = rayDir.xz / (rayDir.y + 0.12) * 0.8 + vec2(Time * 0.012, Time * 0.006);
        float n = fbmClouds(cloudUV);
        float cloudAlpha = smoothstep(1.0 - CloudCoverage, 1.0 - CloudCoverage + 0.35, n) * smoothstep(0.02, 0.2, rayDir.y);
        vec3 cloudDay = mix(vec3(0.95, 0.96, 0.98), sunColor, 0.35);
        vec3 cloudNight = vec3(0.06, 0.08, 0.13);
        vec3 cloudCol = mix(cloudNight, cloudDay, smoothstep(-0.1, 0.2, sDir.y));
        col = mix(col, cloudCol, cloudAlpha * 0.75);
    }

    // Below-horizon ground bounce
    if (rayDir.y < 0.0)
    {
        vec3 horizonCol = computeAtmosphere(normalize(vec3(rayDir.x, 0.01, rayDir.z)), sDir);
        col = mix(horizonCol, horizonCol * 0.35, smoothstep(0.0, -0.35, rayDir.y));
    }

    fs_color = vec4(max(col, vec3(0.0)), 1.0);
}
