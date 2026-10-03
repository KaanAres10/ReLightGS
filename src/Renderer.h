#ifndef RENDERER_H
#define RENDERER_H

#define GLM_SWIZZLE

#include <atomic>
#include <cstring>
#include <filesystem>
#include "3dgs.h"

#include "vulkan/Window.h"
#include "GSScene.h"
#include "vulkan/pipelines/ComputePipeline.h"
#include "vulkan/Swapchain.h"
#include <glm/gtc/quaternion.hpp>

#include "GUIManager.h"
#include "vulkan/ImguiManager.h"
#include "vulkan/QueryManager.h"
#include "AutoLabeler.h"


class Renderer {
public:
    static constexpr uint32_t SHADOW_MAP_SIZE    = 1024;
    static constexpr uint32_t TILE_WIDTH         = 16;
    static constexpr uint32_t TILE_HEIGHT        = 16;
    static constexpr uint32_t MAX_LIGHTS         = 8;   // multi-light cap (matches lit.comp)
    // Shadow atlas layer budget: each spot/directional light uses 1 layer, each
    // point light uses 6 (cube faces). Lights past the budget render unshadowed.
    static constexpr uint32_t SHADOW_ATLAS_LAYERS = 16;

    struct alignas(16) UniformBuffer {
        glm::vec4 camera_position;
        glm::mat4 proj_mat;
        glm::mat4 view_mat;
        uint32_t width;
        uint32_t height;
        float tan_fovx;
        float tan_fovy;
        uint32_t shDegreesMask = 0xFu; // bits 0-3: L0-L3 enabled
        uint32_t isOrthographic = 0u;
    };

    struct VertexAttributeBuffer {
        glm::vec4 conic_opacity;
        glm::vec4 color_radii;
        glm::uvec4 aabb;
        glm::vec2 uv;
        float depth;
        uint32_t __padding[1];       // magic sentinel slot
        glm::vec4 ray_plane;         // RaDe-GS: (q_x, q_y, depth_center, 0)
        glm::vec4 analytic_normal_pad; // (nx, ny, nz, 0) — max-density plane normal
    };

    struct Camera {
        glm::vec3 position;
        glm::quat rotation;
        float fov;
        float nearPlane;
        float farPlane;

        void translate(glm::vec3 translation) {
            position += rotation * translation;
        }
    };

    struct TransformFrame {
        Camera      cam;
        std::string stemName;
    };

    struct NormalsPushConstants {
        uint32_t normalEstMode;
        uint32_t depthFilterMode;
        float    depthFilterSharpness;
        float    depthFilterEpsilon;
        uint32_t isoDepthMode;           // 0=weighted average depth, 1=iso-opacity surface depth
        uint32_t showLabels;             // 1=color by semantic class ID
        uint32_t shadowsEnabled;         // 0=no shadow sampling (returns 1.0)
        uint32_t shadowUpdateMode;       // 0=shadow map, 2=baked per-Gaussian visibility
    };

    // Extends NormalsPushConstants with AO debug flag for lit.comp only.
    struct LitPushConstants {
        uint32_t normalEstMode;
        uint32_t depthFilterMode;
        float    depthFilterSharpness;
        float    depthFilterEpsilon;
        uint32_t isoDepthMode;
        uint32_t showLabels;
        uint32_t shadowsEnabled;
        uint32_t shadowUpdateMode;
        uint32_t aoDebugMode;            // 0=normal lit, 1=show AO grayscale
        uint32_t colorPipeline;          // 0=legacy LDR, 1=linear HDR
        float    exposure;               // linear-HDR: scale on composited linear radiance
        uint32_t outputTonemap;          // linear-HDR: 0=clip, 1=ACES fitted
        uint32_t colorAccumMode;         // mirrors RenderPushConstants::colorAccumMode
        uint32_t compositeSpace;         // linear-HDR: 0=linear compositing, 1=display-space
        uint32_t diffuseWeight;          // linear-HDR: 1=apply material diffuse weight, 0=albedo as is
        uint32_t diffuseTransmission;    // linear-HDR: 1=property_accum.r holds diffuse transmission
    };

    struct ShadowRenderPushConstants {
        uint32_t shadowDepthMode;    // 0=weighted mean, 1=RaDe-GS per-pixel, 2=iso-opacity
        float    shadowIsoThreshold; // transmittance threshold for iso mode (e.g. 0.7)
    };

    struct MatLabPushConstants {
        uint32_t materialPreviewMode;    // 1=all 2=roughness sweep 3=metallic sweep 4=single
        uint32_t previewMaterialId;      // DMS class ID for sweep/single modes
        float    previewRoughnessOvr;    // <0 = use class default
        float    previewMetallicOvr;     // <0 = use class default
        float    previewDiffuseOvr;      // <0 = use class default
        float    previewSpecularOvr;     // <0 = use class default
        float    envMapRotationX;        // X-axis rotation of env map in degrees
        float    envMapRotationY;        // Y-axis rotation of env map in degrees
        float    envMapRotationZ;        // Z-axis rotation of env map in degrees
        uint32_t showUndefinedMaterial;  // 1 = show class-0 undefined sphere (orange)
        uint32_t colorPipeline;          // 0=legacy LDR, 1=linear HDR
        float    exposure;
        uint32_t outputTonemap;          // 0=clip, 1=ACES fitted
    };

    struct DepthVisualizePushConstants {
        uint32_t width;
        uint32_t height;
        uint32_t depthFilterMode;
        float    depthFilterSharpness;
        float    depthFilterEpsilon;
        float    depthVizNear;
        float    depthVizFar;
        uint32_t isoDepthMode;
    };

    struct alignas(16) AOUniformBuffer {
        glm::vec4 aoAabbMin;          // model-space AABB min (w unused)
        glm::vec4 aoAabbMax;          // model-space AABB max (w unused)
        glm::vec4 aoCameraPos;        // model-space camera at bake time (w unused)
        uint32_t  gridRes;
        float     aoStrength;
        uint32_t  aoEnabled;
        float     aoConcentration;
        // SSAO
        uint32_t  ssaoEnabled;
        uint32_t  ssaoSamples;
        float     ssaoRadius;
        float     ssaoBias;
        float     ssaoStrength;
        float     gtaoAlbedo;         // Jimenez 2016 Eq. 12: surface albedo for GI recovery
        float     _ssaoPad1;
        float     _ssaoPad2;
        uint32_t  gaussianAOEnabled;
        float     gaussianAOStrength;
        // GTAO (replaces _gaussianAOPad0/_gaussianAOPad1 — keeps struct size identical)
        uint32_t  gtaoEnabled;
        float     gtaoStrength;
    };

    struct GTAOPrefilterPushConstants {
        uint32_t width;
        uint32_t height;
        uint32_t isoDepthEnabled;
        float    effectRadius;
        float    effectRadiusMul;
        float    effectFalloffRange; // 6 × 4 = 24 bytes
    };

    // Legacy push constants — still used by HBAO main pass (hbao_main.comp).
    struct GTAOPushConstants {
        float    effectRadius;
        float    effectRadiusMul;
        float    effectFalloffRange;
        float    sampleDistPower;
        float    finalValuePower;
        uint32_t isoDepthEnabled;
        uint32_t sliceCount;
        uint32_t stepsPerSlice;
        uint32_t noiseIndex;
        uint32_t width;
        uint32_t height;
        float    tanHalfFovX;
        float    tanHalfFovY;
        float    depthMIPSamplingOffset;     // XE_GTAO_DEFAULT_DEPTH_MIP_SAMPLING_OFFSET (3.30)
    };

    // GTAO 1:1 main pass push constants (matches XeGTAO GTAOConstants subset).
    struct GTAOMainPushConstants {
        float    effectRadius;
        float    effectRadiusMul;
        float    effectFalloffRange;
        float    sampleDistPower;
        float    thinOccluderCompensation;   // XE_GTAO_DEFAULT_THIN_OCCLUDER_COMPENSATION (0.0)
        float    finalValuePower;
        uint32_t sliceCount;
        uint32_t stepsPerSlice;
        uint32_t noiseIndex;
        uint32_t width;
        uint32_t height;
        float    tanHalfFovX;
        float    tanHalfFovY;
        float    depthMIPSamplingOffset;     // XE_GTAO_DEFAULT_DEPTH_MIP_SAMPLING_OFFSET (3.30)
    };

    // GTAO denoise (rgba8→rgba8 intermediate and rgba8→r16f final variant).
    struct GTAODenoisePushConstants {
        uint32_t width;
        uint32_t height;
        float    denoiseBlurBeta;            // 1.2 normally, 1e4 when DenoisePasses==0
    };

    // HBAO uses the legacy r16f→r16f denoise — no DenoiseBlurBeta knob.
    struct HBAODenoisePushConstants {
        uint32_t width;
        uint32_t height;
    };

    struct HBAOpAOPushConstants {
        float    radius;           // view-space AO radius
        float    bias;             // surface angle bias
        float    nearAO;           // weight for 8 nearest Vogel-disk samples
        float    farAO;            // weight for remaining 24 samples
        uint32_t isoDepthEnabled;
        uint32_t noiseIndex;       // gtaoFrameCounter % 64
        uint32_t width, height;    // full-res dimensions
        float    tanHalfFovX;
        float    tanHalfFovY;
        float    powerExponent;    // visibility power curve (default 2.0)
        float    _pad1;            // 12 × 4 = 48 bytes, 16-byte aligned
    };

    struct HBAOpBlurPushConstants {
        float    blurSharpness;
        uint32_t blurRadius;       // 2 or 4
        uint32_t isoDepthEnabled;
        uint32_t width, height;    // 5 × 4 = 20 bytes
    };

    struct MXAOPushConstants {
        float    radius;           // MXAO_SAMPLE_RADIUS
        float    bias;             // MXAO_SAMPLE_NORMAL_BIAS
        float    aoAmount;         // power curve (vis = pow(1-ao, aoAmount*2))
        uint32_t numSamples;       // 4, 8, 16, 24, 32, or 64
        uint32_t isoDepthEnabled;
        uint32_t width, height;
        float    tanHalfFovX;
        float    tanHalfFovY;      // 9 × 4 = 36 bytes
    };

    struct AODepthPrefilterPushConstants {
        uint32_t isoDepthEnabled;
        uint32_t width;
        uint32_t height;
    };

    struct SSAOStandalonePushConstants {
        float    radius;
        float    bias;
        float    powerExponent;
        uint32_t numSamples;
        uint32_t noiseIndex;
        uint32_t isoDepthEnabled;
        uint32_t width, height;
        float    tanHalfFovX;
        float    tanHalfFovY;
        float    _pad0;
        float    _pad1;            // 12 × 4 = 48 bytes
    };

    struct GaussianSSAOBakePushConstants {
        uint32_t width;
        uint32_t height;
        uint32_t normalEstMode;
        uint32_t depthFilterMode;
        float    depthFilterSharpness;
        float    depthFilterEpsilon;
        uint32_t isoDepthMode;
        uint32_t ssaoSamples;
        float    ssaoRadius;
        float    ssaoBias;
        float    ssaoStrength;
        uint32_t numGaussians;
        float    fixedPointScale;
    };

    struct GaussianSSAOFinalizePushConstants {
        uint32_t numGaussians;
    };

    struct VoxelizeParamsUBO {
        glm::vec4 aabbMin;
        glm::vec4 aabbMax;
        uint32_t  numGaussians;
        uint32_t  gridN;
        float     _pad0, _pad1;
    };

    struct BakeFromVoxelsParamsUBO {
        glm::vec4 aabbMin;
        glm::vec4 aabbMax;
        glm::vec4 cameraPos;
        uint32_t  gridRes;
        uint32_t  voxelN;
        float     distThreshold;
        float     probeConcentration;
        uint32_t  numSteps;
        float     sharpness;
        float     densityThreshold;
        float     _pad;
    };

    struct AOBakeParamsUBO {
        glm::vec4 aabbMin;            // model-space AABB min (w unused)
        glm::vec4 aabbMax;            // model-space AABB max (w unused)
        glm::vec4 cameraPos;          // model-space camera position (w unused)
        uint32_t  numGaussians;
        uint32_t  gridRes;
        float     distThreshold;
        float     probeConcentration;
        uint32_t  gaussianStride;
        float     sharpness;
        float     densityThreshold;   // isotropic opacity sum for inside-geometry detection
        float     _pad;               // align to 80 bytes (std140 boundary)
    };

    // One entry per placed light (std140-friendly: four vec4s = 64 bytes).
    struct GpuLight {
        glm::vec4 posRange;      // xyz = model-space position, w = range
        glm::vec4 colorInt;      // xyz = color,               w = intensity (0 if off)
        glm::vec4 dirSpotOuter;  // xyz = model-space direction (toward scene), w = cos(outerAngle)
        glm::vec4 typeSpotInner; // x = type, y = cos(innerAngle), z = castsShadow, w = shadowSlot
    };
    static_assert(sizeof(GpuLight) == 64, "GpuLight size mismatch");

    struct alignas(16) LitUniformBuffer {
        glm::mat4 lightViewMatrix;       // primary (shadow-debug) light
        glm::mat4 lightProjectionMatrix;
        glm::vec4 lightPositionWorld;    // xyz=pos,   w=range   (primary)
        glm::vec4 lightColorIntensity;   // xyz=color, w=intensity (primary)
        glm::vec4 ambientColorStrength;  // xyz=color, w=strength  (global)
        glm::vec4 lightDirection;        // xyz=ray direction toward scene, w=spotOuterAngleCos (primary)
        float     specularStrength;
        uint32_t  lightType;             // primary: 0=point, 1=directional, 2=spot
        float     shadowBias;
        float     spotInnerAngleCos;     // primary
        float     envMapIntensity;
        uint32_t  envMapEnabled;
        uint32_t  skyboxEnabled;
        uint32_t  shadowDebugMode;  // 0=off 1=factor 2=depths 3=face
        float     envMapRotationX;       // env map rotation in degrees
        float     envMapRotationY;
        float     envMapRotationZ;
        uint32_t  numLights;             // active entries in lights[]
        GpuLight  lights[MAX_LIGHTS];
    };
    static_assert(sizeof(LitUniformBuffer) == 240 + 64 * MAX_LIGHTS, "LitUniformBuffer size mismatch");

    // One shadow-atlas layer's view/projection (matches lit.comp ShadowLayer, std430).
    struct alignas(16) ShadowLayerGPU {
        glm::mat4 view;
        glm::mat4 proj;
    };

    struct alignas(16) CubeShadowMatrices {
        glm::mat4 faceViewProj[6];
        float     lightNear;
        float     lightFar;
        float     _pad[2];
    };
    static_assert(sizeof(CubeShadowMatrices) == 400, "CubeShadowMatrices size mismatch");

    struct GaussianMaterial {
        uint32_t segmentId;   // DMS class ID (1-56)
        float    diffuse;     // Lambertian weight [0,1]
        float    specular;    // Fresnel hint for dielectrics [0,1]
        float    roughness;   // perceptual roughness [0=mirror, 1=matte]
        float    metallic;    // 0=dielectric, 1=conductor
    };
    static_assert(sizeof(GaussianMaterial) == 20, "GaussianMaterial size mismatch");

    struct RenderPushConstants {
        uint32_t width;
        uint32_t height;
        uint32_t depthVizEnabled;
        float    depthVizNear;
        float    depthVizFar;
        uint32_t radeDepthMode;      // 0 = standard, 1 = RaDe-GS per-pixel depth
        uint32_t isoDepthEnabled;    // 1 = iso-opacity surface depth picking
        float    isoDepthThreshold;  // transmittance threshold (default 0.7)
        uint32_t accumulateNormals;  // 1 = accumulate analytic (max-density plane) normals
        uint32_t colorAccumMode;     // low 2 bits: 0=raw LDR, 1=linear HDR, 2=display HDR; 4=skip Gaussian upper cap
        uint32_t materialModel;      // linear-HDR: bit0 measured F0, bit1 diffuse transmission, bit2 uniform override
    };

    struct RadixSortPushConstants {
        uint32_t g_num_elements; // == NUM_ELEMENTS
        uint32_t g_shift; // (*)
        uint32_t g_num_workgroups; // == NUMBER_OF_WORKGROUPS as defined in the section above
        uint32_t g_num_blocks_per_workgroup; // == NUM_BLOCKS_PER_WORKGROUP
    };

    explicit Renderer(VulkanSplatting::RendererConfiguration configuration);

    void createGui();

    void initialize();

    void handleInput();

    void retrieveTimestamps();

    void recreateSwapchain();

    void draw();

    void run();

    void stop();

    void loadScene(const std::string& path);

    ~Renderer();

    Camera camera {
        .position = glm::vec3(5.60f, 1.55f, 2.11f),
        .rotation = glm::quat(0.6653047f, -0.0500245f, 0.7427973f, 0.0558512f),
        .fov = 45.0f,
        .nearPlane = 0.1f,
        .farPlane = 1000.0f
    };

private:
    VulkanSplatting::RendererConfiguration configuration;
    std::shared_ptr<Window> window;
    std::shared_ptr<VulkanContext> context;
    std::shared_ptr<ImguiManager> imguiManager;
    std::shared_ptr<GSScene> scene;
    std::shared_ptr<QueryManager> queryManager = std::make_shared<QueryManager>();
    GUIManager guiManager {};

    // IBL resources
    std::shared_ptr<Image>           envMapRawImage;
    VmaAllocation                    envMapRawAllocation         = VK_NULL_HANDLE;
    std::shared_ptr<Image>           envMapPrefilteredImage;     // 512×256 RGBA32F, NUM_ENV_MIPS mips
    VmaAllocation                    envMapPrefilteredAlloc      = VK_NULL_HANDLE;
    std::shared_ptr<Image>           envMapIrradianceImage;      // 32×16 RGBA32F
    VmaAllocation                    envMapIrradianceAlloc       = VK_NULL_HANDLE;
    std::shared_ptr<Image>           brdfLutImage;               // 256×256 RG32F
    VmaAllocation                    brdfLutAllocation           = VK_NULL_HANDLE;
    std::shared_ptr<Image>           envMapDummyImage;           // 1×1 white fallback
    VmaAllocation                    envMapDummyAllocation       = VK_NULL_HANDLE;
    vk::UniqueSampler                envMapSampler;
    vk::UniqueSampler                brdfLutSampler;
    std::string                      envMapLoadedPath;
    int                              envMapIblPipeline = -1;     // colorPipeline the loaded IBL maps were built for
    uint32_t                         envMapRawW = 0, envMapRawH = 0, envMapRawMips = 1;

    std::shared_ptr<ComputePipeline> brdfLutPipeline;
    std::shared_ptr<ComputePipeline> prefilterEnvPipeline;
    std::shared_ptr<ComputePipeline> irradianceConvPipeline;

    static constexpr uint32_t PREFILTER_W   = 512;
    static constexpr uint32_t PREFILTER_H   = 256;
    static constexpr uint32_t NUM_ENV_MIPS  = 8;
    static constexpr uint32_t BRDF_LUT_SIZE = 256;
    static constexpr uint32_t IRRADIANCE_W  = 32;
    static constexpr uint32_t IRRADIANCE_H  = 16;

    // Cubemap shadow maps (point light)
    std::shared_ptr<Image>  shadowCubeFaceImages[6]            = {};
    VmaAllocation           shadowCubeFaceAllocations[6]       = {};
    std::shared_ptr<Image>  shadowDummyFaceImage;
    VmaAllocation           shadowDummyFaceAllocation          = VK_NULL_HANDLE;
    std::shared_ptr<Buffer> cubeShadowMatricesBuffer;
    std::shared_ptr<DescriptorSet> shadowDepthAccumOutputSet;  // set 1 for directional/spot

    std::shared_ptr<ComputePipeline> preprocessPipeline;
    std::shared_ptr<ComputePipeline> renderPipeline;
    std::shared_ptr<ComputePipeline> normalsPipeline;
    std::shared_ptr<ComputePipeline> litPipeline;
    std::shared_ptr<ComputePipeline> prefixSumPipeline;
    std::shared_ptr<ComputePipeline> preprocessSortPipeline;
    std::shared_ptr<ComputePipeline> sortHistPipeline;
    std::shared_ptr<ComputePipeline> sortPipeline;
    std::shared_ptr<ComputePipeline> tileBoundaryPipeline;
    std::shared_ptr<ComputePipeline> depthVisualizePipeline;
    std::shared_ptr<ComputePipeline> materialLabPipeline;

    // Shadow pipelines
    std::shared_ptr<ComputePipeline> shadowPreprocessPipeline;
    std::shared_ptr<ComputePipeline> shadowPrefixSumPipeline;
    std::shared_ptr<ComputePipeline> shadowPreprocessSortPipeline;
    std::shared_ptr<ComputePipeline> shadowTileBoundaryPipeline;
    std::shared_ptr<ComputePipeline> shadowRenderPipeline;
    std::shared_ptr<ComputePipeline> bakeVisibilityPipeline;
    std::shared_ptr<ComputePipeline> bakeGaussianSSAOPipeline;
    std::shared_ptr<ComputePipeline> finalizeGaussianSSAOPipeline;

    // GTAO passes (MIP pyramid → main → denoise) — 1:1 XeGTAO port
    static constexpr uint32_t        GTAO_MIP_COUNT = 5;
    std::shared_ptr<Image>           gtaoDepthMip[GTAO_MIP_COUNT];
    VmaAllocation                    gtaoDepthMipAlloc[GTAO_MIP_COUNT] = {};
    std::shared_ptr<Image>           gtaoEdgesImage;
    VmaAllocation                    gtaoEdgesAlloc = VK_NULL_HANDLE;
    // rgba8 working AO term: rgb = bent normal*0.5+0.5, a = visibility/1.5
    // Two ping-pong buffers for multi-pass denoise.
    std::shared_ptr<Image>           gtaoWorkingAO[2];
    VmaAllocation                    gtaoWorkingAOAlloc[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    // r16f raw AO for HBAO mode (kept separate so HBAO path stays scalar).
    std::shared_ptr<Image>           gtaoRawImage;
    VmaAllocation                    gtaoRawAlloc   = VK_NULL_HANDLE;
    std::shared_ptr<Image>           gtaoFinalImage;
    VmaAllocation                    gtaoFinalAlloc = VK_NULL_HANDLE;
    std::shared_ptr<ComputePipeline> gtaoPrefilterPipeline;
    std::shared_ptr<ComputePipeline> gtaoMainPipeline;
    std::shared_ptr<ComputePipeline> hbaoMainPipeline;
    // GTAO denoise pipelines (XeGTAO 1:1: rgba8 ping-pong + final apply variants)
    std::shared_ptr<ComputePipeline> gtaoDenoiseAtoBPipeline;     // rgba8 working[0] → working[1]
    std::shared_ptr<ComputePipeline> gtaoDenoiseBtoAPipeline;     // rgba8 working[1] → working[0]
    std::shared_ptr<ComputePipeline> gtaoDenoiseFinalFromAPipeline; // rgba8 working[0] → r16f final
    std::shared_ptr<ComputePipeline> gtaoDenoiseFinalFromBPipeline; // rgba8 working[1] → r16f final
    // HBAO denoise (legacy r16f → r16f scalar blur, used by HBAO mode only)
    std::shared_ptr<ComputePipeline> hbaoDenoisePipeline;
    uint32_t                         gtaoFrameCounter = 0;

    void createGTAOImages();
    void createGTAOPipelines();

    // HBAO+ images (mode 4)
    std::shared_ptr<Image>           hbaopDepthArray;     // r32f, W/4 × H/4, 16 array layers
    VmaAllocation                    hbaopDepthArrayAlloc = VK_NULL_HANDLE;
    std::shared_ptr<Image>           hbaopAOArray;        // r16f, W/4 × H/4, 16 array layers
    VmaAllocation                    hbaopAOArrayAlloc    = VK_NULL_HANDLE;
    std::shared_ptr<Image>           hbaopRawImage;       // r16f, W × H (reinterleaved, pre-blur)
    VmaAllocation                    hbaopRawAlloc        = VK_NULL_HANDLE;
    std::shared_ptr<Image>           hbaopBlurTemp;       // r16f, W × H (after X blur)
    VmaAllocation                    hbaopBlurTempAlloc   = VK_NULL_HANDLE;

    std::shared_ptr<ComputePipeline> hbaopDeinterleavePipeline;
    std::shared_ptr<ComputePipeline> hbaopAOPipeline;
    std::shared_ptr<ComputePipeline> hbaopReinterleavePipeline;
    std::shared_ptr<ComputePipeline> hbaopBlurXPipeline;
    std::shared_ptr<ComputePipeline> hbaopBlurYPipeline;

    void createHBAOpImages();
    void createHBAOpPipelines();

    // MXAO (mode 5)
    std::shared_ptr<ComputePipeline> mxaoAOPipeline;
    void createMXAOPipeline();

    // SSAO+ (mode 6) — view-space hemisphere SSAO, reuses hbao+ blur chain
    std::shared_ptr<ComputePipeline> ssaoStandalonePipeline;
    void createSSAOStandalonePipeline();

    // Shared AO depth prefilter (r32f, full-res) — bilateral iso-depth smoothing
    // done once per frame; all AO modes 3-6 read from this instead of depthAccum
    std::shared_ptr<Image>           aoDepthPrefilterImage;
    VmaAllocation                    aoDepthPrefilterAlloc = VK_NULL_HANDLE;
    std::shared_ptr<ComputePipeline> aoDepthPrefilterPipeline;
    void createAODepthPrefilterResources();

    std::shared_ptr<Buffer> uniformBuffer;
    std::shared_ptr<Buffer> vertexAttributeBuffer;
    std::shared_ptr<Buffer> tileOverlapBuffer;
    std::shared_ptr<Buffer> prefixSumPingBuffer;
    std::shared_ptr<Buffer> prefixSumPongBuffer;
    std::shared_ptr<Buffer> sortKBufferEven;
    std::shared_ptr<Buffer> sortKBufferOdd;
    std::shared_ptr<Buffer> sortHistBuffer;
    std::shared_ptr<Buffer> totalSumBufferHost;
    std::shared_ptr<Buffer> tileBoundaryBuffer;
    std::shared_ptr<Buffer> sortVBufferEven;
    std::shared_ptr<Buffer> sortVBufferOdd;

    std::shared_ptr<Image> depthAccumImage;
    VmaAllocation depthAccumAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Image> colorAccumImage;
    VmaAllocation colorAccumAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Image> normalAccumImage;
    VmaAllocation normalAccumAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Image> shadowDepthAccumImage;
    VmaAllocation shadowDepthAccumAllocation = VK_NULL_HANDLE;

    // Per-light shadow atlas: one array image (SHADOW_ATLAS_LAYERS layers), read by
    // lit.comp (set 3) as image2DArray, written one layer at a time by the shadow
    // render pass. shadowAtlasLayerViews hold per-layer 2D views of the same image.
    std::shared_ptr<Image>              shadowAtlasImage;          // e2DArray view (lit set 3)
    VmaAllocation                       shadowAtlasAllocation = VK_NULL_HANDLE;
    std::vector<std::shared_ptr<Image>> shadowAtlasLayerViews;     // per-layer e2D views
    std::shared_ptr<Buffer>             shadowMatricesBuffer;      // ShadowLayerGPU[ATLAS_LAYERS] SSBO (lit set 16)
    std::vector<ShadowLayerGPU>         shadowLayerMatrices;       // CPU mirror, persists across frames
    std::vector<int>                    lightShadowSlot;           // per-light base atlas layer (-1 = none)

    std::shared_ptr<Image> propertyAccumImage;
    VmaAllocation propertyAccumAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Image> gaussianIdImage;
    VmaAllocation gaussianIdAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Image> labelScratchImage;
    VmaAllocation labelScratchAllocation = VK_NULL_HANDLE;

    std::shared_ptr<Buffer> gaussianMaterialBuffer;
    std::vector<GaussianMaterial> gaussianMaterials;
    std::vector<AutoLabeler::GaussianMaterial> rawGaussianLabelMaterials;

    enum class LabelMaterialSource {
        Default,
        Raw
    };
    LabelMaterialSource activeLabelMaterialSource = LabelMaterialSource::Default;

    std::shared_ptr<DescriptorSet> labelOutputSet;
    vk::UniqueCommandBuffer labelRenderCommandBuffer;

    AutoLabeler autoLabeler;

    // Shadow-specific buffers
    std::shared_ptr<Buffer> gaussianVisibilityBuffer;    // float per Gaussian, baked mode
    std::shared_ptr<Buffer> shadowVertexAttributeBuffer;
    std::shared_ptr<Buffer> shadowTileOverlapBuffer;
    std::shared_ptr<Buffer> shadowPrefixSumPingBuffer;
    std::shared_ptr<Buffer> shadowPrefixSumPongBuffer;
    std::shared_ptr<Buffer> shadowTotalSumBufferHost;
    std::shared_ptr<Buffer> shadowTileBoundaryBuffer;
    std::shared_ptr<Buffer> shadowUniformBuffer;  // UniformBuffer layout, light camera params
    std::shared_ptr<Buffer> litUniformBuffer;     // LitUniformBuffer layout, for lit.comp
    std::shared_ptr<Buffer> matLabCameraBuffer;   // UniformBuffer layout, for material_test.comp
    std::shared_ptr<Buffer> matLabLitBuffer;      // LitUniformBuffer layout, for material_test.comp

    // AO volume buffers and pipeline
    std::shared_ptr<Buffer>          aoVolumeBuffer;
    std::shared_ptr<Buffer>          aoProbeValidityBuffer;
    std::shared_ptr<Buffer>          aoBakeParamsBuffer;
    std::shared_ptr<Buffer>          aoRuntimeParamsBuffer;
    std::shared_ptr<ComputePipeline> bakeAOVolumesPipeline;
    bool     aoBaked          = false;
    uint32_t lastBakedGridRes = 0;

    // Per-Gaussian baked SSAO.
    static constexpr uint32_t DEFAULT_GAUSSIAN_SSAO_BAKE_RES = 512;
    std::shared_ptr<Buffer> gaussianAOBuffer;
    std::shared_ptr<Buffer> gaussianAOSumUintBuffer;
    std::shared_ptr<Buffer> gaussianAOWeightUintBuffer;
    bool gaussianSSAOBaked = false;
    uint32_t gaussianSSAOBakeResolution = 0;

    std::shared_ptr<Image> gaussianSSAOBakeOutputImage;
    VmaAllocation gaussianSSAOBakeOutputAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakeDepthImage;
    VmaAllocation gaussianSSAOBakeDepthAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakeColorImage;
    VmaAllocation gaussianSSAOBakeColorAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakeNormalImage;
    VmaAllocation gaussianSSAOBakeNormalAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakePropertyImage;
    VmaAllocation gaussianSSAOBakePropertyAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakeIdImage;
    VmaAllocation gaussianSSAOBakeIdAllocation = VK_NULL_HANDLE;
    std::shared_ptr<Image> gaussianSSAOBakeAOImage;
    VmaAllocation gaussianSSAOBakeAOAllocation = VK_NULL_HANDLE;
    std::shared_ptr<DescriptorSet> gaussianSSAOBakeRenderOutputSet;

    // Gaussian voxelization + voxel-based AO bake
    static constexpr uint32_t MAX_VOXEL_N = 128;
    std::shared_ptr<Buffer>          voxelGridUintBuffer;      // uint, N³ — atomic accumulation
    std::shared_ptr<Buffer>          voxelGridFloatBuffer;     // float, N³ — bake input
    std::shared_ptr<Buffer>          voxelizeParamsBuffer;
    std::shared_ptr<Buffer>          bakeFromVoxelsParamsBuffer;
    std::shared_ptr<ComputePipeline> voxelizePipeline;
    std::shared_ptr<ComputePipeline> bakeFromVoxelsPipeline;
    bool     sceneVoxelized  = false;
    uint32_t lastVoxelizedN  = 0;

    // Probe SH atlas: one tile per probe, SH-evaluated grayscale AO per pixel.
    static constexpr int PROBE_TILE_SZ    = 32;   // pixels per probe tile
    static constexpr int PROBE_ATLAS_TILES = 64;  // tiles per row/col (max 64²=4096 probes)
    static constexpr int PROBE_ATLAS_SZ   = PROBE_TILE_SZ * PROBE_ATLAS_TILES; // 2048 px
    std::shared_ptr<Image> probeAtlasImage;
    vk::UniqueSampler      probeAtlasSampler;
    VmaAllocation          probeAtlasAlloc = VK_NULL_HANDLE;
    void*                  probeAtlasTexId = nullptr; // ImTextureID

    // point_light.png billboard icon for the icon-based light visualization.
    std::shared_ptr<Image> lightIconImage;
    vk::UniqueSampler      lightIconSampler;
    VmaAllocation          lightIconAlloc = VK_NULL_HANDLE;
    void*                  lightIconTexId = nullptr;  // ImTextureID
    // CPU copy of the processed point_light.png RGBA (bulb=black, glass/sparks=white,
    // alpha=coverage) so the light-experiment video can composite the real icon.
    std::vector<uint8_t>   lightIconRGBA;
    int                    lightIconW = 0, lightIconH = 0;
    void createLightIcon();

    std::shared_ptr<DescriptorSet> inputSet;

    std::atomic<bool> running = true;
    bool sceneLoaded = false;

    // Cached/baked shadow mode state
    struct ShadowCacheKey {
        uint64_t sceneGeneration    = 0;
        uint32_t numGaussians       = 0;
        float    lightPos[3]        = {};
        float    lightDir[3]        = {};
        int      lightType          = -1;
        float    sceneMatrix[16]    = {};
        int      shadowDepthMode    = -1;
        float    shadowIsoThreshold = -1.0f;
        float    lightRange         = -1.0f;
        float    spotOuterAngle     = -1.0f;
        int      atlasSlot          = -2;   // re-render when the light's atlas layer moves
        bool operator==(const ShadowCacheKey& o) const {
            return std::memcmp(this, &o, sizeof(*this)) == 0;
        }
    };
    ShadowCacheKey lastShadowKey{};
    std::vector<ShadowCacheKey> lastShadowKeys;   // per-light shadow cache (Phase 2)
    uint64_t sceneShadowGeneration = 0;
    bool shadowCacheValid      = false;
    bool shadowRenderThisFrame_ = false;
    bool shadowRefreshPending   = false;

    std::vector<vk::UniqueFence> inflightFences;

    std::shared_ptr<Swapchain> swapchain;

    vk::UniqueCommandPool commandPool;

    vk::UniqueCommandBuffer preprocessCommandBuffer;
    vk::UniqueCommandBuffer shadowPreprocessCommandBuffer;
    vk::UniqueCommandBuffer renderCommandBuffer;

    uint32_t currentImageIndex;

    std::vector<vk::UniqueSemaphore> renderFinishedSemaphores;

#ifdef __APPLE__
    uint32_t numRadixSortBlocksPerWorkgroup = 256;
#else
    uint32_t numRadixSortBlocksPerWorkgroup = 32;
#endif

    glm::vec3 orbitTarget   = {0.0f, 0.0f, 0.0f};
    float     orbitDistance = 5.0f;
    float     orbitYaw      = 0.0f;
    float     orbitPitch    = 0.0f;
    bool      prevKeyT      = false;
    bool      prevKeyR      = false;

    int fpsCounter = 0;
    std::chrono::high_resolution_clock::time_point lastFpsTime = std::chrono::high_resolution_clock::now();

    unsigned int sortBufferSizeMultiplier = 1;

    void initializeVulkan();

    void loadSceneToGPU();

    void closeScene();

    void resetSceneView();

    void updateCameraFromOrbit();

    void syncOrbitFromCamera();

    void updateCameraLookAt();

    void applyPendingCameraPose();

    void loadScenePresetImage(const std::string& path);

    void loadScenePresetFromJson(const std::string& json, const std::filesystem::path& presetPath);

    void applyRenderSettingsFromJson(const std::string& json);
    void readColorPipelineSettings(const std::string& json);

    void createPreprocessPipeline();

    void createPrefixSumPipeline();

    void createRadixSortPipeline();

    void createPreprocessSortPipeline();

    void createTileBoundaryPipeline();

    void createRenderPipeline();

    void createDepthAccumImage();

    void createColorAccumImage();

    void createNormalAccumImage();

    void createDepthVisualizePipeline();

    void createNormalsPipeline();

    void createLitPipeline();

    void createMaterialLabPipeline();

    void createIblResources();
    void loadEnvironmentMap(const std::string& path);
    bool loadIblCache(const std::string& hdrPath, bool linearHdr);
    void saveIblCache(const std::string& hdrPath, bool linearHdr);
    // Low 2 bits select the HDR decode stage; flag 4 skips only the Gaussian upper cap.
    // Legacy LDR always uses mode 0 and ignores the HDR ablation setting.
    uint32_t colorAccumMode() const
    {
        if (guiManager.colorPipeline != 1) return 0u;
        return static_cast<uint32_t>(guiManager.hdrDecodeStage)
             | (guiManager.hdrGaussianUpperClamp == 0 ? 4u : 0u);
    }
    // render.comp materialModel bits (0 in legacy LDR mode, which keeps the label table as is).
    uint32_t materialModel() const
    {
        if (guiManager.colorPipeline != 1) return 0u;
        uint32_t bits = 0u;
        if (guiManager.hdrMeasuredF0)          bits |= 1u;
        if (guiManager.hdrDiffuseTransmission) bits |= 2u;
        if (bits && guiManager.showUndefinedMaterial) bits |= 4u;
        return bits;
    }
    void createCubeShadowImages();
    // Per-light shadow atlas (Phase 2): synchronous pre-pass renders each
    // shadow-casting light's depth map(s) into its atlas layer(s).
    void createShadowAtlas();
    void renderAllShadows();                       // loops shadow-casting lights, refreshes changed ones
    void renderShadowForLight(int lightIdx, int baseLayer);
    void dispatchShadowRender(std::shared_ptr<Image> target, uint32_t atlasLayer,
                              uint32_t shadowNumInstances,
                              int shadowDepthMode, float shadowIsoThreshold,
                              uint32_t iters);

    void updateMatLabUniforms();

    void createShadowDepthAccumImage();

    void createShadowPipelines();

    void createBakeVisibilityPipeline();

    void createAOVolumesPipeline();
    void createVoxelizePipeline();
    void createGaussianSSAOPipelines();
    void createGaussianSSAOBakeTargets(uint32_t resolution);
    void createGaussianSSAOBakePipeline();
    void ensureGaussianSSAOBakeResolution(uint32_t resolution);
    bool loadGaussianSSAOCache();
    void saveGaussianSSAOCache(uint32_t bakeResolution, uint32_t requestedViews, uint32_t usedViews);
    void saveGaussianSSAOCapture(uint32_t viewIndex, uint32_t bakeResolution);
    void runVoxelize();
    void runAOBake();
    void runGaussianSSAOBake();
    void dilateAOProbes(std::vector<float>& coeffs, const std::vector<float>& validity, uint32_t gRes);
    void updateAOUniforms();
    void createProbeAtlas();
    void updateProbeAtlas(const float* coeffs, uint32_t numProbes);

    void updateLitUniforms();

    void recordShadowPreprocessCommandBuffer();

    void recordPreprocessCommandBuffer();

    bool recordRenderCommandBuffer(uint32_t currentFrame);

    vk::Extent2D getRenderExtent() const;

    void createCommandPool();

    void updateUniforms();

    void createPropertyAccumImage();

    void createGaussianIdImage();

    void createLabelScratchImage();

    void createGaussianMaterialBuffer();

    void uploadGaussianMaterials();

    void copyLabelMaterialsToActive(const std::vector<AutoLabeler::GaussianMaterial>& labels);

    bool applyLabelMaterialSelection(bool forceApply, bool uploadToGpu);

    void recordLabelRenderCommandBuffer(uint32_t numInstances, uint32_t width, uint32_t height);

    bool recordFrameCapture(vk::CommandBuffer commandBuffer,
                            vk::ImageLayout oldLayout,
                            vk::AccessFlags srcAccessMask,
                            vk::PipelineStageFlags srcStageMask,
                            vk::ImageLayout restoreLayout,
                            vk::AccessFlags restoreAccessMask,
                            vk::PipelineStageFlags restoreStageMask);

    void saveCapturedFrame();

    std::string buildCapturePresetJson(const std::string& imagePath);

    void loadCameraJson(const std::string& path);

    bool loadTransformsJson(const std::string& path);
    void runBatchEval();

    void runVideoCapture();
    void runLightExperimentCapture();
    void runComparisonCapture();

    void runAutoLabeling();

    // Light-icon markers drawn into the captured frame (light-experiment video only;
    // empty for every other capture, so the normal capture path is unaffected).
    struct CaptureMarker { float cx, cy; int radius; uint8_t r, g, b; float alpha; };
    std::vector<CaptureMarker> captureMarkers;
    // Simulated-interaction overlays for the light-experiment video (drawn into frames).
    glm::vec2 captureCursorPos{};
    bool      captureCursorVisible = false;
    float     capturePickerAlpha = 0.0f;        // 0 = hidden; the colour-picker panel
    float     capturePickerHue   = 0.0f;        // current hue [0,1] (SV square + hue marker)
    glm::vec3 capturePickerOriginal{0, 0, 0};   // "Original" preview swatch colour

    std::shared_ptr<Buffer> captureReadbackBuffer;
    vk::Extent2D captureReadbackExtent{};
    vk::Format captureReadbackFormat = vk::Format::eUndefined;
    std::string captureReadbackPath;
    glm::vec3 captureCameraPosition{};
    glm::vec3 captureCameraRotationDeg{};
    float captureCameraFov = 0.0f;
    float captureCameraNearPlane = 0.0f;
    float captureCameraFarPlane = 0.0f;
    bool captureFrameInFlight = false;
    bool captureReadbackAlpha = false;
    std::string captureReadbackWhiteBgPath;
    uint32_t captureFrameCounter = 0;

    // Batch evaluation
    std::vector<TransformFrame> batchEvalFrames;
    std::vector<std::string>    batchEvalModes;
    std::string                 batchEvalEnvmapStem;
};


#endif //RENDERER_H
