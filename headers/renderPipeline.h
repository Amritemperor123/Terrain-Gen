#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include "../Linking/include/glad/glad.h"
#include "shader.h"

struct RenderSettings
{
    // Day-Night Cycle & Sky
    float timeOfDay = 10.5f;       // [0.0, 24.0) hours
    bool autoCycle = false;
    float cycleSpeed = 0.25f;      // hours per second
    float sunSize = 2.2f;          // degrees
    float sunIntensity = 2.8f;
    float moonSize = 1.8f;         // degrees
    float moonIntensity = 0.9f;
    float starIntensity = 1.0f;
    float cloudCoverage = 0.42f;

    // Rayleigh & Mie Scattering
    float rayleighStrength = 1.1f;
    float mieStrength = 1.0f;
    float mieG = 0.76f;
    float atmosphereExposure = 1.15f;

    // Soft Shadows
    bool enableShadows = true;
    float shadowSoftness = 1.6f;
    float shadowBias = 0.0025f;
    float shadowDistance = 120.0f;

    // Subsurface Scattering
    bool enableSSS = true;
    float sssStrength = 0.45f;
    float sssDistortion = 0.35f;
    float sssPower = 4.0f;
    glm::vec3 sssColor{ 0.35f, 0.85f, 0.25f };

    // Water & Planar Reflection
    bool enableWater = true;
    bool enablePlanarReflection = true;
    float waterLevel = -1.2f;
    float reflectionDistortion = 0.035f;
    float waterClarity = 0.35f;

    // Animated Normal
    bool enableAnimatedNormal = true;
    float normalAnimSpeed = 0.65f;
    float normalScale = 0.45f;
    float normalStrength = 0.8f;

    // Emission
    bool enableEmission = true;
    float emissionIntensity = 2.5f;
    glm::vec3 emissionColor{ 0.2f, 0.75f, 1.0f };
    float emissionThreshold = 0.58f;

    // Volumetric Fog
    bool enableVolumetrics = true;
    float fogDensity = 0.012f;
    float fogHeightFalloff = 0.08f;
    float fogAnisotropy = 0.55f;
    int fogSteps = 16;

    // Bloom & Tone Mapping
    bool enableBloom = true;
    float bloomThreshold = 1.05f;
    float bloomIntensity = 0.45f;
    float exposure = 1.05f;
};

struct CelestialState
{
    glm::vec3 sunDir;
    glm::vec3 moonDir;
    glm::vec3 activeLightDir;
    glm::vec3 activeLightColor;
    glm::vec3 ambientColor;
    glm::vec3 fogColor;
};

inline CelestialState computeCelestialState(const RenderSettings& s)
{
    CelestialState cs;
    // 6:00 = sunrise (angle 0), 12:00 = noon (PI/2), 18:00 = sunset (PI), 0:00 = midnight (-PI/2)
    const float angle = (s.timeOfDay - 6.0f) / 24.0f * 6.2831853f;
    cs.sunDir = glm::normalize(glm::vec3(std::cos(angle), std::sin(angle), 0.32f));
    cs.moonDir = glm::normalize(-cs.sunDir + glm::vec3(0.0f, 0.05f, -0.1f));

    const float sunElev = cs.sunDir.y;
    const float dayBlend = glm::smoothstep(-0.12f, 0.15f, sunElev);

    // Sun color transitions from warm orange at horizon to crisp white-gold at noon
    const glm::vec3 horizonSun(1.0f, 0.42f, 0.16f);
    const glm::vec3 noonSun(1.0f, 0.96f, 0.90f);
    const glm::vec3 sunColor = glm::mix(horizonSun, noonSun, glm::smoothstep(0.0f, 0.45f, std::max(sunElev, 0.0f))) * s.sunIntensity * 0.55f;

    const glm::vec3 moonColor = glm::vec3(0.45f, 0.60f, 0.90f) * s.moonIntensity * 0.35f;

    if (sunElev > -0.05f)
    {
        cs.activeLightDir = cs.sunDir;
        cs.activeLightColor = sunColor * dayBlend;
    }
    else
    {
        cs.activeLightDir = cs.moonDir;
        cs.activeLightColor = moonColor * (1.0f - dayBlend);
    }

    const glm::vec3 dayAmbient(0.24f, 0.30f, 0.38f);
    const glm::vec3 nightAmbient(0.04f, 0.06f, 0.11f);
    cs.ambientColor = glm::mix(nightAmbient, dayAmbient, dayBlend);

    const glm::vec3 dayFog(0.55f, 0.70f, 0.88f);
    const glm::vec3 sunsetFog(0.75f, 0.45f, 0.32f);
    const glm::vec3 nightFog(0.04f, 0.06f, 0.12f);
    const float sunsetFactor = std::exp(-std::abs(sunElev) * 7.0f);
    cs.fogColor = glm::mix(nightFog, dayFog, dayBlend);
    cs.fogColor = glm::mix(cs.fogColor, sunsetFog, sunsetFactor * 0.65f);

    return cs;
}

class RenderPipeline
{
public:
    static constexpr int SHADOW_RES = 2048;

    std::unique_ptr<Shader> shadowShader;
    std::unique_ptr<Shader> skyShader;
    std::unique_ptr<Shader> terrainShader;
    std::unique_ptr<Shader> waterShader;
    std::unique_ptr<Shader> volumetricShader;
    std::unique_ptr<Shader> bloomExtractShader;
    std::unique_ptr<Shader> bloomBlurShader;
    std::unique_ptr<Shader> compositeShader;

    GLuint shadowFBO = 0, shadowDepthTex = 0;
    GLuint reflectionFBO = 0, reflectionColorTex = 0, reflectionDepthRBO = 0;
    GLuint hdrFBO = 0, hdrColorTex = 0, hdrDepthTex = 0;
    GLuint volumetricFBO = 0, volumetricTex = 0;
    GLuint bloomExtractFBO = 0, bloomExtractTex = 0;
    GLuint bloomPingPongFBO[2]{ 0, 0 }, bloomPingPongTex[2]{ 0, 0 };

    GLuint emptyVAO = 0;
    GLuint waterVAO = 0, waterVBO = 0, waterEBO = 0;

    int curW = 0, curH = 0;

    void init(int width, int height)
    {
        shadowShader       = std::make_unique<Shader>("shaders/shadow_depth.vert", "shaders/shadow_depth.frag");
        skyShader          = std::make_unique<Shader>("shaders/fullscreen.vert", "shaders/sky.frag");
        terrainShader      = std::make_unique<Shader>("shaders/terrain_pbr.vert", "shaders/terrain_pbr.frag");
        waterShader        = std::make_unique<Shader>("shaders/water.vert", "shaders/water.frag");
        volumetricShader   = std::make_unique<Shader>("shaders/fullscreen.vert", "shaders/volumetric_fog.frag");
        bloomExtractShader = std::make_unique<Shader>("shaders/fullscreen.vert", "shaders/bloom_extract.frag");
        bloomBlurShader    = std::make_unique<Shader>("shaders/fullscreen.vert", "shaders/bloom_blur.frag");
        compositeShader    = std::make_unique<Shader>("shaders/fullscreen.vert", "shaders/composite.frag");

        glGenVertexArrays(1, &emptyVAO);
        initShadowFBO();
        initWaterQuad();
        resize(width, height);
    }

    ~RenderPipeline()
    {
        releaseSizeDependentFBOs();
        if (shadowDepthTex) glDeleteTextures(1, &shadowDepthTex);
        if (shadowFBO) glDeleteFramebuffers(1, &shadowFBO);
        if (emptyVAO) glDeleteVertexArrays(1, &emptyVAO);
        if (waterEBO) glDeleteBuffers(1, &waterEBO);
        if (waterVBO) glDeleteBuffers(1, &waterVBO);
        if (waterVAO) glDeleteVertexArrays(1, &waterVAO);
    }

    void resize(int width, int height)
    {
        width = std::max(1, width);
        height = std::max(1, height);
        if (width == curW && height == curH) return;

        curW = width;
        curH = height;
        releaseSizeDependentFBOs();

        const int halfW = std::max(1, width / 2);
        const int halfH = std::max(1, height / 2);

        // Main HDR FBO (color + depth texture)
        glGenFramebuffers(1, &hdrFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, hdrFBO);

        glGenTextures(1, &hdrColorTex);
        glBindTexture(GL_TEXTURE_2D, hdrColorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColorTex, 0);

        glGenTextures(1, &hdrDepthTex);
        glBindTexture(GL_TEXTURE_2D, hdrDepthTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, hdrDepthTex, 0);

        // Planar Reflection FBO (half-res for >100 FPS)
        glGenFramebuffers(1, &reflectionFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, reflectionFBO);

        glGenTextures(1, &reflectionColorTex);
        glBindTexture(GL_TEXTURE_2D, reflectionColorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, halfW, halfH, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, reflectionColorTex, 0);

        glGenRenderbuffers(1, &reflectionDepthRBO);
        glBindRenderbuffer(GL_RENDERBUFFER, reflectionDepthRBO);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, halfW, halfH);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, reflectionDepthRBO);

        // Half-res Volumetric Fog FBO
        createColorFBO(volumetricFBO, volumetricTex, halfW, halfH);

        // Half-res Bloom Extract & Ping-Pong FBOs
        createColorFBO(bloomExtractFBO, bloomExtractTex, halfW, halfH);
        createColorFBO(bloomPingPongFBO[0], bloomPingPongTex[0], halfW, halfH);
        createColorFBO(bloomPingPongFBO[1], bloomPingPongTex[1], halfW, halfH);

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void drawFullscreenQuad() const
    {
        glBindVertexArray(emptyVAO);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
    }

    void drawWaterQuad() const
    {
        glBindVertexArray(waterVAO);
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
    }

private:
    void initShadowFBO()
    {
        glGenFramebuffers(1, &shadowFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFBO);

        glGenTextures(1, &shadowDepthTex);
        glBindTexture(GL_TEXTURE_2D, shadowDepthTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, SHADOW_RES, SHADOW_RES, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        const float borderColor[] = { 1.0f, 1.0f, 1.0f, 1.0f };
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderColor);

        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowDepthTex, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void initWaterQuad()
    {
        const float size = 2500.0f;
        const float verts[] = {
            -size, 0.0f, -size,
             size, 0.0f, -size,
             size, 0.0f,  size,
            -size, 0.0f,  size
        };
        const GLuint inds[] = { 0, 2, 1, 0, 3, 2 };

        glGenVertexArrays(1, &waterVAO);
        glGenBuffers(1, &waterVBO);
        glGenBuffers(1, &waterEBO);

        glBindVertexArray(waterVAO);
        glBindBuffer(GL_ARRAY_BUFFER, waterVBO);
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, waterEBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(inds), inds, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);
    }

    static void createColorFBO(GLuint& fbo, GLuint& tex, int w, int h)
    {
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);

        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    }

    void releaseSizeDependentFBOs()
    {
        auto delFBO = [](GLuint& id) { if (id) { glDeleteFramebuffers(1, &id); id = 0; } };
        auto delTex = [](GLuint& id) { if (id) { glDeleteTextures(1, &id); id = 0; } };
        auto delRBO = [](GLuint& id) { if (id) { glDeleteRenderbuffers(1, &id); id = 0; } };

        delTex(hdrColorTex);
        delTex(hdrDepthTex);
        delFBO(hdrFBO);

        delTex(reflectionColorTex);
        delRBO(reflectionDepthRBO);
        delFBO(reflectionFBO);

        delTex(volumetricTex);
        delFBO(volumetricFBO);

        delTex(bloomExtractTex);
        delFBO(bloomExtractFBO);

        delTex(bloomPingPongTex[0]);
        delTex(bloomPingPongTex[1]);
        delFBO(bloomPingPongFBO[0]);
        delFBO(bloomPingPongFBO[1]);
    }
};
