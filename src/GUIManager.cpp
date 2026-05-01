#include "GUIManager.h"

#include "imgui.h"
#include "implot/implot.h"
#include "ImGuizmo.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
static std::string openFileDialog()
{
    OPENFILENAMEA ofn = {};
    char szFile[MAX_PATH] = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = "Gaussian Splat Files\0*.ply\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrTitle = "Open Gaussian Splat Scene";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    return GetOpenFileNameA(&ofn) ? std::string(szFile) : std::string{};
}
#endif

struct ScrollingBuffer
{
    int maxSize;
    int offset;
    ImVector<ImVec2> data;
    explicit ScrollingBuffer(int max_size = 2000) : maxSize(max_size), offset(0)
    {
        data.reserve(maxSize);
    }
    void addPoint(float x, float y)
    {
        if (data.size() < maxSize)
            data.push_back(ImVec2(x, y));
        else
        {
            data[offset] = ImVec2(x, y);
            offset = (offset + 1) % maxSize;
        }
    }
};

static std::shared_ptr<std::unordered_map<std::string, ScrollingBuffer>> metricsMap;
static std::shared_ptr<std::unordered_map<std::string, float>> textMetricsMap;

GUIManager::GUIManager()
{
    metricsMap = std::make_shared<std::unordered_map<std::string, ScrollingBuffer>>();
    textMetricsMap = std::make_shared<std::unordered_map<std::string, float>>();
}

void GUIManager::init()
{
    ImPlot::CreateContext();
}

void GUIManager::pushCameraInfo(float x, float y, float z, float rx, float ry, float rz)
{
    camPos[0] = x;
    camPos[1] = y;
    camPos[2] = z;
    camEuler[0] = rx;
    camEuler[1] = ry;
    camEuler[2] = rz;
}

void GUIManager::pushFps(float fps)
{
    currentFps = fps;
}

float GUIManager::viewportWidth(float displayWidth) const
{
    const float reservedWidth = panelOpen ? PANEL_W : 0.0f;
    return (std::max)(1.0f, displayWidth - reservedWidth);
}

// ── helpers ──────────────────────────────────────────────────────────────────

static void sectionLabel(const char *text)
{
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.45f, 0.50f, 1.0f));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Spacing();
}

static void readonlyXYZ(const char *label, float x, float y, float z, const char *fmt = "%.2f")
{
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.10f, 0.10f, 0.11f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.60f, 0.60f, 0.65f, 1.0f));
    float vals[3] = {x, y, z};
    char buf[3][32];
    snprintf(buf[0], 32, fmt, x);
    snprintf(buf[1], 32, fmt, y);
    snprintf(buf[2], 32, fmt, z);
    float w = (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(label).x - 10.0f - 4.0f) / 3.0f;
    ImGui::Text("%s", label);
    ImGui::SameLine();
    ImGui::PushItemWidth(w);
    ImGui::InputText("##x", buf[0], 32, ImGuiInputTextFlags_ReadOnly);
    ImGui::SameLine(0, 3);
    ImGui::InputText("##y", buf[1], 32, ImGuiInputTextFlags_ReadOnly);
    ImGui::SameLine(0, 3);
    ImGui::InputText("##z", buf[2], 32, ImGuiInputTextFlags_ReadOnly);
    ImGui::PopItemWidth();
    ImGui::PopStyleColor(2);
}

static void drawOrientationAxis(ImDrawList* drawList, const glm::mat4& view, ImVec2 pos, float size)
{
    struct AxisArrow {
        glm::vec3 axis;
        ImU32 color;
        float z;
    };

    std::array<AxisArrow, 3> arrows = {{
        {glm::vec3(1, 0, 0), IM_COL32(200, 0, 0, 255), 0.0f},
        {glm::vec3(0, 1, 0), IM_COL32(0, 200, 0, 255), 0.0f},
        {glm::vec3(0, 0, 1), IM_COL32(0, 0, 200, 255), 0.0f}
    }};

    for (auto& arrow : arrows) {
        glm::vec3 v = glm::vec3(view * glm::vec4(arrow.axis, 0.0f));
        arrow.axis = v;
        arrow.z = v.z;
    }

    std::sort(arrows.begin(), arrows.end(), [](const AxisArrow& a, const AxisArrow& b) {
        return a.z < b.z;
    });

    drawList->AddCircleFilled(pos, 3.0f, IM_COL32(230, 230, 230, 255));

    for (const auto& arrow : arrows) {
        ImVec2 tip(pos.x + arrow.axis.x * size, pos.y - arrow.axis.y * size);
        drawList->AddLine(pos, tip, arrow.color, 2.0f);

        ImVec2 dir(tip.x - pos.x, tip.y - pos.y);
        float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        if (len < 1.0f) {
            continue;
        }
        dir.x /= len;
        dir.y /= len;
        ImVec2 perp(-dir.y, dir.x);
        float headLen = size * 0.24f;
        float headW = size * 0.11f;
        drawList->AddTriangleFilled(
            tip,
            ImVec2(tip.x - dir.x * headLen + perp.x * headW, tip.y - dir.y * headLen + perp.y * headW),
            ImVec2(tip.x - dir.x * headLen - perp.x * headW, tip.y - dir.y * headLen - perp.y * headW),
            arrow.color);
    }
}

static void drawWorldAxes(ImDrawList* drawList, const float* view, const float* proj,
                          float gridSize, float viewportWidth, float viewportHeight);

void GUIManager::buildSceneGridAndAxes()
{
    if (!sceneLoaded || !gridEnabled) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const float gizmoW = viewportWidth(io.DisplaySize.x);

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetRect(0.0f, 0.0f, gizmoW, io.DisplaySize.y);

    ImDrawList* bgList = ImGui::GetBackgroundDrawList();
    bgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, io.DisplaySize.y), true);

    ImGuizmo::SetDrawlist(bgList);
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    ImGuizmo::DrawGrid(gizmoView, gizmoProj, identity, gridSize);
    drawWorldAxes(bgList, gizmoView, gizmoProj, gridSize, gizmoW, io.DisplaySize.y);

    bgList->PopClipRect();
}

static void drawWorldAxes(ImDrawList* drawList, const float* view, const float* proj,
                          float gridSize, float viewportWidth, float viewportHeight)
{
    const glm::mat4 VP = glm::make_mat4(proj) * glm::make_mat4(view);

    auto projectClip = [&](const glm::vec4& clip) -> ImVec2 {
        float inv = 1.0f / clip.w;
        return ImVec2((clip.x * inv * 0.5f + 0.5f) * viewportWidth,
                      (0.5f - clip.y * inv * 0.5f) * viewportHeight);
    };

    auto drawAxis = [&](const glm::vec3& end, ImU32 color) {
        glm::vec4 a = VP * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glm::vec4 b = VP * glm::vec4(end, 1.0f);
        constexpr float minW = 0.001f;

        if (a.w <= minW && b.w <= minW) {
            return;
        }

        if (a.w <= minW || b.w <= minW) {
            float t = (minW - a.w) / (b.w - a.w);
            t = (std::max)(0.0f, (std::min)(1.0f, t));
            glm::vec4 clipped = a + (b - a) * t;
            if (a.w <= minW) {
                a = clipped;
            } else {
                b = clipped;
            }
        }

        drawList->AddLine(projectClip(a), projectClip(b), color, 2.0f);
    };

    drawAxis(glm::vec3(gridSize, 0.0f, 0.0f), IM_COL32(220, 50,  50,  230));
    drawAxis(glm::vec3(0.0f, gridSize, 0.0f), IM_COL32(50,  200, 50,  230));
    drawAxis(glm::vec3(0.0f, 0.0f, gridSize), IM_COL32(80,  120, 255, 230));
}

// ── buildGui ─────────────────────────────────────────────────────────────────

void GUIManager::buildGui()
{
    const ImGuiIO &io = ImGui::GetIO();
    const float menuH = ImGui::GetFrameHeight();

    // ── gizmo + grid overlay (fullscreen, behind all windows) ────────────────
    if (sceneLoaded)
    {
        const float gizmoW = viewportWidth(io.DisplaySize.x);
        ImGuizmo::Enable(!mouseCapture);
        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetRect(0.0f, 0.0f, gizmoW, io.DisplaySize.y);

        buildSceneGridAndAxes();

        ImDrawList* bgList = ImGui::GetForegroundDrawList();
        bgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, io.DisplaySize.y), true);

        {
            const float axisSize = 26.0f;
            ImVec2 pos(axisSize * 1.15f, io.DisplaySize.y - axisSize * 1.15f);
            drawOrientationAxis(bgList, glm::make_mat4(gizmoView), pos, axisSize);
        }

        // ── light visualization + gizmo ──────────────────────────────────────
        if (litVizEnabled)
        {
            constexpr int LIGHT_GIZMO_ID = 1;
            ImGuizmo::SetID(LIGHT_GIZMO_ID);

            const glm::mat4 VP = glm::make_mat4(gizmoProj) * glm::make_mat4(gizmoView);
            const float W = gizmoW, H = io.DisplaySize.y;
            auto project = [&](float wx, float wy, float wz) -> std::pair<ImVec2, bool> {
                glm::vec4 clip = VP * glm::vec4(wx, wy, wz, 1.0f);
                if (clip.w <= 0.0f) return {{0,0}, false};
                float inv = 1.0f / clip.w;
                return {ImVec2((clip.x * inv * 0.5f + 0.5f) * W,
                               (0.5f - clip.y * inv * 0.5f) * H), true};
            };

            const ImU32 baseCol = IM_COL32(255, 210, 80, 220);
            const ImU32 selCol  = IM_COL32(100, 180, 255, 220);
            const ImU32 col     = lightGizmoEnabled ? selCol : baseCol;

            if (lightType == 0)
            {
                // Point light: 3D wireframe sphere (3 great circles) + center dot
                const glm::vec3 lp(lightPositionWorld[0], lightPositionWorld[1], lightPositionWorld[2]);
                constexpr float R      = 0.35f;
                constexpr int   SEGS   = 32;
                constexpr float TWO_PI = 6.28318530f;

                for (int i = 0; i < SEGS; i++) {
                    float a0 = i * TWO_PI / SEGS, a1 = (i+1) * TWO_PI / SEGS;
                    float cs0 = cosf(a0)*R, sn0 = sinf(a0)*R;
                    float cs1 = cosf(a1)*R, sn1 = sinf(a1)*R;
                    // XY equator
                    auto [pa, oka] = project(lp.x+cs0, lp.y+sn0, lp.z);
                    auto [pb, okb] = project(lp.x+cs1, lp.y+sn1, lp.z);
                    if (oka && okb) bgList->AddLine(pa, pb, col, 1.5f);
                    // XZ meridian
                    auto [qa, qka] = project(lp.x+cs0, lp.y, lp.z+sn0);
                    auto [qb, qkb] = project(lp.x+cs1, lp.y, lp.z+sn1);
                    if (qka && qkb) bgList->AddLine(qa, qb, col, 1.5f);
                    // YZ meridian
                    auto [ra, rka] = project(lp.x, lp.y+cs0, lp.z+sn0);
                    auto [rb, rkb] = project(lp.x, lp.y+cs1, lp.z+sn1);
                    if (rka && rkb) bgList->AddLine(ra, rb, col, 1.5f);
                }
                auto [ctr, ctrOk] = project(lp.x, lp.y, lp.z);
                if (ctrOk) bgList->AddCircleFilled(ctr, 3.5f, col);

                if (!ImGuizmo::IsUsing())
                {
                    float lt[3] = {lightPositionWorld[0], lightPositionWorld[1], lightPositionWorld[2]};
                    float lr[3] = {}, ls[3] = {1, 1, 1};
                    ImGuizmo::RecomposeMatrixFromComponents(lt, lr, ls, lightMatrix);
                }
            }
            else
            {
                glm::vec3 dir = glm::normalize(glm::vec3(lightDirection[0], lightDirection[1], lightDirection[2]));
                glm::vec3 perp = glm::normalize(glm::cross(
                    dir, std::fabs(dir.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
                const float arrowLen = 2.0f;
                for (int i = -1; i <= 1; i++)
                {
                    glm::vec3 tail = perp * (float)i - dir * (arrowLen * 0.5f);
                    glm::vec3 head = tail + dir * arrowLen;
                    auto [ps, os] = project(tail.x, tail.y, tail.z);
                    auto [pe, oe] = project(head.x, head.y, head.z);
                    if (!os || !oe) continue;
                    bgList->AddLine(ps, pe, col, 2.0f);
                    float dx = pe.x - ps.x, dy = pe.y - ps.y;
                    float l2d = sqrtf(dx * dx + dy * dy);
                    if (l2d < 1.0f) continue;
                    dx /= l2d; dy /= l2d;
                    const float hs = 8.0f;
                    bgList->AddTriangleFilled(pe,
                        ImVec2(pe.x - dx * hs + (-dy) * hs * 0.45f, pe.y - dy * hs + dx * hs * 0.45f),
                        ImVec2(pe.x - dx * hs - (-dy) * hs * 0.45f, pe.y - dy * hs - dx * hs * 0.45f), col);
                }
                if (!ImGuizmo::IsUsing())
                {
                    glm::vec3 zA = dir;
                    glm::vec3 upV = std::fabs(zA.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                    glm::vec3 xA = glm::normalize(glm::cross(upV, zA));
                    glm::vec3 yA = glm::cross(zA, xA);
                    glm::mat4 m(1.0f);
                    m[0] = glm::vec4(xA, 0);
                    m[1] = glm::vec4(yA, 0);
                    m[2] = glm::vec4(zA, 0);
                    m[3] = glm::vec4(0, 0, 0, 1);
                    memcpy(lightMatrix, glm::value_ptr(m), sizeof(lightMatrix));
                }
            }

            if (lightGizmoEnabled)
            {
                ImGuizmo::SetID(LIGHT_GIZMO_ID);
                ImGuizmo::SetDrawlist(bgList);
                const auto lop = (lightType == 0) ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
                ImGuizmo::Manipulate(gizmoView, gizmoProj, lop, ImGuizmo::WORLD, lightMatrix);
                if (lightType == 0)
                {
                    lightPositionWorld[0] = lightMatrix[12];
                    lightPositionWorld[1] = lightMatrix[13];
                    lightPositionWorld[2] = lightMatrix[14];
                }
                else
                {
                    float dx = lightMatrix[8], dy = lightMatrix[9], dz = lightMatrix[10];
                    float len = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (len > 0.001f) {
                        lightDirection[0] = dx / len;
                        lightDirection[1] = dy / len;
                        lightDirection[2] = dz / len;
                    }
                }
            }
        }

        // ── gizmo ─────────────────────────────────────────────────────────────
        ImGuizmo::SetID(2);
        ImGuizmo::SetDrawlist(bgList);
        const auto op = (gizmoOp == 0) ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
        if (sceneGizmoEnabled)
            ImGuizmo::Manipulate(gizmoView, gizmoProj, op, ImGuizmo::WORLD, sceneMatrix);

        bgList->PopClipRect();
    }

    // ── collapse toggle strip ─────────────────────────────────────────────────
    {
        const float stripX = viewportWidth(io.DisplaySize.x) - STRIP_W;
        ImGui::SetNextWindowPos(ImVec2(stripX, menuH + 6.0f));
        ImGui::SetNextWindowSize(ImVec2(STRIP_W, 32.0f));
        ImGui::SetNextWindowBgAlpha(0.80f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 3.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1.0f, 2.0f));
        ImGui::Begin("##strip", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoDecoration);
        if (ImGui::Button(panelOpen ? ">" : "<",
                          ImVec2(STRIP_W - 2.0f, 32.0f)))
            panelOpen = !panelOpen;
        ImGui::End();
        ImGui::PopStyleVar(2);
    }

    if (!panelOpen)
    {
        if (ImGui::BeginMainMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::MenuItem("Open Gaussian File...", "Ctrl+O"))
                {
#ifdef _WIN32
                    std::string path = openFileDialog();
                    if (!path.empty())
                        pendingScenePath = path;
#endif
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
        return;
    }

    // ── right panel ──────────────────────────────────────────────────────────
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - PANEL_W, menuH));
    ImGui::SetNextWindowSize(ImVec2(PANEL_W, io.DisplaySize.y - menuH));
    ImGui::SetNextWindowBgAlpha(1.0f);

    ImGuiWindowFlags panelFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));

    if (mouseCapture)
        ImGui::BeginDisabled();

    ImGui::Begin("##panel", nullptr, panelFlags);

    // panel title
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.50f, 0.50f, 0.55f, 1.0f));
    ImGui::TextUnformatted("3DGS  VIEWER");
    ImGui::PopStyleColor();
    ImGui::Separator();

    // ── scene ────────────────────────────────────────────────────────────────
    ImGui::Spacing();
    if (!sceneLoaded)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.54f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.34f, 0.14f, 1.0f));
        if (ImGui::Button("  Open Gaussian File...  ", ImVec2(-1.0f, 36.0f)))
        {
#ifdef _WIN32
            std::string path = openFileDialog();
            if (!path.empty())
                pendingScenePath = path;
#endif
        }
        ImGui::PopStyleColor(3);
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.40f, 0.44f, 1.0f));
        ImGui::TextWrapped("No scene loaded. Open a .ply Gaussian Splat file to begin.");
        ImGui::PopStyleColor();
    }
    else
    {
        // scene name + reload button
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.75f, 0.95f, 0.75f, 1.0f));
        ImGui::TextUnformatted(sceneName.empty() ? "Scene loaded" : sceneName.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.33f, 1.0f));
        if (ImGui::SmallButton("Open..."))
        {
#ifdef _WIN32
            std::string path = openFileDialog();
            if (!path.empty())
                pendingScenePath = path;
#endif
        }
        ImGui::PopStyleColor(2);

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.20f, 0.35f, 0.55f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.46f, 0.70f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.15f, 0.28f, 0.45f, 1.0f));
        if (ImGui::Button("Auto Label Scene", ImVec2(-1.0f, 0.0f)))
        {
            autoLabelPending = true;
        }
        ImGui::PopStyleColor(3);
        ImGui::Checkbox("Show Labels", &showLabels);
    }

    // ── performance ──────────────────────────────────────────────────────────
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("PERFORMANCE"))
    {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.60f, 0.90f, 0.60f, 1.0f));
        ImGui::Text("%.0f FPS", currentFps);
        ImGui::PopStyleColor();

        if (sceneLoaded)
        {
            ImGui::Spacing();
            for (auto &[name, value] : *textMetricsMap)
            {
                ImGui::Text("%-16s %.2f", name.c_str(), value);
            }
            for (auto &[name, values] : *metricsMap)
            {
                float last = values.data.empty() ? 0.0f : values.data.back().y;
                ImGui::Text("%-16s %.2f ms", name.c_str(), last);
            }

            ImGui::Spacing();
            static float history = 10.0f;
            static ImPlotAxisFlags axFlags = ImPlotAxisFlags_AutoFit;
            if (ImPlot::BeginPlot("##gpu", ImVec2(-1, 130)))
            {
                ImPlot::SetupAxes("s", "ms", axFlags, axFlags);
                const float t = (float)ImGui::GetTime();
                ImPlot::SetupAxisLimits(ImAxis_X1, t - history, t, ImGuiCond_Always);
                ImPlot::SetupAxisLimits(ImAxis_Y1, 0, 1);
                for (auto &[name, values] : *metricsMap)
                {
                    if (!values.data.empty())
                        ImPlot::PlotLine(name.c_str(), &values.data[0].x, &values.data[0].y,
                                         values.data.size(), 0, values.offset, 2 * sizeof(float));
                }
                ImPlot::EndPlot();
            }
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##history", &history, 1.0f, 30.0f, "%.0f s history");
        }
    }

    // ── camera ───────────────────────────────────────────────────────────────
    ImGui::Spacing();
    sectionLabel("CAMERA");
    readonlyXYZ("Pos", camPos[0], camPos[1], camPos[2]);
    readonlyXYZ("Rot", camEuler[0], camEuler[1], camEuler[2], "%.1f");

    // ── scene transform ──────────────────────────────────────────────────────
    if (sceneLoaded)
    {
        ImGui::Spacing();
        sectionLabel("SCENE TRANSFORM");

        // Gizmo mode selector
        ImGui::PushStyleColor(ImGuiCol_Button,
                              gizmoOp == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        if (ImGui::Button("E (translate)##gop", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f - 2.0f, 0))) {
            gizmoOp = 0;
            sceneGizmoEnabled = true;
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 4);
        ImGui::PushStyleColor(ImGuiCol_Button,
                              gizmoOp == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        if (ImGui::Button("R (rotate)##gop", ImVec2(-1.0f, 0))) {
            gizmoOp = 1;
            sceneGizmoEnabled = true;
        }
        ImGui::PopStyleColor();

        ImGui::PushStyleColor(ImGuiCol_Button,
                              sceneGizmoEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        if (ImGui::Button(sceneGizmoEnabled ? "Scene Gizmo [ON]" : "Scene Gizmo [OFF]", ImVec2(-1.0f, 0)))
            sceneGizmoEnabled = !sceneGizmoEnabled;
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // Decompose matrix to editable components
        float t[3], r[3], s[3] = {1.0f, 1.0f, 1.0f};
        ImGuizmo::DecomposeMatrixToComponents(sceneMatrix, t, r, s);

        ImGui::Text("Position");
        ImGui::SetNextItemWidth(-1.0f);
        bool posChanged = ImGui::DragFloat3("##spos", t, 0.05f, -1e6f, 1e6f, "%.2f");

        ImGui::Spacing();
        ImGui::Text("Rotation (deg)");
        ImGui::SetNextItemWidth(-1.0f);
        bool rotChanged = ImGui::DragFloat3("##srot", r, 0.5f, -360.0f, 360.0f, "%.1f");

        ImGui::Spacing();
        ImGui::Text("Scale (uniform)");
        ImGui::SetNextItemWidth(-1.0f);
        float uniformScale = s[0];
        bool scaleChanged = ImGui::DragFloat("##sscale", &uniformScale, 0.005f, 0.001f, 100.0f, "%.3f");
        if (scaleChanged) s[0] = s[1] = s[2] = uniformScale;

        if (posChanged || rotChanged || scaleChanged)
            ImGuizmo::RecomposeMatrixFromComponents(t, r, s, sceneMatrix);

        ImGui::Spacing();
        ImGui::Text("Quick Align");
        {
            const float qaW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.33f, 1.0f));
            if (ImGui::Button("-90X##qa", ImVec2(qaW, 0.0f))) {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1,0,0));
                glm::mat4 result = rot * glm::make_mat4(sceneMatrix);
                memcpy(sceneMatrix, glm::value_ptr(result), sizeof(sceneMatrix));
            }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("+90X##qa", ImVec2(qaW, 0.0f))) {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1,0,0));
                glm::mat4 result = rot * glm::make_mat4(sceneMatrix);
                memcpy(sceneMatrix, glm::value_ptr(result), sizeof(sceneMatrix));
            }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("Flip Y##qa", ImVec2(-1.0f, 0.0f))) {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0,0,1));
                glm::mat4 result = rot * glm::make_mat4(sceneMatrix);
                memcpy(sceneMatrix, glm::value_ptr(result), sizeof(sceneMatrix));
            }
            ImGui::PopStyleColor(2);
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.33f, 1.0f));
        if (ImGui::Button("Reference View", ImVec2(-1.0f, 0.0f)))
            pendingReferenceView = true;
        if (ImGui::Button("Reset Transform", ImVec2(-1.0f, 0.0f)))
        {
            static constexpr float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            memcpy(sceneMatrix, identity, sizeof(identity));
        }
        ImGui::PopStyleColor(2);
    }

    // ── camera controls ───────────────────────────────────────────────────────
    ImGui::Spacing();
    sectionLabel("CAMERA CONTROLS");

    // Mode toggle: Orbit / FPS
    ImGui::PushStyleColor(ImGuiCol_Button,
                          cameraMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
    if (ImGui::Button("Orbit", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f - 2.0f, 0)))
        cameraMode = 0;
    ImGui::PopStyleColor();
    ImGui::SameLine(0, 4);
    ImGui::PushStyleColor(ImGuiCol_Button,
                          cameraMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
    if (ImGui::Button("FPS", ImVec2(-1.0f, 0)))
        cameraMode = 1;
    ImGui::PopStyleColor();

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.60f, 0.60f, 0.65f, 1.0f));
    ImGui::PopStyleColor();

    // ── visualization ────────────────────────────────────────────────────────
    if (sceneLoaded)
    {
        ImGui::Spacing();
        sectionLabel("VISUALIZATION");

        // depth toggle
        ImGui::PushStyleColor(ImGuiCol_Button,
                              depthVizEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                              : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
        if (ImGui::Button(depthVizEnabled ? "Depth View  [ON]" : "Depth View [OFF]",
                          ImVec2(-1.0f, 0.0f)))
        {
            depthVizEnabled = !depthVizEnabled;
            if (depthVizEnabled)
            {
                normalVizEnabled = false;
                litVizEnabled = false;
            }
        }
        ImGui::PopStyleColor(2);

        if (depthVizEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("Near");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##dvNear", &depthVizNear, 0.01f, depthVizFar - 0.01f, "%.2f");

            ImGui::Text("Far");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##dvFar", &depthVizFar, depthVizNear + 0.01f, 500.0f, "%.2f");
        }

        ImGui::Spacing();

        // normals / lit mode toggle buttons (mutually exclusive)
        {
            const float halfW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                normalVizEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
            if (ImGui::Button(normalVizEnabled ? "Normals  [ON]" : "Normals [OFF]", ImVec2(halfW, 0.0f))) {
                normalVizEnabled = !normalVizEnabled;
                if (normalVizEnabled) {
                    depthVizEnabled = false;
                    litVizEnabled = false;
                }
            }
            ImGui::PopStyleColor(2);
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                litVizEnabled ? ImVec4(0.55f, 0.35f, 0.10f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.45f, 0.15f, 1.0f));
            if (ImGui::Button(litVizEnabled ? "Lit  [ON]" : "Lit [OFF]", ImVec2(-1.0f, 0.0f))) {
                litVizEnabled = !litVizEnabled;
                if (litVizEnabled) {
                    depthVizEnabled = false;
                    normalVizEnabled = false;
                }
            }
            ImGui::PopStyleColor(2);
        }

        if (normalVizEnabled || litVizEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("Normal Method");

            // Row 1: Cross | Plane Fit
            const float halfW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  normalEstMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                     : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Cross##nm", ImVec2(halfW, 0.0f))) normalEstMode = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  normalEstMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                     : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Plane Fit##nm", ImVec2(-1.0f, 0.0f))) normalEstMode = 1;
            ImGui::PopStyleColor();

            // Row 2: RaDe Grad (only if radeDepthEnabled) | Σ⁻¹ Plane
            if (radeDepthEnabled)
            {
                const float row2W = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      normalEstMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                         : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                if (ImGui::Button("RaDe Grad##nm", ImVec2(row2W, 0.0f))) normalEstMode = 2;
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 4);
            }
            else
            {
                if (normalEstMode == 2) normalEstMode = 1;  // fallback if RaDe-GS disabled
            }
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  normalEstMode == 3 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                     : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Sigma Plane##nm", ImVec2(-1.0f, 0.0f))) normalEstMode = 3;
            ImGui::PopStyleColor();
        }

        ImGui::Spacing();

        // RaDe-GS depth toggle
        ImGui::PushStyleColor(ImGuiCol_Button,
                              radeDepthEnabled ? ImVec4(0.22f, 0.55f, 0.40f, 1.0f)
                                               : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.68f, 0.50f, 1.0f));
        if (ImGui::Button(radeDepthEnabled ? "RaDe-GS Depth  [ON]" : "RaDe-GS Depth [OFF]",
                          ImVec2(-1.0f, 0.0f)))
            radeDepthEnabled = !radeDepthEnabled;
        ImGui::PopStyleColor(2);

        // ISO-opacity depth toggle
        ImGui::PushStyleColor(ImGuiCol_Button,
                              isoDepthEnabled ? ImVec4(0.22f, 0.55f, 0.40f, 1.0f)
                                              : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.68f, 0.50f, 1.0f));
        if (ImGui::Button(isoDepthEnabled ? "ISO-Opacity Depth  [ON]" : "ISO-Opacity Depth [OFF]",
                          ImVec2(-1.0f, 0.0f)))
            isoDepthEnabled = !isoDepthEnabled;
        ImGui::PopStyleColor(2);

        if (isoDepthEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("ISO Threshold");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##isoThresh", &isoDepthThreshold, 0.0f, 1.0f, "%.2f");
        }

        if (depthVizEnabled || normalVizEnabled || litVizEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("Depth Filter");
            const float fmodeW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                depthFilterMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("None##df", ImVec2(fmodeW, 0))) depthFilterMode = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                depthFilterMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Bilateral##df", ImVec2(fmodeW, 0))) depthFilterMode = 1;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                depthFilterMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Guided##df", ImVec2(-1.0f, 0))) depthFilterMode = 2;
            ImGui::PopStyleColor();

            if (depthFilterMode == 1)
            {
                ImGui::Spacing();
                ImGui::Text("Sharpness");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##dfSharp", &depthFilterSharpness, 0.1f, 200.0f, "%.1f");
            }
            else if (depthFilterMode == 2)
            {
                ImGui::Spacing();
                ImGui::Text("Epsilon");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##dfEps", &depthFilterEpsilon, 1e-6f, 0.01f, "%.6f",
                                   ImGuiSliderFlags_Logarithmic);
            }
        }

        if (litVizEnabled)
        {
            ImGui::Spacing();
            sectionLabel("LIGHT");

            ImGui::Text("Type");
            const float typeW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                lightType == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Point##lt", ImVec2(typeW, 0.0f))) lightType = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                lightType == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Directional##lt", ImVec2(-1.0f, 0.0f))) lightType = 1;
            ImGui::PopStyleColor();

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button,
                lightGizmoEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
            if (ImGui::Button(lightGizmoEnabled ? "Light Gizmo  [ON]" : "Light Gizmo [OFF]", ImVec2(-1.0f, 0.0f)))
                lightGizmoEnabled = !lightGizmoEnabled;
            ImGui::PopStyleColor(2);

            ImGui::Spacing();
            if (lightType == 0) {
                ImGui::Text("Position");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##lpos", lightPositionWorld, 0.05f, -1000.0f, 1000.0f, "%.2f");
                ImGui::Text("Range");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##lrng", &lightRange, 0.1f, 200.0f, "%.1f");
            } else {
                ImGui::Text("Direction (ray toward scene)");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##ldir", lightDirection, 0.01f, -1.0f, 1.0f, "%.2f");
            }

            ImGui::Spacing();
            ImGui::Text("Color");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::ColorEdit3("##lcol", lightColor);

            ImGui::Spacing();
            ImGui::Text("Intensity");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##lint", &lightIntensity, 0.0f, 20.0f, "%.2f");

            ImGui::Spacing();
            sectionLabel("AMBIENT");

            ImGui::Text("Color");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::ColorEdit3("##acol", lightAmbientColor);

            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##astr", &lightAmbientStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Text("Specular");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##spec", &lightSpecularStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            sectionLabel("SHADOW");

            ImGui::Text("Bias");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##sbias", &shadowBias, 0.0f, 1.0f, "%.4f",
                               ImGuiSliderFlags_Logarithmic);
        }

        ImGui::Spacing();

        // grid + axes toggle (single button)
        ImGui::PushStyleColor(ImGuiCol_Button,
                              gridEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                          : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
        if (ImGui::Button(gridEnabled ? "Grid & Axes  [ON]" : "Grid & Axes [OFF]", ImVec2(-1.0f, 0.0f)))
            gridEnabled = !gridEnabled;
        ImGui::PopStyleColor(2);

        if (gridEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("Grid size");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##gsize", &gridSize, 1.0f, 100.0f, "%.0f");
        }
    }

    ImGui::End();

    if (mouseCapture)
        ImGui::EndDisabled();

    ImGui::PopStyleVar(2);

    // ── menu bar ─────────────────────────────────────────────────────────────
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("Open Gaussian File...", "Ctrl+O"))
            {
#ifdef _WIN32
                std::string path = openFileDialog();
                if (!path.empty())
                    pendingScenePath = path;
#endif
            }
            ImGui::EndMenu();
        }
        ImGui::EndMainMenuBar();
    }
}

// ── metric helpers ────────────────────────────────────────────────────────────

void GUIManager::pushTextMetric(const std::string &name, float value)
{
    if (!textMetricsMap->contains(name))
        textMetricsMap->insert({name, value});
    else
        textMetricsMap->at(name) = value;
}

void GUIManager::pushMetric(const std::string &name, float value)
{
    if (!metricsMap->contains(name))
        metricsMap->insert({name, ScrollingBuffer{}});
    metricsMap->at(name).addPoint((float)ImGui::GetTime(), value);
}

void GUIManager::pushMetric(const std::unordered_map<std::string, float> &map)
{
    for (auto &[n, v] : map)
        pushMetric(n, v);
}

bool GUIManager::wantCaptureMouse() { return ImGui::GetIO().WantCaptureMouse || ImGuizmo::IsOver() || ImGuizmo::IsUsingAny(); }
bool GUIManager::wantCaptureKeyboard() { return ImGui::GetIO().WantCaptureKeyboard; }
