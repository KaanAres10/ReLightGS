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
    // Colour pipeline / exposure / tonemap widgets, shared by the main and Material Lab panels.
    void colorPipelineControls(const char *idSuffix);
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
    int  autoLabelViewCount = 24;  // 24, 40, 80, 120, 160, 240, or 320

    struct AutoLabelCapture {
        float    position[3];   // world-space camera position
        float    target[3];     // world-space look-at target
        int      index;
        uint32_t numGaussians;  // visible splats rendered this frame
        int      numLabels;     // unique material classes found in mask; -1 = mask not loaded
    };
    std::vector<AutoLabelCapture> autoLabelCaptures;
    bool  autoLabelDebugViz      = false;
    int   autoLabelDebugSelected = -1;
    float autoLabelFrustumScale  = 0.18f; // frustum depth as fraction of cam→target distance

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
    float shadowIsoThreshold  = 0.2f;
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

    // Screen-Space AO mode: 0=none, 1=SSAO, 2=GTAO
    int   screenSpaceAOMode = 6;

    // Screen-Space AO (SSAO)
    bool  ssaoEnabled  = false; // derived: (screenSpaceAOMode == 1)
    bool  ssaoDebugViz = false;
    int   ssaoSamples  = 16;
    float ssaoRadius   = 1.0f;
    float ssaoBias     = 0.025f;
    float ssaoStrength = 1.0f;

    // GTAO settings — 1:1 XeGTAO (XeGTAO::GTAOSettings)
    int   gtaoQualityLevel    = 2;       // 0=Low, 1=Medium, 2=High, 3=Ultra
    int   gtaoDenoisePasses   = 1;       // 0=Disabled, 1=Sharp, 2=Medium, 3=Soft
    float gtaoRadius          = 0.5f;
    float gtaoRadiusMul         = 1.457f;  // XE_GTAO_DEFAULT_RADIUS_MULTIPLIER
    float gtaoFalloffRange      = 0.615f;  // XE_GTAO_DEFAULT_FALLOFF_RANGE
    float gtaoSampleDistPower   = 2.0f;    // XE_GTAO_DEFAULT_SAMPLE_DISTRIBUTION_POWER
    float gtaoThinOccCompensation = 0.0f;  // XE_GTAO_DEFAULT_THIN_OCCLUDER_COMPENSATION
    float gtaoFinalPower        = 2.2f;    // XE_GTAO_DEFAULT_FINAL_VALUE_POWER
    float gtaoMIPSamplingOffset = 3.30f;   // XE_GTAO_DEFAULT_DEPTH_MIP_SAMPLING_OFFSET
    // Derived per-quality (XeGTAO presets); kept for the legacy HBAO path.
    int   gtaoSliceCount      = 3;       // Q2 High preset (1/2/3/9 for Q0/1/2/3)
    int   gtaoStepsPerSlice   = 3;       // Q2 High preset (2/2/3/3 for Q0/1/2/3)
    float gtaoStrength        = 1.0f;
    float gtaoAlbedo          = 0.5f;  // Jimenez 2016 Eq. 12 GI recovery: 0=AO only, ~0.5=mid-gray
    bool  gtaoDebugViz        = false;
    bool  hbaoDebugViz        = false;

    // HBAO+ parameters (mode 4)
    float hbaopRadius        = 0.5f;    // view-space AO radius
    float hbaopBias          = 0.05f;   // surface angle bias [0.0, 0.5]
    float hbaopPowerExponent = 1.0f;    // output power curve [1.0, 4.0]
    float hbaopNearAO        = 1.0f;    // weight for 8 nearest Vogel-disk samples
    float hbaopFarAO         = 1.0f;    // weight for remaining 24 samples
    float hbaopBlurSharpness = 8.0f;    // edge-preserving blur strength [0, 16]
    int   hbaopBlurRadius    = 2;       // separable blur kernel: 2 or 4
    float hbaopStrength      = 1.0f;
    bool  hbaopDebugViz      = false;

    // MXAO parameters (mode 5)
    float mxaoRadius   = 2.5f;   // MXAO_SAMPLE_RADIUS — pixel-space spiral size
    float mxaoBias     = 0.2f;   // MXAO_SAMPLE_NORMAL_BIAS — acne suppression
    float mxaoAmount   = 1.0f;   // MXAO_SSAO_AMOUNT — power curve strength
    int   mxaoSamples  = 16;     // 4, 8, 16, 24, 32, or 64
    float mxaoStrength = 1.0f;   // final AO multiplier in lit.comp
    bool  mxaoDebugViz = false;

    // SSAO+ parameters (mode 6 — view-space hemisphere SSAO with bilateral blur)
    float ssaopRadius        = 1.0f;
    float ssaopBias          = 0.025f;
    float ssaopStrength      = 1.0f;
    int   ssaopSamples       = 64;
    float ssaopPowerExponent = 1.5f;
    float ssaopBlurSharpness = 0.0f;
    int   ssaopBlurRadius    = 0;
    bool  ssaopDebugViz      = false;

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
    bool directLightEnabled = true;   // global master toggle for all direct lights
    bool lightGizmoEnabled = true;
    bool lightIconMode = true;        // true = point_light.png billboard, false = wireframe shapes
    void* lightIconTexId = nullptr;   // ImTextureID for point_light.png (set by Renderer)

    // ── Multiple lights ──────────────────────────────────────────────────────
    // Up to MAX_LIGHTS placeable lights. The scalar fields below
    // (lightType/lightPositionWorld/...) mirror lights[selectedLight] so the
    // gizmo, material lab and preset code can keep reading them unchanged;
    // syncSelectedToScalars()/syncScalarsToSelected() keep the two in sync.
    static constexpr int MAX_LIGHTS = 8;
    struct Light {
        int   type           = 0;     // 0 = point, 1 = directional, 2 = spot
        bool  enabled        = true;  // per-light on/off
        bool  castsShadow    = true;  // per-light shadow toggle
        float position[3]    = {0.11f, 1.49f, -0.90f};
        float direction[3]   = {0.0f, -1.0f, -1.0f};
        float range          = 20.0f;
        float color[3]       = {1.0f, 1.0f, 1.0f};
        float intensity      = 2.0f;
        float spotInnerAngle = 20.0f;
        float spotOuterAngle = 30.0f;
    };
    std::vector<Light> lights { Light{} };  // start with one default light
    int  selectedLight = 0;

    // Selected-light mirror (edited by gizmo / per-light UI controls)
    int lightType = 0; // 0 = point, 1 = directional, 2 = spot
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

    // Load the selected light into the scalar mirror (call when selection changes).
    void syncSelectedToScalars() {
        if (selectedLight < 0 || selectedLight >= static_cast<int>(lights.size())) return;
        const Light& L = lights[selectedLight];
        lightType = L.type;
        for (int i = 0; i < 3; i++) {
            lightPositionWorld[i] = L.position[i];
            lightDirection[i]     = L.direction[i];
            lightColor[i]         = L.color[i];
        }
        lightRange      = L.range;
        lightIntensity  = L.intensity;
        spotInnerAngle  = L.spotInnerAngle;
        spotOuterAngle  = L.spotOuterAngle;
    }
    // Write the scalar mirror back into the selected light (call after UI/gizmo edits).
    void syncScalarsToSelected() {
        if (selectedLight < 0 || selectedLight >= static_cast<int>(lights.size())) return;
        Light& L = lights[selectedLight];
        L.type = lightType;
        for (int i = 0; i < 3; i++) {
            L.position[i]  = lightPositionWorld[i];
            L.direction[i] = lightDirection[i];
            L.color[i]     = lightColor[i];
        }
        L.range          = lightRange;
        L.intensity      = lightIntensity;
        L.spotInnerAngle = spotInnerAngle;
        L.spotOuterAngle = spotOuterAngle;
    }

    bool        envMapEnabled       = false;
    bool        envMapSkyboxEnabled = false;
    float       envMapIntensity     = 1.0f;   // linear-HDR default; legacy LDR presets store 5.0
    char        envMapPath[512]     = {};
    std::string pendingEnvMapPath;
    bool        envMapLoaded        = false;  // set by Renderer after successful HDR load

    // Colour pipeline. 0 = legacy LDR (per-texel Reinhard env, display-space colour, no
    // output encode). 1 = linear HDR (linearized Gaussian colour, linear HDR IBL, linear
    // compositing, exposure -> tonemap -> sRGB once at the end); the default.
    // Presets without a "color_pipeline" key predate it and load as legacy LDR.
    int         colorPipeline       = 1;
    float       exposure            = 1.0f;
    int         outputTonemap       = 0;      // 0 = clip, 1 = ACES fitted
    int         hdrDecodeStage      = 1;      // 1 = per-Gaussian linearization, 2 = post-composite
    int         hdrGaussianUpperClamp = 1;    // 0 = remove only the per-Gaussian upper cap (ablation)
    int         hdrCompositeSpace   = 0;      // 0 = linear compositing, 1 = display-space (A/B)
    // Material model in linear HDR. Defaults = the paper's method (glTF convention: the observed
    // colour is the diffuse reflectance). Measured F0 lowered val PSNR; foliage transmission was
    // neutral on TensoIR and darkened dense foliage on real scenes, so both stay off.
    int         hdrDiffuseWeight    = 0;      // 1 = scale albedo by the material diffuse weight, 0 = albedo as is
    int         hdrMeasuredF0       = 0;      // 1 = dielectric F0 from measured per-label values (0.04 default)
    int         hdrDiffuseTransmission = 0;   // 1 = thin-surface diffuse transmission per label (foliage)

    float       envMapRotationX        = 90.0f;
    float       envMapRotationY        = 0.0f;
    float       envMapRotationZ        = 0.0f;
    bool        showUndefinedMaterial   = false; // show class-0 Gaussians as undefined material
    float       undefinedRoughness     = 0.70f;
    float       undefinedMetallic      = 0.00f;
    float       undefinedDiffuse       = 0.70f;
    float       undefinedSpecular      = 0.10f;
    bool        mlAnalyticLightEnabled = true;  // Material Lab: analytic light on/off
    float       mlEnvMapRotationX     = 0.0f;
    float       mlEnvMapRotationY     = 0.0f;
    float       mlEnvMapRotationZ     = 180.0f;

private:
    float camPos[3] = {};
    float camEuler[3] = {};
    float currentFps = 0.0f;
    bool panelOpen = true;
};

#endif // GUIMANAGER_H
