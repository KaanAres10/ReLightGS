#pragma once

#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <cstdint>

class AutoLabeler {
public:
    struct LabelCamera {
        glm::vec3 position;
        glm::vec3 target;
        glm::mat4 view;
        glm::mat4 proj;
        float fov;
    };

    struct GaussianMaterial {
        uint32_t segmentId;   // DMS class ID (1-56)
        float    diffuse;     // Lambertian weight [0,1]
        float    specular;    // Fresnel hint for dielectrics [0,1]
        float    roughness;   // perceptual roughness [0=mirror, 1=matte]
        float    metallic;    // 0=dielectric, 1=conductor
    };

    struct LabelViewResult {
        uint32_t width;
        uint32_t height;
        std::vector<uint32_t> gaussianIds;
        std::vector<uint16_t> labels;
    };

    // Generate a hemispherical camera array around the scene centre.
    std::vector<LabelCamera> generateViews(glm::vec3 center, float radius, float fovDeg,
                                           float nearPlane, float farPlane);

    // Save RGBA32F float buffer as 24-bit BMP.
    static void saveRgbBmp(const float* rgba, int w, int h, const std::string& path);

    // Save raw uint32 array (Gaussian IDs) as binary file.
    static void saveIdBin(const uint32_t* ids, int w, int h, const std::string& path);

    // Save camera metadata as JSON so Python can load it (informational, not required for lifting).
    static void saveCameraJson(const LabelCamera& cam, int idx, const std::string& dir);

    // Call Python segmentation script; returns true if the script exited cleanly.
    static bool callPython(const std::string& viewsDir, const std::string& masksDir);

    // Load per-pixel label image (uint16 mask PNG written by Python) into view result.
    static bool loadMaskBin(LabelViewResult& view, const std::string& path);

    // Lift 2D per-pixel labels to per-Gaussian labels using the Gaussian ID buffer.
    void buildLabels(uint32_t numGaussians,
                     const std::vector<LabelViewResult>& views,
                     std::vector<GaussianMaterial>& out);

    // 3D spatial label smoothing: majority vote among spatially close Gaussians.
    static void smoothLabels(const std::vector<glm::vec3>& positions,
                             std::vector<GaussianMaterial>& mats,
                             float radius, int passes = 2);

    // Cache I/O.
    static void saveCache(const std::string& path, const std::vector<GaussianMaterial>& mats);
    static bool loadCache(const std::string& path,
                          std::vector<GaussianMaterial>& mats,
                          uint32_t expectedCount);

private:
    static GaussianMaterial materialFromClassId(uint16_t classId);
};
