#ifndef VULKANSPLATTING_H
#define VULKANSPLATTING_H

#include <optional>
#include <string>
#include <memory>

class Window;
class Renderer;

class VulkanSplatting {
public:
    struct RendererConfiguration {
        bool enableVulkanValidationLayers = false;
        std::optional<uint8_t> physicalDeviceId = std::nullopt;
        bool immediateSwapchain = false;
        std::string scene;

        float fov = 45.0f;
        float near = 0.2f;
        float far = 1000.0f;
        bool enableGui = false;

        std::shared_ptr<Window> window;

        // Batch evaluation (activated when evalJson is non-empty)
        std::string evalJson;               // path to transforms_test.json
        std::string evalEnvmap;             // path to .hdr envmap for relighting
        std::string evalModes = "relight";  // comma-separated: "relight", "normal"
        uint32_t    evalWidth  = 800;
        uint32_t    evalHeight = 800;
        std::string evalPreset;             // path to preset PNG — applies render settings (iso-depth, filter, env intensity/rotation, AO) without changing scene/camera
        std::string evalOut = "evaluation"; // output root; renders go to <evalOut>/<scene>/...
        int         colorPipeline = -1;     // --color-pipeline: -1 = default/preset, 0 = legacy LDR, 1 = linear HDR (overrides presets)
        int         diffuseTransmission = -1; // --diffuse-transmission: -1 = default/preset, 0 = off, 1 = on (overrides presets)
        std::string snapshot;               // --snapshot: render one frame of the loaded scene/preset to this PNG and exit

        // Video capture mode (activated when videoCapture is non-empty)
        std::string videoCapture;             // output directory for pipeline demo video frames
        std::string videoPreset;              // optional preset PNG — loads camera/scene/render settings
        uint32_t    videoFramesPerStage = 60; // frames per pipeline stage (6 stages total)

        // Multi-light experiment video (activated when lightDemo is non-empty)
        std::string lightDemo;                // output directory for the light-experiment video frames

        // Original-vs-relit comparison capture (activated when compareDemo is non-empty):
        // orbits once and writes matched orig/ (raw 3DGS) + relit/ frame pairs for a wipe.
        std::string compareDemo;
        std::string compareLighting;          // --compare-lighting "ambient,intensity": override its fill and spot light
    };

    explicit VulkanSplatting(RendererConfiguration configuration) : configuration(configuration) {}

#ifdef VKGS_ENABLE_GLFW
    static std::shared_ptr<Window> createGlfwWindow(std::string name, int width, int height, bool headless = false);
#endif

#ifdef VKGS_ENABLE_METAL
    static std::shared_ptr<Window> createMetalWindow(void *caMetalLayer, int width, int height);
#endif

    void start();

    void initialize();

    void draw();

    void logTranslation(float x, float y);

    void logMovement(float x, float y, float z);

    void stop();
private:
    RendererConfiguration configuration;
    std::shared_ptr<Renderer> renderer;
};

#endif //VULKANSPLATTING_H
