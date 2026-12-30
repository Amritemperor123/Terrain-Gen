#pragma once

#include <vector>
#include <random>
#include <cmath>
#include <algorithm>
#include <glm/glm.hpp>
#include "../Linking/include/glad/glad.h"
#include "../objects/vertex.h"

struct ErosionParams
{
    bool enabled = true;
    int numDroplets = 50000;
    int erosionRadius = 3;
    float inertia = 0.05f;
    float sedimentCapacityFactor = 4.0f;
    float minSedimentCapacity = 0.01f;
    float erodeSpeed = 0.3f;
    float depositSpeed = 0.3f;
    float evaporateSpeed = 0.02f;
    float gravity = 4.0f;
    int maxDropletLifetime = 30;
};

struct NoiseParams
{
    bool enabled = true;
    float strength = 3.0f;
    float frequency = 0.025f;
    int octaves = 4;
};

namespace TerrainNoise
{
    inline float hash2D(int x, int z, unsigned int seed)
    {
        unsigned int h = static_cast<unsigned int>(x) * 374761393u
                       + static_cast<unsigned int>(z) * 668265263u
                       + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= (h >> 16);
        return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }

    inline float valueNoise(float x, float z, unsigned int seed)
    {
        int x0 = static_cast<int>(std::floor(x));
        int z0 = static_cast<int>(std::floor(z));
        float fx = x - static_cast<float>(x0);
        float fz = z - static_cast<float>(z0);

        // Quintic smoothstep
        float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
        float uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);

        float v00 = hash2D(x0, z0, seed);
        float v10 = hash2D(x0 + 1, z0, seed);
        float v01 = hash2D(x0, z0 + 1, seed);
        float v11 = hash2D(x0 + 1, z0 + 1, seed);

        float vx0 = v00 + (v10 - v00) * ux;
        float vx1 = v01 + (v11 - v01) * ux;
        return (vx0 + (vx1 - vx0) * uz) * 2.0f - 1.0f;
    }

    inline float fbm(float x, float z, int octaves, unsigned int seed)
    {
        float sum = 0.0f;
        float amp = 0.5f;
        float freq = 1.0f;
        for (int o = 0; o < octaves; ++o)
        {
            sum += amp * valueNoise(x * freq, z * freq, seed + static_cast<unsigned int>(o) * 1013u);
            freq *= 2.03f;
            amp *= 0.5f;
        }
        return sum;
    }
}

// ----------------------------------------------------------------------------
// 1. Static Topology: Index Generation
// ----------------------------------------------------------------------------
inline void generateTerrainIndices(int m, int n, std::vector<GLuint>& indices)
{
    if (m < 2 || n < 2)
        return;

    const size_t indexCount =
        static_cast<size_t>(m - 1) * (n - 1) * 6;

    indices.resize(indexCount);

    size_t index = 0;
    for (int i = 0; i < m - 1; ++i)
    {
        for (int j = 0; j < n - 1; ++j)
        {
            const GLuint topLeft =
                static_cast<GLuint>(i * n + j);

            const GLuint topRight =
                topLeft + 1;

            const GLuint bottomLeft =
                static_cast<GLuint>((i + 1) * n + j);

            const GLuint bottomRight =
                bottomLeft + 1;

            indices[index++] = topLeft;
            indices[index++] = bottomLeft;
            indices[index++] = topRight;

            indices[index++] = topRight;
            indices[index++] = bottomLeft;
            indices[index++] = bottomRight;
        }
    }
}

// ----------------------------------------------------------------------------
// 2. Static Vertex Attributes Initialization (X, Z, TexCoords)
// ----------------------------------------------------------------------------
inline void initStaticVertices(int m, int n, std::vector<Vertex>& vertices)
{
    if (m <= 0 || n <= 0)
        return;

    const size_t vertexCount =
        static_cast<size_t>(m) * n;

    vertices.resize(vertexCount);

    const float invM = (m > 1) ? 1.0f / static_cast<float>(m - 1) : 0.0f;
    const float invN = (n > 1) ? 1.0f / static_cast<float>(n - 1) : 0.0f;

    for (int i = 0; i < m; ++i)
    {
        for (int j = 0; j < n; ++j)
        {
            const size_t index =
                static_cast<size_t>(i) * n + j;

            Vertex& v = vertices[index];

            v.position.x = static_cast<float>(i) - m * 0.5f;
            v.position.z = static_cast<float>(j) - n * 0.5f;

            v.texCoord = glm::vec2(
                static_cast<float>(i) * invM,
                static_cast<float>(j) * invN
            );
        }
    }
}

// ----------------------------------------------------------------------------
// 3. Terrain Height Generation & Smoothing (Independent of OpenGL)
// ----------------------------------------------------------------------------
inline void generateTerrainHeights(
    int m,
    int n,
    int numHills,
    float maxRadius,
    float heightScale,
    int smoothingPasses,
    unsigned int seed,
    std::vector<float>& heights,
    std::vector<float>& temp)
{
    if (m <= 0 || n <= 0)
        return;

    const size_t vertexCount =
        static_cast<size_t>(m) * n;

    heights.resize(vertexCount);
    std::fill(heights.begin(), heights.end(), 0.0f);

    temp.resize(vertexCount);

    const unsigned int baseSeed = (seed != 0 ? seed : 1337);
    constexpr float PI = 3.14159265358979323846f;

    // Generate hills using per-hill deterministic seeding based on baseSeed
    for (int k = 0; k < numHills; ++k)
    {
        std::mt19937 rng(baseSeed + static_cast<unsigned int>(k) * 2654435761u);
        std::uniform_real_distribution<float> dist01(0.0f, 1.0f);

        const float cx =
            dist01(rng) * static_cast<float>(m - 1);

        const float cz =
            dist01(rng) * static_cast<float>(n - 1);

        const float radius =
            dist01(rng) * maxRadius + 2.0f;

        const float radiusSq =
            radius * radius;

        const float h =
            (dist01(rng) * 2.0f - 1.0f)
            * heightScale * 15.0f;

        const int minX =
            std::max(0, static_cast<int>(cx - radius));

        const int maxX =
            std::min(m - 1, static_cast<int>(cx + radius));

        const int minZ =
            std::max(0, static_cast<int>(cz - radius));

        const int maxZ =
            std::min(n - 1, static_cast<int>(cz + radius));

        const float invRadius =
            1.0f / radius;

        for (int i = minX; i <= maxX; ++i)
        {
            const float dx =
                static_cast<float>(i) - cx;

            for (int j = minZ; j <= maxZ; ++j)
            {
                const float dz =
                    static_cast<float>(j) - cz;

                const float distSq =
                    dx * dx + dz * dz;

                if (distSq >= radiusSq)
                    continue;

                const float dist =
                    std::sqrt(distSq);

                const float t =
                    dist * invRadius;

                const float falloff =
                    0.5f * (std::cos(PI * t) + 1.0f);

                heights[
                    static_cast<size_t>(i) * n + j
                ] += h * falloff;
            }
        }
    }

    // Smoothing passes
    for (int pass = 0; pass < smoothingPasses; ++pass)
    {
        // Horizontal pass
        for (int i = 0; i < m; ++i)
        {
            const size_t row =
                static_cast<size_t>(i) * n;

            for (int j = 0; j < n; ++j)
            {
                float sum = heights[row + j];
                int count = 1;

                if (j > 0)
                {
                    sum += heights[row + j - 1];
                    ++count;
                }

                if (j + 1 < n)
                {
                    sum += heights[row + j + 1];
                    ++count;
                }

                temp[row + j] =
                    sum / static_cast<float>(count);
            }
        }

        // Vertical pass
        for (int i = 0; i < m; ++i)
        {
            const size_t row =
                static_cast<size_t>(i) * n;

            for (int j = 0; j < n; ++j)
            {
                float sum = temp[row + j];
                int count = 1;

                if (i > 0)
                {
                    sum += temp[
                        static_cast<size_t>(i - 1) * n + j
                    ];
                    ++count;
                }

                if (i + 1 < m)
                {
                    sum += temp[
                        static_cast<size_t>(i + 1) * n + j
                    ];
                    ++count;
                }

                heights[row + j] =
                    sum / static_cast<float>(count);
            }
        }
    }
}

// ----------------------------------------------------------------------------
// 3b. Particle-Based Hydraulic Erosion
// ----------------------------------------------------------------------------
inline void applyHydraulicErosion(
    int m,
    int n,
    const ErosionParams& params,
    unsigned int seed,
    std::vector<float>& heights)
{
    if (!params.enabled || m < 3 || n < 3 || params.numDroplets <= 0 || heights.size() < static_cast<size_t>(m) * n)
        return;

    const int radius = std::max(1, std::min(12, params.erosionRadius));

    // Precompute circular erosion brush weights
    struct BrushEntry { int di; int dj; float weight; };
    std::vector<BrushEntry> brush;
    brush.reserve(static_cast<size_t>((2 * radius + 1) * (2 * radius + 1)));

    float weightSum = 0.0f;
    for (int di = -radius; di <= radius; ++di)
    {
        for (int dj = -radius; dj <= radius; ++dj)
        {
            const float dist = std::sqrt(static_cast<float>(di * di + dj * dj));
            if (dist < static_cast<float>(radius))
            {
                const float w = 1.0f - dist / static_cast<float>(radius);
                brush.push_back({ di, dj, w });
                weightSum += w;
            }
        }
    }
    if (weightSum > 0.0f)
    {
        const float invSum = 1.0f / weightSum;
        for (auto& b : brush) b.weight *= invSum;
    }

    // Fast deterministic xorshift32 RNG for high droplet throughput
    unsigned int rngState = (seed != 0 ? seed : 1337u) ^ 0x9E3779B9u;
    auto nextFloat = [&rngState]() -> float {
        rngState ^= rngState << 13;
        rngState ^= rngState >> 17;
        rngState ^= rngState << 5;
        return static_cast<float>(rngState & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    const float maxI = static_cast<float>(m - 2);
    const float maxJ = static_cast<float>(n - 2);

    for (int droplet = 0; droplet < params.numDroplets; ++droplet)
    {
        float posX = nextFloat() * maxI;
        float posZ = nextFloat() * maxJ;
        float dirX = 0.0f;
        float dirZ = 0.0f;
        float speed = 1.0f;
        float water = 1.0f;
        float sediment = 0.0f;

        for (int step = 0; step < params.maxDropletLifetime; ++step)
        {
            const int nodeX = static_cast<int>(posX);
            const int nodeZ = static_cast<int>(posZ);
            if (nodeX < 0 || nodeX >= m - 1 || nodeZ < 0 || nodeZ >= n - 1)
                break;

            const float cellOffsetX = posX - static_cast<float>(nodeX);
            const float cellOffsetZ = posZ - static_cast<float>(nodeZ);

            const size_t idx00 = static_cast<size_t>(nodeX) * n + nodeZ;
            const size_t idx10 = idx00 + n;
            const size_t idx01 = idx00 + 1;
            const size_t idx11 = idx10 + 1;

            const float h00 = heights[idx00];
            const float h10 = heights[idx10];
            const float h01 = heights[idx01];
            const float h11 = heights[idx11];

            // Height and gradient via bilinear interpolation
            const float gradX = (h10 - h00) * (1.0f - cellOffsetZ) + (h11 - h01) * cellOffsetZ;
            const float gradZ = (h01 - h00) * (1.0f - cellOffsetX) + (h11 - h10) * cellOffsetX;
            const float oldHeight = h00 * (1.0f - cellOffsetX) * (1.0f - cellOffsetZ)
                                  + h10 * cellOffsetX * (1.0f - cellOffsetZ)
                                  + h01 * (1.0f - cellOffsetX) * cellOffsetZ
                                  + h11 * cellOffsetX * cellOffsetZ;

            // Update droplet direction with inertia
            dirX = dirX * params.inertia - gradX * (1.0f - params.inertia);
            dirZ = dirZ * params.inertia - gradZ * (1.0f - params.inertia);

            const float lenSq = dirX * dirX + dirZ * dirZ;
            if (lenSq < 1e-8f)
            {
                const float angle = nextFloat() * 6.2831853f;
                dirX = std::cos(angle);
                dirZ = std::sin(angle);
            }
            else
            {
                const float invLen = 1.0f / std::sqrt(lenSq);
                dirX *= invLen;
                dirZ *= invLen;
            }

            posX += dirX;
            posZ += dirZ;

            if (posX < 0.0f || posX >= maxI || posZ < 0.0f || posZ >= maxJ)
                break;

            // Sample new height
            const int nX = static_cast<int>(posX);
            const int nZ = static_cast<int>(posZ);
            const float fX = posX - static_cast<float>(nX);
            const float fZ = posZ - static_cast<float>(nZ);
            const size_t nIdx00 = static_cast<size_t>(nX) * n + nZ;
            const float newHeight = heights[nIdx00] * (1.0f - fX) * (1.0f - fZ)
                                  + heights[nIdx00 + n] * fX * (1.0f - fZ)
                                  + heights[nIdx00 + 1] * (1.0f - fX) * fZ
                                  + heights[nIdx00 + n + 1] * fX * fZ;

            const float deltaHeight = newHeight - oldHeight;
            const float sedimentCapacity = std::max(
                -deltaHeight * speed * water * params.sedimentCapacityFactor,
                params.minSedimentCapacity
            );

            if (sediment > sedimentCapacity || deltaHeight > 0.0f)
            {
                const float amountToDeposit = (deltaHeight > 0.0f)
                    ? std::min(deltaHeight, sediment)
                    : (sediment - sedimentCapacity) * params.depositSpeed;

                sediment -= amountToDeposit;

                heights[idx00] += amountToDeposit * (1.0f - cellOffsetX) * (1.0f - cellOffsetZ);
                heights[idx10] += amountToDeposit * cellOffsetX * (1.0f - cellOffsetZ);
                heights[idx01] += amountToDeposit * (1.0f - cellOffsetX) * cellOffsetZ;
                heights[idx11] += amountToDeposit * cellOffsetX * cellOffsetZ;
            }
            else
            {
                const float amountToErode = std::min(
                    (sedimentCapacity - sediment) * params.erodeSpeed,
                    -deltaHeight
                );

                for (const auto& b : brush)
                {
                    const int bi = nodeX + b.di;
                    const int bj = nodeZ + b.dj;
                    if (bi >= 0 && bi < m && bj >= 0 && bj < n)
                    {
                        const size_t bIdx = static_cast<size_t>(bi) * n + bj;
                        const float deltaSediment = amountToErode * b.weight;
                        heights[bIdx] -= deltaSediment;
                        sediment += deltaSediment;
                    }
                }
            }

            speed = std::sqrt(std::max(0.0f, speed * speed - deltaHeight * params.gravity));
            water *= (1.0f - params.evaporateSpeed);
        }
    }
}

// ----------------------------------------------------------------------------
// 3c. Full Terrain Height Pipeline (Hills + fBm Detail + Smoothing + Erosion)
// ----------------------------------------------------------------------------
inline void generateTerrainHeightsFull(
    int m,
    int n,
    int numHills,
    float maxRadius,
    float heightScale,
    int smoothingPasses,
    unsigned int seed,
    const NoiseParams& noiseParams,
    const ErosionParams& erosionParams,
    std::vector<float>& heights,
    std::vector<float>& temp)
{
    generateTerrainHeights(m, n, numHills, maxRadius, heightScale, smoothingPasses, seed, heights, temp);

    if (noiseParams.enabled && m > 0 && n > 0 && noiseParams.strength > 0.0f)
    {
        const unsigned int baseSeed = (seed != 0 ? seed : 1337u);
        for (int i = 0; i < m; ++i)
        {
            const float wx = (static_cast<float>(i) - m * 0.5f) * noiseParams.frequency;
            const size_t row = static_cast<size_t>(i) * n;
            for (int j = 0; j < n; ++j)
            {
                const float wz = (static_cast<float>(j) - n * 0.5f) * noiseParams.frequency;
                heights[row + j] += TerrainNoise::fbm(wx, wz, noiseParams.octaves, baseSeed) * noiseParams.strength;
            }
        }
    }

    if (erosionParams.enabled)
    {
        applyHydraulicErosion(m, n, erosionParams, seed, heights);
    }
}

// ----------------------------------------------------------------------------
// 4. Dynamic Vertex Attribute Update (Height, Normal, Slope/Biome Color)
// ----------------------------------------------------------------------------
inline void updateTerrainVertices(
    int m,
    int n,
    const std::vector<float>& heights,
    std::vector<Vertex>& vertices)
{
    if (m <= 0 || n <= 0)
        return;

    const size_t vertexCount =
        static_cast<size_t>(m) * n;

    if (vertices.size() < vertexCount)
        vertices.resize(vertexCount);

    for (int i = 0; i < m; ++i)
    {
        for (int j = 0; j < n; ++j)
        {
            const size_t index =
                static_cast<size_t>(i) * n + j;

            const float height =
                heights[index];

            Vertex& v = vertices[index];

            v.position.y = height;

            const float hL = (i > 0)     ? heights[index - n] : height;
            const float hR = (i + 1 < m) ? heights[index + n] : height;
            const float hD = (j > 0)     ? heights[index - 1] : height;
            const float hU = (j + 1 < n) ? heights[index + 1] : height;

            v.normal = glm::normalize(glm::vec3(hL - hR, 2.0f, hD - hU));

            // Slope & altitude based biome coloring for game-ready look
            const float slope = 1.0f - glm::clamp(v.normal.y, 0.0f, 1.0f);

            const glm::vec3 sandColor(0.76f, 0.69f, 0.50f);
            const glm::vec3 grassColor(0.22f, 0.48f, 0.18f);
            const glm::vec3 highlandGrass(0.32f, 0.44f, 0.20f);
            const glm::vec3 rockColor(0.38f, 0.35f, 0.32f);
            const glm::vec3 snowColor(0.92f, 0.94f, 0.97f);

            glm::vec3 baseCol = glm::mix(
                grassColor,
                highlandGrass,
                glm::clamp((height - 1.0f) * 0.15f, 0.0f, 1.0f)
            );

            // Shore / sand transition
            const float sandFactor = 1.0f - glm::smoothstep(-1.5f, 0.5f, height);
            baseCol = glm::mix(baseCol, sandColor, sandFactor);

            // Steep slope -> exposed rock
            const float rockFactor = glm::smoothstep(0.18f, 0.48f, slope);
            baseCol = glm::mix(baseCol, rockColor, rockFactor);

            // High altitude -> snow on flatter surfaces
            const float snowHeight = glm::smoothstep(5.5f, 10.0f, height);
            const float snowSlope = 1.0f - glm::smoothstep(0.35f, 0.65f, slope);
            baseCol = glm::mix(baseCol, snowColor, snowHeight * snowSlope);

            v.color = baseCol;
        }
    }
}

// ----------------------------------------------------------------------------
// 5. Terrain Height Sampler (World-Space Bilinear Interpolation)
// ----------------------------------------------------------------------------
// Given a world-space (worldX, worldZ) position and the terrain heights grid,
// returns the interpolated terrain Y height at that point.
// The terrain grid maps vertex (i, j) -> world (i - m*0.5, j - n*0.5).
inline float sampleTerrainHeight(
    float worldX,
    float worldZ,
    int m,
    int n,
    const std::vector<float>& heights)
{
    if (heights.empty() || m <= 0 || n <= 0)
        return 0.0f;

    // Convert world position back to continuous grid coordinates
    const float gi = worldX + m * 0.5f;
    const float gj = worldZ + n * 0.5f;

    // Integer grid cell indices (clamped to valid range)
    const int i0 = std::max(0, std::min(m - 2, static_cast<int>(std::floor(gi))));
    const int j0 = std::max(0, std::min(n - 2, static_cast<int>(std::floor(gj))));
    const int i1 = i0 + 1;
    const int j1 = j0 + 1;

    // Fractional offsets within the cell [0, 1]
    const float tx = gi - static_cast<float>(i0);
    const float tz = gj - static_cast<float>(j0);

    // Clamp fractions to [0, 1] to avoid out-of-range artifacts
    const float fx = std::max(0.0f, std::min(1.0f, tx));
    const float fz = std::max(0.0f, std::min(1.0f, tz));

    // Bilinear interpolation over four surrounding grid corners
    const float h00 = heights[static_cast<size_t>(i0) * n + j0];
    const float h10 = heights[static_cast<size_t>(i1) * n + j0];
    const float h01 = heights[static_cast<size_t>(i0) * n + j1];
    const float h11 = heights[static_cast<size_t>(i1) * n + j1];

    const float h0 = h00 + (h10 - h00) * fx;
    const float h1 = h01 + (h11 - h01) * fx;

    return h0 + (h1 - h0) * fz;
}

// Legacy single-function wrapper (backward compatibility)
inline void generateTerrain(
    int m,
    int n,
    int numHills,
    float maxRadius,
    float heightScale,
    int smoothingPasses,
    std::vector<Vertex>& vertices,
    std::vector<GLuint>& indices,
    unsigned int seed = 1337)
{
    std::vector<float> heights;
    std::vector<float> temp;
    initStaticVertices(m, n, vertices);
    generateTerrainIndices(m, n, indices);
    generateTerrainHeights(m, n, numHills, maxRadius, heightScale, smoothingPasses, seed, heights, temp);
    updateTerrainVertices(m, n, heights, vertices);
}
