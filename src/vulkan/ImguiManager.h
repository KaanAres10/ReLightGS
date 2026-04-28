#ifndef IMGUIMANAGER_H
#define IMGUIMANAGER_H

#include <functional>

#include "VulkanContext.h"
#include "Swapchain.h"
#include "Window.h"

struct ImDrawList;

class ImguiManager {
public:
    enum class DrawLayer {
        All,
        Background,
        Foreground
    };

    ImguiManager(std::shared_ptr<VulkanContext> context, std::shared_ptr<Swapchain> swapchain, std::shared_ptr<Window> window);

    void createCommandPool();

    void setStyle();

    void init();
    void immediateSubmit(std::function<void(VkCommandBuffer cmd)>&& function);

    void buildFrame(std::function<void(void)> imguiFunction);
    void render(vk::CommandBuffer commandBuffer, uint32_t currentImageIndex, DrawLayer layer = DrawLayer::All);
    void draw(vk::CommandBuffer commandBuffer, uint32_t currentImageIndex, std::function<void(void)> imguiFunction);

    ~ImguiManager();

private:
    std::shared_ptr<VulkanContext> context;
    std::shared_ptr<Swapchain> swapchain;
    std::shared_ptr<Window> window;
    vk::UniqueCommandPool commandPool;
    vk::UniqueCommandBuffer commandBuffer;
    vk::UniqueFence fence;
    vk::UniqueDescriptorPool descriptorPool;
    ImDrawList* backgroundDrawList = nullptr;
};



#endif //IMGUIMANAGER_H
