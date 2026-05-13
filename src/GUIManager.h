#ifndef GUIMANAGER_H
#define GUIMANAGER_H
#include <unordered_map>
#include <vector>
#include <string>
#include <memory>

class GUIManager
{
public:
    GUIManager();

    static constexpr float PANEL_W = 380.0f;
    static constexpr float STRIP_W = 28.0f;

    static void init();

    void buildGui();
    void buildSceneGridAndAxes();

    static void pushTextMetric(const std::string &name, float value);
    static void pushMetric(const std::string &name, float value);
    static void pushMetric(const std::unordered_map<std::string, float> &name);
    static bool wantCaptureMouse();
    static bool wantCaptureKeyboard();

    float viewportWidth(float displayWidth) const;

    void pushCameraInfo(float x, float y, float z, float rx, float ry, float rz);
    void pushFps(float fps);

    bool mouseCapture = false;
    std::string pendingScenePath;
    std::string pendingCameraJsonPath;
    bool pendingCloseScene = false;
    bool pendingReferenceView = false;
    bool autoLabelPending = false;
    bool autoLabelSmoothingEnabled = true;
    bool captureFramePending = false;
    bool captureFrameInProgress = false;
    std::string captureFrameStatus;
    bool showLabels              = false;
    // Material Lab
    int  materialPreviewMode    = 0;    // 0=off 1=all materials 2=roughness sweep 3=metallic sweep 4=single
    int  previewMaterialId      = 26;   // DMS class for sweep/single (default: Metal)
    float previewRoughnessOvr   = -1.f; // <0 = use class default
    float previewMetallicOvr    = -1.f;
    float previewDiffuseOvr     = -1.f;
    float previewSpecularOvr    = -1.f;
    bool sceneLoaded = false;
    std::string sceneName;
    uint32_t gaussianCount = 0;

    // column-major 4x4 scene model matrix (identity by default)
    float sceneMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    // camera matrices passed from renderer each frame (pre-Vulkan-flip, OpenGL convention)
    float gizmoView[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float gizmoProj[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    int gizmoOp = 0; // 0=translate, 1=rotate
    bool sceneGizmoEnabled = true;
    bool cameraOrbiting = false;
    int cameraMode = 0; // 0=orbit, 1=fps
    bool cameraPosePending = false;
    float pendingCameraPos[3] = {};
    float pendingCameraEuler[3] = {};

    uint32_t shDegreesMask = 0xFu; // bits 0-3: L0-L3 enabled

    bool depthVizEnabled = false;
    float depthVizNear = 0.1f;
    float depthVizFar = 50.0f;

    bool  radeDepthEnabled    = false;
    bool  isoDepthEnabled     = false;
    float isoDepthThreshold   = 0.7f;

    bool  shadowsEnabled      = true;
    int   shadowUpdateMode    = 0;    // 0=real-time, 1=cached, 2=baked
    bool  shadowBakePending    = false;
    bool  shadowBaked          = false;
    bool  shadowDeletePending  = false;
    int   shadowDepthMode     = 0;    // 0=weighted mean, 1=RaDe-GS, 2=iso-opacity
    float shadowIsoThreshold  = 0.7f;
    int   shadowDebugMode     = 0;    // 0=off 1=factor 2=depths 3=face

    // Ambient Occlusion
    bool  aoEnabled            = false;
    bool  aoBakePending        = false;
    bool  aoBaked              = false;
    int   aoGridRes            = 8;
    float aoStrength           = 1.0f;
    float aoSharpness          = 1.0f; // tau multiplier: 1=soft, >1=sharper AO
    float aoDistThreshold      = 5.0f;
    float aoProbeConcentration = 2.0f; // k: 0=uniform, higher=denser near camera
    // Debug
    bool  aoDebugViz           = false;
    bool  aoProbeViz           = false;
    float aoProbeVizRadius     = 0.05f;
    // Cached bake info for probe visualization and runtime shader
    float aoBakedCameraPos[3]  = {};     // model-space camera position at bake time
    float aoBakedAabbMin[3]    = {};     // model-space AABB min used for the last bake
    float aoBakedAabbMax[3]    = {};     // model-space AABB max used for the last bake
    float aoBakedConcentration = 2.0f;
    int   aoBakedGridResActual = 0;

    // Gaussian voxelization
    bool  aoVoxelizePending = false;
    bool  aoVoxelized       = false;
    int   aoVoxelizedN      = 0;
    int   aoVoxelN          = 64;   // voxel grid resolution (16–128)
    int   aoVoxelSteps      = 64;   // ray march steps per direction

    // Screen-Space AO (SSAO)
    bool  ssaoEnabled  = false;
    bool  ssaoDebugViz = false;
    int   ssaoSamples  = 16;
    float ssaoRadius   = 1.0f;
    float ssaoBias     = 0.025f;
    float ssaoStrength = 1.0f;

    // Per-Gaussian baked SSAO
    bool  gaussianAOEnabled        = false;
    bool  gaussianAOBakePending    = false;
    bool  gaussianAOBaked          = false;
    bool  gaussianAODebugViz       = false;
    bool  gaussianAOSaveBakeCaptures = true;
    int   gaussianAOBakeResolution = 512; // 512, 1024, 2048, or 4096
    int   gaussianAOBakeViews      = 24;  // 24, 40, 80, 120, 160, 240, or 320
    float gaussianAOStrength       = 1.0f;

    void* probeAtlasTexId  = nullptr;  // ImTextureID set by Renderer; one 24px tile per probe

    bool gridEnabled = true;
    float gridSize = 10.0f;

    bool normalVizEnabled = false;
    int normalEstMode = 1;   // 0 = cross-product, 1 = plane fit
    int depthFilterMode = 2; // 0 = none, 1 = bilateral, 2 = guided
    float depthFilterSharpness = 10.0f;
    float depthFilterEpsilon = 0.0001f;

    bool litVizEnabled = false;
    int lightType = 0; // 0 = point, 1 = directional
    bool lightGizmoEnabled = true;
    float lightMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float lightPositionWorld[3] = {0.11f, 1.49f, -0.90f};
    float lightDirection[3] = {0.0f, -1.0f, -1.0f};
    float lightRange = 20.0f;
    float lightColor[3] = {1.0f, 1.0f, 1.0f};
    float lightIntensity = 2.0f;
    float lightAmbientColor[3] = {1.0f, 1.0f, 1.0f};
    float lightAmbientStrength = 0.20f;
    float lightSpecularStrength = 0.35f;
    float shadowBias = 0.020f;

    float spotInnerAngle = 20.0f;
    float spotOuterAngle = 30.0f;

    bool        envMapEnabled       = false;
    bool        envMapSkyboxEnabled = true;
    float       envMapIntensity     = 1.0f;
    char        envMapPath[512]     = {};
    std::string pendingEnvMapPath;

private:
    float camPos[3] = {};
    float camEuler[3] = {};
    float currentFps = 0.0f;
    bool panelOpen = true;
};

#endif // GUIMANAGER_H
