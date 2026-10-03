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
static std::string openFileDialog(const char *filter = "Scene Files\0*.ply;*.png\0Gaussian Splat Files\0*.ply\0Captured Scene Images\0*.png\0All Files\0*.*\0",
                                  const char *title = "Open Scene")
{
    OPENFILENAMEA ofn = {};
    char szFile[MAX_PATH] = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    return GetOpenFileNameA(&ofn) ? std::string(szFile) : std::string{};
}

static std::string openCameraJsonDialog()
{
    return openFileDialog("Camera JSON Files\0*.json\0All Files\0*.*\0", "Load Camera JSON");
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
    if (cameraPosePending)
        return;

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

static void materialTestMenuItem(int &materialPreviewMode)
{
    const bool active = materialPreviewMode != 0;
    if (active)
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.20f, 1.0f));

    if (ImGui::MenuItem(active ? "Material Test [ON]" : "Material Test"))
        materialPreviewMode = active ? 0 : 1;

    if (active)
        ImGui::PopStyleColor();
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

static void drawOrientationAxis(ImDrawList *drawList, const glm::mat4 &view, ImVec2 pos, float size)
{
    struct AxisArrow
    {
        glm::vec3 axis;
        ImU32 color;
        float z;
    };

    std::array<AxisArrow, 3> arrows = {{{glm::vec3(1, 0, 0), IM_COL32(200, 0, 0, 255), 0.0f},
                                        {glm::vec3(0, 1, 0), IM_COL32(0, 200, 0, 255), 0.0f},
                                        {glm::vec3(0, 0, 1), IM_COL32(0, 0, 200, 255), 0.0f}}};

    for (auto &arrow : arrows)
    {
        glm::vec3 v = glm::vec3(view * glm::vec4(arrow.axis, 0.0f));
        arrow.axis = v;
        arrow.z = v.z;
    }

    std::sort(arrows.begin(), arrows.end(), [](const AxisArrow &a, const AxisArrow &b)
              { return a.z < b.z; });

    drawList->AddCircleFilled(pos, 3.0f, IM_COL32(230, 230, 230, 255));

    for (const auto &arrow : arrows)
    {
        ImVec2 tip(pos.x + arrow.axis.x * size, pos.y - arrow.axis.y * size);
        drawList->AddLine(pos, tip, arrow.color, 2.0f);

        ImVec2 dir(tip.x - pos.x, tip.y - pos.y);
        float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        if (len < 1.0f)
        {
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

static void drawWorldAxes(ImDrawList *drawList, const float *view, const float *proj,
                          float gridSize, float viewportWidth, float viewportHeight);

void GUIManager::buildSceneGridAndAxes()
{
    if (!sceneLoaded)
        return;

    const ImGuiIO &io = ImGui::GetIO();
    const float gizmoW = viewportWidth(io.DisplaySize.x);
    const float dispW  = io.DisplaySize.x;
    const float dispH  = io.DisplaySize.y;

    ImDrawList *bgList = ImGui::GetBackgroundDrawList();

    // Grid and axes — only when gridEnabled, clipped to viewport.
    if (gridEnabled)
    {
        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetRect(0.0f, 0.0f, gizmoW, dispH);

        bgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, dispH), true);

        ImGuizmo::SetDrawlist(bgList);
        static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        ImGuizmo::DrawGrid(gizmoView, gizmoProj, identity, gridSize);
        if (!captureFramePending && !captureFrameInProgress)
            drawWorldAxes(bgList, gizmoView, gizmoProj, gridSize, gizmoW, dispH);

        bgList->PopClipRect();
    }

    // AO probe grid overlay — uses background draw list so it renders before Gaussians.
    if (aoProbeViz && aoBaked && aoBakedGridResActual >= 2)
    {
        // Probe positions are model-space; include sceneMatrix so VP projects them correctly.
        const glm::mat4 M  = glm::make_mat4(sceneMatrix);
        const glm::mat4 V  = glm::make_mat4(gizmoView);
        const glm::mat4 P  = glm::make_mat4(gizmoProj);
        const glm::mat4 VP = P * V * M;

        glm::vec3 cam(aoBakedCameraPos[0], aoBakedCameraPos[1], aoBakedCameraPos[2]);
        glm::vec3 aMin(aoBakedAabbMin[0], aoBakedAabbMin[1], aoBakedAabbMin[2]);
        glm::vec3 aMax(aoBakedAabbMax[0], aoBakedAabbMax[1], aoBakedAabbMax[2]);
        float kc = aoBakedConcentration;
        int gRes = aoBakedGridResActual;

        auto expAxis = [](int idx, int N, float k) -> float {
            float u = 2.0f * float(idx) / float(N - 1) - 1.0f;
            if (std::abs(k) < 1e-4f) return u;
            float expKm1 = std::exp(k) - 1.0f;
            return std::copysign((std::exp(std::abs(u) * k) - 1.0f) / expKm1, u);
        };

        auto probeAxisPos = [&](int idx, int N, float camAxis, float amin, float amax) -> float {
            float u = expAxis(idx, N, kc);
            float ext = (u < 0.0f) ? (camAxis - amin) : (amax - camAxis);
            return camAxis + u * ext;
        };

        // Clip rect covers the full window so probes near the viewport edge don't get
        // culled by the panel boundary. x-axis is mapped to gizmoW because the projection
        // matrix was built for the render extent (gizmoW × dispH), not the full display.
        ImDrawList *fgList = ImGui::GetForegroundDrawList();
        fgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, dispH), true);

        // Collect visible probes, sort back-to-front so nearer spheres paint on top.
        struct ProbeSorted { float clipW; float sx, sy, dotR; int probeIdx; };
        std::vector<ProbeSorted> sorted;
        sorted.reserve(gRes * gRes * gRes);

        for (int iz = 0; iz < gRes; iz++) {
            for (int iy = 0; iy < gRes; iy++) {
                for (int ix = 0; ix < gRes; ix++) {
                    glm::vec3 pos(
                        probeAxisPos(ix, gRes, cam.x, aMin.x, aMax.x),
                        probeAxisPos(iy, gRes, cam.y, aMin.y, aMax.y),
                        probeAxisPos(iz, gRes, cam.z, aMin.z, aMax.z));
                    glm::vec4 clip = VP * glm::vec4(pos, 1.0f);
                    if (clip.w <= 0.001f) continue;

                    float inv  = 1.0f / clip.w;
                    float sx   = (clip.x * inv * 0.5f + 0.5f) * gizmoW;
                    float sy   = (0.5f - clip.y * inv * 0.5f) * dispH;
                    float dotR = std::clamp(aoProbeVizRadius / clip.w * gizmoW, 4.0f, 80.0f);

                    if (sx < -dotR || sx > gizmoW + dotR) continue;
                    if (sy < -dotR || sy > dispH + dotR) continue;

                    int probeIdx = iz * gRes * gRes + iy * gRes + ix;
                    sorted.push_back({clip.w, sx, sy, dotR, probeIdx});
                }
            }
        }

        std::sort(sorted.begin(), sorted.end(),
                  [](const ProbeSorted& a, const ProbeSorted& b){ return a.clipW > b.clipW; });

        // Atlas layout: PROBE_ATLAS_TILES tiles per row, each PROBE_TILE_SZ px.
        constexpr int ATLAS_TILES = 64;
        constexpr int TILE_SZ     = 32;
        constexpr float INV_ATLAS = 1.0f / (float)(ATLAS_TILES * TILE_SZ); // = 1/2048

        for (const auto& p : sorted) {
            if (!probeAtlasTexId) continue;
            int tileCol = p.probeIdx % ATLAS_TILES;
            int tileRow = p.probeIdx / ATLAS_TILES;
            float u0 = tileCol * TILE_SZ * INV_ATLAS;
            float v0 = tileRow * TILE_SZ * INV_ATLAS;
            float u1 = u0 + TILE_SZ * INV_ATLAS;
            float v1 = v0 + TILE_SZ * INV_ATLAS;
            fgList->AddImage((ImTextureID)probeAtlasTexId,
                             ImVec2(p.sx - p.dotR, p.sy - p.dotR),
                             ImVec2(p.sx + p.dotR, p.sy + p.dotR),
                             ImVec2(u0, v0), ImVec2(u1, v1),
                             IM_COL32(255, 255, 255, 235));
        }

        fgList->PopClipRect();
    }

    // AutoLabeler COLMAP-style camera path / frustum debug overlay
    if (autoLabelDebugViz && !autoLabelCaptures.empty())
    {
        const glm::mat4 V  = glm::make_mat4(gizmoView);
        const glm::mat4 P  = glm::make_mat4(gizmoProj);
        const glm::mat4 VP = P * V; // camera positions are world-space

        auto projectPt = [&](glm::vec3 wp) -> std::pair<bool, ImVec2>
        {
            glm::vec4 clip = VP * glm::vec4(wp, 1.0f);
            if (clip.w < 0.001f)
                return {false, {}};
            float inv = 1.0f / clip.w;
            return {true, ImVec2((clip.x * inv * 0.5f + 0.5f) * gizmoW,
                                 (0.5f - clip.y * inv * 0.5f) * dispH)};
        };

        // Catmull-Rom spline point
        auto catmullRom = [](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, float t) -> glm::vec3
        {
            float t2 = t * t, t3 = t2 * t;
            return 0.5f * (2.0f * p1
                         + (-p0 + p2) * t
                         + (2.0f*p0 - 5.0f*p1 + 4.0f*p2 - p3) * t2
                         + (-p0 + 3.0f*p1 - 3.0f*p2 + p3) * t3);
        };

        // Dashed polyline across a list of screen-space points (phase-continuous)
        auto drawDashedPolyline = [&](ImDrawList *dl, const std::vector<ImVec2> &pts,
                                      ImU32 col, float thick, float dashPx, float gapPx)
        {
            float phase = 0.0f;
            bool  on    = true;
            for (int i = 1; i < (int)pts.size(); i++)
            {
                ImVec2 a = pts[i - 1], b = pts[i];
                float dx = b.x - a.x, dy = b.y - a.y;
                float segLen = std::sqrt(dx * dx + dy * dy);
                if (segLen < 0.1f)
                    continue;
                float nx = dx / segLen, ny = dy / segLen;
                float pos = 0.0f;
                while (pos < segLen)
                {
                    float step = (on ? dashPx : gapPx) - phase;
                    float end  = pos + step;
                    if (end >= segLen)
                    {
                        if (on)
                            dl->AddLine(ImVec2(a.x + nx * pos, a.y + ny * pos),
                                        ImVec2(a.x + nx * segLen, a.y + ny * segLen), col, thick);
                        phase += segLen - pos;
                        pos = segLen;
                    }
                    else
                    {
                        if (on)
                            dl->AddLine(ImVec2(a.x + nx * pos, a.y + ny * pos),
                                        ImVec2(a.x + nx * end, a.y + ny * end), col, thick);
                        pos   = end;
                        phase = 0.0f;
                        on    = !on;
                    }
                }
            }
        };

        // Build frustum corners for one camera in world space
        auto frustumCorners = [&](const AutoLabelCapture &c, float scale)
            -> std::array<glm::vec3, 5> // [apex, TL, TR, BR, BL]
        {
            glm::vec3 pos(c.position[0], c.position[1], c.position[2]);
            glm::vec3 tgt(c.target[0],   c.target[1],   c.target[2]);
            glm::vec3 fwd = tgt - pos;
            float dist = glm::length(fwd);
            if (dist < 1e-5f)
                return {pos, pos, pos, pos, pos};
            fwd /= dist;

            float d = dist * scale;
            glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
            if (std::abs(glm::dot(fwd, worldUp)) > 0.98f)
                worldUp = glm::vec3(1.0f, 0.0f, 0.0f);
            glm::vec3 right = glm::normalize(glm::cross(fwd, worldUp));
            glm::vec3 up    = glm::cross(right, fwd);

            float half = d * 0.55f;
            glm::vec3 ctr = pos + fwd * d;
            return {pos,
                    ctr + up * half - right * half, // TL
                    ctr + up * half + right * half, // TR
                    ctr - up * half + right * half, // BR
                    ctr - up * half - right * half};// BL
        };

        ImDrawList *fgList = ImGui::GetForegroundDrawList();
        fgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, dispH), true);

        // ── Catmull-Rom smooth path ───────────────────────────────────────────
        {
            const int  N         = (int)autoLabelCaptures.size();
            const int  steps     = 8; // spline samples per segment
            std::vector<ImVec2> screenPts;
            screenPts.reserve(N * steps);

            auto capPos = [&](int idx) -> glm::vec3
            {
                idx = std::clamp(idx, 0, N - 1);
                return {autoLabelCaptures[idx].position[0],
                        autoLabelCaptures[idx].position[1],
                        autoLabelCaptures[idx].position[2]};
            };

            for (int i = 0; i < N - 1; i++)
            {
                glm::vec3 p0 = capPos(i - 1), p1 = capPos(i),
                          p2 = capPos(i + 1), p3 = capPos(i + 2);
                for (int s = 0; s <= steps; s++)
                {
                    float t  = s / float(steps);
                    auto [ok, sc] = projectPt(catmullRom(p0, p1, p2, p3, t));
                    if (ok)
                        screenPts.push_back(sc);
                }
            }

            if (screenPts.size() >= 2)
                drawDashedPolyline(fgList, screenPts,
                                   IM_COL32(0, 0, 0, 255), 5.0f, 11.0f, 7.0f);
        }

        // ── frustum pyramids ──────────────────────────────────────────────────
        ImFont *labelFont  = ImGui::GetFont();
        const float labelSz = 26.0f;

        for (int i = 0; i < (int)autoLabelCaptures.size(); i++)
        {
            const auto &c   = autoLabelCaptures[i];
            bool selected   = (i == autoLabelDebugSelected);

            ImU32 col;
            if (selected)
                col = IM_COL32(255, 230, 40, 255);
            else if (c.numGaussians == 0)
                col = IM_COL32(160, 160, 160, 180);
            else
                col = IM_COL32(255, 60, 60, 255);

            float thick   = selected ? 3.0f : 2.5f;
            auto  corners = frustumCorners(c, autoLabelFrustumScale);

            std::array<std::pair<bool, ImVec2>, 5> ss;
            for (int k = 0; k < 5; k++)
                ss[k] = projectPt(corners[k]);

            auto line = [&](int a, int b)
            {
                if (ss[a].first && ss[b].first)
                    fgList->AddLine(ss[a].second, ss[b].second, col, thick);
            };

            line(0, 1); line(0, 2); line(0, 3); line(0, 4); // apex → corners
            line(1, 2); line(2, 3); line(3, 4); line(4, 1); // base rect

            if (ss[0].first)
            {
                char lbl[8];
                snprintf(lbl, sizeof(lbl), "%d", i);
                ImVec2 tp(ss[0].second.x + 7.0f, ss[0].second.y - 14.0f);
                // thick black outline: draw at 8 surrounding offsets
                ImU32 shadow = IM_COL32(0, 0, 0, 255);
                for (int ox = -3; ox <= 3; ox += 3)
                    for (int oy = -3; oy <= 3; oy += 3)
                        if (ox != 0 || oy != 0)
                            fgList->AddText(labelFont, labelSz,
                                            ImVec2(tp.x + ox, tp.y + oy), shadow, lbl);
                // main text
                ImU32 txtCol = selected ? IM_COL32(255, 240, 60, 255)
                                        : IM_COL32(255, 255, 255, 255);
                fgList->AddText(labelFont, labelSz, tp, txtCol, lbl);
            }
        }

        fgList->PopClipRect();
    }
}

static void drawWorldAxes(ImDrawList *drawList, const float *view, const float *proj,
                          float gridSize, float viewportWidth, float viewportHeight)
{
    const glm::mat4 VP = glm::make_mat4(proj) * glm::make_mat4(view);

    auto projectClip = [&](const glm::vec4 &clip) -> ImVec2
    {
        float inv = 1.0f / clip.w;
        return ImVec2((clip.x * inv * 0.5f + 0.5f) * viewportWidth,
                      (0.5f - clip.y * inv * 0.5f) * viewportHeight);
    };

    auto drawAxis = [&](const glm::vec3 &end, ImU32 color)
    {
        glm::vec4 a = VP * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glm::vec4 b = VP * glm::vec4(end, 1.0f);
        constexpr float minW = 0.001f;

        if (a.w <= minW && b.w <= minW)
        {
            return;
        }

        if (a.w <= minW || b.w <= minW)
        {
            float t = (minW - a.w) / (b.w - a.w);
            t = (std::max)(0.0f, (std::min)(1.0f, t));
            glm::vec4 clipped = a + (b - a) * t;
            if (a.w <= minW)
            {
                a = clipped;
            }
            else
            {
                b = clipped;
            }
        }

        drawList->AddLine(projectClip(a), projectClip(b), color, 2.0f);
    };

    drawAxis(glm::vec3(gridSize, 0.0f, 0.0f), IM_COL32(220, 50, 50, 230));
    drawAxis(glm::vec3(0.0f, gridSize, 0.0f), IM_COL32(50, 200, 50, 230));
    drawAxis(glm::vec3(0.0f, 0.0f, gridSize), IM_COL32(80, 120, 255, 230));
}

// ── Material Test class property helpers (match AutoLabeler.cpp + material_test.comp) ──

static float mlClassRoughness(int id)
{
    switch (id)
    {
    case 1:
        return 0.80f;
    case 2:
        return 0.65f;
    case 3:
        return 0.90f;
    case 4:
        return 0.95f;
    case 5:
        return 0.95f;
    case 6:
        return 0.85f;
    case 7:
        return 0.25f;
    case 8:
        return 0.90f;
    case 9:
        return 0.70f;
    case 10:
        return 0.85f;
    case 11:
        return 0.90f;
    case 12:
        return 0.30f;
    case 13:
        return 0.95f;
    case 15:
        return 1.00f;
    case 16:
        return 0.90f;
    case 17:
        return 0.80f;
    case 18:
        return 0.95f;
    case 19:
        return 0.05f;
    case 20:
        return 0.02f;
    case 21:
        return 0.75f;
    case 23:
        return 0.08f;
    case 24:
        return 0.60f;
    case 26:
        return 0.20f;
    case 27:
        return 0.01f;
    case 29:
        return 0.50f;
    case 30:
        return 0.90f;
    case 32:
        return 0.80f;
    case 33:
        return 0.10f;
    case 34:
        return 0.40f;
    case 35:
        return 0.85f;
    case 36:
        return 0.98f;
    case 37:
        return 0.75f;
    case 38:
        return 1.00f;
    case 39:
        return 0.95f;
    case 41:
        return 0.98f;
    case 43:
        return 0.85f;
    case 44:
        return 0.15f;
    case 46:
        return 0.15f;
    case 47:
        return 0.85f;
    case 48:
        return 0.03f;
    case 49:
        return 0.30f;
    case 50:
        return 0.30f;
    case 51:
        return 0.88f;
    case 52:
        return 0.55f;
    case 53:
        return 0.92f;
    case 56:
        return 0.92f;
    default:
        return 0.70f;
    }
}

static float mlClassMetallic(int id)
{
    switch (id)
    {
    case 26:
        return 1.00f;
    case 27:
        return 0.95f;
    default:
        return 0.00f;
    }
}

static float mlClassDiffuse(int id)
{
    switch (id)
    {
    case 1:
        return 0.72f;
    case 2:
        return 0.70f;
    case 3:
        return 0.75f;
    case 4:
        return 0.80f;
    case 5:
        return 0.85f;
    case 6:
        return 0.80f;
    case 7:
        return 0.65f;
    case 8:
        return 0.60f;
    case 9:
        return 0.70f;
    case 10:
        return 0.75f;
    case 11:
        return 0.80f;
    case 12:
        return 0.65f;
    case 13:
        return 0.85f;
    case 15:
        return 0.90f;
    case 16:
        return 0.80f;
    case 17:
        return 0.75f;
    case 18:
        return 0.85f;
    case 19:
        return 0.35f;
    case 20:
        return 0.25f;
    case 21:
        return 0.75f;
    case 23:
        return 0.55f;
    case 24:
        return 0.72f;
    case 26:
        return 0.35f;
    case 27:
        return 0.10f;
    case 29:
        return 0.82f;
    case 30:
        return 0.85f;
    case 32:
        return 0.80f;
    case 33:
        return 0.30f;
    case 34:
        return 0.65f;
    case 35:
        return 0.70f;
    case 36:
        return 0.80f;
    case 37:
        return 0.75f;
    case 38:
        return 0.50f;
    case 39:
        return 0.90f;
    case 41:
        return 0.72f;
    case 43:
        return 0.75f;
    case 44:
        return 0.60f;
    case 46:
        return 0.65f;
    case 47:
        return 0.82f;
    case 48:
        return 0.20f;
    case 49:
        return 0.60f;
    case 50:
        return 0.82f;
    case 51:
        return 0.78f;
    case 52:
        return 0.78f;
    case 53:
        return 0.75f;
    case 56:
        return 0.55f;
    default:
        return 0.70f;
    }
}

static float mlClassSpecular(int id)
{
    switch (id)
    {
    case 1:
        return 0.05f;
    case 2:
        return 0.08f;
    case 3:
        return 0.05f;
    case 4:
        return 0.02f;
    case 5:
        return 0.02f;
    case 6:
        return 0.05f;
    case 7:
        return 0.45f;
    case 8:
        return 0.05f;
    case 9:
        return 0.15f;
    case 10:
        return 0.08f;
    case 11:
        return 0.03f;
    case 12:
        return 0.30f;
    case 13:
        return 0.03f;
    case 15:
        return 0.00f;
    case 16:
        return 0.04f;
    case 17:
        return 0.10f;
    case 18:
        return 0.02f;
    case 19:
        return 0.85f;
    case 20:
        return 0.90f;
    case 21:
        return 0.05f;
    case 23:
        return 0.70f;
    case 24:
        return 0.15f;
    case 26:
        return 0.95f;
    case 27:
        return 0.99f;
    case 29:
        return 0.10f;
    case 30:
        return 0.04f;
    case 32:
        return 0.10f;
    case 33:
        return 0.80f;
    case 34:
        return 0.35f;
    case 35:
        return 0.08f;
    case 36:
        return 0.04f;
    case 37:
        return 0.07f;
    case 38:
        return 0.00f;
    case 39:
        return 0.05f;
    case 41:
        return 0.03f;
    case 43:
        return 0.08f;
    case 44:
        return 0.40f;
    case 46:
        return 0.45f;
    case 47:
        return 0.05f;
    case 48:
        return 0.88f;
    case 49:
        return 0.50f;
    case 50:
        return 0.20f;
    case 51:
        return 0.06f;
    case 52:
        return 0.10f;
    case 53:
        return 0.04f;
    case 56:
        return 0.05f;
    default:
        return 0.15f;
    }
}

// Colour pipeline, exposure and output tonemap. Switching the pipeline makes the Renderer
// rebuild (or load from cache) the IBL maps for that mode on the next frame.
void GUIManager::colorPipelineControls(const char *idSuffix)
{
    char id[64];
    ImGui::Spacing();
    ImGui::Text("Colour Pipeline");
    ImGui::SetNextItemWidth(-1.0f);
    snprintf(id, sizeof(id), "##colpipe%s", idSuffix);
    ImGui::Combo(id, &colorPipeline, "LDR (legacy)\0Linear HDR\0");
    if (colorPipeline != 1)
        return;

    ImGui::Text("Exposure");
    ImGui::SetNextItemWidth(-1.0f);
    snprintf(id, sizeof(id), "##exposure%s", idSuffix);
    ImGui::DragFloat(id, &exposure, 0.02f, 0.0f, 64.0f, "%.2f");

    ImGui::Text("Output Tonemap");
    ImGui::SetNextItemWidth(-1.0f);
    snprintf(id, sizeof(id), "##tonemap%s", idSuffix);
    ImGui::Combo(id, &outputTonemap, "Clip (eval protocol)\0ACES filmic\0");

    // Material model (glTF metallic-roughness): observed colour is the diffuse reflectance.
    bool dw = hdrDiffuseWeight != 0, f0 = hdrMeasuredF0 != 0, dt = hdrDiffuseTransmission != 0;
    snprintf(id, sizeof(id), "Label diffuse weight##dw%s", idSuffix);
    if (ImGui::Checkbox(id, &dw)) hdrDiffuseWeight = dw ? 1 : 0;
    snprintf(id, sizeof(id), "Measured F0 per label##f0%s", idSuffix);
    if (ImGui::Checkbox(id, &f0)) hdrMeasuredF0 = f0 ? 1 : 0;
    snprintf(id, sizeof(id), "Diffuse transmission (foliage)##dt%s", idSuffix);
    if (ImGui::Checkbox(id, &dt)) hdrDiffuseTransmission = dt ? 1 : 0;
}

// ── buildGui ─────────────────────────────────────────────────────────────────

void GUIManager::buildGui()
{
    const ImGuiIO &io = ImGui::GetIO();
    const float menuH = ImGui::GetFrameHeight();

    // ── gizmo + grid overlay (fullscreen, behind all windows) ────────────────
    if (sceneLoaded || materialPreviewMode != 0)
    {
        const float gizmoW = viewportWidth(io.DisplaySize.x);
        ImGuizmo::Enable(!mouseCapture);
        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetRect(0.0f, 0.0f, gizmoW, io.DisplaySize.y);

        if (sceneLoaded)
            buildSceneGridAndAxes();

        ImDrawList *bgList = ImGui::GetForegroundDrawList();
        bgList->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(gizmoW, io.DisplaySize.y), true);

        if (!captureFramePending && !captureFrameInProgress)
        {
            const float axisSize = 26.0f;
            ImVec2 pos(axisSize * 1.15f, io.DisplaySize.y - axisSize * 1.15f);
            drawOrientationAxis(bgList, glm::make_mat4(gizmoView), pos, axisSize);
        }

        // ── light visualization + gizmo ──────────────────────────────────────
        if ((litVizEnabled && sceneLoaded) || materialPreviewMode != 0)
        {
            constexpr int LIGHT_GIZMO_ID = 1;
            ImGuizmo::SetID(LIGHT_GIZMO_ID);

            const glm::mat4 VP = glm::make_mat4(gizmoProj) * glm::make_mat4(gizmoView);
            const float W = gizmoW, H = io.DisplaySize.y;
            auto project = [&](float wx, float wy, float wz) -> std::pair<ImVec2, bool>
            {
                glm::vec4 clip = VP * glm::vec4(wx, wy, wz, 1.0f);
                if (clip.w <= 0.0f)
                    return {{0, 0}, false};
                float inv = 1.0f / clip.w;
                return {ImVec2((clip.x * inv * 0.5f + 0.5f) * W,
                               (0.5f - clip.y * inv * 0.5f) * H),
                        true};
            };

            const ImU32 selCol = IM_COL32(100, 180, 255, 220);  // selected light
            const ImU32 dimCol = IM_COL32(255, 210, 80, 110);   // non-selected lights

            // Draws a single light's wireframe (no gizmo/matrix side effects).
            auto drawLightWire = [&](int type, const glm::vec3 &lp, const glm::vec3 &dirN,
                                     float range, float spotInner, float spotOuter,
                                     ImU32 c, ImU32 cInner)
            {
                constexpr int SEGS = 32;
                constexpr float TWO_PI = 6.28318530f;
                if (type == 0)
                {
                    // Point light: 3D wireframe sphere (3 great circles) + center dot
                    constexpr float R = 0.35f;
                    for (int i = 0; i < SEGS; i++)
                    {
                        float a0 = i * TWO_PI / SEGS, a1 = (i + 1) * TWO_PI / SEGS;
                        float cs0 = cosf(a0) * R, sn0 = sinf(a0) * R;
                        float cs1 = cosf(a1) * R, sn1 = sinf(a1) * R;
                        auto [pa, oka] = project(lp.x + cs0, lp.y + sn0, lp.z);
                        auto [pb, okb] = project(lp.x + cs1, lp.y + sn1, lp.z);
                        if (oka && okb) bgList->AddLine(pa, pb, c, 1.5f);
                        auto [qa, qka] = project(lp.x + cs0, lp.y, lp.z + sn0);
                        auto [qb, qkb] = project(lp.x + cs1, lp.y, lp.z + sn1);
                        if (qka && qkb) bgList->AddLine(qa, qb, c, 1.5f);
                        auto [ra, rka] = project(lp.x, lp.y + cs0, lp.z + sn0);
                        auto [rb, rkb] = project(lp.x, lp.y + cs1, lp.z + sn1);
                        if (rka && rkb) bgList->AddLine(ra, rb, c, 1.5f);
                    }
                    auto [ctr, ctrOk] = project(lp.x, lp.y, lp.z);
                    if (ctrOk) bgList->AddCircleFilled(ctr, 3.5f, c);
                }
                else if (type == 2)
                {
                    // Spot light: cone visual (apex + outer/inner ring + spokes)
                    glm::vec3 dir = glm::normalize(dirN);
                    glm::vec3 side = glm::normalize(glm::cross(
                        std::fabs(dir.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0), dir));
                    glm::vec3 up3 = glm::cross(dir, side);
                    const float coneLen  = glm::clamp(range * 0.4f, 0.5f, 3.0f);
                    const float outerRad = coneLen * std::tan(glm::radians(spotOuter));
                    const float innerRad = coneLen * std::tan(glm::radians(spotInner));
                    const glm::vec3 coneBase = lp + dir * coneLen;
                    for (int i = 0; i < SEGS; i++)
                    {
                        float a0 = i * TWO_PI / SEGS, a1 = (i + 1) * TWO_PI / SEGS;
                        glm::vec3 p0 = coneBase + side * cosf(a0) * outerRad + up3 * sinf(a0) * outerRad;
                        glm::vec3 p1 = coneBase + side * cosf(a1) * outerRad + up3 * sinf(a1) * outerRad;
                        auto [pa, oka] = project(p0.x, p0.y, p0.z);
                        auto [pb, okb] = project(p1.x, p1.y, p1.z);
                        if (oka && okb) bgList->AddLine(pa, pb, c, 1.5f);
                    }
                    for (int i = 0; i < SEGS; i++)
                    {
                        float a0 = i * TWO_PI / SEGS, a1 = (i + 1) * TWO_PI / SEGS;
                        glm::vec3 p0 = coneBase + side * cosf(a0) * innerRad + up3 * sinf(a0) * innerRad;
                        glm::vec3 p1 = coneBase + side * cosf(a1) * innerRad + up3 * sinf(a1) * innerRad;
                        auto [pa, oka] = project(p0.x, p0.y, p0.z);
                        auto [pb, okb] = project(p1.x, p1.y, p1.z);
                        if (oka && okb) bgList->AddLine(pa, pb, cInner, 1.0f);
                    }
                    for (int i = 0; i < 4; i++)
                    {
                        float a = i * TWO_PI / 4.0f;
                        glm::vec3 rim = coneBase + side * cosf(a) * outerRad + up3 * sinf(a) * outerRad;
                        auto [pa, oka] = project(lp.x, lp.y, lp.z);
                        auto [pb, okb] = project(rim.x, rim.y, rim.z);
                        if (oka && okb) bgList->AddLine(pa, pb, c, 1.5f);
                    }
                    auto [ctr, ctrOk] = project(lp.x, lp.y, lp.z);
                    if (ctrOk) bgList->AddCircleFilled(ctr, 3.5f, c);
                }
                else
                {
                    // Directional light: arrow visual (anchored near the light position)
                    glm::vec3 dir = glm::normalize(dirN);
                    glm::vec3 perp = glm::normalize(glm::cross(
                        dir, std::fabs(dir.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
                    const float arrowLen = 2.0f;
                    for (int i = -1; i <= 1; i++)
                    {
                        glm::vec3 tail = lp + perp * (float)i - dir * (arrowLen * 0.5f);
                        glm::vec3 head = tail + dir * arrowLen;
                        auto [ps, os] = project(tail.x, tail.y, tail.z);
                        auto [pe, oe] = project(head.x, head.y, head.z);
                        if (!os || !oe) continue;
                        bgList->AddLine(ps, pe, c, 2.0f);
                        float dx = pe.x - ps.x, dy = pe.y - ps.y;
                        float l2d = sqrtf(dx * dx + dy * dy);
                        if (l2d < 1.0f) continue;
                        dx /= l2d; dy /= l2d;
                        const float hs = 8.0f;
                        bgList->AddTriangleFilled(pe,
                            ImVec2(pe.x - dx * hs + (-dy) * hs * 0.45f, pe.y - dy * hs + dx * hs * 0.45f),
                            ImVec2(pe.x - dx * hs - (-dy) * hs * 0.45f, pe.y - dy * hs - dx * hs * 0.45f), c);
                    }
                }
            };

            // Alternative visualization: a point_light.png billboard tinted by the
            // light's color, instead of the wireframe shapes.
            const bool useIcon = lightIconMode && lightIconTexId != nullptr;
            auto colorTint = [](const float c[3], int alpha) -> ImU32 {
                return IM_COL32(int(glm::clamp(c[0], 0.0f, 1.0f) * 255.0f),
                                int(glm::clamp(c[1], 0.0f, 1.0f) * 255.0f),
                                int(glm::clamp(c[2], 0.0f, 1.0f) * 255.0f), alpha);
            };
            // Camera basis (world space) from the view matrix (column-major): the
            // first/second rows of the rotation are the camera right / up vectors.
            const glm::vec3 camRight = glm::normalize(glm::vec3(gizmoView[0], gizmoView[4], gizmoView[8]));
            const glm::vec3 camUp    = glm::normalize(glm::vec3(gizmoView[1], gizmoView[5], gizmoView[9]));

            // A camera-facing quad sized in WORLD units, so it scales with perspective
            // (3D feel) instead of being a fixed-size 2D overlay.
            auto drawLightIcon = [&](const glm::vec3 &pos, ImU32 tint, float worldR, bool selected)
            {
                const glm::vec3 r = camRight * worldR;
                const glm::vec3 u = camUp * worldR;
                auto [pTL, okTL] = project(pos.x - r.x + u.x, pos.y - r.y + u.y, pos.z - r.z + u.z);
                auto [pTR, okTR] = project(pos.x + r.x + u.x, pos.y + r.y + u.y, pos.z + r.z + u.z);
                auto [pBR, okBR] = project(pos.x + r.x - u.x, pos.y + r.y - u.y, pos.z + r.z - u.z);
                auto [pBL, okBL] = project(pos.x - r.x - u.x, pos.y - r.y - u.y, pos.z - r.z - u.z);
                if (!(okTL && okTR && okBR && okBL)) return;
                bgList->AddImageQuad((ImTextureID)lightIconTexId, pTL, pTR, pBR, pBL,
                                     ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), tint);
                if (selected)
                {
                    auto [pc, okc] = project(pos.x, pos.y, pos.z);
                    if (okc)
                    {
                        float dx = pTR.x - pTL.x, dy = pTR.y - pTL.y;
                        float radPx = 0.5f * sqrtf(dx * dx + dy * dy);
                        bgList->AddCircle(pc, radPx + 4.0f, selCol, 0, 2.0f);
                    }
                }
            };

            // The Light Gizmo toggle is a master switch: when off, hide both the
            // debug wireframes (sphere/cone/arrow) and the manipulation gizmo.
            if (lightGizmoEnabled)
            {
                // Draw all non-selected enabled lights dimmed (skip in Material Lab,
                // which previews a single light via the scalar mirror only).
                if (litVizEnabled && sceneLoaded)
                {
                    for (int li = 0; li < static_cast<int>(lights.size()); li++)
                    {
                        if (li == selectedLight || !lights[li].enabled) continue;
                        const Light &L = lights[li];
                        glm::vec3 lpos(L.position[0], L.position[1], L.position[2]);
                        if (useIcon)
                            drawLightIcon(lpos, colorTint(L.color, 200), 0.42f, false);
                        else
                            drawLightWire(L.type, lpos,
                                          glm::vec3(L.direction[0], L.direction[1], L.direction[2]),
                                          L.range, L.spotInnerAngle, L.spotOuterAngle, dimCol, dimCol);
                    }
                }

                // Selected light (scalar mirror) — drawn highlighted, drives the gizmo.
                // Only shown/active when a light is actually selected (selectedLight >= 0).
                if (selectedLight >= 0)
                {
                const glm::vec3 lp(lightPositionWorld[0], lightPositionWorld[1], lightPositionWorld[2]);
                const glm::vec3 dir(lightDirection[0], lightDirection[1], lightDirection[2]);
                if (useIcon)
                    drawLightIcon(lp, colorTint(lightColor, 255), 0.55f, true);
                else
                    drawLightWire(lightType, lp, dir, lightRange, spotInnerAngle, spotOuterAngle,
                                  selCol, IM_COL32(255, 210, 80, 110));
                } // selectedLight >= 0

                // Rebuild the gizmo matrix from the selected light when the gizmo is idle.
                if (selectedLight >= 0 && !ImGuizmo::IsUsing())
                {
                    const glm::vec3 _lp(lightPositionWorld[0], lightPositionWorld[1], lightPositionWorld[2]);
                    const glm::vec3 _dir(lightDirection[0], lightDirection[1], lightDirection[2]);
                    if (lightType == 0)
                    {
                        float lt[3] = {lightPositionWorld[0], lightPositionWorld[1], lightPositionWorld[2]};
                        float lr[3] = {}, ls[3] = {1, 1, 1};
                        ImGuizmo::RecomposeMatrixFromComponents(lt, lr, ls, lightMatrix);
                    }
                    else
                    {
                        glm::vec3 zA = glm::normalize(_dir);
                        glm::vec3 upV = std::fabs(zA.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                        glm::vec3 xA = glm::normalize(glm::cross(upV, zA));
                        glm::vec3 yA = glm::cross(zA, xA);
                        glm::mat4 m(1.0f);
                        m[0] = glm::vec4(xA, 0);
                        m[1] = glm::vec4(yA, 0);
                        m[2] = glm::vec4(zA, 0);
                        m[3] = (lightType == 2) ? glm::vec4(_lp, 1) : glm::vec4(0, 0, 0, 1);
                        memcpy(lightMatrix, glm::value_ptr(m), sizeof(lightMatrix));
                    }
                }

                // Manipulation gizmo — only when a light is selected.
                if (selectedLight >= 0)
                {
                ImGuizmo::SetID(LIGHT_GIZMO_ID);
                ImGuizmo::SetDrawlist(bgList);
                ImGuizmo::OPERATION lop;
                if (lightType == 1)       lop = ImGuizmo::ROTATE;
                else if (lightType == 2)  lop = ImGuizmo::TRANSLATE;
                else                      lop = ImGuizmo::TRANSLATE;
                ImGuizmo::Manipulate(gizmoView, gizmoProj, lop, ImGuizmo::WORLD, lightMatrix);
                if (lightType == 0 || lightType == 2)
                {
                    lightPositionWorld[0] = lightMatrix[12];
                    lightPositionWorld[1] = lightMatrix[13];
                    lightPositionWorld[2] = lightMatrix[14];
                }
                else
                {
                    float dx = lightMatrix[8], dy = lightMatrix[9], dz = lightMatrix[10];
                    float len = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (len > 0.001f)
                    {
                        lightDirection[0] = dx / len;
                        lightDirection[1] = dy / len;
                        lightDirection[2] = dz / len;
                    }
                }
                } // selectedLight >= 0 (gizmo)
            }
        }

        // ── gizmo ─────────────────────────────────────────────────────────────
        if (sceneLoaded)
        {
            ImGuizmo::SetID(2);
            ImGuizmo::SetDrawlist(bgList);
            const auto op = (gizmoOp == 0) ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
            if (sceneGizmoEnabled)
                ImGuizmo::Manipulate(gizmoView, gizmoProj, op, ImGuizmo::WORLD, sceneMatrix);
        }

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
                if (ImGui::MenuItem("Open Scene...", "Ctrl+O"))
                {
#ifdef _WIN32
                    std::string path = openFileDialog();
                    if (!path.empty())
                        pendingScenePath = path;
#endif
                }
                ImGui::EndMenu();
            }
            materialTestMenuItem(materialPreviewMode);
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
        if (ImGui::Button("  Open Scene...  ", ImVec2(-1.0f, 36.0f)))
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
        ImGui::TextWrapped("No scene loaded. Open a .ply scene or captured .png image to begin.");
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
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.34f, 0.14f, 0.14f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.48f, 0.20f, 0.20f, 1.0f));
        if (ImGui::SmallButton("Close"))
            pendingCloseScene = true;
        ImGui::PopStyleColor(2);

        ImGui::Spacing();
        {
            const char* labelViewItems[] = {"24", "40", "80", "120", "160", "240", "320"};
            const int   labelViewValues[] = {24, 40, 80, 120, 160, 240, 320};
            int labelViewIndex = 0;
            if      (autoLabelViewCount >= 320) labelViewIndex = 6;
            else if (autoLabelViewCount >= 240) labelViewIndex = 5;
            else if (autoLabelViewCount >= 160) labelViewIndex = 4;
            else if (autoLabelViewCount >= 120) labelViewIndex = 3;
            else if (autoLabelViewCount >= 80)  labelViewIndex = 2;
            else if (autoLabelViewCount >= 40)  labelViewIndex = 1;
            ImGui::Text("Capture Views");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo("##autoLabelViews", &labelViewIndex, labelViewItems, IM_ARRAYSIZE(labelViewItems)))
                autoLabelViewCount = labelViewValues[labelViewIndex];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("First 40 views use the current orbit sweep. Extra views are AABB-fitted overview captures. Higher counts improve coverage but take longer.");
        }
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.35f, 0.55f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.46f, 0.70f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.15f, 0.28f, 0.45f, 1.0f));
        if (ImGui::Button("Auto Label Scene", ImVec2(-1.0f, 0.0f)))
        {
            autoLabelPending = true;
        }
        ImGui::PopStyleColor(3);
        ImGui::Checkbox("Show Labels", &showLabels);
        ImGui::Checkbox("Override Fallback Material", &showUndefinedMaterial);
        if (showUndefinedMaterial) {
            float colW = (ImGui::GetContentRegionAvail().x - 8.0f) / 2.0f;
            ImGui::SetNextItemWidth(colW); ImGui::SliderFloat("##undef_diff", &undefinedDiffuse,   0.0f, 1.0f, "Dif%.2f"); ImGui::SameLine();
            ImGui::SetNextItemWidth(colW); ImGui::SliderFloat("##undef_spec", &undefinedSpecular,  0.0f, 1.0f, "Spc%.2f");
            ImGui::SetNextItemWidth(colW); ImGui::SliderFloat("##undef_roug", &undefinedRoughness, 0.0f, 1.0f, "Rgh%.2f"); ImGui::SameLine();
            ImGui::SetNextItemWidth(colW); ImGui::SliderFloat("##undef_meta", &undefinedMetallic,  0.0f, 1.0f, "Met%.2f");
        }

        if (!autoLabelCaptures.empty())
        {
            ImGui::Checkbox("Capture Debug Viz", &autoLabelDebugViz);
            if (autoLabelDebugViz)
            {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(72.0f);
                ImGui::SliderFloat("##frustScale", &autoLabelFrustumScale, 0.02f, 0.60f, "sz%.2f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Frustum display size (fraction of cam→target distance)");

                {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.09f, 0.09f, 0.11f, 1.0f));
                ImGui::BeginChild("##autolabel_debug", ImVec2(-1.0f, 130.0f), true,
                                  ImGuiWindowFlags_HorizontalScrollbar);

                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.55f, 0.65f, 1.0f));
                ImGui::TextUnformatted("#   Position (xyz)              Splats  Labels");
                ImGui::PopStyleColor();
                ImGui::Separator();

                for (int i = 0; i < (int)autoLabelCaptures.size(); i++)
                {
                    const auto &c = autoLabelCaptures[i];
                    bool selected = (autoLabelDebugSelected == i);

                    if (selected)
                        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.35f, 0.30f, 0.10f, 1.0f));

                    char line[128];
                    if (c.numGaussians == 0)
                        snprintf(line, sizeof(line), "%-3d  skipped (0 splats)", i);
                    else if (c.numLabels >= 0)
                        snprintf(line, sizeof(line), "%-3d  %7.3f %7.3f %7.3f   %6u  %d",
                                 i, c.position[0], c.position[1], c.position[2],
                                 c.numGaussians, c.numLabels);
                    else
                        snprintf(line, sizeof(line), "%-3d  %7.3f %7.3f %7.3f   %6u  --",
                                 i, c.position[0], c.position[1], c.position[2],
                                 c.numGaussians);

                    if (ImGui::Selectable(line, selected, 0, ImVec2(0.0f, 0.0f)))
                        autoLabelDebugSelected = selected ? -1 : i;

                    if (selected)
                        ImGui::PopStyleColor();
                }

                ImGui::EndChild();
                ImGui::PopStyleColor();

                if (autoLabelDebugSelected >= 0 && autoLabelDebugSelected < (int)autoLabelCaptures.size())
                {
                    const auto &sel = autoLabelCaptures[autoLabelDebugSelected];
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.80f, 0.40f, 1.0f));
                    ImGui::Text("Frame %d  pos(%.3f, %.3f, %.3f)  tgt(%.3f, %.3f, %.3f)",
                                sel.index,
                                sel.position[0], sel.position[1], sel.position[2],
                                sel.target[0],   sel.target[1],   sel.target[2]);
                    ImGui::PopStyleColor();
                }
                } // inner table block
            }
        }
    }

    ImGui::Spacing();
    const bool captureBusy = captureFramePending || captureFrameInProgress;
    if (captureBusy)
        ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.34f, 0.46f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.46f, 0.62f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.13f, 0.26f, 0.36f, 1.0f));
    if (ImGui::Button("Capture", ImVec2(-1.0f, 0.0f)))
    {
        captureFramePending = true;
        captureFrameStatus = "Capturing...";
    }
    ImGui::PopStyleColor(3);
    if (captureBusy)
        ImGui::EndDisabled();
    if (!captureFrameStatus.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.50f, 0.60f, 0.66f, 1.0f));
        ImGui::TextWrapped("%s", captureFrameStatus.c_str());
        ImGui::PopStyleColor();
    }

    // ── material test ────────────────────────────────────────────────────────
    ImGui::Spacing();
    const bool materialPreviewActive = materialPreviewMode != 0;
    if (materialPreviewActive)
    {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.45f, 0.28f, 0.06f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.55f, 0.35f, 0.08f, 1.0f));
    }

    // Keep the header's stored open state synced with the render mode, so menu/button exits stay closed.
    ImGui::SetNextItemOpen(materialPreviewActive, ImGuiCond_Always);
    const bool mlOpen = ImGui::CollapsingHeader(
        materialPreviewActive ? "MATERIAL TEST  [ACTIVE]###MATLAB" : "MATERIAL TEST###MATLAB");
    if (materialPreviewActive)
        ImGui::PopStyleColor(2);

    if (mlOpen && !materialPreviewActive)
        materialPreviewMode = 1;
    else if (!mlOpen && materialPreviewActive)
        materialPreviewMode = 0;

    if (materialPreviewMode != 0)
    {
        // Active — show full controls
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.20f, 1.0f));
        ImGui::TextUnformatted("Material Test  [ACTIVE]");
        ImGui::PopStyleColor();
        ImGui::Spacing();

        // Auto-populate on mode or material change
        static int prevMlMode = 0;
        static int prevMlMat = 26;
        bool mlModeChanged = (prevMlMode != materialPreviewMode);
        bool mlMatChanged = (prevMlMat != previewMaterialId);
        if (mlModeChanged || (materialPreviewMode == 4 && mlMatChanged))
        {
            if (materialPreviewMode == 2)
            {
                previewMetallicOvr = 0.0f;
            }
            else if (materialPreviewMode == 3)
            {
                previewRoughnessOvr = 0.30f;
            }
            else if (materialPreviewMode == 4)
            {
                previewRoughnessOvr = mlClassRoughness(previewMaterialId);
                previewMetallicOvr = mlClassMetallic(previewMaterialId);
                previewDiffuseOvr = mlClassDiffuse(previewMaterialId);
                previewSpecularOvr = mlClassSpecular(previewMaterialId);
            }
        }
        prevMlMode = materialPreviewMode;
        prevMlMat = previewMaterialId;

        // Mode selector
        ImGui::Text("Mode");
        const float modeW = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.25f;
        auto modeBtn = [&](const char *label, int id)
        {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  materialPreviewMode == id ? ImVec4(0.55f, 0.35f, 0.08f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.68f, 0.45f, 0.12f, 1.0f));
            if (ImGui::Button(label, ImVec2(modeW, 0)))
                materialPreviewMode = id;
            ImGui::PopStyleColor(2);
        };
        modeBtn("All##ml", 1);
        ImGui::SameLine(0, 4);
        modeBtn("Rough##ml", 2);
        ImGui::SameLine(0, 4);
        modeBtn("Metal##ml", 3);
        ImGui::SameLine(0, 4);
        modeBtn("Single##ml", 4);

        // Mode description
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.50f, 0.50f, 0.55f, 1.0f));
        if (materialPreviewMode == 1)
            ImGui::TextUnformatted("All 46 DMS material classes (7x7 grid)");
        else if (materialPreviewMode == 2)
            ImGui::TextUnformatted("Roughness 0->1, neutral dielectric gray");
        else if (materialPreviewMode == 3)
            ImGui::TextUnformatted("Metallic 0->1, neutral gray material");
        else if (materialPreviewMode == 4)
            ImGui::TextUnformatted("Single material, adjustable properties");
        ImGui::PopStyleColor();

        // Material selector — only for mode 4 (sweep modes are material-independent)
        if (materialPreviewMode == 4)
        {
            static const struct
            {
                uint32_t id;
                const char *name;
            } DMS_CLASSES[] = {
                {1u, "Animal Skin"}, {2u, "Bone/Teeth/Horn"}, {3u, "Brickwork"}, {4u, "Cardboard"}, {5u, "Carpet/Rug"}, {6u, "Ceiling Tile"}, {7u, "Ceramic"}, {8u, "Chalkboard"}, {9u, "Clutter"}, {10u, "Concrete"}, {11u, "Cork"}, {12u, "Engineered Stone"}, {13u, "Fabric/Cloth"}, {15u, "Fire"}, {16u, "Foliage"}, {17u, "Food"}, {18u, "Fur"}, {19u, "Gemstone"}, {20u, "Glass"}, {21u, "Hair"}, {23u, "Ice"}, {24u, "Leather"}, {26u, "Metal"}, {27u, "Mirror"}, {29u, "Paint/Plaster"}, {30u, "Paper"}, {32u, "Photo/Painting"}, {33u, "Plastic, Clear"}, {34u, "Plastic, Opaque"}, {35u, "Rubber/Latex"}, {36u, "Sand"}, {37u, "Skin/Lips"}, {38u, "Sky"}, {39u, "Snow"}, {41u, "Soil/Mud"}, {43u, "Stone, Natural"}, {44u, "Stone, Polished"}, {46u, "Tile"}, {47u, "Wallpaper"}, {48u, "Water"}, {49u, "Wax"}, {50u, "Whiteboard"}, {51u, "Wicker"}, {52u, "Wood"}, {53u, "Wood (Tree)"}, {56u, "Asphalt"}};
            static const int DMS_COUNT = 46;

            ImGui::Spacing();
            ImGui::Text("Material");
            int selIdx = 0;
            for (int i = 0; i < DMS_COUNT; i++)
                if (DMS_CLASSES[i].id == static_cast<uint32_t>(previewMaterialId))
                {
                    selIdx = i;
                    break;
                }
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##mlmat", DMS_CLASSES[selIdx].name))
            {
                for (int i = 0; i < DMS_COUNT; i++)
                {
                    bool sel = (DMS_CLASSES[i].id == static_cast<uint32_t>(previewMaterialId));
                    if (ImGui::Selectable(DMS_CLASSES[i].name, sel))
                        previewMaterialId = static_cast<int>(DMS_CLASSES[i].id);
                    if (sel)
                        ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }

        // Roughness — shown for mode 3 (pin) and mode 4 (editable with class default)
        if (materialPreviewMode == 3 || materialPreviewMode == 4)
        {
            ImGui::Spacing();
            if (materialPreviewMode == 3)
                ImGui::Text("Roughness (pinned)");
            else
                ImGui::Text("Roughness");
            ImGui::SetNextItemWidth(materialPreviewMode == 4 ? ImGui::GetContentRegionAvail().x - 90.0f : -1.0f);
            ImGui::SliderFloat("##mlrough", &previewRoughnessOvr, 0.0f, 1.0f, "%.2f");
            if (materialPreviewMode == 4)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Class Def##rr"))
                    previewRoughnessOvr = mlClassRoughness(previewMaterialId);
            }
        }

        // Metallic — shown for mode 2 (pin) and mode 4 (editable with class default)
        if (materialPreviewMode == 2 || materialPreviewMode == 4)
        {
            ImGui::Spacing();
            if (materialPreviewMode == 2)
                ImGui::Text("Metallic (pinned)");
            else
                ImGui::Text("Metallic");
            ImGui::SetNextItemWidth(materialPreviewMode == 4 ? ImGui::GetContentRegionAvail().x - 90.0f : -1.0f);
            ImGui::SliderFloat("##mlmetal", &previewMetallicOvr, 0.0f, 1.0f, "%.2f");
            if (materialPreviewMode == 4)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Class Def##rm"))
                    previewMetallicOvr = mlClassMetallic(previewMaterialId);
            }
        }

        // Diffuse + Specular — mode 4 only
        if (materialPreviewMode == 4)
        {
            ImGui::Spacing();
            ImGui::Text("Diffuse");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 90.0f);
            ImGui::SliderFloat("##mldiff", &previewDiffuseOvr, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            if (ImGui::SmallButton("Class Def##rd"))
                previewDiffuseOvr = mlClassDiffuse(previewMaterialId);

            ImGui::Spacing();
            ImGui::Text("Specular F0");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 90.0f);
            ImGui::SliderFloat("##mlspec", &previewSpecularOvr, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            if (ImGui::SmallButton("Class Def##rs"))
                previewSpecularOvr = mlClassSpecular(previewMaterialId);
        }

        // ── Light controls ─────────────────────────────────────────────────
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("LIGHT##ml", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::Checkbox("Analytic Light##mlena", &mlAnalyticLightEnabled);

            if (!mlAnalyticLightEnabled)
                ImGui::BeginDisabled();

            const float thirdW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::Text("Type");
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  lightType == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Point##mlt", ImVec2(thirdW, 0)))
                lightType = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  lightType == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Spot##mlt", ImVec2(thirdW, 0)))
                lightType = 2;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  lightType == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Directional##mlt", ImVec2(-1.0f, 0)))
                lightType = 1;
            ImGui::PopStyleColor();

            ImGui::Spacing();
            if (lightType == 0)
            {
                ImGui::Text("Position");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##mlpos", lightPositionWorld, 0.05f, -1000.0f, 1000.0f, "%.2f");
                ImGui::Text("Range");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##mlrng", &lightRange, 0.1f, 200.0f, "%.1f");
            }
            else if (lightType == 2)
            {
                ImGui::Text("Position");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##mlspos", lightPositionWorld, 0.05f, -1000.0f, 1000.0f, "%.2f");
                ImGui::Text("Direction (toward scene)");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##mlsdir", lightDirection, 0.01f, -1.0f, 1.0f, "%.2f");
                ImGui::Text("Range");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##mlsrng", &lightRange, 0.1f, 200.0f, "%.1f");
                ImGui::Text("Inner Angle");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##mlsina", &spotInnerAngle, 1.0f, 89.0f, "%.1f deg");
                ImGui::Text("Outer Angle");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##mlsoua", &spotOuterAngle, 1.0f, 90.0f, "%.1f deg");
                if (spotInnerAngle > spotOuterAngle) spotInnerAngle = spotOuterAngle;
            }
            else
            {
                ImGui::Text("Direction (toward scene)");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat3("##mldir", lightDirection, 0.01f, -1.0f, 1.0f, "%.2f");
            }

            ImGui::Spacing();
            ImGui::Text("Color");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::ColorEdit3("##mllcol", lightColor);
            ImGui::Text("Intensity");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mllint", &lightIntensity, 0.0f, 20.0f, "%.2f");

            if (!mlAnalyticLightEnabled)
                ImGui::EndDisabled();

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.45f, 0.50f, 1.0f));
            ImGui::TextUnformatted("AMBIENT");
            ImGui::PopStyleColor();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::Text("Color");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::ColorEdit3("##mlacol", lightAmbientColor);
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mlastr", &lightAmbientStrength, 0.0f, 2.0f, "%.2f");
        }

        // ── Environment Map / IBL ───────────────────────────────────────────
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("ENV MAP / IBL##ml", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::Spacing();
            const float halfW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                envMapEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
            if (ImGui::Button(envMapEnabled ? "IBL  [ON]##ml" : "IBL [OFF]##ml", ImVec2(halfW, 0.0f)))
                envMapEnabled = !envMapEnabled;
            ImGui::PopStyleColor(2);
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                envMapSkyboxEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
            if (ImGui::Button(envMapSkyboxEnabled ? "Skybox  [ON]##ml" : "Skybox [OFF]##ml", ImVec2(-1.0f, 0.0f)))
                envMapSkyboxEnabled = !envMapSkyboxEnabled;
            ImGui::PopStyleColor(2);

            ImGui::Spacing();
            ImGui::Text("HDR File");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f);
            ImGui::InputText("##mlenvpath", envMapPath, sizeof(envMapPath),
                             ImGuiInputTextFlags_ReadOnly);
            ImGui::SameLine(0, 4);
#ifdef _WIN32
            if (ImGui::Button("Open...##mlenv", ImVec2(-1.0f, 0.0f)))
            {
                std::string p = openFileDialog(
                    "HDR Files\0*.hdr\0All Files\0*.*\0", "Open HDR Environment Map");
                if (!p.empty())
                {
                    strncpy(envMapPath, p.c_str(), sizeof(envMapPath) - 1);
                    envMapPath[sizeof(envMapPath) - 1] = '\0';
                    pendingEnvMapPath = p;
                }
            }
#endif

            ImGui::Spacing();
            ImGui::Text("Intensity");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::DragFloat("##mlenvint", &envMapIntensity, 0.05f, 0.0f, 100.0f, "%.2f");

            colorPipelineControls("ml");

            ImGui::Spacing();
            ImGui::Text("Rotation");
            float colW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::SetNextItemWidth(colW);
            ImGui::DragFloat("##mlenvrotX", &mlEnvMapRotationX, 1.0f, -360.0f, 360.0f, "X%.0f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(colW);
            ImGui::DragFloat("##mlenvrotY", &mlEnvMapRotationY, 1.0f, -360.0f, 360.0f, "Y%.0f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(colW);
            ImGui::DragFloat("##mlenvrotZ", &mlEnvMapRotationZ, 1.0f, -360.0f, 360.0f, "Z%.0f");
            ImGui::Spacing();
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.45f, 0.18f, 0.18f, 1.0f));
        if (ImGui::Button("Exit Material Test", ImVec2(-1.0f, 0.0f)))
            materialPreviewMode = 0;
        ImGui::PopStyleColor(2);
        ImGui::Spacing();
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
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.45f, 0.50f, 1.0f));
    ImGui::TextUnformatted("CAMERA");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::SmallButton("Load Camera..."))
    {
#ifdef _WIN32
        std::string path = openCameraJsonDialog();
        if (!path.empty())
            pendingCameraJsonPath = path;
#endif
    }
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::Text("Position");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputFloat3("##campos", camPos, "%.3f"))
    {
        memcpy(pendingCameraPos, camPos, sizeof(pendingCameraPos));
        memcpy(pendingCameraEuler, camEuler, sizeof(pendingCameraEuler));
        cameraPosePending = true;
    }

    ImGui::Spacing();
    ImGui::Text("Rotation (deg)");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputFloat3("##camrot", camEuler, "%.2f"))
    {
        memcpy(pendingCameraPos, camPos, sizeof(pendingCameraPos));
        memcpy(pendingCameraEuler, camEuler, sizeof(pendingCameraEuler));
        cameraPosePending = true;
    }

    // ── scene transform ──────────────────────────────────────────────────────
    if (sceneLoaded)
    {
        ImGui::Spacing();
        sectionLabel("SCENE TRANSFORM");

        // Gizmo mode selector
        ImGui::PushStyleColor(ImGuiCol_Button,
                              gizmoOp == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        if (ImGui::Button("E (translate)##gop", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f - 2.0f, 0)))
        {
            gizmoOp = 0;
            sceneGizmoEnabled = true;
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0, 4);
        ImGui::PushStyleColor(ImGuiCol_Button,
                              gizmoOp == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
        if (ImGui::Button("R (rotate)##gop", ImVec2(-1.0f, 0)))
        {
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
        if (scaleChanged)
            s[0] = s[1] = s[2] = uniformScale;

        if (posChanged || rotChanged || scaleChanged)
            ImGuizmo::RecomposeMatrixFromComponents(t, r, s, sceneMatrix);

        ImGui::Spacing();
        ImGui::Text("Quick Align");
        {
            const float qaW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.22f, 0.24f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.30f, 0.33f, 1.0f));
            if (ImGui::Button("-90X##qa", ImVec2(qaW, 0.0f)))
            {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1, 0, 0));
                glm::mat4 result = rot * glm::make_mat4(sceneMatrix);
                memcpy(sceneMatrix, glm::value_ptr(result), sizeof(sceneMatrix));
            }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("+90X##qa", ImVec2(qaW, 0.0f)))
            {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(1, 0, 0));
                glm::mat4 result = rot * glm::make_mat4(sceneMatrix);
                memcpy(sceneMatrix, glm::value_ptr(result), sizeof(sceneMatrix));
            }
            ImGui::SameLine(0, 4);
            if (ImGui::Button("Flip Y##qa", ImVec2(-1.0f, 0.0f)))
            {
                glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0, 0, 1));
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

        ImGui::Spacing();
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
            if (ImGui::Button(normalVizEnabled ? "Normals  [ON]" : "Normals [OFF]", ImVec2(halfW, 0.0f)))
            {
                normalVizEnabled = !normalVizEnabled;
                if (normalVizEnabled)
                {
                    depthVizEnabled = false;
                    litVizEnabled = false;
                }
            }
            ImGui::PopStyleColor(2);
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  litVizEnabled ? ImVec4(0.55f, 0.35f, 0.10f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.45f, 0.15f, 1.0f));
            if (ImGui::Button(litVizEnabled ? "Lit  [ON]" : "Lit [OFF]", ImVec2(-1.0f, 0.0f)))
            {
                litVizEnabled = !litVizEnabled;
                if (litVizEnabled)
                {
                    depthVizEnabled = false;
                    normalVizEnabled = false;
                    normalEstMode = 3; // Sigma Plane
                    isoDepthEnabled = true;
                    shadowUpdateMode = 1; // Cached
                    shadowDepthMode = 2;  // Iso-Opacity
                    shadowIsoThreshold = 0.2f;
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
            if (ImGui::Button("Cross##nm", ImVec2(halfW, 0.0f)))
                normalEstMode = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  normalEstMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                     : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Plane Fit##nm", ImVec2(-1.0f, 0.0f)))
                normalEstMode = 1;
            ImGui::PopStyleColor();

            // Row 2: RaDe Grad (only if radeDepthEnabled) | Σ⁻¹ Plane
            if (radeDepthEnabled)
            {
                const float row2W = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      normalEstMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                         : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                if (ImGui::Button("RaDe Grad##nm", ImVec2(row2W, 0.0f)))
                    normalEstMode = 2;
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 4);
            }
            else
            {
                if (normalEstMode == 2)
                    normalEstMode = 1; // fallback if RaDe-GS disabled
            }
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  normalEstMode == 3 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                     : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Sigma Plane##nm", ImVec2(-1.0f, 0.0f)))
                normalEstMode = 3;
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

        // SH band visualization
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("SH Bands"))
        {
            bool l0 = (shDegreesMask & 1u) != 0u;
            bool l1 = (shDegreesMask & 2u) != 0u;
            bool l2 = (shDegreesMask & 4u) != 0u;
            bool l3 = (shDegreesMask & 8u) != 0u;
            if (ImGui::Checkbox("L0  (DC)##sh", &l0))
                shDegreesMask = (shDegreesMask & ~1u) | (l0 ? 1u : 0u);
            ImGui::SameLine(0, 12);
            if (ImGui::Checkbox("L1  (Linear)##sh", &l1))
                shDegreesMask = (shDegreesMask & ~2u) | (l1 ? 2u : 0u);
            if (ImGui::Checkbox("L2  (Quadratic)##sh", &l2))
                shDegreesMask = (shDegreesMask & ~4u) | (l2 ? 4u : 0u);
            ImGui::SameLine(0, 12);
            if (ImGui::Checkbox("L3  (Cubic)##sh", &l3))
                shDegreesMask = (shDegreesMask & ~8u) | (l3 ? 8u : 0u);
            const float btnW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
            if (ImGui::Button("All##sh", ImVec2(btnW, 0)))
                shDegreesMask = 0xFu;
            ImGui::SameLine(0, 4);
            if (ImGui::Button("None##sh", ImVec2(-1.0f, 0)))
                shDegreesMask = 0u;
        }

        if (depthVizEnabled || normalVizEnabled || litVizEnabled)
        {
            ImGui::Spacing();
            ImGui::Text("Depth Filter");
            const float fmodeW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  depthFilterMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("None##df", ImVec2(fmodeW, 0)))
                depthFilterMode = 0;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  depthFilterMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Bilateral##df", ImVec2(fmodeW, 0)))
                depthFilterMode = 1;
            ImGui::PopStyleColor();
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  depthFilterMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
            if (ImGui::Button("Guided##df", ImVec2(-1.0f, 0)))
                depthFilterMode = 2;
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
            if (ImGui::CollapsingHeader("LIGHT"))
            {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button,
                    directLightEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                if (ImGui::Button(directLightEnabled ? "Direct Light  [ON]" : "Direct Light [OFF]", ImVec2(-1.0f, 0.0f)))
                    directLightEnabled = !directLightEnabled;
                ImGui::PopStyleColor(2);

                // ── light list (select / add / remove) ───────────────────────
                ImGui::Spacing();
                ImGui::Text("Lights (%d/%d)", static_cast<int>(lights.size()), MAX_LIGHTS);
                auto typeName = [](int t) { return t == 0 ? "Point" : (t == 1 ? "Directional" : "Spot"); };
                ImGui::BeginChild("##lightlist", ImVec2(-1.0f, 96.0f), true);
                for (int li = 0; li < static_cast<int>(lights.size()); li++)
                {
                    ImGui::PushID(li);
                    bool en = lights[li].enabled;
                    if (ImGui::Checkbox("##en", &en))
                        lights[li].enabled = en;
                    ImGui::SameLine();
                    char rowLabel[64];
                    snprintf(rowLabel, sizeof(rowLabel), "%d: %s%s", li + 1, typeName(lights[li].type),
                             lights[li].castsShadow ? "  [S]" : "");
                    if (ImGui::Selectable(rowLabel, selectedLight == li))
                    {
                        if (selectedLight == li)
                        {
                            syncScalarsToSelected();
                            selectedLight = -1;          // deselect: no gizmo
                        }
                        else
                        {
                            syncScalarsToSelected();
                            selectedLight = li;
                            syncSelectedToScalars();
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::EndChild();

                const float lbW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
                ImGui::BeginDisabled(static_cast<int>(lights.size()) >= MAX_LIGHTS);
                if (ImGui::Button("+ Add##addlight", ImVec2(lbW, 0.0f)))
                {
                    syncScalarsToSelected();
                    // Clone the selected light if one is selected, otherwise clone the first.
                    int src = (selectedLight >= 0) ? selectedLight : 0;
                    Light nl = lights[src];
                    nl.position[0] += 1.0f;             // offset so it's visible
                    lights.push_back(nl);
                    selectedLight = static_cast<int>(lights.size()) - 1;
                    syncSelectedToScalars();
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0, 4);
                ImGui::BeginDisabled(lights.size() <= 1 || selectedLight < 0);
                if (ImGui::Button("Remove##rmlight", ImVec2(-1.0f, 0.0f)))
                {
                    lights.erase(lights.begin() + selectedLight);
                    selectedLight = -1;   // deselect after remove
                }
                ImGui::EndDisabled();

                ImGui::Spacing();
                ImGui::Text("Type");
                const float typeW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      lightType == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                if (ImGui::Button("Point##lt", ImVec2(typeW, 0.0f)))
                    lightType = 0;
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 4);
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      lightType == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                if (ImGui::Button("Spot##lt", ImVec2(typeW, 0.0f)))
                    lightType = 2;
                ImGui::PopStyleColor();
                ImGui::SameLine(0, 4);
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      lightType == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                if (ImGui::Button("Directional##lt", ImVec2(-1.0f, 0.0f)))
                    lightType = 1;
                ImGui::PopStyleColor();

                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      lightGizmoEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                if (ImGui::Button(lightGizmoEnabled ? "Light Gizmo  [ON]" : "Light Gizmo [OFF]", ImVec2(-1.0f, 0.0f)))
                    lightGizmoEnabled = !lightGizmoEnabled;
                ImGui::PopStyleColor(2);

                // Light visualization style: icon billboard vs. wireframe shapes.
                if (lightIconTexId != nullptr)
                {
                    ImGui::Spacing();
                    ImGui::Text("Light Markers");
                    const float halfW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
                    ImGui::PushStyleColor(ImGuiCol_Button,
                        lightIconMode ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    if (ImGui::Button("Icon##lvis", ImVec2(halfW, 0.0f)))
                        lightIconMode = true;
                    ImGui::PopStyleColor();
                    ImGui::SameLine(0, 4);
                    ImGui::PushStyleColor(ImGuiCol_Button,
                        !lightIconMode ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    if (ImGui::Button("Wireframe##lvis", ImVec2(-1.0f, 0.0f)))
                        lightIconMode = false;
                    ImGui::PopStyleColor();
                }

                // Per-light shadow toggle (selected light).
                if (selectedLight >= 0) {
                ImGui::Spacing();
                {
                    bool &cast = lights[selectedLight].castsShadow;
                    ImGui::PushStyleColor(ImGuiCol_Button,
                        cast ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                    if (ImGui::Button(cast ? "Cast Shadow  [ON]" : "Cast Shadow [OFF]", ImVec2(-1.0f, 0.0f)))
                        cast = !cast;
                    ImGui::PopStyleColor(2);
                }

                ImGui::Spacing();
                if (lightType == 0)
                {
                    ImGui::Text("Position");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::DragFloat3("##lpos", lightPositionWorld, 0.05f, -1000.0f, 1000.0f, "%.2f");
                    ImGui::Text("Range");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::SliderFloat("##lrng", &lightRange, 0.1f, 200.0f, "%.1f");
                }
                else if (lightType == 2)
                {
                    ImGui::Text("Position");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::DragFloat3("##lspos", lightPositionWorld, 0.05f, -1000.0f, 1000.0f, "%.2f");
                    ImGui::Text("Direction (toward scene)");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::DragFloat3("##lsdir", lightDirection, 0.01f, -1.0f, 1.0f, "%.2f");
                    ImGui::Text("Range");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::SliderFloat("##lsrng", &lightRange, 0.1f, 200.0f, "%.1f");
                    ImGui::Text("Inner Angle");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::SliderFloat("##lsina", &spotInnerAngle, 1.0f, 89.0f, "%.1f deg");
                    ImGui::Text("Outer Angle");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::SliderFloat("##lsoua", &spotOuterAngle, 1.0f, 90.0f, "%.1f deg");
                    if (spotInnerAngle > spotOuterAngle) spotInnerAngle = spotOuterAngle;
                }
                else
                {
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
                } // selectedLight >= 0
            }

            if (ImGui::CollapsingHeader("AMBIENT"))
            {
                ImGui::Spacing();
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
            }

            if (ImGui::CollapsingHeader("ENVIRONMENT MAP"))
            {
                ImGui::Spacing();
                const float halfW = (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f;
                ImGui::PushStyleColor(ImGuiCol_Button,
                    envMapEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                if (ImGui::Button(envMapEnabled ? "IBL  [ON]" : "IBL [OFF]", ImVec2(halfW, 0.0f)))
                    envMapEnabled = !envMapEnabled;
                ImGui::PopStyleColor(2);
                ImGui::SameLine(0, 4);
                ImGui::PushStyleColor(ImGuiCol_Button,
                    envMapSkyboxEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                if (ImGui::Button(envMapSkyboxEnabled ? "Skybox  [ON]" : "Skybox [OFF]", ImVec2(-1.0f, 0.0f)))
                    envMapSkyboxEnabled = !envMapSkyboxEnabled;
                ImGui::PopStyleColor(2);

                ImGui::Spacing();
                ImGui::Text("HDR File");
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f);
                ImGui::InputText("##envpath", envMapPath, sizeof(envMapPath),
                                 ImGuiInputTextFlags_ReadOnly);
                ImGui::SameLine(0, 4);
#ifdef _WIN32
                if (ImGui::Button("Open...##env", ImVec2(-1.0f, 0.0f)))
                {
                    std::string p = openFileDialog(
                        "HDR Files\0*.hdr\0All Files\0*.*\0", "Open HDR Environment Map");
                    if (!p.empty())
                    {
                        strncpy(envMapPath, p.c_str(), sizeof(envMapPath) - 1);
                        envMapPath[sizeof(envMapPath) - 1] = '\0';
                        pendingEnvMapPath = p;
                    }
                }
#endif

                ImGui::Spacing();
                ImGui::Text("Intensity");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::DragFloat("##envint", &envMapIntensity, 0.05f, 0.0f, 100.0f, "%.2f");

                colorPipelineControls("env");

                ImGui::Spacing();
                ImGui::Text("Rotation");
                float envColW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
                ImGui::SetNextItemWidth(envColW);
                ImGui::DragFloat("##envrotX", &envMapRotationX, 1.0f, -360.0f, 360.0f, "X%.0f");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(envColW);
                ImGui::DragFloat("##envrotY", &envMapRotationY, 1.0f, -360.0f, 360.0f, "Y%.0f");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(envColW);
                ImGui::DragFloat("##envrotZ", &envMapRotationZ, 1.0f, -360.0f, 360.0f, "Z%.0f");
                ImGui::Spacing();
            }

            if (ImGui::CollapsingHeader("SHADOW"))
            {
                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      shadowsEnabled ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                if (ImGui::Button(shadowsEnabled ? "Shadows  [ON]" : "Shadows [OFF]", ImVec2(-1.0f, 0.0f)))
                    shadowsEnabled = !shadowsEnabled;
                ImGui::PopStyleColor(2);

                if (shadowsEnabled)
                {
                    ImGui::Spacing();
                    ImGui::Text("Update Mode");
                    const float umW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          shadowUpdateMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    if (ImGui::Button("Real-time##sum", ImVec2(umW, 0)))
                        shadowUpdateMode = 0;
                    ImGui::PopStyleColor();
                    ImGui::SameLine(0, 4);
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          shadowUpdateMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    if (ImGui::Button("Cached##sum", ImVec2(umW, 0)))
                        shadowUpdateMode = 1;
                    ImGui::PopStyleColor();
                    ImGui::SameLine(0, 4);
                    ImGui::PushStyleColor(ImGuiCol_Button,
                                          shadowUpdateMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                    if (ImGui::Button("Baked##sum", ImVec2(-1.0f, 0)))
                        shadowUpdateMode = 2;
                    ImGui::PopStyleColor();

                    if (shadowUpdateMode == 2)
                    {
                        ImGui::Spacing();
                        if (ImGui::Button("Bake Now", ImVec2(-1.0f, 0.0f)))
                            shadowBakePending = true;
                        if (shadowBaked)
                        {
                            ImGui::Spacing();
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.18f, 0.18f, 1.0f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.70f, 0.25f, 0.25f, 1.0f));
                            if (ImGui::Button("Delete Bake", ImVec2(-1.0f, 0.0f)))
                                shadowDeletePending = true;
                            ImGui::PopStyleColor(2);
                        }
                        ImGui::Spacing();
                        ImGui::PushStyleColor(ImGuiCol_Text, shadowBaked
                                                                 ? ImVec4(0.40f, 0.80f, 0.40f, 1.0f)
                                                                 : ImVec4(0.55f, 0.55f, 0.55f, 1.0f));
                        ImGui::TextUnformatted(shadowBaked ? "Status: baked" : "Status: not baked");
                        ImGui::PopStyleColor();
                    }
                    else
                    {
                        ImGui::Spacing();
                        ImGui::Text("Bias");
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::SliderFloat("##sbias", &shadowBias, 0.0f, 1.0f, "%.4f",
                                           ImGuiSliderFlags_Logarithmic);

                        ImGui::Spacing();
                        ImGui::Text("Depth Mode");
                        const float smW = (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f;
                        ImGui::PushStyleColor(ImGuiCol_Button,
                                              shadowDepthMode == 0 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                        if (ImGui::Button("Weighted##sdm", ImVec2(smW, 0)))
                            shadowDepthMode = 0;
                        ImGui::PopStyleColor();
                        ImGui::SameLine(0, 4);
                        ImGui::PushStyleColor(ImGuiCol_Button,
                                              shadowDepthMode == 1 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                        if (ImGui::Button("RaDe-GS##sdm", ImVec2(smW, 0)))
                            shadowDepthMode = 1;
                        ImGui::PopStyleColor();
                        ImGui::SameLine(0, 4);
                        ImGui::PushStyleColor(ImGuiCol_Button,
                                              shadowDepthMode == 2 ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f) : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                        if (ImGui::Button("Iso-Opacity##sdm", ImVec2(-1.0f, 0)))
                            shadowDepthMode = 2;
                        ImGui::PopStyleColor();

                        if (shadowDepthMode == 2)
                        {
                            ImGui::Spacing();
                            ImGui::Text("ISO Threshold");
                            ImGui::SetNextItemWidth(-1.0f);
                            ImGui::SliderFloat("##shadowIsoT", &shadowIsoThreshold, 0.01f, 0.99f, "%.2f");
                        }
                    }
                } // if (shadowsEnabled)

                // ── Shadow Debug ──────────────────────────────────────────────
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextUnformatted("Shadow Debug");
                ImGui::Spacing();
                {
                    const float bW = (ImGui::GetContentRegionAvail().x - 12.0f) / 4.0f;
                    const char* labels[]   = {"None##sdbg",   "Factor##sdbg", "Depths##sdbg", "Face##sdbg"};
                    const char* tooltips[] = {
                        "Normal rendering",
                        "Shadow factor grayscale (white=lit, black=shadowed)",
                        "Depth compare: R=frag depth, G=shadow map depth, B=shadow factor",
                        "Point light cubemap face index (color coded by axis)"
                    };
                    for (int i = 0; i < 4; i++) {
                        if (i > 0) ImGui::SameLine(0, 4);
                        ImGui::PushStyleColor(ImGuiCol_Button,
                            shadowDebugMode == i ? ImVec4(0.22f, 0.44f, 0.72f, 1.0f)
                                                 : ImVec4(0.18f, 0.18f, 0.20f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.50f, 0.80f, 1.0f));
                        if (ImGui::Button(labels[i], ImVec2(bW, 0))) shadowDebugMode = i;
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tooltips[i]);
                        ImGui::PopStyleColor(2);
                    }
                }
                ImGui::Spacing();

                // ── Ambient Occlusion ─────────────────────────────────────────
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextUnformatted("Ambient Occlusion");
                ImGui::Spacing();

                ImGui::BeginDisabled(!aoBaked);
                ImGui::Checkbox("Enable AO", &aoEnabled);
                ImGui::EndDisabled();

                ImGui::Spacing();
                ImGui::Text("Strength");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##aoStr", &aoStrength, 0.0f, 2.0f, "%.2f");

                ImGui::Spacing();
                ImGui::Text("Grid Resolution (N\xc3\x97N\xc3\x97N probes)");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderInt("##aoGrid", &aoGridRes, 4, 16);

                ImGui::Spacing();
                ImGui::Text("Distance Threshold");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##aoDist", &aoDistThreshold, 0.001f, 20.0f, "%.3f", ImGuiSliderFlags_Logarithmic);

                ImGui::Spacing();
                ImGui::Text("Concentration");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Exponential density: 0=uniform spacing, higher=more probes\nnear the camera focus and fewer at the edges.");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##aoConc", &aoProbeConcentration, 0.0f, 6.0f, "%.2f");

                ImGui::Spacing();
                ImGui::Text("Sharpness");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Steepens the occlusion curve (tau multiplier).\n1=soft, >1=sharper shadow edges. Requires re-bake.");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##aoSharp", &aoSharpness, 0.5f, 10.0f, "%.2f", ImGuiSliderFlags_Logarithmic);

                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextUnformatted("Voxel Grid (fast bake source)");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Pre-computes a 3D opacity grid from all Gaussians.\nBake AO will use this instead of iterating Gaussians\n— ~100x faster and camera-independent.");

                ImGui::Spacing();
                ImGui::Text("Voxel Resolution (N\xc3\x97N\xc3\x97N)");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderInt("##voxelN", &aoVoxelN, 16, 128);

                ImGui::Spacing();
                ImGui::Text("Ray March Steps");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderInt("##voxelSteps", &aoVoxelSteps, 8, 128);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Steps per probe direction through the voxel grid.\nMore steps = smoother AO, slightly slower bake.");

                ImGui::Spacing();
                if (ImGui::Button("Voxelize Scene", ImVec2(-1.0f, 0.0f)))
                    aoVoxelizePending = true;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Builds the 3D voxel grid from Gaussian geometry.\nDo this once before clicking Bake AO.");

                ImGui::Spacing();
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, aoVoxelized
                        ? ImVec4(0.40f, 0.80f, 0.40f, 1.0f)
                        : ImVec4(0.55f, 0.55f, 0.55f, 1.0f));
                    if (aoVoxelized)
                        ImGui::Text("Voxelized (%d\xc2\xb3 = %d voxels)", aoVoxelizedN,
                                    aoVoxelizedN * aoVoxelizedN * aoVoxelizedN);
                    else
                        ImGui::TextUnformatted("Not voxelized  (Bake AO will use Gaussian iteration)");
                    ImGui::PopStyleColor();
                }

                ImGui::Separator();
                ImGui::Spacing();
                if (ImGui::Button("Bake AO", ImVec2(-1.0f, 0.0f)))
                    aoBakePending = true;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Bakes around the current camera orbit target.\nMove the camera to where you want probes, then bake.\nVoxelize first for fast bake.");

                // Debug tools (visible when baked)
                ImGui::Spacing();
                ImGui::BeginDisabled(!aoBaked);
                ImGui::Checkbox("Debug: AO Grayscale", &aoDebugViz);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("White=no occlusion, Black=fully occluded.\nShows raw AO value bypassing the Enable toggle.");
                ImGui::Checkbox("Debug: Show Probes", &aoProbeViz);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Draws the probe grid in 3D. Brightness reflects stored AO.");
                if (aoProbeViz) {
                    ImGui::SliderFloat("Probe Sphere Size", &aoProbeVizRadius, 0.01f, 0.3f, "%.3f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Reference world-space radius for perspective-correct sizing.");
                }
                ImGui::EndDisabled();

                ImGui::Spacing();
                ImGui::PushStyleColor(ImGuiCol_Text, aoBaked
                    ? ImVec4(0.40f, 0.80f, 0.40f, 1.0f)
                    : ImVec4(0.55f, 0.55f, 0.55f, 1.0f));
                if (aoBaked)
                    ImGui::Text("Baked (%d\xc2\xb3 = %d probes)", aoBakedGridResActual,
                                aoBakedGridResActual * aoBakedGridResActual * aoBakedGridResActual);
                else
                    ImGui::TextUnformatted("Not baked");
                ImGui::PopStyleColor();

                ImGui::Spacing();
            }
        }

        if (ImGui::CollapsingHeader("Screen-Space AO")) {
            ImGui::Spacing();

            // Mode selector dropdown
            ImGui::Text("Mode");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-1.0f);
            const char* aoModeItems[] = {"None", "SSAO", "GTAO", "HBAO", "HBAO+", "MXAO", "SSAO+"};
            if (ImGui::Combo("##aoMode", &screenSpaceAOMode, aoModeItems, IM_ARRAYSIZE(aoModeItems))) {
                ssaoDebugViz  = false;
                gtaoDebugViz  = false;
                hbaoDebugViz  = false;
                hbaopDebugViz = false;
                mxaoDebugViz  = false;
                ssaopDebugViz = false;
            }

            ImGui::Spacing();

            // ── SSAO settings ────────────────────────────────────────────────
            if (screenSpaceAOMode == 1) {
            ImGui::Spacing();
            ImGui::Text("Samples");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderInt("##ssaoSamples", &ssaoSamples, 4, 128);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("More samples = less noise, more GPU cost. 16-32 is a good balance.");

            ImGui::Spacing();
            ImGui::Text("Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaoRadius", &ssaoRadius, 0.01f, 10.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("World-space hemisphere radius. Scale to match scene units.");

            ImGui::Spacing();
            ImGui::Text("Bias");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaoBias", &ssaoBias, 0.0f, 0.5f, "%.4f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Depth bias to prevent self-occlusion acne on flat surfaces.");

            ImGui::Spacing();
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaoStrength", &ssaoStrength, 0.0f, 3.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Checkbox("Debug: SSAO Grayscale", &ssaoDebugViz);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("White=unoccluded, Black=fully occluded. Shows raw SSAO value.");
            } // end SSAO

            // ── GTAO settings (XeGTAO::GTAOSettings 1:1) ─────────────────────
            if (screenSpaceAOMode == 2) {
            ImGui::Spacing();
            ImGui::Text("Quality Level");
            ImGui::SetNextItemWidth(-1.0f);
            const char* qualityItems[] = {"Low", "Medium", "High", "Ultra"};
            ImGui::Combo("##gtaoQualityLevel", &gtaoQualityLevel, qualityItems, IM_ARRAYSIZE(qualityItems));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Higher quality = more slices/steps per pixel = slower.\nLow=1s/2st, Medium=2s/2st, High=3s/3st, Ultra=9s/3st");
            gtaoQualityLevel = std::clamp(gtaoQualityLevel, 0, 3);

            ImGui::Spacing();
            ImGui::Text("Denoising Level");
            ImGui::SetNextItemWidth(-1.0f);
            const char* denoiseItems[] = {"Disabled", "Sharp", "Medium", "Soft"};
            ImGui::Combo("##gtaoDenoise", &gtaoDenoisePasses, denoiseItems, IM_ARRAYSIZE(denoiseItems));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Number of edge-aware denoise passes (XeGTAO DenoisePasses).");
            gtaoDenoisePasses = std::clamp(gtaoDenoisePasses, 0, 3);

            ImGui::Spacing();
            ImGui::Text("Effect Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##gtaoRadius", &gtaoRadius, 0.05f, 1000.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("World (viewspace) effect radius.\nExpected range: depends on the scene, 0.01 to 1000+.");

            ImGui::Spacing();
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##gtaoStrength", &gtaoStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Text("GI Albedo (Eq. 12)");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##gtaoAlbedo", &gtaoAlbedo, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Surface albedo for inter-reflection recovery.\n0=pure AO, 0.5=mid-gray (default), 1=no darkening.");

            if (ImGui::CollapsingHeader("Auto-tuned settings (heuristics)")) {
                ImGui::Spacing();
                ImGui::Text("Radius Multiplier");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoRadMul", &gtaoRadiusMul, 0.3f, 3.0f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Multiplies the 'Effect Radius' — defaults to XE_GTAO_DEFAULT_RADIUS_MULTIPLIER = 1.457.");

                ImGui::Text("Falloff Range");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoFalloff", &gtaoFalloffRange, 0.0f, 1.0f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Default 0.615. Gentle sample fade as we approach 'Effect Radius'.");

                ImGui::Text("Sample Distribution Power");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoSampDist", &gtaoSampleDistPower, 1.0f, 3.0f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Default 2.0. Focus more samples toward the center (>1.0) or distribute equally (1.0).");

                ImGui::Text("Thin Occluder Compensation");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoThinOcc", &gtaoThinOccCompensation, 0.0f, 0.7f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Default 0.0. Reduces impact of samples further behind centre to counter depth-buffer thickness bias.");

                ImGui::Text("Final Power");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoFinalPower", &gtaoFinalPower, 0.5f, 5.0f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Default 2.2. Power applied to final visibility (occlusion = pow(occlusion, finalPower)).");

                ImGui::Text("Depth MIP Sampling Offset");
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::SliderFloat("##gtaoMipOff", &gtaoMIPSamplingOffset, 0.0f, 30.0f, "%.3f");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Default 3.3. Performance vs temporal stability tradeoff (higher = fewer texture bytes).");
            }

            ImGui::Spacing();
            ImGui::Checkbox("Debug: GTAO Grayscale", &gtaoDebugViz);
            } // end GTAO

            // ── HBAO settings ─────────────────────────────────────────────────
            if (screenSpaceAOMode == 3) {
            ImGui::Spacing();
            ImGui::Text("Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaoRadius", &gtaoRadius, 0.05f, 1000.0f, "%.3f", ImGuiSliderFlags_Logarithmic);

            ImGui::Spacing();
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaoStrength", &gtaoStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Text("Slices");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderInt("##hbaoSlices", &gtaoSliceCount, 1, 9);

            ImGui::Spacing();
            ImGui::Text("Steps per Slice");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderInt("##hbaoSteps", &gtaoStepsPerSlice, 1, 6);

            ImGui::Spacing();
            ImGui::Text("Final Power");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaoFinalPower", &gtaoFinalPower, 0.5f, 5.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Checkbox("Debug: HBAO Grayscale", &hbaoDebugViz);
            } // end HBAO

            // ── HBAO+ settings ────────────────────────────────────────────────
            if (screenSpaceAOMode == 4) {
            ImGui::Spacing();
            ImGui::Text("Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopRadius", &hbaopRadius, 0.1f, 5.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("View-space AO radius. Larger = more area sampled.");

            ImGui::Text("Bias");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopBias", &hbaopBias, 0.0f, 0.5f, "%.3f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Angle bias to suppress self-occlusion acne (0.05-0.2 typical).");

            ImGui::Text("Power Exponent");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopPowerExp", &hbaopPowerExponent, 0.5f, 5.0f, "%.2f");

            ImGui::Text("Near AO Weight");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopNearAO", &hbaopNearAO, 0.0f, 4.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Weight for the 8 nearest Vogel-disk samples (contact shadows).");

            ImGui::Text("Far AO Weight");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopFarAO", &hbaopFarAO, 0.0f, 4.0f, "%.2f");

            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##hbaopStrength", &hbaopStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Checkbox("Debug: HBAO+ Grayscale", &hbaopDebugViz);
            } // end HBAO+

            // ── MXAO settings ─────────────────────────────────────────────────
            if (screenSpaceAOMode == 5) {
            ImGui::Spacing();
            ImGui::Text("Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mxaoRadius", &mxaoRadius, 0.5f, 20.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Spiral sampling radius in pixel-space (MXAO_SAMPLE_RADIUS).\nLarger = more area, softer AO.");

            ImGui::Spacing();
            ImGui::Text("Bias");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mxaoBias", &mxaoBias, 0.0f, 0.8f, "%.3f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Normal angle bias to suppress self-occlusion on flat surfaces.");

            ImGui::Spacing();
            ImGui::Text("AO Amount");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mxaoAmount", &mxaoAmount, 0.0f, 4.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Power curve: vis = pow(1 - ao, Amount * 2). Higher = darker.");

            ImGui::Spacing();
            ImGui::Text("Samples");
            ImGui::SetNextItemWidth(-1.0f);
            const char* sampleItems[] = {"4", "8", "16", "24", "32", "64"};
            const int sampleVals[]    = { 4,   8,   16,   24,   32,   64};
            int selIdx = 2; // default: 16
            for (int i = 0; i < 6; i++) if (sampleVals[i] == mxaoSamples) { selIdx = i; break; }
            if (ImGui::Combo("##mxaoSamples", &selIdx, sampleItems, IM_ARRAYSIZE(sampleItems)))
                mxaoSamples = sampleVals[selIdx];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Number of spiral samples. More = less noise, higher GPU cost.");

            ImGui::Spacing();
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##mxaoStrength", &mxaoStrength, 0.0f, 2.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Checkbox("Debug: MXAO Grayscale", &mxaoDebugViz);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("White=unoccluded, Black=fully occluded. Shows raw MXAO visibility.");
            } // end MXAO

            // ── SSAO+ settings ────────────────────────────────────────────────
            if (screenSpaceAOMode == 6) {
            ImGui::Spacing();
            ImGui::Text("Radius");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaopRadius", &ssaopRadius, 0.01f, 10.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("World-space hemisphere radius. Scale to match scene units.");

            ImGui::Spacing();
            ImGui::Text("Bias");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaopBias", &ssaopBias, 0.0f, 0.5f, "%.4f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Depth bias to prevent self-occlusion acne on flat surfaces.");

            ImGui::Spacing();
            ImGui::Text("Power Exponent");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaopPower", &ssaopPowerExponent, 0.5f, 8.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Visibility power curve: vis = pow(1 - occ, exponent). Higher = darker.");

            ImGui::Spacing();
            ImGui::Text("Samples");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderInt("##ssaopSamples", &ssaopSamples, 4, 128);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Per-frame hemisphere samples. Temporal accumulation via IGN noise.\n32–64 is a good balance; 128 gives near-reference quality.");
            ssaopSamples = std::clamp(ssaopSamples, 4, 128);

            ImGui::Spacing();
            ImGui::Text("Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaopStrength", &ssaopStrength, 0.0f, 3.0f, "%.2f");

            ImGui::Spacing();
            ImGui::Text("Blur Sharpness");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##ssaopBlurSharpness", &ssaopBlurSharpness, 0.0f, 16.0f, "%.1f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Edge-preserving blur sharpness. Higher = sharper edges, less smoothing.");

            ImGui::Spacing();
            ImGui::Text("Blur Radius");
            ImGui::SetNextItemWidth(-1.0f);
            const char* blurRadItems[] = {"None", "2", "4"};
            const int blurRadVals[] = {0, 2, 4};
            int blurSelIdx = (ssaopBlurRadius >= 4) ? 2 : (ssaopBlurRadius >= 2) ? 1 : 0;
            if (ImGui::Combo("##ssaopBlurRadius", &blurSelIdx, blurRadItems, IM_ARRAYSIZE(blurRadItems)))
                ssaopBlurRadius = blurRadVals[blurSelIdx];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Separable bilateral blur kernel radius in pixels.");

            ImGui::Spacing();
            ImGui::Checkbox("Debug: SSAO+ Grayscale", &ssaopDebugViz);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("White=unoccluded, Black=fully occluded. Shows the final blurred AO visibility.");
            } // end SSAO+

            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextUnformatted("Baked Gaussian SSAO");

            ImGui::BeginDisabled(!gaussianAOBaked);
            ImGui::Checkbox("Enable Baked Gaussian AO", &gaussianAOEnabled);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Uses the multi-view baked per-Gaussian AO buffer in lit mode.");
            ImGui::Checkbox("Debug: Baked Gaussian AO", &gaussianAODebugViz);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("White=no occlusion, Black=fully occluded.\nShows the per-Gaussian baked AO value.");
            ImGui::EndDisabled();

            ImGui::Spacing();
            ImGui::Text("Baked Strength");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::SliderFloat("##gaussianAOStrength", &gaussianAOStrength, 0.0f, 3.0f, "%.2f");

            ImGui::Spacing();
            const char* resItems[] = {"512", "1024", "2048 (2K)", "4096 (4K)"};
            const int resValues[] = {512, 1024, 2048, 4096};
            int resIndex = 0;
            if (gaussianAOBakeResolution >= 4096) resIndex = 3;
            else if (gaussianAOBakeResolution >= 2048) resIndex = 2;
            else if (gaussianAOBakeResolution >= 1024) resIndex = 1;
            ImGui::Text("Bake Resolution");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo("##gaussianAORes", &resIndex, resItems, IM_ARRAYSIZE(resItems)))
                gaussianAOBakeResolution = resValues[resIndex];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Higher resolutions improve small AO detail but use much more VRAM and bake time.");

            const char* viewItems[] = {"24", "40", "80", "120", "160", "240", "320"};
            const int viewValues[] = {24, 40, 80, 120, 160, 240, 320};
            int viewIndex = 0;
            if (gaussianAOBakeViews >= 320) viewIndex = 6;
            else if (gaussianAOBakeViews >= 240) viewIndex = 5;
            else if (gaussianAOBakeViews >= 160) viewIndex = 4;
            else if (gaussianAOBakeViews >= 120) viewIndex = 3;
            else if (gaussianAOBakeViews >= 80) viewIndex = 2;
            else if (gaussianAOBakeViews >= 40) viewIndex = 1;
            ImGui::Spacing();
            ImGui::Text("Bake Views");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo("##gaussianAOViews", &viewIndex, viewItems, IM_ARRAYSIZE(viewItems)))
                gaussianAOBakeViews = viewValues[viewIndex];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("First 40 views use the current orbit sweep. Extra views are zoomed-out AABB-fitted overview captures. 240/320 can take a while.");

            ImGui::Checkbox("Save Bake Captures", &gaussianAOSaveBakeCaptures);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Writes per-view AO preview PNGs directly into this scene's ao folder while baking.");

            ImGui::Spacing();
            ImGui::BeginDisabled(!sceneLoaded);
            if (ImGui::Button("Bake Gaussian SSAO", ImVec2(-1.0f, 0.0f)))
                gaussianAOBakePending = true;
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("Captures multiple views, computes SSAO, and averages it per Gaussian.");

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, gaussianAOBaked
                ? ImVec4(0.40f, 0.80f, 0.40f, 1.0f)
                : ImVec4(0.55f, 0.55f, 0.55f, 1.0f));
            if (gaussianAOBaked)
                ImGui::TextUnformatted("Baked");
            else
                ImGui::TextUnformatted("Not baked");
            ImGui::PopStyleColor();

            ImGui::Spacing();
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
            if (ImGui::MenuItem("Open Scene...", "Ctrl+O"))
            {
#ifdef _WIN32
                std::string path = openFileDialog();
                if (!path.empty())
                    pendingScenePath = path;
#endif
            }
            ImGui::EndMenu();
        }
        materialTestMenuItem(materialPreviewMode);
        ImGui::EndMainMenuBar();
    }

    // Persist this frame's scalar-mirror edits (gizmo + per-light controls)
    // back into the selected light so updateLitUniforms() sees them next frame.
    syncScalarsToSelected();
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
