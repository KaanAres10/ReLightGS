#include "Renderer.h"

#include <fstream>

#include "vulkan/Swapchain.h"

#include <memory>
#include "shaders.h"
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <array>

#include "vulkan/Utils.h"

#include <spdlog/spdlog.h>

void Renderer::initialize()
{
    initializeVulkan();
    createGui();
    createCommandPool();
    if (!configuration.scene.empty())
    {
        loadSceneToGPU();
        resetSceneView();
        createPreprocessPipeline();
        createPrefixSumPipeline();
        createRadixSortPipeline();
        createPreprocessSortPipeline();
        createTileBoundaryPipeline();
        createDepthAccumImage();
        createColorAccumImage();
        createNormalAccumImage();
        createShadowDepthAccumImage();
        createRenderPipeline();
        createDepthVisualizePipeline();
        createNormalsPipeline();
        createShadowPipelines();
        createLitPipeline();
        recordPreprocessCommandBuffer();
        recordShadowPreprocessCommandBuffer();
        sceneLoaded = true;
        guiManager.sceneLoaded = true;
        auto sep = configuration.scene.find_last_of("\\/");
        guiManager.sceneName = (sep != std::string::npos)
                                   ? configuration.scene.substr(sep + 1)
                                   : configuration.scene;
    }
}

void Renderer::handleInput()
{
    auto delta = window->getCursorTranslation();
    auto keys = window->getKeys();
    auto buttons = window->getMouseButton();
    double scroll = window->getScrollDelta();

    const bool guiWantsMouse = configuration.enableGui && guiManager.wantCaptureMouse();
    const bool guiWantsKeyboard = configuration.enableGui && guiManager.wantCaptureKeyboard();

    // T / R gizmo shortcut (rising-edge only, not while typing in a text field)
    if (!guiWantsKeyboard && guiManager.sceneLoaded)
    {
        if (keys[7] && !prevKeyT)
        {
            guiManager.gizmoOp = 0; // E = translate
            guiManager.sceneGizmoEnabled = true;
        }
        if (keys[8] && !prevKeyR)
        {
            guiManager.gizmoOp = 1; // R = rotate
            guiManager.sceneGizmoEnabled = true;
        }
    }
    prevKeyT = keys[7];
    prevKeyR = keys[8];

    // ESC always exits FPS mode
    if (keys[6] && guiManager.cameraMode == 1)
    {
        guiManager.cameraMode = 0;
        window->mouseCapture(false);
        guiManager.mouseCapture = false;
        // Re-anchor examine/orbit mode from the current free camera.
        auto fwd = glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
        orbitTarget = camera.position + fwd * orbitDistance;
        syncOrbitFromCamera();
    }

    if (guiManager.cameraMode == 1)
    {
        // ── FPS mode ─────────────────────────────────────────────────────────
        if (!guiManager.mouseCapture)
        {
            window->mouseCapture(true);
            guiManager.mouseCapture = true;
        }

        if (delta[0] != 0.0 || delta[1] != 0.0)
        {
            camera.rotation = glm::rotate(camera.rotation,
                                          static_cast<float>(delta[0]) * 0.005f, glm::vec3(0.0f, -1.0f, 0.0f));
            camera.rotation = glm::rotate(camera.rotation,
                                          static_cast<float>(delta[1]) * 0.005f, glm::vec3(-1.0f, 0.0f, 0.0f));
        }

        if (!guiWantsKeyboard)
        {
            glm::vec3 dir(0.0f);
            if (keys[0])
                dir += glm::vec3(0.0f, 0.0f, -1.0f);
            if (keys[1])
                dir += glm::vec3(-1.0f, 0.0f, 0.0f);
            if (keys[2])
                dir += glm::vec3(0.0f, 0.0f, 1.0f);
            if (keys[3])
                dir += glm::vec3(1.0f, 0.0f, 0.0f);
            if (keys[4])
                dir += glm::vec3(0.0f, 1.0f, 0.0f);
            if (keys[5])
                dir += glm::vec3(0.0f, -1.0f, 0.0f);
            if (dir != glm::vec3(0.0f))
            {
                dir = glm::normalize(dir);
                camera.position += (glm::mat4_cast(camera.rotation) * glm::vec4(dir, 1.0f)).xyz() * 0.3f;
            }
        }
    }
    else
    {
        // ── Orbit mode ───────────────────────────────────────────────────────
        if (guiManager.mouseCapture)
        {
            window->mouseCapture(false);
            guiManager.mouseCapture = false;
        }

        if (!guiWantsMouse)
        {
            const float dx = static_cast<float>(delta[0]);
            const float dy = static_cast<float>(delta[1]);
            const auto viewportExtent = getRenderExtent();
            const auto width = viewportExtent.width;
            const auto height = viewportExtent.height;
            const float invWidth = width > 0 ? 1.0f / static_cast<float>(width) : 0.0f;
            const float invHeight = height > 0 ? 1.0f / static_cast<float>(height) : 0.0f;
            constexpr float fullTurn = 6.283185307179586f;
            guiManager.cameraOrbiting = buttons[0];

            // Left drag: NVIDIA-style examine orbit around a fixed Y-up center.
            if (buttons[0] && (dx != 0.0f || dy != 0.0f))
            {
                glm::vec2 displacement(dx * invWidth, dy * invHeight);
                displacement *= fullTurn;

                const glm::vec3 up(0.0f, 1.0f, 0.0f);
                glm::vec3 centerToEye = camera.position - orbitTarget;
                float radius = glm::length(centerToEye);
                if (radius > 1e-6f)
                {
                    centerToEye = glm::normalize(centerToEye);

                    glm::mat4 rotY = glm::rotate(glm::mat4(1.0f), -displacement.x, up);
                    centerToEye = glm::vec3(rotY * glm::vec4(centerToEye, 0.0f));

                    glm::vec3 axisX = glm::cross(up, centerToEye);
                    if (glm::dot(axisX, axisX) > 1e-6f)
                    {
                        axisX = glm::normalize(axisX);
                        glm::mat4 rotX = glm::rotate(glm::mat4(1.0f), -displacement.y, axisX);
                        glm::vec3 rotated = glm::vec3(rotX * glm::vec4(centerToEye, 0.0f));
                        if (glm::sign(rotated.x) == glm::sign(centerToEye.x))
                        {
                            centerToEye = rotated;
                        }
                    }

                    camera.position = orbitTarget + centerToEye * radius;
                    updateCameraLookAt();
                    syncOrbitFromCamera();
                }
            }

            // Right drag: pan the examine center in the camera plane.
            if (buttons[2] && (dx != 0.0f || dy != 0.0f))
            {
                float viewHeight = 2.0f * orbitDistance * std::tan(glm::radians(camera.fov) * 0.5f);
                float viewWidth = viewHeight * (height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f);
                auto right = glm::mat3_cast(camera.rotation) * glm::vec3(1.0f, 0.0f, 0.0f);
                auto up = glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 1.0f, 0.0f);
                glm::vec3 panOffset = (-dx * invWidth * viewWidth) * right + (dy * invHeight * viewHeight) * up;
                orbitTarget += panOffset;
                camera.position += panOffset;
                updateCameraLookAt();
                syncOrbitFromCamera();
            }

            // Scroll: dolly along the orbit radius.
            if (scroll != 0.0)
            {
                orbitDistance = std::max(0.05f,
                                         orbitDistance - static_cast<float>(scroll) * orbitDistance * 0.1f);
                glm::vec3 centerToEye = camera.position - orbitTarget;
                if (glm::dot(centerToEye, centerToEye) > 1e-12f)
                {
                    camera.position = orbitTarget + glm::normalize(centerToEye) * orbitDistance;
                    updateCameraLookAt();
                    syncOrbitFromCamera();
                }
            }
        }
        else
        {
            guiManager.cameraOrbiting = false;
        }
    }
}

void Renderer::retrieveTimestamps()
{
    std::vector<uint64_t> timestamps(queryManager->nextId);
    auto res = context->device->getQueryPoolResults(context->queryPool.get(), 0, queryManager->nextId,
                                                    timestamps.size() * sizeof(uint64_t),
                                                    timestamps.data(), sizeof(uint64_t),
                                                    vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWait);
    if (res != vk::Result::eSuccess)
    {
        throw std::runtime_error("Failed to retrieve timestamps");
    }

    auto metrics = queryManager->parseResults(timestamps);
    for (auto &metric : metrics)
    {
        if (configuration.enableGui)
            guiManager.pushMetric(metric.first, metric.second / 1000000.0);
    }
}

vk::Extent2D Renderer::getRenderExtent() const
{
    auto extent = swapchain->swapchainExtent;
    if (configuration.enableGui)
    {
        const float visibleWidth = guiManager.viewportWidth(static_cast<float>(extent.width));
        const auto clampedWidth = static_cast<uint32_t>(std::max(1.0f, std::floor(visibleWidth)));
        extent.width = std::min(extent.width, clampedWidth);
    }
    return extent;
}

void Renderer::recreateSwapchain()
{
    auto oldExtent = swapchain->swapchainExtent;
    spdlog::debug("Recreating swapchain");
    swapchain->recreate();
    if (swapchain->swapchainExtent == oldExtent)
    {
        return;
    }

    if (!sceneLoaded)
        return;

    auto [width, height] = swapchain->swapchainExtent;
    auto tileX = (width + 16 - 1) / 16;
    auto tileY = (height + 16 - 1) / 16;
    tileBoundaryBuffer->realloc(tileX * tileY * sizeof(uint32_t) * 2);

    createDepthAccumImage();
    createColorAccumImage();
    createNormalAccumImage();
    recordPreprocessCommandBuffer();
    createRenderPipeline();
    createDepthVisualizePipeline();
    createNormalsPipeline();
    createLitPipeline();
    recordShadowPreprocessCommandBuffer();
}

void Renderer::initializeVulkan()
{
    spdlog::debug("Initializing Vulkan");
    window = configuration.window;
    context = std::make_shared<VulkanContext>(window->getRequiredInstanceExtensions(), std::vector<std::string>{},
                                              configuration.enableVulkanValidationLayers);

    context->createInstance();
    auto surface = static_cast<vk::SurfaceKHR>(window->createSurface(context));
    context->selectPhysicalDevice(configuration.physicalDeviceId, surface);

    vk::PhysicalDeviceFeatures pdf{};
    vk::PhysicalDeviceVulkan11Features pdf11{};
    vk::PhysicalDeviceVulkan12Features pdf12{};
    pdf.shaderStorageImageWriteWithoutFormat = true;
    pdf.shaderInt64 = true;
    // pdf.robustBufferAccess = true;
    // pdf12.shaderFloat16 = true;]
#ifndef __APPLE__
    pdf12.shaderBufferInt64Atomics = true;
    pdf12.shaderSharedInt64Atomics = true;
#endif

    context->createLogicalDevice(pdf, pdf11, pdf12);
    context->createDescriptorPool(8);

    swapchain = std::make_shared<Swapchain>(context, window, configuration.immediateSwapchain);

    for (int i = 0; i < FRAMES_IN_FLIGHT; i++)
    {
        inflightFences.emplace_back(
            context->device->createFenceUnique(vk::FenceCreateInfo(vk::FenceCreateFlagBits::eSignaled)));
    }

    renderFinishedSemaphores.resize(FRAMES_IN_FLIGHT);
    for (int i = 0; i < FRAMES_IN_FLIGHT; i++)
    {
        renderFinishedSemaphores[i] = context->device->createSemaphoreUnique(vk::SemaphoreCreateInfo());
    }
}

void Renderer::loadSceneToGPU()
{
    spdlog::debug("Loading scene to GPU");
    scene = std::make_shared<GSScene>(configuration.scene);
    scene->load(context);

    // reset descriptor pool
    context->device->resetDescriptorPool(context->descriptorPool.get());
}

void Renderer::resetSceneView()
{
    camera.fov = 60.0f;
    camera.nearPlane = 0.1f;
    camera.farPlane = 2000.0f;

    glm::vec3 boundsMin = scene ? scene->getBoundsMin() : glm::vec3(-1.0f);
    glm::vec3 boundsMax = scene ? scene->getBoundsMax() : glm::vec3(1.0f);
    glm::vec3 sceneCenter = scene ? scene->getCenter() : (boundsMin + boundsMax) * 0.5f;

    glm::mat4 scenePlacement = glm::translate(glm::mat4(1.0f), -sceneCenter) * glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    memcpy(guiManager.sceneMatrix, glm::value_ptr(scenePlacement), sizeof(guiManager.sceneMatrix));
    camera.position = glm::vec3(3.25f, 1.25f, -0.32f);
    camera.rotation = glm::normalize(glm::quat(glm::radians(glm::vec3(166.4f, 89.3f, -180.0f))));
    orbitDistance = glm::length(camera.position);
    orbitTarget = camera.position + glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -orbitDistance);

    guiManager.gridEnabled = true;
    guiManager.gridSize = 10.0f;
    guiManager.sceneGizmoEnabled = true;
}

void Renderer::updateCameraFromOrbit()
{
    const float cosPitch = std::cos(orbitPitch);
    glm::vec3 offset(
        std::sin(orbitYaw) * cosPitch,
        std::sin(orbitPitch),
        std::cos(orbitYaw) * cosPitch);

    camera.position = orbitTarget + offset * orbitDistance;

    updateCameraLookAt();
}

void Renderer::syncOrbitFromCamera()
{
    glm::vec3 offset = camera.position - orbitTarget;
    orbitDistance = glm::length(offset);
    if (!std::isfinite(orbitDistance) || orbitDistance < 0.001f)
    {
        orbitDistance = 1.0f;
        offset = glm::vec3(0.0f, 0.0f, orbitDistance);
    }

    glm::vec3 dir = offset / orbitDistance;
    orbitPitch = std::asin(glm::clamp(dir.y, -1.0f, 1.0f));
    orbitYaw = std::atan2(dir.x, dir.z);
}

void Renderer::updateCameraLookAt()
{
    glm::mat4 view = glm::lookAt(camera.position, orbitTarget, glm::vec3(0.0f, 1.0f, 0.0f));
    camera.rotation = glm::normalize(glm::quat_cast(glm::mat3(glm::inverse(view))));
}

void Renderer::createPreprocessPipeline()
{
    spdlog::debug("Creating preprocess pipeline");
    uniformBuffer = Buffer::uniform(context, sizeof(UniformBuffer));
    vertexAttributeBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(VertexAttributeBuffer), false);
    tileOverlapBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);

    preprocessPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "preprocess", SPV_PREPROCESS, SPV_PREPROCESS_len));
    inputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    inputSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                        scene->vertexBuffer);
    inputSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                        scene->cov3DBuffer);
    inputSet->build();
    preprocessPipeline->addDescriptorSet(0, inputSet);

    auto uniformOutputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    uniformOutputSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                                vk::ShaderStageFlagBits::eCompute,
                                                uniformBuffer);
    uniformOutputSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                vk::ShaderStageFlagBits::eCompute,
                                                vertexAttributeBuffer);
    uniformOutputSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                                vk::ShaderStageFlagBits::eCompute,
                                                tileOverlapBuffer);
    uniformOutputSet->build();

    preprocessPipeline->addDescriptorSet(1, uniformOutputSet);
    preprocessPipeline->build();
}

Renderer::Renderer(VulkanSplatting::RendererConfiguration configuration) : configuration(std::move(configuration))
{
}

void Renderer::loadScene(const std::string &path)
{
    context->device->waitIdle();
    configuration.scene = path;
    sortBufferSizeMultiplier = 1;

    // Destroy all pipelines (and their UniqueDescriptorSets) before resetDescriptorPool.
    // resetDescriptorPool invalidates existing VkDescriptorSet handles; if UniqueDescriptorSet
    // destructors fire afterwards they call vkFreeDescriptorSets on dead handles → crash.
    inputSet.reset();
    preprocessPipeline.reset();
    prefixSumPipeline.reset();
    preprocessSortPipeline.reset();
    sortHistPipeline.reset();
    sortPipeline.reset();
    tileBoundaryPipeline.reset();
    renderPipeline.reset();
    depthVisualizePipeline.reset();
    normalsPipeline.reset();
    litPipeline.reset();
    shadowPreprocessPipeline.reset();
    shadowPrefixSumPipeline.reset();
    shadowPreprocessSortPipeline.reset();
    shadowTileBoundaryPipeline.reset();
    shadowRenderPipeline.reset();

    loadSceneToGPU();
    resetSceneView();
    createPreprocessPipeline();
    createPrefixSumPipeline();
    createRadixSortPipeline();
    createPreprocessSortPipeline();
    createTileBoundaryPipeline();
    createDepthAccumImage();
    createColorAccumImage();
    createNormalAccumImage();
    createShadowDepthAccumImage();
    createRenderPipeline();
    createDepthVisualizePipeline();
    createNormalsPipeline();
    createShadowPipelines();
    createLitPipeline();
    recordPreprocessCommandBuffer();
    recordShadowPreprocessCommandBuffer();
    sceneLoaded = true;
    guiManager.sceneLoaded = true;
    auto sep = path.find_last_of("\\/");
    guiManager.sceneName = (sep != std::string::npos) ? path.substr(sep + 1) : path;
}

void Renderer::createGui()
{
    if (!configuration.enableGui)
    {
        return;
    }

    spdlog::debug("Creating GUI");

    imguiManager = std::make_shared<ImguiManager>(context, swapchain, window);
    imguiManager->init();
    guiManager.init();
}

void Renderer::createPrefixSumPipeline()
{
    spdlog::debug("Creating prefix sum pipeline");
    prefixSumPingBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    prefixSumPongBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    totalSumBufferHost = Buffer::staging(context, sizeof(uint32_t));

    prefixSumPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "prefix_sum", SPV_PREFIX_SUM, SPV_PREFIX_SUM_len));
    auto descriptorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             prefixSumPingBuffer);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             prefixSumPongBuffer);
    descriptorSet->build();

    prefixSumPipeline->addDescriptorSet(0, descriptorSet);
    prefixSumPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    prefixSumPipeline->build();
}

void Renderer::createRadixSortPipeline()
{
    spdlog::debug("Creating radix sort pipeline");
    sortKBufferEven = Buffer::storage(context, scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier,
                                      false, 0, "sortKBufferEven");
    sortKBufferOdd = Buffer::storage(context, scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier,
                                     false, 0, "sortKBufferOdd");
    sortVBufferEven = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier,
                                      false, 0, "sortVBufferEven");
    sortVBufferOdd = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier,
                                     false, 0, "sortVBufferOdd");

    uint32_t globalInvocationSize = scene->getNumVertices() * sortBufferSizeMultiplier / numRadixSortBlocksPerWorkgroup;
    uint32_t remainder = scene->getNumVertices() * sortBufferSizeMultiplier % numRadixSortBlocksPerWorkgroup;
    globalInvocationSize += remainder > 0 ? 1 : 0;

    auto numWorkgroups = (globalInvocationSize + 256 - 1) / 256;

    sortHistBuffer = Buffer::storage(context, numWorkgroups * 256 * sizeof(uint32_t), false);

    sortHistPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "hist", SPV_HIST, SPV_HIST_len));
    sortPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "sort", SPV_SORT, SPV_SORT_len));

    auto descriptorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferEven);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortHistBuffer);
    descriptorSet->build();
    sortHistPipeline->addDescriptorSet(0, descriptorSet);
    sortHistPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants));
    sortHistPipeline->build();

    descriptorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferEven);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferEven);
    descriptorSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortVBufferEven);
    descriptorSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortVBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(3, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortVBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(3, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortVBufferEven);
    descriptorSet->bindBufferToDescriptorSet(4, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortHistBuffer);
    descriptorSet->build();
    sortPipeline->addDescriptorSet(0, descriptorSet);
    sortPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants));
    sortPipeline->build();
}

void Renderer::createPreprocessSortPipeline()
{
    spdlog::debug("Creating preprocess sort pipeline");
    preprocessSortPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "preprocess_sort", SPV_PREPROCESS_SORT, SPV_PREPROCESS_SORT_len));
    auto descriptorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             vertexAttributeBuffer);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             prefixSumPingBuffer);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             prefixSumPongBuffer);
    descriptorSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferEven);
    descriptorSet->bindBufferToDescriptorSet(3, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortVBufferEven);
    descriptorSet->build();

    preprocessSortPipeline->addDescriptorSet(0, descriptorSet);
    preprocessSortPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    preprocessSortPipeline->build();
}

void Renderer::createTileBoundaryPipeline()
{
    spdlog::debug("Creating tile boundary pipeline");
    auto [width, height] = swapchain->swapchainExtent;
    auto tileX = (width + 16 - 1) / 16;
    auto tileY = (height + 16 - 1) / 16;
    tileBoundaryBuffer = Buffer::storage(context, tileX * tileY * sizeof(uint32_t) * 2, false);

    tileBoundaryPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "tile_boundary", SPV_TILE_BOUNDARY, SPV_TILE_BOUNDARY_len));
    auto descriptorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             sortKBufferEven);
    // descriptorSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
    //                                          sortKBufferOdd);
    descriptorSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                             tileBoundaryBuffer);
    descriptorSet->build();

    tileBoundaryPipeline->addDescriptorSet(0, descriptorSet);
    tileBoundaryPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    tileBoundaryPipeline->build();
}

void Renderer::createRenderPipeline()
{
    spdlog::debug("Creating render pipeline");
    renderPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "render", SPV_RENDER, SPV_RENDER_len));
    auto inputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    inputSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                        vertexAttributeBuffer);
    inputSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                        tileBoundaryBuffer);
    inputSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
                                        sortVBufferEven);
    // inputSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute,
    //                                     sortKBufferOdd);
    inputSet->build();

    auto outputSet = std::make_shared<DescriptorSet>(context, 1);
    for (auto &image : swapchain->swapchainImages)
    {
        outputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                            image);
    }
    outputSet->bindImageToDescriptorSet(1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                        depthAccumImage);
    outputSet->bindImageToDescriptorSet(2, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                        colorAccumImage);
    outputSet->bindImageToDescriptorSet(3, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                        normalAccumImage);
    outputSet->build();
    renderPipeline->addDescriptorSet(0, inputSet);
    renderPipeline->addDescriptorSet(1, outputSet);
    renderPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(RenderPushConstants));
    renderPipeline->build();
}

void Renderer::createDepthAccumImage()
{
    auto [width, height] = swapchain->swapchainExtent;

    if (depthAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(depthAccumImage->image);
        depthAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, depthAccumAllocation);
        depthAccumAllocation = VK_NULL_HANDLE;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imageInfo, &allocInfo,
                       &vkImage, &depthAccumAllocation, nullptr) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create depth accum image");
    }

    auto imageView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    depthAccumImage = std::make_shared<Image>(
        vk::Image(vkImage), std::move(imageView),
        vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{width, height});

    // Transition to eGeneral for storage image access
    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    barrier.oldLayout = vk::ImageLayout::eUndefined;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

void Renderer::createColorAccumImage()
{
    auto [width, height] = swapchain->swapchainExtent;

    if (colorAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(colorAccumImage->image);
        colorAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, colorAccumAllocation);
        colorAccumAllocation = VK_NULL_HANDLE;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imageInfo, &allocInfo,
                       &vkImage, &colorAccumAllocation, nullptr) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create color accum image");
    }

    auto imageView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    colorAccumImage = std::make_shared<Image>(
        vk::Image(vkImage), std::move(imageView),
        vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{width, height});

    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    barrier.oldLayout = vk::ImageLayout::eUndefined;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

void Renderer::createNormalAccumImage()
{
    auto [width, height] = swapchain->swapchainExtent;

    if (normalAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(normalAccumImage->image);
        normalAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, normalAccumAllocation);
        normalAccumAllocation = VK_NULL_HANDLE;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imageInfo, &allocInfo,
                       &vkImage, &normalAccumAllocation, nullptr) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create normal accum image");
    }

    auto imageView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    normalAccumImage = std::make_shared<Image>(
        vk::Image(vkImage), std::move(imageView),
        vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{width, height});

    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    barrier.oldLayout = vk::ImageLayout::eUndefined;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

void Renderer::createDepthVisualizePipeline()
{
    depthVisualizePipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "depth_visualize", SPV_DEPTH_VISUALIZE, SPV_DEPTH_VISUALIZE_len));

    auto depthSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    depthSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                       vk::ShaderStageFlagBits::eCompute, depthAccumImage);
    depthSet->build();
    depthVisualizePipeline->addDescriptorSet(0, depthSet);

    auto outputSet = std::make_shared<DescriptorSet>(context, 1);
    for (auto &image : swapchain->swapchainImages)
    {
        outputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                            vk::ShaderStageFlagBits::eCompute, image);
    }
    outputSet->build();
    depthVisualizePipeline->addDescriptorSet(1, outputSet);

    depthVisualizePipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0,
                                            sizeof(DepthVisualizePushConstants));
    depthVisualizePipeline->build();
}

void Renderer::createNormalsPipeline()
{
    normalsPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "normals", SPV_NORMALS, SPV_NORMALS_len));

    auto depthSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    depthSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                       vk::ShaderStageFlagBits::eCompute, depthAccumImage);
    depthSet->build();
    normalsPipeline->addDescriptorSet(0, depthSet);

    auto normalsUniformSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    normalsUniformSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                                 vk::ShaderStageFlagBits::eCompute, uniformBuffer);
    normalsUniformSet->build();
    normalsPipeline->addDescriptorSet(1, normalsUniformSet);

    auto normalsOutputSet = std::make_shared<DescriptorSet>(context, 1);
    for (auto &image : swapchain->swapchainImages)
    {
        normalsOutputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                                   vk::ShaderStageFlagBits::eCompute, image);
    }
    normalsOutputSet->build();
    normalsPipeline->addDescriptorSet(2, normalsOutputSet);

    auto normalsAccumSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    normalsAccumSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                              vk::ShaderStageFlagBits::eCompute, normalAccumImage);
    normalsAccumSet->build();
    normalsPipeline->addDescriptorSet(3, normalsAccumSet);

    normalsPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(NormalsPushConstants));
    normalsPipeline->build();
}

void Renderer::createLitPipeline()
{
    litPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "lit", SPV_LIT, SPV_LIT_len));

    // set 0: main depth accum
    auto depthSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    depthSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                       vk::ShaderStageFlagBits::eCompute, depthAccumImage);
    depthSet->build();
    litPipeline->addDescriptorSet(0, depthSet);

    // set 1: main camera Params UBO
    auto litParamsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litParamsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                            vk::ShaderStageFlagBits::eCompute, uniformBuffer);
    litParamsSet->build();
    litPipeline->addDescriptorSet(1, litParamsSet);

    // set 2: raw colour accum
    auto colorSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    colorSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                       vk::ShaderStageFlagBits::eCompute, colorAccumImage);
    colorSet->build();
    litPipeline->addDescriptorSet(2, colorSet);

    // set 3: shadow depth accum
    auto shadowDepthSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowDepthSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                             vk::ShaderStageFlagBits::eCompute, shadowDepthAccumImage);
    shadowDepthSet->build();
    litPipeline->addDescriptorSet(3, shadowDepthSet);

    // set 4: LitUniformBuffer
    auto litUBOSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litUBOSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                         vk::ShaderStageFlagBits::eCompute, litUniformBuffer);
    litUBOSet->build();
    litPipeline->addDescriptorSet(4, litUBOSet);

    // set 5: per-swapchain-image output
    auto litOutputSet = std::make_shared<DescriptorSet>(context, 1);
    for (auto &image : swapchain->swapchainImages)
    {
        litOutputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                               vk::ShaderStageFlagBits::eCompute, image);
    }
    litOutputSet->build();
    litPipeline->addDescriptorSet(5, litOutputSet);

    // set 6: analytic normal accum (mode 3)
    auto litNormalAccumSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litNormalAccumSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                               vk::ShaderStageFlagBits::eCompute, normalAccumImage);
    litNormalAccumSet->build();
    litPipeline->addDescriptorSet(6, litNormalAccumSet);

    litPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(NormalsPushConstants));
    litPipeline->build();
}

void Renderer::createShadowDepthAccumImage()
{
    if (shadowDepthAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(shadowDepthAccumImage->image);
        shadowDepthAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, shadowDepthAccumAllocation);
        shadowDepthAccumAllocation = VK_NULL_HANDLE;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    imageInfo.extent = {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imageInfo, &allocInfo,
                       &vkImage, &shadowDepthAccumAllocation, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create shadow depth accum image");

    auto imageView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    shadowDepthAccumImage = std::make_shared<Image>(
        vk::Image(vkImage), std::move(imageView),
        vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{SHADOW_MAP_SIZE, SHADOW_MAP_SIZE});

    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    barrier.oldLayout = vk::ImageLayout::eUndefined;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

void Renderer::createShadowPipelines()
{
    constexpr uint32_t shadowTileCount = (SHADOW_MAP_SIZE / 16) * (SHADOW_MAP_SIZE / 16);

    shadowVertexAttributeBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(VertexAttributeBuffer), false);
    shadowTileOverlapBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowPrefixSumPingBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowPrefixSumPongBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowTotalSumBufferHost = Buffer::staging(context, sizeof(uint32_t));
    shadowTileBoundaryBuffer = Buffer::storage(context, shadowTileCount * sizeof(uint32_t) * 2, false);
    shadowUniformBuffer = Buffer::uniform(context, sizeof(UniformBuffer));
    litUniformBuffer = Buffer::uniform(context, sizeof(LitUniformBuffer));

    // Shadow preprocess: same shader as main, but set 1 → shadow buffers
    shadowPreprocessPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "preprocess", SPV_PREPROCESS, SPV_PREPROCESS_len));
    shadowPreprocessPipeline->addDescriptorSet(0, inputSet); // shared vertex data
    auto shadowUniformOutputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowUniformOutputSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                                      vk::ShaderStageFlagBits::eCompute, shadowUniformBuffer);
    shadowUniformOutputSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                      vk::ShaderStageFlagBits::eCompute, shadowVertexAttributeBuffer);
    shadowUniformOutputSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                                      vk::ShaderStageFlagBits::eCompute, shadowTileOverlapBuffer);
    shadowUniformOutputSet->build();
    shadowPreprocessPipeline->addDescriptorSet(1, shadowUniformOutputSet);
    shadowPreprocessPipeline->build();

    // Shadow prefix sum
    shadowPrefixSumPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "prefix_sum", SPV_PREFIX_SUM, SPV_PREFIX_SUM_len));
    auto shadowPrefixSumDescSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowPrefixSumDescSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                      vk::ShaderStageFlagBits::eCompute, shadowPrefixSumPingBuffer);
    shadowPrefixSumDescSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                      vk::ShaderStageFlagBits::eCompute, shadowPrefixSumPongBuffer);
    shadowPrefixSumDescSet->build();
    shadowPrefixSumPipeline->addDescriptorSet(0, shadowPrefixSumDescSet);
    shadowPrefixSumPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    shadowPrefixSumPipeline->build();

    // Shadow preprocess sort (writes into shared sortKBufferEven / sortVBufferEven)
    shadowPreprocessSortPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "preprocess_sort", SPV_PREPROCESS_SORT, SPV_PREPROCESS_SORT_len));
    auto shadowPreprocessSortDescSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowPreprocessSortDescSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                           vk::ShaderStageFlagBits::eCompute, shadowVertexAttributeBuffer);
    shadowPreprocessSortDescSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                           vk::ShaderStageFlagBits::eCompute, shadowPrefixSumPingBuffer);
    shadowPreprocessSortDescSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                           vk::ShaderStageFlagBits::eCompute, shadowPrefixSumPongBuffer);
    shadowPreprocessSortDescSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                                           vk::ShaderStageFlagBits::eCompute, sortKBufferEven);
    shadowPreprocessSortDescSet->bindBufferToDescriptorSet(3, vk::DescriptorType::eStorageBuffer,
                                                           vk::ShaderStageFlagBits::eCompute, sortVBufferEven);
    shadowPreprocessSortDescSet->build();
    shadowPreprocessSortPipeline->addDescriptorSet(0, shadowPreprocessSortDescSet);
    shadowPreprocessSortPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    shadowPreprocessSortPipeline->build();

    // Shadow tile boundary (reads shared sortKBufferEven, writes shadowTileBoundaryBuffer)
    shadowTileBoundaryPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "tile_boundary", SPV_TILE_BOUNDARY, SPV_TILE_BOUNDARY_len));
    auto shadowTileBoundaryDescSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowTileBoundaryDescSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                         vk::ShaderStageFlagBits::eCompute, sortKBufferEven);
    shadowTileBoundaryDescSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                         vk::ShaderStageFlagBits::eCompute, shadowTileBoundaryBuffer);
    shadowTileBoundaryDescSet->build();
    shadowTileBoundaryPipeline->addDescriptorSet(0, shadowTileBoundaryDescSet);
    shadowTileBoundaryPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t));
    shadowTileBoundaryPipeline->build();

    // Shadow render pipeline
    shadowRenderPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "shadow_render", SPV_SHADOW_RENDER, SPV_SHADOW_RENDER_len));
    auto shadowRenderInputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowRenderInputSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                    vk::ShaderStageFlagBits::eCompute, shadowVertexAttributeBuffer);
    shadowRenderInputSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                                    vk::ShaderStageFlagBits::eCompute, shadowTileBoundaryBuffer);
    shadowRenderInputSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                                    vk::ShaderStageFlagBits::eCompute, sortVBufferEven);
    shadowRenderInputSet->build();
    auto shadowRenderOutputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowRenderOutputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                                    vk::ShaderStageFlagBits::eCompute, shadowDepthAccumImage);
    shadowRenderOutputSet->build();
    shadowRenderPipeline->addDescriptorSet(0, shadowRenderInputSet);
    shadowRenderPipeline->addDescriptorSet(1, shadowRenderOutputSet);
    shadowRenderPipeline->build();
}

void Renderer::updateLitUniforms()
{
    glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    glm::mat4 modelInv = glm::inverse(modelMat);

    // JS: splat.getWorldPosition(tempSplatWorldPosition)
    //     shadowTarget = tempSplatWorldPosition + vec3(0, 1, 0)
    glm::vec3 sceneOriginWorld = glm::vec3(modelMat * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    glm::vec3 targetWorld = sceneOriginWorld + glm::vec3(0.0f, 1.0f, 0.0f);

    constexpr float shadowFocusRadius = 6.5f;
    constexpr float shadowNear = 0.1f;

    glm::vec3 lightDirWorld = glm::normalize(glm::vec3(
        guiManager.lightDirection[0],
        guiManager.lightDirection[1],
        guiManager.lightDirection[2]));

    glm::vec3 lightPosWorld;
    float shadowFovDeg;
    float shadowFar;

    if (guiManager.lightType == 0)
    {
        // JS: shadowCamera.position.copy(lightPositionWorld)
        lightPosWorld = glm::vec3(
            guiManager.lightPositionWorld[0],
            guiManager.lightPositionWorld[1],
            guiManager.lightPositionWorld[2]);

        // JS: 2 * atan(shadowFocusRadius / max(distanceToTarget, 0.25))
        float distanceToTarget = glm::length(lightPosWorld - targetWorld);
        shadowFovDeg = glm::clamp(
            glm::degrees(2.0f * std::atan(shadowFocusRadius / std::max(distanceToTarget, 0.25f))),
            35.0f, 140.0f);

        // JS: far = max(10.0, distanceToTarget + shadowFocusRadius + 4.0)
        shadowFar = std::max(10.0f, distanceToTarget + shadowFocusRadius + 4.0f);
    }
    else
    {
        // Directional: anchor behind scene center instead of world origin
        lightPosWorld = targetWorld - lightDirWorld * 20.0f;
        shadowFovDeg = 30.0f;
        shadowFar = 100.0f;
    }

    glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 toTarget = glm::normalize(targetWorld - lightPosWorld);
    if (std::abs(glm::dot(toTarget, up)) > 0.99f)
        up = glm::vec3(0.0f, 0.0f, 1.0f);

    // JS: shadowCamera.position.copy(lightPositionWorld); shadowCamera.lookAt(shadowTarget)
    glm::mat4 lightCamView = glm::lookAt(lightPosWorld, targetWorld, up);
    glm::mat4 lightViewWorld = lightCamView * modelMat;
    float shadowTanFov = std::tan(glm::radians(shadowFovDeg) * 0.5f);
    glm::mat4 lightProj = glm::perspective(glm::radians(shadowFovDeg), 1.0f, shadowNear, shadowFar);

    // Vulkan Y/Z flip (same convention as main camera)
    for (int c = 0; c < 4; c++)
    {
        lightViewWorld[c][1] *= -1.0f;
        lightViewWorld[c][2] *= -1.0f;
        lightProj[c][1] *= -1.0f;
    }

    // Shadow pass camera data
    UniformBuffer shadowData{};
    shadowData.width = SHADOW_MAP_SIZE;
    shadowData.height = SHADOW_MAP_SIZE;
    shadowData.camera_position = modelInv * glm::vec4(lightPosWorld, 1.0f);
    shadowData.view_mat = lightViewWorld;
    shadowData.proj_mat = lightProj * lightViewWorld;
    shadowData.tan_fovx = shadowTanFov;
    shadowData.tan_fovy = shadowTanFov;
    shadowUniformBuffer->upload(&shadowData, sizeof(UniformBuffer), 0);

    // lit.comp reconstructs model-space positions, so convert light data to model space
    glm::vec3 lightPosModel = glm::vec3(modelInv * glm::vec4(lightPosWorld, 1.0f));
    glm::vec3 lightDirModel = glm::normalize(glm::mat3(modelInv) * lightDirWorld);

    // Scale light range by average model scale so attenuation is correct in model space
    float sx = glm::length(glm::vec3(modelMat[0]));
    float sy = glm::length(glm::vec3(modelMat[1]));
    float sz = glm::length(glm::vec3(modelMat[2]));
    float lightRangeModel = guiManager.lightRange / std::max((sx + sy + sz) / 3.0f, 1e-6f);

    LitUniformBuffer litData{};
    litData.lightViewMatrix = lightViewWorld;
    litData.lightProjectionMatrix = lightProj;
    litData.lightPositionWorld = glm::vec4(lightPosModel, lightRangeModel);
    litData.lightColorIntensity = glm::vec4(
        guiManager.lightColor[0], guiManager.lightColor[1],
        guiManager.lightColor[2], guiManager.lightIntensity);
    litData.ambientColorStrength = glm::vec4(
        guiManager.lightAmbientColor[0], guiManager.lightAmbientColor[1],
        guiManager.lightAmbientColor[2], guiManager.lightAmbientStrength);
    litData.lightDirection = glm::vec4(lightDirModel, 0.0f);
    litData.specularStrength = guiManager.lightSpecularStrength;
    litData.lightType = static_cast<uint32_t>(guiManager.lightType);
    litData.shadowBias = guiManager.shadowBias;
    litData._pad = 0.0f;
    litUniformBuffer->upload(&litData, sizeof(LitUniformBuffer), 0);
}

void Renderer::recordShadowPreprocessCommandBuffer()
{
    if (!shadowPreprocessCommandBuffer)
    {
        vk::CommandBufferAllocateInfo allocInfo{commandPool.get(), vk::CommandBufferLevel::ePrimary, 1};
        shadowPreprocessCommandBuffer = std::move(
            context->device->allocateCommandBuffersUnique(allocInfo)[0]);
    }
    shadowPreprocessCommandBuffer->reset();

    auto numGroups = (scene->getNumVertices() + 255) / 256;
    const auto iters = static_cast<uint32_t>(
        std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));

    shadowPreprocessCommandBuffer->begin(vk::CommandBufferBeginInfo{});

    shadowPreprocessPipeline->bind(shadowPreprocessCommandBuffer, 0, 0);
    shadowPreprocessCommandBuffer->dispatch(numGroups, 1, 1);
    shadowTileOverlapBuffer->computeWriteReadBarrier(shadowPreprocessCommandBuffer.get());

    vk::BufferCopy copyRegion = {0, 0, shadowTileOverlapBuffer->size};
    shadowPreprocessCommandBuffer->copyBuffer(
        shadowTileOverlapBuffer->buffer, shadowPrefixSumPingBuffer->buffer, 1, &copyRegion);
    shadowPrefixSumPingBuffer->computeWriteReadBarrier(shadowPreprocessCommandBuffer.get());

    shadowPrefixSumPipeline->bind(shadowPreprocessCommandBuffer, 0, 0);
    for (uint32_t timestep = 0; timestep <= iters; timestep++)
    {
        shadowPreprocessCommandBuffer->pushConstants(
            shadowPrefixSumPipeline->pipelineLayout.get(),
            vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &timestep);
        shadowPreprocessCommandBuffer->dispatch(numGroups, 1, 1);

        if (timestep % 2 == 0)
        {
            shadowPrefixSumPongBuffer->computeWriteReadBarrier(shadowPreprocessCommandBuffer.get());
            shadowPrefixSumPingBuffer->computeReadWriteBarrier(shadowPreprocessCommandBuffer.get());
        }
        else
        {
            shadowPrefixSumPingBuffer->computeWriteReadBarrier(shadowPreprocessCommandBuffer.get());
            shadowPrefixSumPongBuffer->computeReadWriteBarrier(shadowPreprocessCommandBuffer.get());
        }
    }

    auto totalSumRegion = vk::BufferCopy{(scene->getNumVertices() - 1) * sizeof(uint32_t), 0, sizeof(uint32_t)};
    if (iters % 2 == 0)
        shadowPreprocessCommandBuffer->copyBuffer(
            shadowPrefixSumPingBuffer->buffer, shadowTotalSumBufferHost->buffer, 1, &totalSumRegion);
    else
        shadowPreprocessCommandBuffer->copyBuffer(
            shadowPrefixSumPongBuffer->buffer, shadowTotalSumBufferHost->buffer, 1, &totalSumRegion);

    shadowPreprocessCommandBuffer->end();
}

void Renderer::draw()
{
    // Pick up file load requested from GUI (safe here: GPU idle from previous frame fence)
    if (!guiManager.pendingScenePath.empty())
    {
        std::string path = guiManager.pendingScenePath;
        guiManager.pendingScenePath.clear();
        loadScene(path);
    }
    if (guiManager.pendingReferenceView)
    {
        guiManager.pendingReferenceView = false;
        if (sceneLoaded)
        {
            resetSceneView();
        }
    }

    auto ret = context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX);
    if (ret != vk::Result::eSuccess)
    {
        throw std::runtime_error("Failed to wait for fence");
    }
    context->device->resetFences(inflightFences[0].get());

    auto res = context->device->acquireNextImageKHR(swapchain->swapchain.get(), UINT64_MAX,
                                                    swapchain->imageAvailableSemaphores[0].get(),
                                                    nullptr, &currentImageIndex);
    if (res == vk::Result::eErrorOutOfDateKHR)
    {
        recreateSwapchain();
        return;
    }
    else if (res != vk::Result::eSuccess && res != vk::Result::eSuboptimalKHR)
    {
        throw std::runtime_error("Failed to acquire swapchain image");
    }

startOfRenderLoop:
    handleInput();

    if (sceneLoaded)
    {
        updateUniforms();

        auto submitInfo = vk::SubmitInfo{}.setCommandBuffers(preprocessCommandBuffer.get());
        context->queues[VulkanContext::Queue::COMPUTE].queue.submit(submitInfo, inflightFences[0].get());

        ret = context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX);
        if (ret != vk::Result::eSuccess)
            throw std::runtime_error("Failed to wait for fence");
        context->device->resetFences(inflightFences[0].get());

        if (guiManager.litVizEnabled)
        {
            updateLitUniforms();
            auto shadowSubmitInfo = vk::SubmitInfo{}.setCommandBuffers(shadowPreprocessCommandBuffer.get());
            context->queues[VulkanContext::Queue::COMPUTE].queue.submit(shadowSubmitInfo, inflightFences[0].get());

            ret = context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX);
            if (ret != vk::Result::eSuccess)
                throw std::runtime_error("Failed to wait for shadow preprocess fence");
            context->device->resetFences(inflightFences[0].get());
        }
    }

    if (!recordRenderCommandBuffer(0))
    {
        goto startOfRenderLoop;
    }
    vk::PipelineStageFlags waitStage = vk::PipelineStageFlagBits::eComputeShader;
    auto renderSubmitInfo = vk::SubmitInfo{}.setWaitSemaphores(swapchain->imageAvailableSemaphores[0].get()).setCommandBuffers(renderCommandBuffer.get()).setSignalSemaphores(renderFinishedSemaphores[0].get()).setWaitDstStageMask(waitStage);
    context->queues[VulkanContext::Queue::COMPUTE].queue.submit(renderSubmitInfo, inflightFences[0].get());

    vk::PresentInfoKHR presentInfo{};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSemaphores[0].get();
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain->swapchain.get();
    presentInfo.pImageIndices = &currentImageIndex;

    try
    {
        ret = context->queues[VulkanContext::Queue::PRESENT].queue.presentKHR(presentInfo);
    }
    catch (vk::OutOfDateKHRError &e)
    {
        recreateSwapchain();
        return;
    }

    if (ret == vk::Result::eErrorOutOfDateKHR || ret == vk::Result::eSuboptimalKHR)
    {
        recreateSwapchain();
    }
    else if (ret != vk::Result::eSuccess)
    {
        throw std::runtime_error("Failed to present swapchain image");
    }
}

void Renderer::run()
{
    while (running)
    {
        if (!window->tick())
        {
            break;
        }

        draw();

        auto now = std::chrono::high_resolution_clock::now();
        auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFpsTime).count();
        if (diff > 500)
        {
            float fps = fpsCounter * 1000.0f / static_cast<float>(diff);
            guiManager.pushFps(fps);
            fpsCounter = 0;
            lastFpsTime = now;
        }
        else
        {
            fpsCounter++;
        }

        auto euler = glm::degrees(glm::eulerAngles(camera.rotation));
        guiManager.pushCameraInfo(camera.position.x, camera.position.y, camera.position.z,
                                  euler.x, euler.y, euler.z);

        if (sceneLoaded)
        {
            retrieveTimestamps();
        }
    }

    context->device->waitIdle();
}

void Renderer::stop()
{
    // wait till device is idle
    running = false;

    context->device->waitIdle();
}

void Renderer::createCommandPool()
{
    spdlog::debug("Creating command pool");
    vk::CommandPoolCreateInfo poolInfo = {};
    poolInfo.queueFamilyIndex = context->queues[VulkanContext::Queue::COMPUTE].queueFamily;
    poolInfo.flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer;

    commandPool = context->device->createCommandPoolUnique(poolInfo, nullptr);
}

void Renderer::recordPreprocessCommandBuffer()
{
    spdlog::debug("Recording preprocess command buffer");
    if (!preprocessCommandBuffer)
    {
        vk::CommandBufferAllocateInfo allocateInfo = {commandPool.get(), vk::CommandBufferLevel::ePrimary, 1};
        auto buffers = context->device->allocateCommandBuffersUnique(allocateInfo);
        preprocessCommandBuffer = std::move(buffers[0]);
    }
    preprocessCommandBuffer->reset();

    auto numGroups = (scene->getNumVertices() + 255) / 256;

    preprocessCommandBuffer->begin(vk::CommandBufferBeginInfo{});

    preprocessCommandBuffer->resetQueryPool(context->queryPool.get(), 0, 12);

    preprocessPipeline->bind(preprocessCommandBuffer, 0, 0);
    preprocessCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                            queryManager->registerQuery("preprocess_start"));
    preprocessCommandBuffer->dispatch(numGroups, 1, 1);
    tileOverlapBuffer->computeWriteReadBarrier(preprocessCommandBuffer.get());

    vk::BufferCopy copyRegion = {0, 0, tileOverlapBuffer->size};
    preprocessCommandBuffer->copyBuffer(tileOverlapBuffer->buffer, prefixSumPingBuffer->buffer, 1, &copyRegion);

    prefixSumPingBuffer->computeWriteReadBarrier(preprocessCommandBuffer.get());

    preprocessCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                            queryManager->registerQuery("preprocess_end"));

    prefixSumPipeline->bind(preprocessCommandBuffer, 0, 0);
    preprocessCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                            queryManager->registerQuery("prefix_sum_start"));
    const auto iters = static_cast<uint32_t>(std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));
    for (uint32_t timestep = 0; timestep <= iters; timestep++)
    {
        preprocessCommandBuffer->pushConstants(prefixSumPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(uint32_t), &timestep);
        preprocessCommandBuffer->dispatch(numGroups, 1, 1);

        if (timestep % 2 == 0)
        {
            prefixSumPongBuffer->computeWriteReadBarrier(preprocessCommandBuffer.get());
            prefixSumPingBuffer->computeReadWriteBarrier(preprocessCommandBuffer.get());
        }
        else
        {
            prefixSumPingBuffer->computeWriteReadBarrier(preprocessCommandBuffer.get());
            prefixSumPongBuffer->computeReadWriteBarrier(preprocessCommandBuffer.get());
        }
    }

    auto totalSumRegion = vk::BufferCopy{(scene->getNumVertices() - 1) * sizeof(uint32_t), 0, sizeof(uint32_t)};
    if (iters % 2 == 0)
    {
        preprocessCommandBuffer->copyBuffer(prefixSumPingBuffer->buffer, totalSumBufferHost->buffer, 1,
                                            &totalSumRegion);
    }
    else
    {
        preprocessCommandBuffer->copyBuffer(prefixSumPongBuffer->buffer, totalSumBufferHost->buffer, 1,
                                            &totalSumRegion);
    }

    preprocessCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                            queryManager->registerQuery("prefix_sum_end"));

    preprocessCommandBuffer->end();
}

bool Renderer::recordRenderCommandBuffer(uint32_t currentFrame)
{
    if (!renderCommandBuffer)
    {
        renderCommandBuffer = std::move(context->device->allocateCommandBuffersUnique(
            vk::CommandBufferAllocateInfo(commandPool.get(), vk::CommandBufferLevel::ePrimary, 1))[0]);
    }

    if (!sceneLoaded)
    {
        renderCommandBuffer->reset({});
        renderCommandBuffer->begin(vk::CommandBufferBeginInfo{});

        vk::ImageMemoryBarrier barrier{};
        barrier.oldLayout = vk::ImageLayout::eUndefined;
        barrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
        barrier.image = swapchain->swapchainImages[currentImageIndex]->image;
        barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
        barrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                             vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);

        if (configuration.enableGui)
        {
            imguiManager->draw(renderCommandBuffer.get(), currentImageIndex,
                               std::bind(&GUIManager::buildGui, &guiManager));
        }

        barrier.oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
        barrier.newLayout = vk::ImageLayout::ePresentSrcKHR;
        barrier.srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
        barrier.dstAccessMask = vk::AccessFlagBits::eMemoryRead;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::PipelineStageFlagBits::eBottomOfPipe,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);

        renderCommandBuffer->end();
        return true;
    }

    uint32_t numInstances = totalSumBufferHost->readOne<uint32_t>();
    // spdlog::debug("Num instances: {}", numInstances);
    guiManager.pushTextMetric("instances", numInstances);
    if (numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
    {
        auto old = sortBufferSizeMultiplier;
        while (numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
        {
            sortBufferSizeMultiplier++;
        }
        spdlog::info("Reallocating sort buffers. {} -> {}", old, sortBufferSizeMultiplier);
        sortKBufferEven->realloc(scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier);
        sortKBufferOdd->realloc(scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier);
        sortVBufferEven->realloc(scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier);
        sortVBufferOdd->realloc(scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier);

        uint32_t globalInvocationSize = scene->getNumVertices() * sortBufferSizeMultiplier /
                                        numRadixSortBlocksPerWorkgroup;
        uint32_t remainder = scene->getNumVertices() * sortBufferSizeMultiplier % numRadixSortBlocksPerWorkgroup;
        globalInvocationSize += remainder > 0 ? 1 : 0;

        auto numWorkgroups = (globalInvocationSize + 256 - 1) / 256;

        sortHistBuffer->realloc(numWorkgroups * 256 * sizeof(uint32_t));

        recordPreprocessCommandBuffer();
        return false;
    }

    renderCommandBuffer->reset({});
    renderCommandBuffer->begin(vk::CommandBufferBeginInfo{});

#ifdef VKGS_ENABLE_METAL
    if (numInstances == 0 && __APPLE__)
    {
        renderCommandBuffer->end();
        return true;
    }
#endif

    vertexAttributeBuffer->computeWriteReadBarrier(renderCommandBuffer.get());

    const auto iters = static_cast<uint32_t>(std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));
    auto numGroups = (scene->getNumVertices() + 255) / 256;

    // ── shadow pass (runs first, uses shared sort buffers) ───────────────────
    if (guiManager.litVizEnabled && !guiManager.depthVizEnabled)
    {
        uint32_t shadowNumInstances = shadowTotalSumBufferHost->readOne<uint32_t>();

        // Ensure shadow vertex attributes (written by shadowPreprocessCommandBuffer) are visible
        shadowVertexAttributeBuffer->computeWriteReadBarrier(renderCommandBuffer.get());

        // Shadow preprocess sort → sortKBufferEven / sortVBufferEven
        shadowPreprocessSortPipeline->bind(renderCommandBuffer, 0, iters % 2 == 0 ? 0 : 1);
        const uint32_t shadowTileX = SHADOW_MAP_SIZE / 16;
        renderCommandBuffer->pushConstants(shadowPreprocessSortPipeline->pipelineLayout.get(),
                                           vk::ShaderStageFlagBits::eCompute, 0,
                                           sizeof(uint32_t), &shadowTileX);
        renderCommandBuffer->dispatch(numGroups, 1, 1);
        sortKBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());

        // Shadow radix sort
        for (int i = 0; i < 8; i++)
        {
            sortHistPipeline->bind(renderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
            auto invSize = (shadowNumInstances + numRadixSortBlocksPerWorkgroup - 1) / numRadixSortBlocksPerWorkgroup;
            invSize = (invSize + 255) / 256;
            if (invSize == 0)
                invSize = 1;

            RadixSortPushConstants spc{};
            spc.g_num_elements = shadowNumInstances;
            spc.g_num_blocks_per_workgroup = numRadixSortBlocksPerWorkgroup;
            spc.g_shift = static_cast<uint32_t>(i) * 8;
            spc.g_num_workgroups = invSize;

            renderCommandBuffer->pushConstants(sortHistPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(RadixSortPushConstants), &spc);
            renderCommandBuffer->dispatch(invSize, 1, 1);
            sortHistBuffer->computeWriteReadBarrier(renderCommandBuffer.get());

            sortPipeline->bind(renderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
            renderCommandBuffer->pushConstants(sortPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(RadixSortPushConstants), &spc);
            renderCommandBuffer->dispatch(invSize, 1, 1);

            if (i % 2 == 0)
            {
                sortKBufferOdd->computeWriteReadBarrier(renderCommandBuffer.get());
                sortVBufferOdd->computeWriteReadBarrier(renderCommandBuffer.get());
            }
            else
            {
                sortKBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());
                sortVBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());
            }
        }

        // Shadow tile boundary
        renderCommandBuffer->fillBuffer(shadowTileBoundaryBuffer->buffer, 0, VK_WHOLE_SIZE, 0);
        Utils::BarrierBuilder()
            .queueFamilyIndex(context->queues[VulkanContext::Queue::COMPUTE].queueFamily)
            .addBufferBarrier(shadowTileBoundaryBuffer, vk::AccessFlagBits::eTransferWrite,
                              vk::AccessFlagBits::eShaderWrite)
            .build(renderCommandBuffer.get(), vk::PipelineStageFlagBits::eTransfer,
                   vk::PipelineStageFlagBits::eComputeShader);

        shadowTileBoundaryPipeline->bind(renderCommandBuffer, 0, 0);
        renderCommandBuffer->pushConstants(shadowTileBoundaryPipeline->pipelineLayout.get(),
                                           vk::ShaderStageFlagBits::eCompute, 0,
                                           sizeof(uint32_t), &shadowNumInstances);
        renderCommandBuffer->dispatch((shadowNumInstances + 255) / 256, 1, 1);
        shadowTileBoundaryBuffer->computeWriteReadBarrier(renderCommandBuffer.get());

        // Shadow render → shadowDepthAccumImage
        shadowRenderPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0});
        renderCommandBuffer->dispatch(SHADOW_MAP_SIZE / TILE_WIDTH, SHADOW_MAP_SIZE / TILE_HEIGHT, 1);

        // Barrier: shadow render write → lit pass read
        vk::ImageMemoryBarrier shadowBarrier{};
        shadowBarrier.oldLayout = vk::ImageLayout::eGeneral;
        shadowBarrier.newLayout = vk::ImageLayout::eGeneral;
        shadowBarrier.image = shadowDepthAccumImage->image;
        shadowBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        shadowBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        shadowBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        shadowBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        shadowBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        renderCommandBuffer->pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader,
            vk::PipelineStageFlagBits::eComputeShader,
            {}, nullptr, nullptr, shadowBarrier);
    }

    preprocessSortPipeline->bind(renderCommandBuffer, 0, iters % 2 == 0 ? 0 : 1);
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("preprocess_sort_start"));
    const auto renderExtent = getRenderExtent();
    uint32_t tileX = (renderExtent.width + TILE_WIDTH - 1) / TILE_WIDTH;
    // assert(tileX == 50);
    renderCommandBuffer->pushConstants(preprocessSortPipeline->pipelineLayout.get(),
                                       vk::ShaderStageFlagBits::eCompute, 0,
                                       sizeof(uint32_t), &tileX);
    renderCommandBuffer->dispatch(numGroups, 1, 1);

    sortKBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("preprocess_sort_end"));

    // std::cout << "Num instances: " << numInstances << std::endl;

    assert(numInstances <= scene->getNumVertices() * sortBufferSizeMultiplier);
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("sort_start"));
    for (auto i = 0; i < 8; i++)
    {
        sortHistPipeline->bind(renderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
        auto invocationSize = (numInstances + numRadixSortBlocksPerWorkgroup - 1) / numRadixSortBlocksPerWorkgroup;
        invocationSize = (invocationSize + 255) / 256;

        RadixSortPushConstants pushConstants{};
        pushConstants.g_num_elements = numInstances;
        pushConstants.g_num_blocks_per_workgroup = numRadixSortBlocksPerWorkgroup;
        pushConstants.g_shift = i * 8;
        pushConstants.g_num_workgroups = invocationSize;
        renderCommandBuffer->pushConstants(sortHistPipeline->pipelineLayout.get(),
                                           vk::ShaderStageFlagBits::eCompute, 0,
                                           sizeof(RadixSortPushConstants), &pushConstants);

        renderCommandBuffer->dispatch(invocationSize, 1, 1);

        sortHistBuffer->computeWriteReadBarrier(renderCommandBuffer.get());

        sortPipeline->bind(renderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
        renderCommandBuffer->pushConstants(sortPipeline->pipelineLayout.get(),
                                           vk::ShaderStageFlagBits::eCompute, 0,
                                           sizeof(RadixSortPushConstants), &pushConstants);
        renderCommandBuffer->dispatch(invocationSize, 1, 1);

        if (i % 2 == 0)
        {
            sortKBufferOdd->computeWriteReadBarrier(renderCommandBuffer.get());
            sortVBufferOdd->computeWriteReadBarrier(renderCommandBuffer.get());
        }
        else
        {
            sortKBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());
            sortVBufferEven->computeWriteReadBarrier(renderCommandBuffer.get());
        }
    }
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("sort_end"));

    renderCommandBuffer->fillBuffer(tileBoundaryBuffer->buffer, 0, VK_WHOLE_SIZE, 0);

    Utils::BarrierBuilder().queueFamilyIndex(context->queues[VulkanContext::Queue::COMPUTE].queueFamily).addBufferBarrier(tileBoundaryBuffer, vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderWrite).build(renderCommandBuffer.get(), vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader);

    // Since we have 64 bit keys, the sort result is always in the even buffer
    tileBoundaryPipeline->bind(renderCommandBuffer, 0, 0);
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("tile_boundary_start"));
    renderCommandBuffer->pushConstants(tileBoundaryPipeline->pipelineLayout.get(),
                                       vk::ShaderStageFlagBits::eCompute, 0,
                                       sizeof(uint32_t), &numInstances);
    renderCommandBuffer->dispatch((numInstances + 255) / 256, 1, 1);

    tileBoundaryBuffer->computeWriteReadBarrier(renderCommandBuffer.get());
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("tile_boundary_end"));

    if (configuration.enableGui)
    {
        imguiManager->buildFrame(std::bind(&GUIManager::buildGui, &guiManager));
    }

    vk::ImageMemoryBarrier imageMemoryBarrier{};
    imageMemoryBarrier.image = swapchain->swapchainImages[currentImageIndex]->image;
    imageMemoryBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

    imageMemoryBarrier.oldLayout = vk::ImageLayout::eUndefined;
    imageMemoryBarrier.newLayout = vk::ImageLayout::eTransferDstOptimal;
    imageMemoryBarrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                         vk::PipelineStageFlagBits::eTransfer,
                                         vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);

    const vk::ClearColorValue clearColor(std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f});
    const vk::ImageSubresourceRange colorRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    renderCommandBuffer->clearColorImage(swapchain->swapchainImages[currentImageIndex]->image,
                                         vk::ImageLayout::eTransferDstOptimal,
                                         clearColor, colorRange);

    const bool drawSceneGrid = configuration.enableGui && guiManager.gridEnabled;
    imageMemoryBarrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    imageMemoryBarrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;

    if (drawSceneGrid)
    {
        imageMemoryBarrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                             vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);

        imguiManager->render(renderCommandBuffer.get(), currentImageIndex, ImguiManager::DrawLayer::Background);

        imageMemoryBarrier.oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
        imageMemoryBarrier.newLayout = vk::ImageLayout::eGeneral;
        imageMemoryBarrier.srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::PipelineStageFlagBits::eComputeShader,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
    }
    else
    {
        imageMemoryBarrier.newLayout = vk::ImageLayout::eGeneral;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                             vk::PipelineStageFlagBits::eComputeShader,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
    }

    renderPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, currentImageIndex});
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("render_start"));
    const uint32_t width = renderExtent.width;
    const uint32_t height = renderExtent.height;
    RenderPushConstants renderConstants{};
    renderConstants.width = width;
    renderConstants.height = height;
    renderConstants.depthVizEnabled = 0u;
    renderConstants.depthVizNear = guiManager.depthVizNear;
    renderConstants.depthVizFar = guiManager.depthVizFar;
    renderConstants.radeDepthMode = guiManager.radeDepthEnabled ? 1u : 0u;
    renderConstants.isoDepthEnabled = guiManager.isoDepthEnabled ? 1u : 0u;
    renderConstants.isoDepthThreshold = guiManager.isoDepthThreshold;
    renderConstants.accumulateNormals = (guiManager.normalEstMode == 3) ? 1u : 0u;
    renderCommandBuffer->pushConstants(renderPipeline->pipelineLayout.get(),
                                       vk::ShaderStageFlagBits::eCompute, 0,
                                       sizeof(RenderPushConstants), &renderConstants);

    renderCommandBuffer->dispatch((width + TILE_WIDTH - 1) / TILE_WIDTH,
                                  (height + TILE_HEIGHT - 1) / TILE_HEIGHT, 1);

    // ── filtered depth / normals / lit pass ─────────────────────────────────
    if (guiManager.depthVizEnabled || guiManager.normalVizEnabled || guiManager.litVizEnabled)
    {
        // depth_accum: write → read
        vk::ImageMemoryBarrier depthBarrier{};
        depthBarrier.oldLayout = vk::ImageLayout::eGeneral;
        depthBarrier.newLayout = vk::ImageLayout::eGeneral;
        depthBarrier.image = depthAccumImage->image;
        depthBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        depthBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        depthBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
        depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

        const bool runDepthViz = guiManager.depthVizEnabled;
        const bool runLitViz = !runDepthViz && guiManager.litVizEnabled;
        const bool runNormalViz = !runDepthViz && guiManager.normalVizEnabled;

        // color_accum: write → read (needed for lit pass)
        vk::ImageMemoryBarrier colorBarrier{};
        colorBarrier.oldLayout = vk::ImageLayout::eGeneral;
        colorBarrier.newLayout = vk::ImageLayout::eGeneral;
        colorBarrier.image = colorAccumImage->image;
        colorBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        colorBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        colorBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        colorBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        colorBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

        // normal_accum: write → read (needed for analytic normal mode 3)
        vk::ImageMemoryBarrier normalBarrier{};
        normalBarrier.oldLayout = vk::ImageLayout::eGeneral;
        normalBarrier.newLayout = vk::ImageLayout::eGeneral;
        normalBarrier.image = normalAccumImage->image;
        normalBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        normalBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        normalBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        normalBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        normalBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

        if (runLitViz)
        {
            std::array<vk::ImageMemoryBarrier, 3> barriers = {depthBarrier, colorBarrier, normalBarrier};
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::DependencyFlagBits::eByRegion,
                                                 nullptr, nullptr, barriers);
        }
        else
        {
            std::array<vk::ImageMemoryBarrier, 2> barriers = {depthBarrier, normalBarrier};
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::DependencyFlagBits::eByRegion,
                                                 nullptr, nullptr, barriers);
        }

        if (runDepthViz)
        {
            depthVisualizePipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, currentImageIndex});
            DepthVisualizePushConstants dpc{
                width,
                height,
                static_cast<uint32_t>(guiManager.depthFilterMode),
                guiManager.depthFilterSharpness,
                guiManager.depthFilterEpsilon,
                guiManager.depthVizNear,
                guiManager.depthVizFar,
                guiManager.isoDepthEnabled ? 1u : 0u};
            renderCommandBuffer->pushConstants(depthVisualizePipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(DepthVisualizePushConstants), &dpc);
            renderCommandBuffer->dispatch((width + 15) / 16, (height + 15) / 16, 1);
        }
        else if (runLitViz)
        {
            litPipeline->bind(renderCommandBuffer, 0,
                              std::vector<uint32_t>{0, 0, 0, 0, 0, currentImageIndex, 0});
            NormalsPushConstants npc{
                static_cast<uint32_t>(guiManager.normalEstMode),
                static_cast<uint32_t>(guiManager.depthFilterMode),
                guiManager.depthFilterSharpness,
                guiManager.depthFilterEpsilon,
                guiManager.isoDepthEnabled ? 1u : 0u};
            renderCommandBuffer->pushConstants(litPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(NormalsPushConstants), &npc);
            renderCommandBuffer->dispatch((width + 15) / 16, (height + 15) / 16, 1);
        }
        else if (runNormalViz)
        {
            normalsPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, currentImageIndex, 0});
            NormalsPushConstants npc{
                static_cast<uint32_t>(guiManager.normalEstMode),
                static_cast<uint32_t>(guiManager.depthFilterMode),
                guiManager.depthFilterSharpness,
                guiManager.depthFilterEpsilon,
                guiManager.isoDepthEnabled ? 1u : 0u};
            renderCommandBuffer->pushConstants(normalsPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(NormalsPushConstants), &npc);
            renderCommandBuffer->dispatch((width + 15) / 16, (height + 15) / 16, 1);
        }
    }

    // image layout transition: general -> present
    imageMemoryBarrier.oldLayout = vk::ImageLayout::eGeneral;
    imageMemoryBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
    imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

    if (configuration.enableGui)
    {
        imageMemoryBarrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                             vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
    }
    else
    {
        imageMemoryBarrier.newLayout = vk::ImageLayout::ePresentSrcKHR;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eMemoryRead;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                             vk::PipelineStageFlagBits::eBottomOfPipe,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
    }
    renderCommandBuffer->writeTimestamp(vk::PipelineStageFlagBits::eComputeShader, context->queryPool.get(),
                                        queryManager->registerQuery("render_end"));

    if (configuration.enableGui)
    {
        imguiManager->render(renderCommandBuffer.get(), currentImageIndex, ImguiManager::DrawLayer::Foreground);

        imageMemoryBarrier.oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
        imageMemoryBarrier.srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;

        imageMemoryBarrier.newLayout = vk::ImageLayout::ePresentSrcKHR;
        imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eMemoryRead;

        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                             vk::PipelineStageFlagBits::eComputeShader,
                                             vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
    }
    renderCommandBuffer->end();

    return true;
}

void Renderer::updateUniforms()
{
    UniformBuffer data{};
    const auto viewportExtent = getRenderExtent();
    const auto width = viewportExtent.width;
    const auto height = viewportExtent.height;
    data.width = width;
    data.height = height;

    glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    glm::mat4 modelInv = glm::inverse(modelMat);

    data.camera_position = modelInv * glm::vec4(camera.position, 1.0f);

    auto rotation = glm::mat4_cast(camera.rotation);
    auto translation = glm::translate(glm::mat4(1.0f), camera.position);
    auto camView = (guiManager.cameraMode == 0)
        ? glm::lookAt(camera.position, orbitTarget, glm::vec3(0.0f, 1.0f, 0.0f))
        : glm::inverse(translation * rotation);
    auto view = camView * modelMat;

    float tan_fovx = std::tan(glm::radians(camera.fov) / 2.0);
    float tan_fovy = tan_fovx * static_cast<float>(height) / static_cast<float>(width);

    auto proj = glm::perspective(std::atan(tan_fovy) * 2.0f,
                                 static_cast<float>(width) / static_cast<float>(height),
                                 camera.nearPlane, camera.farPlane);

    data.view_mat = view;
    data.proj_mat = proj * view;

    // Vulkan NDC Y/Z flip
    for (int c = 0; c < 4; c++)
    {
        data.view_mat[c][1] *= -1.0f;
        data.view_mat[c][2] *= -1.0f;
        data.proj_mat[c][1] *= -1.0f;
    }

    data.tan_fovx = tan_fovx;
    data.tan_fovy = tan_fovy;

    // Pre-flip matrices for the ImGuizmo gizmo (standard OpenGL/GLM convention)
    memcpy(guiManager.gizmoView, glm::value_ptr(camView), sizeof(float) * 16);
    memcpy(guiManager.gizmoProj, glm::value_ptr(proj), sizeof(float) * 16);

    uniformBuffer->upload(&data, sizeof(UniformBuffer), 0);
}

Renderer::~Renderer()
{
    if (depthAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(depthAccumImage->image);
        depthAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, depthAccumAllocation);
        depthAccumAllocation = VK_NULL_HANDLE;
    }
    if (colorAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(colorAccumImage->image);
        colorAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, colorAccumAllocation);
        colorAccumAllocation = VK_NULL_HANDLE;
    }
    if (normalAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(normalAccumImage->image);
        normalAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, normalAccumAllocation);
        normalAccumAllocation = VK_NULL_HANDLE;
    }
    if (shadowDepthAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(shadowDepthAccumImage->image);
        shadowDepthAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, shadowDepthAccumAllocation);
        shadowDepthAccumAllocation = VK_NULL_HANDLE;
    }
}
