#ifndef GUIMANAGER_H
#define GUIMANAGER_H
#include <unordered_map>
#include <vector>
#include <string>
#include <memory>

class GUIManager {
public:
    GUIManager();

    static void init();

    void buildGui();

    static void pushTextMetric(const std::string& name, float value);
    static void pushMetric(const std::string& name, float value);
    static void pushMetric(const std::unordered_map<std::string, float>& name);
    static bool wantCaptureMouse();
    static bool wantCaptureKeyboard();

    void pushCameraInfo(float x, float y, float z, float rx, float ry, float rz);
    void pushFps(float fps);

    bool mouseCapture = false;
    std::string pendingScenePath;
    bool sceneLoaded = false;
    std::string sceneName;
    uint32_t gaussianCount = 0;

    // column-major 4x4 scene model matrix (identity by default)
    float sceneMatrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // camera matrices passed from renderer each frame (pre-Vulkan-flip, OpenGL convention)
    float gizmoView[16]   = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    float gizmoProj[16]   = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    int   gizmoOp         = 0; // 0=translate, 1=rotate
    int   cameraMode      = 0; // 0=orbit, 1=fps

    bool  depthVizEnabled = false;
    float depthVizNear    = 0.1f;
    float depthVizFar     = 50.0f;

    bool  gridEnabled     = false;
    float gridSize        = 10.0f;

    bool  normalVizEnabled     = false;
    int   normalEstMode        = 0;     // 0 = cross-product, 1 = plane fit
    int   depthFilterMode      = 0;     // 0 = none, 1 = bilateral, 2 = guided
    float depthFilterSharpness = 10.0f;
    float depthFilterEpsilon   = 0.0001f;

private:
    float camPos[3]   = {};
    float camEuler[3] = {};
    float currentFps  = 0.0f;
    bool  panelOpen   = true;
};

#endif //GUIMANAGER_H
