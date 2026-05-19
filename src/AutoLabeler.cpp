#include "AutoLabeler.h"

#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <cstring>
#include <algorithm>
#include <unordered_map>

#include <spdlog/spdlog.h>

static constexpr uint32_t CACHE_MAGIC = 0x4C424C47u; // "GLBL"
static constexpr uint32_t CACHE_VERSION = 2u;

// ── material table ────────────────────────────────────────────────────────────

AutoLabeler::GaussianMaterial AutoLabeler::materialFromClassId(uint16_t id)
{
    // DMS taxonomy (Apple ml-dms-dataset, 46 classes)
    // Fields: {segmentId, diffuse, specular, roughness, metallic}
    // Disney/glTF PBR conventions: specular encodes dielectric F0 hint (0.16*s^2),
    // metallic=1 suppresses diffuse and uses baseColor as F0.
    switch (id)
    {
    case  1: return {id, 0.72f, 0.05f, 0.80f, 0.00f}; // Animal skin
    case  2: return {id, 0.70f, 0.08f, 0.65f, 0.00f}; // Bone/teeth/horn
    case  3: return {id, 0.75f, 0.05f, 0.90f, 0.00f}; // Brickwork
    case  4: return {id, 0.80f, 0.02f, 0.95f, 0.00f}; // Cardboard
    case  5: return {id, 0.85f, 0.02f, 0.95f, 0.00f}; // Carpet/rug
    case  6: return {id, 0.80f, 0.05f, 0.85f, 0.00f}; // Ceiling tile
    case  7: return {id, 0.65f, 0.45f, 0.25f, 0.00f}; // Ceramic
    case  8: return {id, 0.60f, 0.05f, 0.90f, 0.00f}; // Chalkboard
    case  9: return {id, 0.70f, 0.15f, 0.70f, 0.00f}; // Clutter
    case 10: return {id, 0.75f, 0.08f, 0.85f, 0.00f}; // Concrete
    case 11: return {id, 0.80f, 0.03f, 0.90f, 0.00f}; // Cork
    case 12: return {id, 0.65f, 0.30f, 0.30f, 0.00f}; // Engineered stone
    case 13: return {id, 0.85f, 0.03f, 0.95f, 0.00f}; // Fabric/cloth
    case 15: return {id, 0.90f, 0.00f, 1.00f, 0.00f}; // Fire
    case 16: return {id, 0.80f, 0.04f, 0.90f, 0.00f}; // Foliage
    case 17: return {id, 0.75f, 0.10f, 0.80f, 0.00f}; // Food
    case 18: return {id, 0.85f, 0.02f, 0.95f, 0.00f}; // Fur
    case 19: return {id, 0.35f, 0.85f, 0.05f, 0.00f}; // Gemstone
    case 20: return {id, 0.25f, 0.90f, 0.02f, 0.00f}; // Glass
    case 21: return {id, 0.75f, 0.05f, 0.75f, 0.00f}; // Hair
    case 23: return {id, 0.55f, 0.70f, 0.08f, 0.00f}; // Ice
    case 24: return {id, 0.72f, 0.15f, 0.60f, 0.00f}; // Leather
    case 26: return {id, 0.35f, 0.95f, 0.20f, 1.00f}; // Metal
    case 27: return {id, 0.10f, 0.99f, 0.01f, 0.95f}; // Mirror
    case 29: return {id, 0.82f, 0.10f, 0.50f, 0.00f}; // Paint/plaster/enamel
    case 30: return {id, 0.85f, 0.04f, 0.90f, 0.00f}; // Paper
    case 32: return {id, 0.80f, 0.10f, 0.80f, 0.00f}; // Photograph/painting
    case 33: return {id, 0.30f, 0.80f, 0.10f, 0.00f}; // Plastic, clear
    case 34: return {id, 0.65f, 0.35f, 0.40f, 0.00f}; // Plastic, non-clear
    case 35: return {id, 0.70f, 0.08f, 0.85f, 0.00f}; // Rubber/latex
    case 36: return {id, 0.80f, 0.04f, 0.98f, 0.00f}; // Sand
    case 37: return {id, 0.75f, 0.07f, 0.75f, 0.00f}; // Skin/lips
    case 38: return {id, 0.50f, 0.00f, 1.00f, 0.00f}; // Sky
    case 39: return {id, 0.90f, 0.05f, 0.95f, 0.00f}; // Snow
    case 41: return {id, 0.72f, 0.03f, 0.98f, 0.00f}; // Soil/mud
    case 43: return {id, 0.75f, 0.08f, 0.85f, 0.00f}; // Stone, natural
    case 44: return {id, 0.60f, 0.40f, 0.15f, 0.00f}; // Stone, polished
    case 46: return {id, 0.65f, 0.45f, 0.15f, 0.00f}; // Tile
    case 47: return {id, 0.82f, 0.05f, 0.85f, 0.00f}; // Wallpaper
    case 48: return {id, 0.20f, 0.88f, 0.03f, 0.00f}; // Water
    case 49: return {id, 0.60f, 0.50f, 0.30f, 0.00f}; // Wax
    case 50: return {id, 0.82f, 0.20f, 0.30f, 0.00f}; // Whiteboard
    case 51: return {id, 0.78f, 0.06f, 0.88f, 0.00f}; // Wicker
    case 52: return {id, 0.78f, 0.10f, 0.55f, 0.00f}; // Wood
    case 53: return {id, 0.75f, 0.04f, 0.92f, 0.00f}; // Wood, tree
    case 56: return {id, 0.55f, 0.05f, 0.92f, 0.00f}; // Asphalt
    default: return {id, 0.70f, 0.15f, 0.70f, 0.00f}; // unknown / unlabeled
    }
}

// ── camera generation ─────────────────────────────────────────────────────────

std::vector<AutoLabeler::LabelCamera> AutoLabeler::generateViews(
    glm::vec3 center, float radius, float fovDeg, float nearPlane, float farPlane)
{
    std::vector<LabelCamera> cams;

    const float elevations[] = {10.0f, 30.0f, 50.0f};
    const int nAzimuths = 8;
    const float proj_mat_fov = glm::radians(fovDeg);
    const float aspect = 1.0f; // square render for label views

    glm::mat4 proj = glm::perspective(proj_mat_fov, aspect, nearPlane, farPlane);
    // Vulkan NDC Y flip
    proj[1][1] *= -1.0f;

    for (float elev : elevations)
    {
        float sinE = std::sin(glm::radians(elev));
        float cosE = std::cos(glm::radians(elev));
        for (int a = 0; a < nAzimuths; a++)
        {
            float az = glm::radians(static_cast<float>(a) * 360.0f / nAzimuths);
            glm::vec3 dir(cosE * std::sin(az), sinE, cosE * std::cos(az));
            glm::vec3 pos = center + dir * radius;

            LabelCamera cam;
            cam.position = pos;
            cam.target = center;
            cam.fov = fovDeg;
            cam.view = glm::lookAt(pos, center, glm::vec3(0.0f, 1.0f, 0.0f));
            cam.proj = proj;
            cams.push_back(cam);
        }
    }

    // One top-down view
    {
        glm::vec3 pos = center + glm::vec3(0.0f, radius, 0.0f);
        LabelCamera cam;
        cam.position = pos;
        cam.target = center;
        cam.fov = fovDeg;
        cam.view = glm::lookAt(pos, center, glm::vec3(0.0f, 0.0f, -1.0f));
        cam.proj = proj;
        cams.push_back(cam);
    }

    return cams;
}

// ── BMP writer ────────────────────────────────────────────────────────────────

void AutoLabeler::saveRgbBmp(const float *rgba, int w, int h, const std::string &path)
{
    // 24-bit BMP, rows bottom-up (BMP convention)
    const int rowBytes = ((w * 3 + 3) / 4) * 4; // padded to 4 bytes
    const int pixelData = rowBytes * h;

    std::vector<uint8_t> file(54 + pixelData, 0);
    uint8_t *p = file.data();

    // BMP file header
    p[0] = 'B';
    p[1] = 'M';
    uint32_t fileSize = 54 + pixelData;
    memcpy(p + 2, &fileSize, 4);
    uint32_t offset = 54;
    memcpy(p + 10, &offset, 4);

    // BITMAPINFOHEADER
    uint32_t headerSize = 40;
    memcpy(p + 14, &headerSize, 4);
    memcpy(p + 18, &w, 4);
    int negH = -h; // negative = top-down scan order
    memcpy(p + 22, &negH, 4);
    uint16_t planes = 1, bpp = 24;
    memcpy(p + 26, &planes, 2);
    memcpy(p + 28, &bpp, 2);
    memcpy(p + 34, &pixelData, 4);

    uint8_t *pix = p + 54;
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const float *src = rgba + (y * w + x) * 4;
            uint8_t r = static_cast<uint8_t>(std::clamp(src[0], 0.0f, 1.0f) * 255.0f);
            uint8_t g = static_cast<uint8_t>(std::clamp(src[1], 0.0f, 1.0f) * 255.0f);
            uint8_t b = static_cast<uint8_t>(std::clamp(src[2], 0.0f, 1.0f) * 255.0f);
            int dst = y * rowBytes + x * 3;
            pix[dst] = b; // BMP is BGR
            pix[dst + 1] = g;
            pix[dst + 2] = r;
        }
    }

    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char *>(file.data()), file.size());
}

// ── Gaussian ID binary ────────────────────────────────────────────────────────

void AutoLabeler::saveIdBin(const uint32_t *ids, int w, int h, const std::string &path)
{
    std::ofstream f(path, std::ios::binary);
    uint32_t dims[2] = {static_cast<uint32_t>(w), static_cast<uint32_t>(h)};
    f.write(reinterpret_cast<const char *>(dims), sizeof(dims));
    f.write(reinterpret_cast<const char *>(ids), w * h * sizeof(uint32_t));
}

// ── camera JSON (informational) ───────────────────────────────────────────────

void AutoLabeler::saveCameraJson(const LabelCamera &cam, int idx, const std::string &dir)
{
    char name[32];
    snprintf(name, sizeof(name), "cam_%03d.json", idx);
    std::ofstream f((std::filesystem::path(dir) / name).string());
    f << "{\n";
    f << "  \"position\": [" << cam.position.x << "," << cam.position.y << "," << cam.position.z << "],\n";
    f << "  \"target\":   [" << cam.target.x << "," << cam.target.y << "," << cam.target.z << "],\n";
    f << "  \"fov\": " << cam.fov << "\n";
    f << "}\n";
}

// ── Python call ───────────────────────────────────────────────────────────────

bool AutoLabeler::callPython(const std::string &viewsDir, const std::string &masksDir)
{
    namespace fs = std::filesystem;
    fs::path repoRoot = fs::path(__FILE__).parent_path().parent_path();
    std::string scriptPath = (repoRoot / "tools" / "dms_segment.py").string();

    // Prefer the project venv; fall back to system python if it doesn't exist.
    fs::path venvPython = repoRoot / ".venv-gsam2" / "Scripts" / "python.exe";
    std::string pythonExe = fs::exists(venvPython) ? venvPython.string() : "python";

    // On Windows, cmd.exe /C requires the entire command wrapped in an extra
    // pair of quotes when the executable path itself is quoted.
    std::string inner = "\"" + pythonExe + "\" \"" + scriptPath + "\""
                                                                  " --input \"" +
                        viewsDir + "\""
                                   " --output \"" +
                        masksDir + "\"";
    std::string cmd = "cmd /c \"" + inner + "\"";
    spdlog::info("AutoLabeler: calling Python: {}", inner);
    int ret = std::system(cmd.c_str());
    if (ret != 0)
        spdlog::warn("AutoLabeler: Python script returned non-zero exit code {}", ret);
    return (ret == 0);
}

// ── mask loader (raw uint16 binary written by Python) ────────────────────────

bool AutoLabeler::loadMaskBin(LabelViewResult &view, const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;

    uint32_t dims[2];
    f.read(reinterpret_cast<char *>(dims), sizeof(dims));
    if (!f)
        return false;

    uint32_t w = dims[0], h = dims[1];
    view.width = w;
    view.height = h;
    view.labels.resize(w * h);
    f.read(reinterpret_cast<char *>(view.labels.data()), w * h * sizeof(uint16_t));
    return f.good();
}

// ── label lifting ─────────────────────────────────────────────────────────────

void AutoLabeler::buildLabels(uint32_t numGaussians,
                              const std::vector<LabelViewResult> &views,
                              std::vector<GaussianMaterial> &out)
{
    // votes[gaussianId] → {classId → vote count}
    std::vector<std::unordered_map<uint16_t, uint32_t>> votes(numGaussians);

    for (const auto &view : views)
    {
        uint32_t n = view.width * view.height;
        for (uint32_t i = 0; i < n; i++)
        {
            uint32_t gid = view.gaussianIds[i];
            uint16_t label = (i < view.labels.size()) ? view.labels[i] : 0u;
            if (gid == 0xFFFFFFFFu || label == 0u)
                continue;
            votes[gid][label]++;
        }
    }

    out.resize(numGaussians);
    for (uint32_t gid = 0; gid < numGaussians; gid++)
    {
        uint16_t best = 100u; // default: generic_object
        uint32_t score = 0u;
        for (auto &[label, cnt] : votes[gid])
        {
            if (cnt > score)
            {
                score = cnt;
                best = label;
            }
        }
        out[gid] = materialFromClassId(best);
    }
}

// ── 3D spatial label smoothing ────────────────────────────────────────────────

void AutoLabeler::smoothLabels(const std::vector<glm::vec3> &positions,
                               std::vector<GaussianMaterial> &mats,
                               float radius, int passes)
{
    if (positions.empty())
        return;
    const uint32_t n = static_cast<uint32_t>(positions.size());

    glm::vec3 bMin = positions[0], bMax = positions[0];
    for (const auto &p : positions)
    {
        bMin = glm::min(bMin, p);
        bMax = glm::max(bMax, p);
    }
    bMin -= glm::vec3(radius * 0.5f);
    bMax += glm::vec3(radius * 0.5f);

    glm::vec3 range = bMax - bMin;
    glm::ivec3 gridDims(
        std::max(1, static_cast<int>(range.x / radius) + 1),
        std::max(1, static_cast<int>(range.y / radius) + 1),
        std::max(1, static_cast<int>(range.z / radius) + 1));
    // Cap grid to avoid excessive memory use
    gridDims = glm::min(gridDims, glm::ivec3(512));

    auto toCell = [&](const glm::vec3 &p) -> glm::ivec3
    {
        glm::ivec3 c = glm::ivec3((p - bMin) / radius);
        return glm::clamp(c, glm::ivec3(0), gridDims - glm::ivec3(1));
    };
    auto cellIdx = [&](glm::ivec3 c) -> size_t
    {
        return static_cast<size_t>(c.x) + static_cast<size_t>(c.y) * gridDims.x + static_cast<size_t>(c.z) * gridDims.x * gridDims.y;
    };

    size_t totalCells = static_cast<size_t>(gridDims.x) * gridDims.y * gridDims.z;
    std::vector<std::vector<uint32_t>> cells(totalCells);
    for (uint32_t i = 0; i < n; i++)
        cells[cellIdx(toCell(positions[i]))].push_back(i);

    std::vector<uint16_t> labels(n);
    for (uint32_t i = 0; i < n; i++)
        labels[i] = static_cast<uint16_t>(mats[i].segmentId);

    constexpr int MAX_NEIGHBORS = 100;
    uint32_t voteCount[256];

    for (int pass = 0; pass < passes; pass++)
    {
        std::vector<uint16_t> newLabels = labels;

        for (uint32_t i = 0; i < n; i++)
        {
            memset(voteCount, 0, sizeof(voteCount));
            glm::ivec3 cc = toCell(positions[i]);
            int total = 0;

            for (int dz = -1; dz <= 1 && total < MAX_NEIGHBORS; dz++)
                for (int dy = -1; dy <= 1 && total < MAX_NEIGHBORS; dy++)
                    for (int dx = -1; dx <= 1 && total < MAX_NEIGHBORS; dx++)
                    {
                        glm::ivec3 nc = cc + glm::ivec3(dx, dy, dz);
                        if (nc.x < 0 || nc.y < 0 || nc.z < 0 ||
                            nc.x >= gridDims.x || nc.y >= gridDims.y || nc.z >= gridDims.z)
                            continue;
                        for (uint32_t j : cells[cellIdx(nc)])
                        {
                            uint16_t lbl = labels[j];
                            if (lbl < 256 && lbl != 0u && lbl != 100u)
                                voteCount[lbl]++;
                            if (++total >= MAX_NEIGHBORS)
                                break;
                        }
                    }

            uint16_t best = labels[i];
            uint32_t bestCnt = 0;
            for (int c = 0; c < 256; c++)
            {
                if (voteCount[c] > bestCnt)
                {
                    bestCnt = voteCount[c];
                    best = static_cast<uint16_t>(c);
                }
            }
            // Only reassign when the current label is truly isolated (≤20% of votes)
            // AND the winner strongly dominates (≥70% of votes). At real boundaries both
            // labels share ~50% so neither condition fires — boundaries are preserved.
            // Only isolated noise patches trigger a reassignment.
            const uint16_t curLabel = labels[i];
            const uint32_t ownVotes = (curLabel < 256) ? voteCount[curLabel] : 0u;
            if (total > 0
                && best != curLabel
                && ownVotes  <= static_cast<uint32_t>(total * 0.20f)
                && bestCnt   >= static_cast<uint32_t>(total * 0.70f))
            {
                newLabels[i] = best;
            }
        }

        labels = newLabels;
    }

    for (uint32_t i = 0; i < n; i++)
    {
        auto mat = materialFromClassId(labels[i]);
        mats[i].segmentId = mat.segmentId;
        mats[i].diffuse   = mat.diffuse;
        mats[i].specular  = mat.specular;
        mats[i].roughness = mat.roughness;
        mats[i].metallic  = mat.metallic;
    }
}

// ── cache I/O ─────────────────────────────────────────────────────────────────

void AutoLabeler::saveCache(const std::string &path, const std::vector<GaussianMaterial> &mats)
{
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char *>(&CACHE_MAGIC), 4);
    f.write(reinterpret_cast<const char *>(&CACHE_VERSION), 4);
    uint32_t cnt = static_cast<uint32_t>(mats.size());
    f.write(reinterpret_cast<const char *>(&cnt), 4);
    uint32_t stride = sizeof(GaussianMaterial);
    f.write(reinterpret_cast<const char *>(&stride), 4);
    f.write(reinterpret_cast<const char *>(mats.data()), mats.size() * sizeof(GaussianMaterial));
}

bool AutoLabeler::loadCache(const std::string &path,
                            std::vector<GaussianMaterial> &mats,
                            uint32_t expectedCount)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;

    uint32_t magic, version, cnt, stride;
    f.read(reinterpret_cast<char *>(&magic), 4);
    f.read(reinterpret_cast<char *>(&version), 4);
    f.read(reinterpret_cast<char *>(&cnt), 4);
    f.read(reinterpret_cast<char *>(&stride), 4);

    if (magic != CACHE_MAGIC || version != CACHE_VERSION || cnt != expectedCount)
        return false;
    if (stride != sizeof(GaussianMaterial))
        return false;

    mats.resize(cnt);
    f.read(reinterpret_cast<char *>(mats.data()), cnt * sizeof(GaussianMaterial));
    return f.good();
}
