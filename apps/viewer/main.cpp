#include <filesystem>
#include <iostream>
#include <libenvpp/env.hpp>

#include "3dgs.h"
#include "args.hxx"
#include "spdlog/spdlog.h"


int main(int argc, char** argv) {
    spdlog::set_pattern("[%H:%M:%S] [%^%L%$] %v");
    spdlog::flush_on(spdlog::level::trace);  // flush every message so crash location is accurate

    args::ArgumentParser parser("Vulkan Splatting");
    args::HelpFlag helpFlag{parser, "help", "Display this help menu", {'h', "help"}};
    args::Flag validationLayersFlag{
        parser, "validation-layers", "Enable Vulkan validation layers", {"validation"}
    };
    args::Flag verboseFlag{parser, "verbose", "Enable verbose logging", {'v', "verbose"}};
    args::ValueFlag<uint32_t> physicalDeviceIdFlag{
        parser, "physical-device", "Select physical device by index", {'d', "device"}
    };
    args::Flag immediateSwapchainFlag{
        parser, "immediate-swapchain", "Set swapchain mode to immediate (VK_PRESENT_MODE_IMMEDIATE_KHR)",
        {'i', "immediate-swapchain"}
    };
    args::ValueFlag<uint32_t> widthFlag{parser, "width", "Set window width", {'w', "width"}};
    args::ValueFlag<uint32_t> heightFlag{parser, "height", "Set window height", {'h', "height"}};
    args::Flag noGuiFlag{parser, "no-gui", "Disable GUI", { "no-gui"}};
    args::ValueFlag<std::string> evalJsonFlag{parser, "eval-json", "Path to transforms_test.json for batch evaluation", {"eval-json"}};
    args::ValueFlag<std::string> evalEnvmapFlag{parser, "eval-envmap", "Path to .hdr envmap for relighting evaluation", {"eval-envmap"}};
    args::ValueFlag<std::string> evalModeFlag{parser, "eval-mode", "Comma-separated eval modes: relight,normal [default: relight]", {"eval-mode"}};
    args::ValueFlag<uint32_t> evalWidthFlag{parser, "eval-width", "Render width for batch eval [default: 800]", {"eval-width"}};
    args::ValueFlag<uint32_t> evalHeightFlag{parser, "eval-height", "Render height for batch eval [default: 800]", {"eval-height"}};
    args::ValueFlag<std::string> evalPresetFlag{parser, "eval-preset", "Path to preset PNG – applies render settings (iso-depth, filter, env intensity/rotation, AO) without overriding scene/camera/envmap", {"eval-preset"}};
    args::Positional<std::string> scenePath{parser, "scene", "Path to scene file"};

    try {
        parser.ParseCLI(argc, argv);
    } catch (const args::Completion& e) {
        std::cout << e.what();
        return 0;
    }
    catch (const args::Help&) {
        std::cout << parser;
        return 0;
    }
    catch (const args::ParseError& e) {
        std::cout << e.what() << std::endl;
        std::cout << parser;
        return 1;
    }

    auto pre = env::prefix("VKGS");
    auto validationLayers = pre.register_variable<bool>("VALIDATION_LAYERS");
    auto physicalDeviceId = pre.register_variable<uint8_t>("PHYSICAL_DEVICE");
    auto immediateSwapchain = pre.register_variable<bool>("IMMEDIATE_SWAPCHAIN");
    auto envVars = pre.parse_and_validate();

    if (args::get(verboseFlag)) {
        spdlog::set_level(spdlog::level::debug);
    }

    std::string sceneFile = args::get(scenePath);

    if (!sceneFile.empty() && !std::filesystem::exists(sceneFile)) {
        spdlog::critical("File does not exist: {}", sceneFile);
        return 1;
    }

    VulkanSplatting::RendererConfiguration config{
        envVars.get_or(validationLayers, false),
        envVars.get(physicalDeviceId).has_value()
            ? std::make_optional(envVars.get(physicalDeviceId).value())
            : std::nullopt,
        envVars.get_or(immediateSwapchain, false),
        sceneFile
    };

    if (validationLayersFlag) {
        config.enableVulkanValidationLayers = args::get(validationLayersFlag);
    }

    if (physicalDeviceIdFlag) {
        config.physicalDeviceId = std::make_optional<uint8_t>(static_cast<uint8_t>(args::get(physicalDeviceIdFlag)));
    }

    if (immediateSwapchainFlag) {
        config.immediateSwapchain = args::get(immediateSwapchainFlag);
    }

    if (noGuiFlag) {
        config.enableGui = false;
    } else {
        config.enableGui = true;
    }

    if (evalJsonFlag) {
        config.evalJson = args::get(evalJsonFlag);
        config.enableGui = false;
    }
    if (evalEnvmapFlag) config.evalEnvmap = args::get(evalEnvmapFlag);
    if (evalModeFlag)   config.evalModes  = args::get(evalModeFlag);
    if (evalWidthFlag)   config.evalWidth   = args::get(evalWidthFlag);
    if (evalHeightFlag)  config.evalHeight  = args::get(evalHeightFlag);
    if (evalPresetFlag)  config.evalPreset  = args::get(evalPresetFlag);

    uint32_t width  = widthFlag  ? args::get(widthFlag)  : 1600;
    uint32_t height = heightFlag ? args::get(heightFlag) : 1000;
    if (!config.evalJson.empty()) {
        width  = config.evalWidth;
        height = config.evalHeight;
    }

    config.window = VulkanSplatting::createGlfwWindow("Vulkan Splatting", width, height, !config.evalJson.empty());

#ifndef DEBUG
    try {
#endif
    auto renderer = VulkanSplatting(config);
    renderer.start();
#ifndef DEBUG
    } catch (const std::exception& e) {
        spdlog::critical(e.what());
        std::cout << e.what() << std::endl;
        return 0;
    }
#endif
    return 0;
}
