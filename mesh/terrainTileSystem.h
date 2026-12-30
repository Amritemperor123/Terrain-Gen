#pragma once

#include <vector>
#include <array>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include "../Linking/include/glad/glad.h"
#include "../objects/vertex.h"

struct TileSystemParams
{
    int tileSize = 32;            // Quads per tile side (16, 32, 64)
    float viewDistance = 220.0f;  // Max distance from camera to keep tiles loaded & rendered
    int maxUploadsPerFrame = 8;   // Budget for GPU VBO uploads per frame (prevents hiccups)
    bool frustumCulling = true;   // Cull tiles outside camera frustum
    bool enableLOD = true;        // Use distance-based LOD (0=full, 1=half, 2=quarter)
    float lodDistance1 = 90.0f;   // Distance threshold for LOD 1
    float lodDistance2 = 170.0f;  // Distance threshold for LOD 2
};

struct TileRenderStats
{
    int totalTiles = 0;
    int loadedTiles = 0;
    int renderedTiles = 0;
    int uploadedThisFrame = 0;
    int culledTiles = 0;
};

struct TerrainTile
{
    int tileX = 0;
    int tileZ = 0;
    int startI = 0;
    int startJ = 0;
    int localM = 0;
    int localN = 0;

    glm::vec3 minBounds{ 0.0f };
    glm::vec3 maxBounds{ 0.0f };
    glm::vec3 center{ 0.0f };

    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint customEbo = 0;
    GLsizei customIndexCount = 0;
    bool isFullTile = true;
    bool isUploaded = false;
};

class TerrainTileSystem
{
public:
    TerrainTileSystem() = default;

    ~TerrainTileSystem()
    {
        releaseAll();
    }

    void releaseAll()
    {
        for (auto& tile : tiles)
        {
            releaseTileGpu(tile);
        }
        tiles.clear();
        releaseSharedLODs();
    }

    // Rebuilds tile metadata & AABBs from a newly generated heightmap (does not upload all VBOs at once!)
    void buildFromHeights(int m, int n, const std::vector<float>& heights, const TileSystemParams& params)
    {
        releaseAll();

        if (m < 2 || n < 2 || heights.size() < static_cast<size_t>(m) * n)
            return;

        gridM = m;
        gridN = n;
        currentTileSize = std::max(4, params.tileSize);

        buildSharedLODs(currentTileSize);

        const int numTilesX = (m - 1 + currentTileSize - 1) / currentTileSize;
        const int numTilesZ = (n - 1 + currentTileSize - 1) / currentTileSize;
        tiles.reserve(static_cast<size_t>(numTilesX) * numTilesZ);

        for (int tx = 0; tx < numTilesX; ++tx)
        {
            const int startI = tx * currentTileSize;
            const int endI = std::min(m - 1, startI + currentTileSize);

            for (int tz = 0; tz < numTilesZ; ++tz)
            {
                const int startJ = tz * currentTileSize;
                const int endJ = std::min(n - 1, startJ + currentTileSize);

                TerrainTile tile;
                tile.tileX = tx;
                tile.tileZ = tz;
                tile.startI = startI;
                tile.startJ = startJ;
                tile.localM = endI - startI + 1;
                tile.localN = endJ - startJ + 1;
                tile.isFullTile = (tile.localM == currentTileSize + 1 && tile.localN == currentTileSize + 1);

                float minY = 1e9f;
                float maxY = -1e9f;
                for (int i = startI; i <= endI; ++i)
                {
                    const size_t row = static_cast<size_t>(i) * n;
                    for (int j = startJ; j <= endJ; ++j)
                    {
                        const float h = heights[row + j];
                        if (h < minY) minY = h;
                        if (h > maxY) maxY = h;
                    }
                }

                tile.minBounds = glm::vec3(
                    static_cast<float>(startI) - m * 0.5f,
                    minY - 0.5f,
                    static_cast<float>(startJ) - n * 0.5f
                );
                tile.maxBounds = glm::vec3(
                    static_cast<float>(endI) - m * 0.5f,
                    maxY + 0.5f,
                    static_cast<float>(endJ) - n * 0.5f
                );
                tile.center = 0.5f * (tile.minBounds + tile.maxBounds);

                tiles.push_back(std::move(tile));
            }
        }
    }

    // Main render pass: streams in nearby tiles up to maxUploadsPerFrame, evicts distant tiles,
    // applies frustum culling + LOD selection, and draws visible tiles.
    TileRenderStats render(
        const std::vector<float>& heights,
        const TileSystemParams& params,
        const glm::vec3& cameraPos,
        const glm::mat4& viewProj,
        bool wireframeMode,
        bool useFrustumCulling)
    {
        TileRenderStats stats;
        stats.totalTiles = static_cast<int>(tiles.size());

        if (tiles.empty() || heights.size() < static_cast<size_t>(gridM) * gridN)
            return stats;

        // If tileSize changed dynamically, rebuild tile grid
        if (std::max(4, params.tileSize) != currentTileSize)
        {
            buildFromHeights(gridM, gridN, heights, params);
        }

        std::array<glm::vec4, 6> frustumPlanes;
        if (useFrustumCulling && params.frustumCulling)
        {
            extractFrustumPlanes(viewProj, frustumPlanes);
        }

        const float loadDist = params.viewDistance;
        const float evictDist = params.viewDistance * 1.25f;

        // Sort tile indices by distance to camera so nearest tiles stream in first
        visibleOrder.clear();
        visibleOrder.reserve(tiles.size());

        for (size_t idx = 0; idx < tiles.size(); ++idx)
        {
            TerrainTile& tile = tiles[idx];
            const float dist = distanceToAABB(cameraPos, tile.minBounds, tile.maxBounds);

            if (dist > evictDist && tile.isUploaded)
            {
                releaseTileGpu(tile);
            }

            if (dist <= loadDist)
            {
                visibleOrder.push_back({ idx, dist });
            }
        }

        std::sort(visibleOrder.begin(), visibleOrder.end(),
            [](const TileSortItem& a, const TileSortItem& b) { return a.dist < b.dist; });

        glPolygonMode(GL_FRONT_AND_BACK, wireframeMode ? GL_LINE : GL_FILL);

        for (const auto& item : visibleOrder)
        {
            TerrainTile& tile = tiles[item.idx];

            // Stream VBO upload within per-frame budget
            if (!tile.isUploaded)
            {
                if (stats.uploadedThisFrame < std::max(1, params.maxUploadsPerFrame))
                {
                    uploadTileGpu(tile, heights);
                    stats.uploadedThisFrame++;
                }
                else
                {
                    continue;
                }
            }

            // Frustum culling
            if (useFrustumCulling && params.frustumCulling)
            {
                if (!isAABBInFrustum(tile.minBounds, tile.maxBounds, frustumPlanes))
                {
                    stats.culledTiles++;
                    continue;
                }
            }

            // Select LOD and draw
            int lod = 0;
            if (params.enableLOD && tile.isFullTile)
            {
                if (item.dist > params.lodDistance2 && lodEBOs[2] != 0)
                    lod = 2;
                else if (item.dist > params.lodDistance1 && lodEBOs[1] != 0)
                    lod = 1;
            }

            glBindVertexArray(tile.vao);
            if (tile.isFullTile)
            {
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lodEBOs[lod]);
                glDrawElements(GL_TRIANGLES, lodIndexCounts[lod], GL_UNSIGNED_INT, nullptr);
            }
            else
            {
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tile.customEbo);
                glDrawElements(GL_TRIANGLES, tile.customIndexCount, GL_UNSIGNED_INT, nullptr);
            }
            stats.renderedTiles++;
        }

        glBindVertexArray(0);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

        // Count currently loaded tiles
        for (const auto& tile : tiles)
        {
            if (tile.isUploaded) stats.loadedTiles++;
        }

        return stats;
    }

    // Simplified shadow-pass render (draws already-loaded tiles within shadow distance)
    void renderShadowPass(const glm::vec3& focusPos, float maxDist)
    {
        if (tiles.empty()) return;

        for (const auto& tile : tiles)
        {
            if (!tile.isUploaded) continue;
            if (distanceToAABB(focusPos, tile.minBounds, tile.maxBounds) > maxDist) continue;

            glBindVertexArray(tile.vao);
            if (tile.isFullTile)
            {
                // Use LOD 1 for shadows when available for extra performance
                const int lod = (lodEBOs[1] != 0) ? 1 : 0;
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lodEBOs[lod]);
                glDrawElements(GL_TRIANGLES, lodIndexCounts[lod], GL_UNSIGNED_INT, nullptr);
            }
            else
            {
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tile.customEbo);
                glDrawElements(GL_TRIANGLES, tile.customIndexCount, GL_UNSIGNED_INT, nullptr);
            }
        }
        glBindVertexArray(0);
    }

private:
    struct TileSortItem
    {
        size_t idx;
        float dist;
    };

    std::vector<TerrainTile> tiles;
    std::vector<TileSortItem> visibleOrder;
    std::vector<Vertex> scratchVertices;
    std::vector<GLuint> scratchIndices;

    int gridM = 0;
    int gridN = 0;
    int currentTileSize = 32;

    std::array<GLuint, 3> lodEBOs{ 0, 0, 0 };
    std::array<GLsizei, 3> lodIndexCounts{ 0, 0, 0 };

    static float distanceToAABB(const glm::vec3& p, const glm::vec3& bMin, const glm::vec3& bMax)
    {
        const float dx = std::max({ bMin.x - p.x, 0.0f, p.x - bMax.x });
        const float dy = std::max({ bMin.y - p.y, 0.0f, p.y - bMax.y });
        const float dz = std::max({ bMin.z - p.z, 0.0f, p.z - bMax.z });
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    static void extractFrustumPlanes(const glm::mat4& vp, std::array<glm::vec4, 6>& planes)
    {
        // Gribb-Hartmann method (GLM is column-major: vp[col][row])
        const glm::vec4 r0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
        const glm::vec4 r1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
        const glm::vec4 r2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
        const glm::vec4 r3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

        planes[0] = r3 + r0; // Left
        planes[1] = r3 - r0; // Right
        planes[2] = r3 + r1; // Bottom
        planes[3] = r3 - r1; // Top
        planes[4] = r3 + r2; // Near
        planes[5] = r3 - r2; // Far

        for (auto& p : planes)
        {
            const float len = glm::length(glm::vec3(p));
            if (len > 1e-6f) p /= len;
        }
    }

    static bool isAABBInFrustum(const glm::vec3& bMin, const glm::vec3& bMax, const std::array<glm::vec4, 6>& planes)
    {
        for (const auto& plane : planes)
        {
            glm::vec3 pVertex(
                plane.x >= 0.0f ? bMax.x : bMin.x,
                plane.y >= 0.0f ? bMax.y : bMin.y,
                plane.z >= 0.0f ? bMax.z : bMin.z
            );
            if (glm::dot(glm::vec3(plane), pVertex) + plane.w < 0.0f)
                return false;
        }
        return true;
    }

    void buildGridIndices(int lm, int ln, int step, std::vector<GLuint>& outIndices)
    {
        outIndices.clear();
        if (lm < 2 || ln < 2) return;

        for (int i = 0; i + step < lm; i += step)
        {
            const int nextI = std::min(lm - 1, i + step);
            for (int j = 0; j + step < ln; j += step)
            {
                const int nextJ = std::min(ln - 1, j + step);
                const GLuint tl = static_cast<GLuint>(i * ln + j);
                const GLuint tr = static_cast<GLuint>(i * ln + nextJ);
                const GLuint bl = static_cast<GLuint>(nextI * ln + j);
                const GLuint br = static_cast<GLuint>(nextI * ln + nextJ);

                outIndices.push_back(tl);
                outIndices.push_back(bl);
                outIndices.push_back(tr);

                outIndices.push_back(tr);
                outIndices.push_back(bl);
                outIndices.push_back(br);
            }
        }
    }

    void buildSharedLODs(int tileSize)
    {
        releaseSharedLODs();
        const int lm = tileSize + 1;
        const int ln = tileSize + 1;
        const int steps[3] = { 1, 2, 4 };

        for (int l = 0; l < 3; ++l)
        {
            if (l > 0 && tileSize < steps[l] * 2)
                continue;

            buildGridIndices(lm, ln, steps[l], scratchIndices);
            if (scratchIndices.empty()) continue;

            glGenBuffers(1, &lodEBOs[l]);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lodEBOs[l]);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                scratchIndices.size() * sizeof(GLuint),
                scratchIndices.data(),
                GL_STATIC_DRAW);
            lodIndexCounts[l] = static_cast<GLsizei>(scratchIndices.size());
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    void releaseSharedLODs()
    {
        for (int l = 0; l < 3; ++l)
        {
            if (lodEBOs[l] != 0)
            {
                glDeleteBuffers(1, &lodEBOs[l]);
                lodEBOs[l] = 0;
            }
            lodIndexCounts[l] = 0;
        }
    }

    void uploadTileGpu(TerrainTile& tile, const std::vector<float>& heights)
    {
        const size_t vCount = static_cast<size_t>(tile.localM) * tile.localN;
        scratchVertices.resize(vCount);

        const float invM = (gridM > 1) ? 1.0f / static_cast<float>(gridM - 1) : 0.0f;
        const float invN = (gridN > 1) ? 1.0f / static_cast<float>(gridN - 1) : 0.0f;

        const glm::vec3 sandColor(0.76f, 0.69f, 0.50f);
        const glm::vec3 grassColor(0.22f, 0.48f, 0.18f);
        const glm::vec3 highlandGrass(0.32f, 0.44f, 0.20f);
        const glm::vec3 rockColor(0.38f, 0.35f, 0.32f);
        const glm::vec3 snowColor(0.92f, 0.94f, 0.97f);

        for (int li = 0; li < tile.localM; ++li)
        {
            const int i = tile.startI + li;
            for (int lj = 0; lj < tile.localN; ++lj)
            {
                const int j = tile.startJ + lj;
                const size_t hIdx = static_cast<size_t>(i) * gridN + j;
                const float height = heights[hIdx];

                Vertex& v = scratchVertices[static_cast<size_t>(li) * tile.localN + lj];
                v.position = glm::vec3(
                    static_cast<float>(i) - gridM * 0.5f,
                    height,
                    static_cast<float>(j) - gridN * 0.5f
                );
                v.texCoord = glm::vec2(static_cast<float>(i) * invM, static_cast<float>(j) * invN);

                const float hL = (i > 0)         ? heights[hIdx - gridN] : height;
                const float hR = (i + 1 < gridM) ? heights[hIdx + gridN] : height;
                const float hD = (j > 0)         ? heights[hIdx - 1]     : height;
                const float hU = (j + 1 < gridN) ? heights[hIdx + 1]     : height;
                v.normal = glm::normalize(glm::vec3(hL - hR, 2.0f, hD - hU));

                const float slope = 1.0f - glm::clamp(v.normal.y, 0.0f, 1.0f);
                glm::vec3 baseCol = glm::mix(grassColor, highlandGrass, glm::clamp((height - 1.0f) * 0.15f, 0.0f, 1.0f));
                const float sandFactor = 1.0f - glm::smoothstep(-1.5f, 0.5f, height);
                baseCol = glm::mix(baseCol, sandColor, sandFactor);
                const float rockFactor = glm::smoothstep(0.18f, 0.48f, slope);
                baseCol = glm::mix(baseCol, rockColor, rockFactor);
                const float snowHeight = glm::smoothstep(5.5f, 10.0f, height);
                const float snowSlope = 1.0f - glm::smoothstep(0.35f, 0.65f, slope);
                v.color = glm::mix(baseCol, snowColor, snowHeight * snowSlope);
            }
        }

        glGenVertexArrays(1, &tile.vao);
        glGenBuffers(1, &tile.vbo);

        glBindVertexArray(tile.vao);
        glBindBuffer(GL_ARRAY_BUFFER, tile.vbo);
        glBufferData(GL_ARRAY_BUFFER, scratchVertices.size() * sizeof(Vertex), scratchVertices.data(), GL_STATIC_DRAW);

        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, position));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, color));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, normal));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (GLvoid*)offsetof(Vertex, texCoord));
        glEnableVertexAttribArray(3);

        if (!tile.isFullTile)
        {
            buildGridIndices(tile.localM, tile.localN, 1, scratchIndices);
            tile.customIndexCount = static_cast<GLsizei>(scratchIndices.size());
            glGenBuffers(1, &tile.customEbo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tile.customEbo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, scratchIndices.size() * sizeof(GLuint), scratchIndices.data(), GL_STATIC_DRAW);
        }

        glBindVertexArray(0);
        tile.isUploaded = true;
    }

    void releaseTileGpu(TerrainTile& tile)
    {
        if (tile.customEbo != 0)
        {
            glDeleteBuffers(1, &tile.customEbo);
            tile.customEbo = 0;
        }
        if (tile.vbo != 0)
        {
            glDeleteBuffers(1, &tile.vbo);
            tile.vbo = 0;
        }
        if (tile.vao != 0)
        {
            glDeleteVertexArrays(1, &tile.vao);
            tile.vao = 0;
        }
        tile.isUploaded = false;
    }
};
