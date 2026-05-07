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

private:
    float camPos[3] = {};
    float camEuler[3] = {};
    float currentFps = 0.0f;
    bool panelOpen = true;
};

#endif // GUIMANAGER_H
