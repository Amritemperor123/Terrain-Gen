#include "headers/lib.h"

// Force discrete GPU on hybrid (Optimus/PowerXpress) laptops.
extern "C"
{
    __declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

struct TerrainParams
{
    int m = 160;
    int n = 160;
    int numHills = 35;
    float maxHillRadius = 28.0f;
    float heightScale = 0.65f;
    int smoothingPasses = 1;
    unsigned int seed = 1337;
    NoiseParams noise;
    ErosionParams erosion;
};

static void bindTerrainShaderUniforms(
    Shader& shader,
    const RenderSettings& rs,
    const CelestialState& cs,
    const glm::vec3& camPos,
    const glm::mat4& lightSpaceMatrix,
    const glm::vec4& clipPlane,
    float timeSec,
    GLuint shadowTex)
{
    shader.setVec3f(camPos, "CameraPos");
    shader.setVec3f(cs.activeLightDir, "LightDir");
    shader.setVec3f(cs.activeLightColor, "LightColor");
    shader.setVec3f(cs.ambientColor, "AmbientColor");
    shader.set1f(timeSec, "Time");
    shader.setMat4fv(lightSpaceMatrix, "LightSpaceMatrix");
    shader.setVec4f(clipPlane, "ClipPlane");

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    shader.set1i(0, "ShadowMap");
    shader.set1i(rs.enableShadows ? 1 : 0, "EnableShadows");
    shader.set1f(rs.shadowSoftness, "ShadowSoftness");
    shader.set1f(rs.shadowBias, "ShadowBias");

    shader.set1i(rs.enableSSS ? 1 : 0, "EnableSSS");
    shader.set1f(rs.sssStrength, "SSSStrength");
    shader.set1f(rs.sssDistortion, "SSSDistortion");
    shader.set1f(rs.sssPower, "SSSPower");
    shader.setVec3f(rs.sssColor, "SSSColor");

    shader.set1i(rs.enableAnimatedNormal ? 1 : 0, "EnableAnimatedNormal");
    shader.set1f(rs.normalAnimSpeed, "NormalAnimSpeed");
    shader.set1f(rs.normalScale, "NormalScale");
    shader.set1f(rs.normalStrength, "NormalStrength");

    shader.set1i(rs.enableEmission ? 1 : 0, "EnableEmission");
    shader.set1f(rs.emissionIntensity, "EmissionIntensity");
    shader.setVec3f(rs.emissionColor, "EmissionColor");
    shader.set1f(rs.emissionThreshold, "EmissionThreshold");

    shader.set1f(rs.rayleighStrength, "RayleighStrength");
}

int main()
{
    if (!glfwInit())
    {
        std::cerr << "ERROR::MAIN::GLFW_INIT_FAILED\n";
        return -1;
    }

    GLFWmonitor* primaryMonitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = primaryMonitor ? glfwGetVideoMode(primaryMonitor) : nullptr;

    int windowWidth = mode ? mode->width : 1280;
    int windowHeight = mode ? mode->height : 720;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_RESIZABLE, GL_TRUE);

    GLFWwindow* window = glfwCreateWindow(windowWidth, windowHeight, "Terrain & Cube Generator - Game Ready", primaryMonitor, nullptr);
    if (!window)
    {
        std::cerr << "WARNING::MAIN::FULLSCREEN_FAILED, falling back to windowed mode...\n";
        window = glfwCreateWindow(1280, 720, "Terrain & Cube Generator - Game Ready", nullptr, nullptr);
    }
    if (!window)
    {
        std::cerr << "ERROR::MAIN::WINDOW_INIT_FAILED\n";
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);
    // Disable V-Sync so we can achieve >100 FPS consistently
    glfwSwapInterval(0);

    glfwSetFramebufferSizeCallback(window, frame_buffer_size_callback);
    glfwSetCursorPosCallback(window, mouse_callback);
    glfwSetScrollCallback(window, scroll_callback);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        std::cerr << "ERROR::MAIN::GLAD_INIT_FAILED\n";
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    glViewport(0, 0, windowWidth, windowHeight);
    glEnable(GL_DEPTH_TEST);

    // Initialize HDR Render Pipeline
    RenderPipeline pipeline;
    pipeline.init(windowWidth, windowHeight);

    // Active parameters
    TerrainParams activeParams;
    TileSystemParams tileParams;
    CubeParams activeCubeParams;
    RenderSettings renderSettings;

    // Terrain heightmap & tile system
    std::vector<float> terrainHeights;
    int currentTerrainM = activeParams.m;
    int currentTerrainN = activeParams.n;
    TerrainTileSystem tileSystem;
    TileRenderStats tileStats;

    // Cube persistent buffers
    std::vector<Vertex> cubeVertices;
    std::vector<GLuint> cubeIndices;

    // Request synchronization state
    std::mutex requestMutex;
    TerrainParams targetParams = activeParams;
    uint64_t targetVersion = 0;
    bool stopRequested = false;

    std::future<void> terrainFuture;
    std::atomic<bool> isGenerating{ false };

    std::mutex pendingMutex;
    std::vector<float> pendingHeights;
    int pendingM = 0;
    int pendingN = 0;
    bool uploadPending = false;
    uint64_t pendingVersion = 0;

    // Cube OpenGL Buffers
    GLuint cubeVAO, cubeVBO, cubeEBO;
    glGenVertexArrays(1, &cubeVAO);
    glGenBuffers(1, &cubeVBO);
    glGenBuffers(1, &cubeEBO);

    glBindVertexArray(cubeVAO);
    glBindBuffer(GL_ARRAY_BUFFER, cubeVBO);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, cubeEBO);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, color));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, texCoord));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    auto updateCubeMesh = [&]() {
        generateCubes(activeCubeParams, cubeVertices, cubeIndices,
                      currentTerrainM, currentTerrainN, terrainHeights);

        glBindVertexArray(cubeVAO);
        glBindBuffer(GL_ARRAY_BUFFER, cubeVBO);
        glBufferData(GL_ARRAY_BUFFER, cubeVertices.size() * sizeof(Vertex), cubeVertices.data(), GL_DYNAMIC_DRAW);

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, cubeEBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, cubeIndices.size() * sizeof(GLuint), cubeIndices.data(), GL_DYNAMIC_DRAW);
        glBindVertexArray(0);
    };

    updateCubeMesh();

    // --- Background worker for terrain generation & hydraulic erosion ---
    auto runWorker = [&]() {
        std::vector<float> workerHeights;
        std::vector<float> workerTemp;

        while (true)
        {
            TerrainParams paramsSnapshot;
            uint64_t versionSnapshot = 0;
            bool shouldStop = false;

            {
                std::lock_guard<std::mutex> lk(requestMutex);
                if (stopRequested)
                {
                    shouldStop = true;
                }
                else
                {
                    paramsSnapshot = targetParams;
                    versionSnapshot = targetVersion;
                }
            }

            if (shouldStop)
                break;

            generateTerrainHeightsFull(
                paramsSnapshot.m, paramsSnapshot.n,
                paramsSnapshot.numHills, paramsSnapshot.maxHillRadius,
                paramsSnapshot.heightScale, paramsSnapshot.smoothingPasses,
                paramsSnapshot.seed,
                paramsSnapshot.noise,
                paramsSnapshot.erosion,
                workerHeights, workerTemp
            );

            {
                std::lock_guard<std::mutex> lk(pendingMutex);
                if (versionSnapshot > pendingVersion)
                {
                    pendingVersion = versionSnapshot;
                    pendingHeights = std::move(workerHeights);
                    pendingM = paramsSnapshot.m;
                    pendingN = paramsSnapshot.n;
                    uploadPending = true;
                }
            }

            {
                std::lock_guard<std::mutex> lk(requestMutex);
                if (stopRequested || targetVersion == versionSnapshot)
                {
                    isGenerating = false;
                    break;
                }
            }
        }
    };

    auto requestGeneration = [&]() {
        {
            std::lock_guard<std::mutex> lk(requestMutex);
            targetParams = activeParams;
            targetVersion++;
        }

        bool expected = false;
        if (isGenerating.compare_exchange_strong(expected, true))
        {
            if (terrainFuture.valid())
            {
                terrainFuture.get();
            }
            terrainFuture = std::async(std::launch::async, runWorker);
        }
    };

    requestGeneration();

    glm::mat4 ModelMatrix(1.0f);
    bool wireframeMode = false;

    double lastTime = glfwGetTime();
    float smoothedFPS = 120.0f;

    while (!glfwWindowShouldClose(window))
    {
        const double now = glfwGetTime();
        const float dt = static_cast<float>(now - lastTime);
        lastTime = now;

        const float instantFPS = (dt > 0.0001f) ? (1.0f / dt) : 999.0f;
        smoothedFPS = smoothedFPS * 0.92f + instantFPS * 0.08f;

        if (renderSettings.autoCycle)
        {
            renderSettings.timeOfDay += renderSettings.cycleSpeed * dt;
            if (renderSettings.timeOfDay >= 24.0f) renderSettings.timeOfDay -= 24.0f;
        }

        updateInput(window);
        glfwPollEvents();

        int displayW, displayH;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        pipeline.resize(displayW, displayH);

        // --- Apply newly generated terrain heightmap to tile system ---
        if (uploadPending)
        {
            std::lock_guard<std::mutex> lk(pendingMutex);
            if (uploadPending)
            {
                terrainHeights = std::move(pendingHeights);
                currentTerrainM = pendingM;
                currentTerrainN = pendingN;
                tileSystem.buildFromHeights(currentTerrainM, currentTerrainN, terrainHeights, tileParams);
                updateCubeMesh();
                uploadPending = false;
            }
        }

        const float aspect = (displayH > 0) ? (static_cast<float>(displayW) / static_cast<float>(displayH)) : 1.0f;
        const glm::mat4 ProjectionMatrix = glm::perspective(glm::radians(45.0f), aspect, 0.2f, 600.0f);
        const glm::vec3 camPos = getCameraPosition();
        const glm::mat4 ViewMatrix = glm::lookAt(camPos, gOrbitTarget, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 ViewProj = ProjectionMatrix * ViewMatrix;
        const glm::mat4 InvViewProj = glm::inverse(ViewProj);

        const CelestialState cs = computeCelestialState(renderSettings);
        const float timeSec = static_cast<float>(now);

        // Compute directional light-space matrix centered on orbit target
        const float sDist = renderSettings.shadowDistance;
        const glm::mat4 lightProj = glm::ortho(-sDist, sDist, -sDist, sDist, 1.0f, sDist * 4.0f);
        const glm::vec3 lightPos = gOrbitTarget + cs.activeLightDir * (sDist * 2.0f);
        const glm::mat4 lightView = glm::lookAt(lightPos, gOrbitTarget, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 LightSpaceMatrix = lightProj * lightView;

        // ============================================================
        // PASS 1: Directional Shadow Map
        // ============================================================
        if (renderSettings.enableShadows)
        {
            glViewport(0, 0, RenderPipeline::SHADOW_RES, RenderPipeline::SHADOW_RES);
            glBindFramebuffer(GL_FRAMEBUFFER, pipeline.shadowFBO);
            glClear(GL_DEPTH_BUFFER_BIT);
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);

            pipeline.shadowShader->use();
            pipeline.shadowShader->setMat4fv(LightSpaceMatrix, "LightSpaceMatrix");
            pipeline.shadowShader->setMat4fv(ModelMatrix, "ModelMatrix");

            tileSystem.renderShadowPass(gOrbitTarget, sDist * 1.4f);

            if (!cubeIndices.empty())
            {
                glBindVertexArray(cubeVAO);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(cubeIndices.size()), GL_UNSIGNED_INT, nullptr);
                glBindVertexArray(0);
            }

            glCullFace(GL_BACK);
            glDisable(GL_CULL_FACE);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        // ============================================================
        // PASS 2: Planar Reflection (Half-Res)
        // ============================================================
        if (renderSettings.enableWater && renderSettings.enablePlanarReflection)
        {
            const int halfW = std::max(1, displayW / 2);
            const int halfH = std::max(1, displayH / 2);
            glViewport(0, 0, halfW, halfH);
            glBindFramebuffer(GL_FRAMEBUFFER, pipeline.reflectionFBO);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            glm::vec3 reflCamPos = camPos;
            reflCamPos.y = 2.0f * renderSettings.waterLevel - camPos.y;
            glm::vec3 reflTarget = gOrbitTarget;
            reflTarget.y = 2.0f * renderSettings.waterLevel - gOrbitTarget.y;

            const glm::mat4 reflView = glm::lookAt(reflCamPos, reflTarget, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::mat4 reflViewProj = ProjectionMatrix * reflView;
            const glm::mat4 invReflViewProj = glm::inverse(reflViewProj);

            // Sky in reflection
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_LEQUAL);
            pipeline.skyShader->use();
            pipeline.skyShader->setMat4fv(invReflViewProj, "InvViewProj");
            pipeline.skyShader->setVec3f(reflCamPos, "CameraPos");
            pipeline.skyShader->setVec3f(cs.sunDir, "SunDir");
            pipeline.skyShader->setVec3f(cs.moonDir, "MoonDir");
            pipeline.skyShader->set1f(timeSec, "Time");
            pipeline.skyShader->set1f(renderSettings.sunSize, "SunSize");
            pipeline.skyShader->set1f(renderSettings.sunIntensity, "SunIntensity");
            pipeline.skyShader->set1f(renderSettings.moonSize, "MoonSize");
            pipeline.skyShader->set1f(renderSettings.moonIntensity, "MoonIntensity");
            pipeline.skyShader->set1f(renderSettings.starIntensity, "StarIntensity");
            pipeline.skyShader->set1f(renderSettings.cloudCoverage, "CloudCoverage");
            pipeline.skyShader->set1f(renderSettings.rayleighStrength, "RayleighStrength");
            pipeline.skyShader->set1f(renderSettings.mieStrength, "MieStrength");
            pipeline.skyShader->set1f(renderSettings.mieG, "MieG");
            pipeline.skyShader->set1f(renderSettings.atmosphereExposure, "AtmosphereExposure");
            pipeline.drawFullscreenQuad();
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);

            // Clipped terrain + cubes in reflection
            glEnable(GL_CLIP_DISTANCE0);
            pipeline.terrainShader->use();
            pipeline.terrainShader->setMat4fv(ModelMatrix, "ModelMatrix");
            pipeline.terrainShader->setMat4fv(reflView, "ViewMatrix");
            pipeline.terrainShader->setMat4fv(ProjectionMatrix, "ProjectionMatrix");
            bindTerrainShaderUniforms(
                *pipeline.terrainShader, renderSettings, cs, reflCamPos,
                LightSpaceMatrix, glm::vec4(0.0f, 1.0f, 0.0f, -renderSettings.waterLevel + 0.05f),
                timeSec, pipeline.shadowDepthTex
            );
            pipeline.terrainShader->set1i(0, "IsObstaclePass");
            tileSystem.render(terrainHeights, tileParams, reflCamPos, reflViewProj, false, true);

            if (!cubeIndices.empty())
            {
                pipeline.terrainShader->set1i(1, "IsObstaclePass");
                glBindVertexArray(cubeVAO);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(cubeIndices.size()), GL_UNSIGNED_INT, nullptr);
                glBindVertexArray(0);
            }
            glDisable(GL_CLIP_DISTANCE0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        // ============================================================
        // PASS 3: Main HDR Scene Pass
        // ============================================================
        glViewport(0, 0, displayW, displayH);
        glBindFramebuffer(GL_FRAMEBUFFER, pipeline.hdrFBO);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // 3a. Sky
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        pipeline.skyShader->use();
        pipeline.skyShader->setMat4fv(InvViewProj, "InvViewProj");
        pipeline.skyShader->setVec3f(camPos, "CameraPos");
        pipeline.skyShader->setVec3f(cs.sunDir, "SunDir");
        pipeline.skyShader->setVec3f(cs.moonDir, "MoonDir");
        pipeline.skyShader->set1f(timeSec, "Time");
        pipeline.skyShader->set1f(renderSettings.sunSize, "SunSize");
        pipeline.skyShader->set1f(renderSettings.sunIntensity, "SunIntensity");
        pipeline.skyShader->set1f(renderSettings.moonSize, "MoonSize");
        pipeline.skyShader->set1f(renderSettings.moonIntensity, "MoonIntensity");
        pipeline.skyShader->set1f(renderSettings.starIntensity, "StarIntensity");
        pipeline.skyShader->set1f(renderSettings.cloudCoverage, "CloudCoverage");
        pipeline.skyShader->set1f(renderSettings.rayleighStrength, "RayleighStrength");
        pipeline.skyShader->set1f(renderSettings.mieStrength, "MieStrength");
        pipeline.skyShader->set1f(renderSettings.mieG, "MieG");
        pipeline.skyShader->set1f(renderSettings.atmosphereExposure, "AtmosphereExposure");
        pipeline.drawFullscreenQuad();
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);

        // 3b. Tiled Terrain
        pipeline.terrainShader->use();
        pipeline.terrainShader->setMat4fv(ModelMatrix, "ModelMatrix");
        pipeline.terrainShader->setMat4fv(ViewMatrix, "ViewMatrix");
        pipeline.terrainShader->setMat4fv(ProjectionMatrix, "ProjectionMatrix");
        bindTerrainShaderUniforms(
            *pipeline.terrainShader, renderSettings, cs, camPos,
            LightSpaceMatrix, glm::vec4(0.0f),
            timeSec, pipeline.shadowDepthTex
        );
        pipeline.terrainShader->set1i(0, "IsObstaclePass");
        tileStats = tileSystem.render(terrainHeights, tileParams, camPos, ViewProj, wireframeMode, true);

        // 3c. Obstacle Cubes
        if (!cubeIndices.empty())
        {
            pipeline.terrainShader->set1i(1, "IsObstaclePass");
            glBindVertexArray(cubeVAO);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(cubeIndices.size()), GL_UNSIGNED_INT, nullptr);
            glBindVertexArray(0);
        }

        // 3d. Water Plane with Planar Reflection & Animated Normals
        if (renderSettings.enableWater)
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            glm::mat4 waterModel = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, renderSettings.waterLevel, 0.0f));
            pipeline.waterShader->use();
            pipeline.waterShader->setMat4fv(waterModel, "ModelMatrix");
            pipeline.waterShader->setMat4fv(ViewMatrix, "ViewMatrix");
            pipeline.waterShader->setMat4fv(ProjectionMatrix, "ProjectionMatrix");

            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, pipeline.reflectionColorTex);
            pipeline.waterShader->set1i(0, "ReflectionTex");

            pipeline.waterShader->setVec3f(camPos, "CameraPos");
            pipeline.waterShader->setVec3f(cs.activeLightDir, "LightDir");
            pipeline.waterShader->setVec3f(cs.activeLightColor, "LightColor");
            pipeline.waterShader->setVec3f(cs.ambientColor, "AmbientColor");
            pipeline.waterShader->set1f(timeSec, "Time");

            pipeline.waterShader->set1i(renderSettings.enablePlanarReflection ? 1 : 0, "EnablePlanarReflection");
            pipeline.waterShader->set1f(renderSettings.reflectionDistortion, "ReflectionDistortion");
            pipeline.waterShader->set1f(renderSettings.waterClarity, "WaterClarity");

            pipeline.waterShader->set1i(renderSettings.enableAnimatedNormal ? 1 : 0, "EnableAnimatedNormal");
            pipeline.waterShader->set1f(renderSettings.normalAnimSpeed, "NormalAnimSpeed");
            pipeline.waterShader->set1f(renderSettings.normalScale, "NormalScale");
            pipeline.waterShader->set1f(renderSettings.normalStrength, "NormalStrength");

            pipeline.drawWaterQuad();
            glDisable(GL_BLEND);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);

        // ============================================================
        // PASS 4: Half-Res Volumetric Fog
        // ============================================================
        const int halfW = std::max(1, displayW / 2);
        const int halfH = std::max(1, displayH / 2);
        if (renderSettings.enableVolumetrics)
        {
            glViewport(0, 0, halfW, halfH);
            glBindFramebuffer(GL_FRAMEBUFFER, pipeline.volumetricFBO);
            glDisable(GL_DEPTH_TEST);

            pipeline.volumetricShader->use();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, pipeline.hdrDepthTex);
            pipeline.volumetricShader->set1i(0, "SceneDepthTex");

            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, pipeline.shadowDepthTex);
            pipeline.volumetricShader->set1i(1, "ShadowMap");

            pipeline.volumetricShader->setMat4fv(InvViewProj, "InvViewProj");
            pipeline.volumetricShader->setMat4fv(LightSpaceMatrix, "LightSpaceMatrix");
            pipeline.volumetricShader->setVec3f(camPos, "CameraPos");
            pipeline.volumetricShader->setVec3f(cs.activeLightDir, "LightDir");
            pipeline.volumetricShader->setVec3f(cs.activeLightColor, "LightColor");
            pipeline.volumetricShader->setVec3f(cs.fogColor, "FogColor");
            pipeline.volumetricShader->set1i(1, "EnableVolumetrics");
            pipeline.volumetricShader->set1f(renderSettings.fogDensity, "FogDensity");
            pipeline.volumetricShader->set1f(renderSettings.fogHeightFalloff, "FogHeightFalloff");
            pipeline.volumetricShader->set1f(renderSettings.fogAnisotropy, "FogAnisotropy");
            pipeline.volumetricShader->set1i(renderSettings.fogSteps, "FogSteps");
            pipeline.volumetricShader->set1i(renderSettings.enableShadows ? 1 : 0, "EnableShadows");

            pipeline.drawFullscreenQuad();
            glEnable(GL_DEPTH_TEST);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        // ============================================================
        // PASS 5: Half-Res Bloom (Extract + Separable Blur)
        // ============================================================
        if (renderSettings.enableBloom)
        {
            glViewport(0, 0, halfW, halfH);
            glDisable(GL_DEPTH_TEST);

            glBindFramebuffer(GL_FRAMEBUFFER, pipeline.bloomExtractFBO);
            pipeline.bloomExtractShader->use();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, pipeline.hdrColorTex);
            pipeline.bloomExtractShader->set1i(0, "SceneHDRTex");
            pipeline.bloomExtractShader->set1f(renderSettings.bloomThreshold, "BloomThreshold");
            pipeline.drawFullscreenQuad();

            pipeline.bloomBlurShader->use();
            bool horizontal = true;
            bool firstIter = true;
            for (int i = 0; i < 4; ++i)
            {
                glBindFramebuffer(GL_FRAMEBUFFER, pipeline.bloomPingPongFBO[horizontal ? 1 : 0]);
                pipeline.bloomBlurShader->set1i(horizontal ? 1 : 0, "Horizontal");
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, firstIter ? pipeline.bloomExtractTex : pipeline.bloomPingPongTex[horizontal ? 0 : 1]);
                pipeline.bloomBlurShader->set1i(0, "ImageTex");
                pipeline.drawFullscreenQuad();
                horizontal = !horizontal;
                firstIter = false;
            }
            glEnable(GL_DEPTH_TEST);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        // ============================================================
        // PASS 6: Final Composite + ACES Tone Mapping
        // ============================================================
        glViewport(0, 0, displayW, displayH);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DEPTH_TEST);

        pipeline.compositeShader->use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, pipeline.hdrColorTex);
        pipeline.compositeShader->set1i(0, "SceneHDRTex");

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, pipeline.volumetricTex);
        pipeline.compositeShader->set1i(1, "VolumetricFogTex");

        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, pipeline.bloomPingPongTex[0]);
        pipeline.compositeShader->set1i(2, "BloomTex");

        pipeline.compositeShader->set1i(renderSettings.enableVolumetrics ? 1 : 0, "EnableVolumetrics");
        pipeline.compositeShader->set1i(renderSettings.enableBloom ? 1 : 0, "EnableBloom");
        pipeline.compositeShader->set1f(renderSettings.bloomIntensity, "BloomIntensity");
        pipeline.compositeShader->set1f(renderSettings.exposure, "Exposure");
        pipeline.drawFullscreenQuad();
        glEnable(GL_DEPTH_TEST);

        // ============================================================
        // PASS 7: Dear ImGui Sidebars
        // ============================================================
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // ----------------------------------------------------
        // Left Sidebar: Performance, Terrain, Tiles & Erosion
        // ----------------------------------------------------
        {
            ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(350.0f, static_cast<float>(displayH) - 20.0f), ImGuiCond_Always);
            ImGui::Begin("Terrain & World");

            ImGui::TextColored(
                smoothedFPS >= 100.0f ? ImVec4(0.3f, 1.0f, 0.4f, 1.0f) : ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
                "FPS: %.1f (%.2f ms)", smoothedFPS, 1000.0f / std::max(smoothedFPS, 1.0f)
            );
            ImGui::Text("Tiles: %d total | %d loaded | %d drawn (%d culled)",
                tileStats.totalTiles, tileStats.loadedTiles, tileStats.renderedTiles, tileStats.culledTiles);
            ImGui::Separator();

            if (isGenerating)
            {
                const char* spinFrames[] = { "| Generating...", "/ Generating...", "- Generating...", "\\ Generating..." };
                int frame = static_cast<int>(ImGui::GetTime() * 8.0) % 4;
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "%s", spinFrames[frame]);
                ImGui::Separator();
            }

            bool changed = false;

            if (ImGui::CollapsingHeader("Landscape & Noise", ImGuiTreeNodeFlags_DefaultOpen))
            {
                changed |= ImGui::SliderInt("Length (M)", &activeParams.m, 16, 1024);
                changed |= ImGui::SliderInt("Width (N)", &activeParams.n, 16, 1024);
                changed |= ImGui::SliderInt("Number of Hills", &activeParams.numHills, 1, 150);
                changed |= ImGui::SliderFloat("Max Hill Radius", &activeParams.maxHillRadius, 2.0f, 120.0f);
                changed |= ImGui::SliderFloat("Height Scale", &activeParams.heightScale, 0.0f, 2.5f);
                changed |= ImGui::SliderInt("Blur Passes", &activeParams.smoothingPasses, 0, 8);
                changed |= ImGui::Checkbox("Enable fBm Detail", &activeParams.noise.enabled);
                if (activeParams.noise.enabled)
                {
                    changed |= ImGui::SliderFloat("Detail Strength", &activeParams.noise.strength, 0.0f, 10.0f);
                    changed |= ImGui::SliderFloat("Detail Frequency", &activeParams.noise.frequency, 0.005f, 0.15f, "%.3f");
                    changed |= ImGui::SliderInt("Detail Octaves", &activeParams.noise.octaves, 1, 6);
                }

                int terrainSeed = static_cast<int>(activeParams.seed);
                if (ImGui::InputInt("Terrain Seed", &terrainSeed))
                {
                    if (terrainSeed < 0) terrainSeed = 0;
                    activeParams.seed = static_cast<unsigned int>(terrainSeed);
                    changed = true;
                }
                if (ImGui::Button("Randomize Seed"))
                {
                    activeParams.seed += 1;
                    changed = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Regenerate"))
                {
                    changed = true;
                }
            }

            if (ImGui::CollapsingHeader("Hydraulic Erosion", ImGuiTreeNodeFlags_DefaultOpen))
            {
                changed |= ImGui::Checkbox("Enable Hydraulic Erosion", &activeParams.erosion.enabled);
                changed |= ImGui::SliderInt("Droplets", &activeParams.erosion.numDroplets, 1000, 200000);
                changed |= ImGui::SliderInt("Erosion Radius", &activeParams.erosion.erosionRadius, 1, 10);
                changed |= ImGui::SliderFloat("Inertia", &activeParams.erosion.inertia, 0.0f, 1.0f);
                changed |= ImGui::SliderFloat("Sediment Capacity", &activeParams.erosion.sedimentCapacityFactor, 0.5f, 12.0f);
                changed |= ImGui::SliderFloat("Erode Speed", &activeParams.erosion.erodeSpeed, 0.01f, 1.0f);
                changed |= ImGui::SliderFloat("Deposit Speed", &activeParams.erosion.depositSpeed, 0.01f, 1.0f);
                changed |= ImGui::SliderFloat("Evaporate Speed", &activeParams.erosion.evaporateSpeed, 0.001f, 0.2f, "%.3f");
                changed |= ImGui::SliderFloat("Gravity", &activeParams.erosion.gravity, 0.5f, 12.0f);
                changed |= ImGui::SliderInt("Droplet Lifetime", &activeParams.erosion.maxDropletLifetime, 8, 80);
            }

            if (ImGui::CollapsingHeader("Tile-Based Rendering", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::SliderInt("Tile Size", &tileParams.tileSize, 8, 128);
                ImGui::SliderFloat("View Distance", &tileParams.viewDistance, 40.0f, 600.0f);
                ImGui::SliderInt("Max Uploads / Frame", &tileParams.maxUploadsPerFrame, 1, 32);
                ImGui::Checkbox("Frustum Culling", &tileParams.frustumCulling);
                ImGui::Checkbox("Enable LOD", &tileParams.enableLOD);
                if (tileParams.enableLOD)
                {
                    ImGui::SliderFloat("LOD 1 Distance", &tileParams.lodDistance1, 20.0f, 300.0f);
                    ImGui::SliderFloat("LOD 2 Distance", &tileParams.lodDistance2, 40.0f, 500.0f);
                }
                ImGui::Checkbox("Wireframe Mode", &wireframeMode);
            }

            if (changed)
            {
                requestGeneration();
            }

            if (ImGui::CollapsingHeader("Controls"))
            {
                ImGui::BulletText("Left Mouse: Orbit");
                ImGui::BulletText("Right Mouse / WASD: Pan");
                ImGui::BulletText("Q/E: Up/Down | Scroll: Zoom");
            }

            ImGui::End();
        }

        // ----------------------------------------------------
        // Right Sidebar: Obstacles, Sky, Lighting, Volumetrics
        // ----------------------------------------------------
        {
            ImGui::SetNextWindowPos(ImVec2(static_cast<float>(displayW) - 10.0f, 10.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(360.0f, static_cast<float>(displayH) - 20.0f), ImGuiCond_Always);
            ImGui::Begin("Atmosphere, Lighting & FX");

            if (ImGui::CollapsingHeader("Day-Night Cycle & Sky", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::SliderFloat("Time of Day (hr)", &renderSettings.timeOfDay, 0.0f, 24.0f, "%.2f");
                ImGui::Checkbox("Auto Day-Night Cycle", &renderSettings.autoCycle);
                if (renderSettings.autoCycle)
                    ImGui::SliderFloat("Cycle Speed (hr/s)", &renderSettings.cycleSpeed, 0.05f, 3.0f);
                ImGui::SliderFloat("Sun Size (deg)", &renderSettings.sunSize, 0.5f, 8.0f);
                ImGui::SliderFloat("Sun Intensity", &renderSettings.sunIntensity, 0.2f, 6.0f);
                ImGui::SliderFloat("Moon Size (deg)", &renderSettings.moonSize, 0.5f, 8.0f);
                ImGui::SliderFloat("Moon Intensity", &renderSettings.moonIntensity, 0.1f, 3.0f);
                ImGui::SliderFloat("Star Intensity", &renderSettings.starIntensity, 0.0f, 3.0f);
                ImGui::SliderFloat("Cloud Coverage", &renderSettings.cloudCoverage, 0.0f, 0.85f);
            }

            if (ImGui::CollapsingHeader("Rayleigh & Mie Scattering"))
            {
                ImGui::SliderFloat("Rayleigh Strength", &renderSettings.rayleighStrength, 0.1f, 3.0f);
                ImGui::SliderFloat("Mie Strength", &renderSettings.mieStrength, 0.0f, 3.0f);
                ImGui::SliderFloat("Mie Anisotropy (g)", &renderSettings.mieG, 0.1f, 0.95f);
                ImGui::SliderFloat("Atmosphere Exposure", &renderSettings.atmosphereExposure, 0.2f, 3.0f);
            }

            if (ImGui::CollapsingHeader("Soft Shadows"))
            {
                ImGui::Checkbox("Enable Soft Shadows", &renderSettings.enableShadows);
                ImGui::SliderFloat("Shadow Softness", &renderSettings.shadowSoftness, 0.5f, 4.0f);
                ImGui::SliderFloat("Shadow Bias", &renderSettings.shadowBias, 0.0005f, 0.01f, "%.4f");
                ImGui::SliderFloat("Shadow Distance", &renderSettings.shadowDistance, 30.0f, 300.0f);
            }

            if (ImGui::CollapsingHeader("Subsurface Scattering (SSS)"))
            {
                ImGui::Checkbox("Enable SSS", &renderSettings.enableSSS);
                ImGui::SliderFloat("SSS Strength", &renderSettings.sssStrength, 0.0f, 2.0f);
                ImGui::SliderFloat("SSS Distortion", &renderSettings.sssDistortion, 0.0f, 1.0f);
                ImGui::SliderFloat("SSS Power", &renderSettings.sssPower, 1.0f, 12.0f);
                ImGui::ColorEdit3("SSS Tint", &renderSettings.sssColor.x);
            }

            if (ImGui::CollapsingHeader("Water & Planar Reflection"))
            {
                ImGui::Checkbox("Enable Water", &renderSettings.enableWater);
                ImGui::Checkbox("Enable Planar Reflection", &renderSettings.enablePlanarReflection);
                ImGui::SliderFloat("Water Level", &renderSettings.waterLevel, -10.0f, 10.0f);
                ImGui::SliderFloat("Reflection Distortion", &renderSettings.reflectionDistortion, 0.0f, 0.12f, "%.3f");
                ImGui::SliderFloat("Water Opacity Bias", &renderSettings.waterClarity, 0.0f, 0.9f);
            }

            if (ImGui::CollapsingHeader("Animated Normals"))
            {
                ImGui::Checkbox("Enable Animated Normals", &renderSettings.enableAnimatedNormal);
                ImGui::SliderFloat("Anim Speed", &renderSettings.normalAnimSpeed, 0.0f, 3.0f);
                ImGui::SliderFloat("Normal Scale", &renderSettings.normalScale, 0.05f, 2.0f);
                ImGui::SliderFloat("Normal Strength", &renderSettings.normalStrength, 0.0f, 2.5f);
            }

            if (ImGui::CollapsingHeader("Emission & Bloom"))
            {
                ImGui::Checkbox("Enable Emission", &renderSettings.enableEmission);
                ImGui::SliderFloat("Emission Intensity", &renderSettings.emissionIntensity, 0.0f, 8.0f);
                ImGui::SliderFloat("Emissive Threshold", &renderSettings.emissionThreshold, 0.2f, 0.95f);
                ImGui::ColorEdit3("Emission Color", &renderSettings.emissionColor.x);
                ImGui::Separator();
                ImGui::Checkbox("Enable Bloom", &renderSettings.enableBloom);
                ImGui::SliderFloat("Bloom Threshold", &renderSettings.bloomThreshold, 0.3f, 2.5f);
                ImGui::SliderFloat("Bloom Intensity", &renderSettings.bloomIntensity, 0.0f, 2.0f);
                ImGui::SliderFloat("HDR Exposure", &renderSettings.exposure, 0.2f, 3.0f);
            }

            if (ImGui::CollapsingHeader("Volumetric Fog", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Checkbox("Enable Volumetric Fog", &renderSettings.enableVolumetrics);
                ImGui::SliderFloat("Fog Density", &renderSettings.fogDensity, 0.0f, 0.06f, "%.4f");
                ImGui::SliderFloat("Height Falloff", &renderSettings.fogHeightFalloff, 0.01f, 0.5f, "%.3f");
                ImGui::SliderFloat("Scattering (g)", &renderSettings.fogAnisotropy, 0.0f, 0.9f);
                ImGui::SliderInt("Raymarch Steps", &renderSettings.fogSteps, 8, 40);
            }

            if (ImGui::CollapsingHeader("Obstacle Cube Generator"))
            {
                bool cubeChanged = false;
                cubeChanged |= ImGui::SliderInt("Number of Cubes", &activeCubeParams.count, 0, 500);
                cubeChanged |= ImGui::SliderFloat("Width", &activeCubeParams.width, 0.1f, 20.0f);
                cubeChanged |= ImGui::SliderFloat("Height", &activeCubeParams.height, 0.1f, 20.0f);
                cubeChanged |= ImGui::SliderFloat("Depth", &activeCubeParams.depth, 0.1f, 20.0f);
                cubeChanged |= ImGui::SliderFloat("Dim Randomness", &activeCubeParams.dimensionRandomness, 0.0f, 2.0f);
                cubeChanged |= ImGui::SliderFloat("Spread Scale", &activeCubeParams.scaleOfRandomness, 1.0f, 200.0f);

                int cubeSeed = static_cast<int>(activeCubeParams.seed);
                if (ImGui::InputInt("Cube Seed", &cubeSeed))
                {
                    if (cubeSeed < 0) cubeSeed = 0;
                    activeCubeParams.seed = static_cast<unsigned int>(cubeSeed);
                    cubeChanged = true;
                }
                if (ImGui::Button("Randomize Cubes"))
                {
                    activeCubeParams.seed += 1;
                    cubeChanged = true;
                }
                if (cubeChanged)
                {
                    updateCubeMesh();
                }
            }

            ImGui::End();
        }

        // Rendering ImGui
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    // Signal worker thread to terminate and wait
    {
        std::lock_guard<std::mutex> lk(requestMutex);
        stopRequested = true;
    }
    if (terrainFuture.valid())
    {
        terrainFuture.get();
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    tileSystem.releaseAll();

    glDeleteVertexArrays(1, &cubeVAO);
    glDeleteBuffers(1, &cubeVBO);
    glDeleteBuffers(1, &cubeEBO);

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
