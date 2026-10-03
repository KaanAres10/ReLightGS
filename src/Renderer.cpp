#include "Renderer.h"

#include <fstream>
#include <filesystem>
#include "stb_image.h"
#include "stb_image_write.h"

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
#include <unordered_set>
#include <cctype>
#include <iomanip>
#include <initializer_list>
#include <iterator>
#include <regex>
#include <sstream>
#include <string_view>
#include <system_error>
#include <cstdlib>

#include "vulkan/Utils.h"
#include "imgui.h"
#include "imgui_impl_vulkan.h"
#include "ImGuizmo.h"

#include <spdlog/spdlog.h>

namespace
{
    struct SceneViewPreset
    {
        const char *filename;
        glm::vec3 scenePosition;
        glm::vec3 sceneRotationDeg;
        glm::vec3 cameraPosition;
        glm::vec3 cameraRotationDeg;
    };

    std::string lowercaseFilename(const std::string &path)
    {
        std::string name = std::filesystem::path(path).filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c)
                       { return static_cast<char>(std::tolower(c)); });
        return name;
    }

    const SceneViewPreset *findSceneViewPreset(const std::string &path)
    {
        static const std::array<SceneViewPreset, 12> presets = {{
            {"truck.ply",
             {-5.69f, 0.00f, 1.44f},
             {-8.5f, -77.0f, -180.0f},
             {-5.73f, 0.80f, -2.73f},
             {161.0f, -9.9f, 180.0f}},
            {"garden.ply",
             {0.03f, 0.00f, -1.78f},
             {150.0f, -0.0f, 0.0f},
             {-0.54f, 0.92f, 2.09f},
             {-28.4f, -9.3f, 0.0f}},
            {"chair.ply",
             {0.02f, 0.00f, -0.05f},
             {-90.0f, 90.0f, -0.0f},
             {3.36f, 1.17f, -0.05f},
             {166.4f, 89.3f, 180.0f}},
            {"kitchen.ply",
             {0.00f, 0.00f, 0.00f},
             {-36.5f, -0.0f, -180.0f},
             {0.58f, 0.43f, -4.11f},
             {149.5f, 13.5f, -180.0f}},
            {"bike.ply",
             {0.00f, 0.00f, 0.00f},
             {-20.0f, 33.5f, 168.0f},
             {3.43f, 0.46f, 0.34f},
             {-13.2f, 86.9f, -0.0f}},
            {"lego.ply",
             {0.01f, -0.02f, -0.17f},
             {-90.0f, -0.0f, 0.0f},
             {3.25f, 1.25f, -0.32f},
             {166.4f, 89.3f, -180.0f}},
            {"train.ply",
             {0.00f, 0.00f, 0.00f},
             {-180.0f, 40.0f, 0.0f},
             {2.62f, 0.62f, -1.48f},
             {166.0f, 63.6f, -180.0f}},
            {"arcviz_room.ply",
             {0.00f, 0.00f, 0.00f},
             {177.0f, -90.0f, 0.0f},
             {0.85f, 0.36f, -0.47f},
             {159.6f, 67.8f, 180.0f}},
            {"drums.ply",
             {-0.05f, 0.04f, -0.18f},
             {90.0f, -90.0f, -180.0f},
             {1.96f, 2.53f, 0.06f},
             {-47.1f, 84.2f, 0.0f}},
            {"materials.ply",
             {0.05f, -0.09f, 0.00f},
             {-90.0f, 90.0f, 0.0f},
             {3.29f, 1.12f, 0.01f},
             {166.4f, 89.3f, 180.0f}},
            {"drjohnson.ply",
             {0.41f, 0.00f, 0.00f},
             {90.0f, -0.0f, 67.0f},
             {-0.52f, 0.67f, -0.20f},
             {177.6f, -88.3f, 180.0f}},
            {"counter.ply",
             {-0.18f, 1.46f, -1.69f},
             {-90.0f, -90.0f, -120.0f},
             {1.985f, 1.654f, -0.405f},
             {-53.92f, 58.54f, 0.0f}},
        }};

        const std::string filename = lowercaseFilename(path);
        auto it = std::find_if(presets.begin(), presets.end(), [&](const SceneViewPreset &preset)
                               { return filename == preset.filename; });
        return it != presets.end() ? &*it : nullptr;
    }

    void setSceneMatrixFromComponents(float *sceneMatrix, glm::vec3 position, glm::vec3 rotationDeg)
    {
        float t[3] = {position.x, position.y, position.z};
        float r[3] = {rotationDeg.x, rotationDeg.y, rotationDeg.z};
        float s[3] = {1.0f, 1.0f, 1.0f};
        ImGuizmo::RecomposeMatrixFromComponents(t, r, s, sceneMatrix);
    }

    glm::mat4 makeSceneMatrixFromComponents(glm::vec3 position, glm::vec3 rotationDeg)
    {
        float sceneMatrix[16];
        setSceneMatrixFromComponents(sceneMatrix, position, rotationDeg);
        return glm::make_mat4(sceneMatrix);
    }

    glm::vec3 lookAtUp(glm::vec3 position, glm::vec3 target)
    {
        const glm::vec3 forward = glm::normalize(target - position);
        const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
        return std::abs(glm::dot(forward, worldUp)) > 0.98f
                   ? glm::vec3(0.0f, 0.0f, -1.0f)
                   : worldUp;
    }

    AutoLabeler::LabelCamera makeLabelCameraFromRotation(glm::vec3 position, glm::quat rotation,
                                                         glm::vec3 target, float fovDeg,
                                                         float nearPlane, float farPlane)
    {
        AutoLabeler::LabelCamera cam;
        cam.position = position;
        cam.target = target;
        cam.fov = fovDeg;
        cam.view = glm::inverse(glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation));
        cam.proj = glm::perspective(glm::radians(fovDeg), 1.0f, nearPlane, farPlane);
        cam.proj[1][1] *= -1.0f;
        return cam;
    }

    AutoLabeler::LabelCamera makeOrbitLabelCamera(glm::vec3 position, glm::vec3 target,
                                                  float fovDeg, float nearPlane, float farPlane)
    {
        AutoLabeler::LabelCamera cam;
        cam.position = position;
        cam.target = target;
        cam.fov = fovDeg;
        cam.view = glm::lookAt(position, target, lookAtUp(position, target));
        cam.proj = glm::perspective(glm::radians(fovDeg), 1.0f, nearPlane, farPlane);
        cam.proj[1][1] *= -1.0f;
        return cam;
    }

    std::vector<AutoLabeler::LabelCamera> generateAdaptiveCaptureViews(glm::vec3 basePosition,
                                                                       glm::quat baseRotation,
                                                                       glm::vec3 focus,
                                                                       float preferredFocusDistance,
                                                                       float fovDeg,
                                                                       float nearPlane,
                                                                       float farPlane,
                                                                       uint32_t maxViews = 48u)
    {
        const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
        const glm::vec3 forward = glm::mat3_cast(baseRotation) * glm::vec3(0.0f, 0.0f, -1.0f);
        const float fallbackDistance = std::max(preferredFocusDistance, 0.5f);

        glm::vec3 baseOffset = basePosition - focus;
        float distance = glm::length(baseOffset);
        if (!std::isfinite(distance) || distance < 0.05f)
        {
            distance = fallbackDistance;
            focus = basePosition + forward * distance;
            baseOffset = basePosition - focus;
        }

        const float minDistance = 0.25f;
        if (distance < minDistance)
        {
            baseOffset = glm::normalize(baseOffset) * minDistance;
            distance = minDistance;
        }

        const uint32_t clampedMax = std::max(maxViews, 1u);
        std::vector<AutoLabeler::LabelCamera> cameras;
        cameras.reserve(clampedMax);
        cameras.push_back(makeLabelCameraFromRotation(basePosition, baseRotation, focus,
                                                      fovDeg, nearPlane, farPlane));

        auto addOrbitView = [&](float yawDeg, float pitchDeg)
        {
            if (cameras.size() >= clampedMax)
                return;
            glm::vec3 offset = glm::vec3(
                glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), worldUp) * glm::vec4(baseOffset, 0.0f));

            glm::vec3 viewForward = glm::normalize(-offset);
            glm::vec3 right = glm::cross(viewForward, worldUp);
            if (glm::dot(right, right) < 1e-6f)
            {
                right = glm::mat3_cast(baseRotation) * glm::vec3(1.0f, 0.0f, 0.0f);
            }
            right = glm::normalize(right);

            offset = glm::vec3(
                glm::rotate(glm::mat4(1.0f), glm::radians(pitchDeg), right) * glm::vec4(offset, 0.0f));
            if (glm::dot(offset, offset) > 1e-6f)
            {
                offset = glm::normalize(offset) * distance;
            }

            cameras.push_back(makeOrbitLabelCamera(focus + offset, focus,
                                                   fovDeg, nearPlane, farPlane));
        };

        static constexpr std::array<float, 12> yawOffsets = {
            0.0f, 30.0f, -30.0f, 60.0f, -60.0f, 90.0f,
            -90.0f, 120.0f, -120.0f, 150.0f, -150.0f, 180.0f};
        static constexpr std::array<float, 4> pitchOffsets = {0.0f, 18.0f, -16.0f, 32.0f};

        for (float pitchDeg : pitchOffsets)
        {
            for (float yawDeg : yawOffsets)
            {
                if (yawDeg == 0.0f && pitchDeg == 0.0f)
                {
                    continue;
                }
                addOrbitView(yawDeg, pitchDeg);
            }
        }

        return cameras;
    }

    void removeGeneratedAutoLabelFiles(const std::filesystem::path &dir, std::initializer_list<std::string_view> prefixes)
    {
        if (!std::filesystem::exists(dir))
        {
            return;
        }

        for (const auto &entry : std::filesystem::directory_iterator(dir))
        {
            if (!entry.is_regular_file())
            {
                continue;
            }

            const std::string filename = entry.path().filename().string();
            const bool generatedFile = std::any_of(prefixes.begin(), prefixes.end(), [&](std::string_view prefix)
                                                   { return filename.rfind(prefix, 0) == 0; });
            if (generatedFile)
            {
                std::filesystem::remove(entry.path());
            }
        }
    }

    bool isCaptureFormatSupported(vk::Format format)
    {
        switch (format)
        {
        case vk::Format::eB8G8R8A8Unorm:
        case vk::Format::eB8G8R8A8Srgb:
        case vk::Format::eR8G8B8A8Unorm:
        case vk::Format::eR8G8B8A8Srgb:
            return true;
        default:
            return false;
        }
    }

    void appendBigEndian32(std::vector<uint8_t> &bytes, uint32_t value)
    {
        bytes.push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
        bytes.push_back(static_cast<uint8_t>(value & 0xFFu));
    }

    uint32_t crc32(const uint8_t *data, size_t size)
    {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < size; i++)
        {
            crc ^= data[i];
            for (int bit = 0; bit < 8; bit++)
            {
                crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1u)) : (crc >> 1u);
            }
        }
        return ~crc;
    }

    uint32_t adler32(const std::vector<uint8_t> &data)
    {
        constexpr uint32_t mod = 65521u;
        uint32_t a = 1u;
        uint32_t b = 0u;
        for (uint8_t byte : data)
        {
            a = (a + byte) % mod;
            b = (b + a) % mod;
        }
        return (b << 16u) | a;
    }

    void writePngChunk(std::vector<uint8_t> &png, const char type[4], const std::vector<uint8_t> &data)
    {
        appendBigEndian32(png, static_cast<uint32_t>(data.size()));
        const size_t crcStart = png.size();
        png.insert(png.end(), type, type + 4);
        png.insert(png.end(), data.begin(), data.end());
        appendBigEndian32(png, crc32(png.data() + crcStart, png.size() - crcStart));
    }

    constexpr const char *kPresetPngKeyword = "ReLightGS-Preset";

    uint32_t readBigEndian32(const uint8_t *bytes)
    {
        return (static_cast<uint32_t>(bytes[0]) << 24u) |
               (static_cast<uint32_t>(bytes[1]) << 16u) |
               (static_cast<uint32_t>(bytes[2]) << 8u) |
               static_cast<uint32_t>(bytes[3]);
    }

    std::vector<uint8_t> makePngITextChunkData(std::string_view keyword, std::string_view text)
    {
        std::vector<uint8_t> data;
        data.reserve(keyword.size() + text.size() + 5);
        data.insert(data.end(), keyword.begin(), keyword.end());
        data.push_back(0u); // keyword terminator
        data.push_back(0u); // compression flag: uncompressed
        data.push_back(0u); // compression method
        data.push_back(0u); // empty language tag
        data.push_back(0u); // empty translated keyword
        data.insert(data.end(), text.begin(), text.end());
        return data;
    }

    bool readPngEmbeddedText(const std::string &path, std::string_view wantedKeyword, std::string &out)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return false;

        std::vector<uint8_t> png((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        static constexpr uint8_t signature[8] = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};
        if (png.size() < sizeof(signature) || std::memcmp(png.data(), signature, sizeof(signature)) != 0)
            return false;

        size_t offset = sizeof(signature);
        while (offset + 12u <= png.size())
        {
            const uint32_t length = readBigEndian32(png.data() + offset);
            const size_t typeStart = offset + 4u;
            const size_t dataStart = offset + 8u;
            const size_t dataEnd = dataStart + static_cast<size_t>(length);
            const size_t nextChunk = dataEnd + 4u;
            if (dataEnd < dataStart || nextChunk < dataEnd || nextChunk > png.size())
                return false;

            const char *type = reinterpret_cast<const char *>(png.data() + typeStart);
            const uint8_t *data = png.data() + dataStart;

            if (std::memcmp(type, "iTXt", 4) == 0)
            {
                size_t pos = 0;
                while (pos < length && data[pos] != 0u)
                    pos++;
                if (pos >= length)
                {
                    offset = nextChunk;
                    continue;
                }

                std::string keyword(reinterpret_cast<const char *>(data), pos);
                pos++;
                if (pos + 2u > length)
                {
                    offset = nextChunk;
                    continue;
                }

                const uint8_t compressionFlag = data[pos++];
                pos++; // compression method

                while (pos < length && data[pos] != 0u)
                    pos++;
                if (pos >= length)
                {
                    offset = nextChunk;
                    continue;
                }
                pos++;

                while (pos < length && data[pos] != 0u)
                    pos++;
                if (pos >= length)
                {
                    offset = nextChunk;
                    continue;
                }
                pos++;

                if (keyword.size() == wantedKeyword.size() &&
                    std::equal(keyword.begin(), keyword.end(), wantedKeyword.begin()) &&
                    compressionFlag == 0u)
                {
                    out.assign(reinterpret_cast<const char *>(data + pos), length - pos);
                    return true;
                }
            }
            else if (std::memcmp(type, "tEXt", 4) == 0)
            {
                size_t pos = 0;
                while (pos < length && data[pos] != 0u)
                    pos++;
                if (pos < length)
                {
                    std::string keyword(reinterpret_cast<const char *>(data), pos);
                    if (keyword.size() == wantedKeyword.size() &&
                        std::equal(keyword.begin(), keyword.end(), wantedKeyword.begin()))
                    {
                        pos++;
                        out.assign(reinterpret_cast<const char *>(data + pos), length - pos);
                        return true;
                    }
                }
            }
            else if (std::memcmp(type, "IEND", 4) == 0)
            {
                break;
            }

            offset = nextChunk;
        }

        return false;
    }

    std::vector<uint8_t> makeZlibStoredStream(const std::vector<uint8_t> &data)
    {
        std::vector<uint8_t> stream;
        stream.reserve(data.size() + (data.size() / 65535u + 1u) * 5u + 6u);
        stream.push_back(0x78u);
        stream.push_back(0x01u);

        size_t offset = 0;
        do
        {
            const size_t remaining = data.size() - offset;
            const uint16_t blockSize = static_cast<uint16_t>(std::min<size_t>(remaining, 65535u));
            const bool finalBlock = offset + blockSize >= data.size();
            stream.push_back(finalBlock ? 0x01u : 0x00u);
            stream.push_back(static_cast<uint8_t>(blockSize & 0xFFu));
            stream.push_back(static_cast<uint8_t>((blockSize >> 8u) & 0xFFu));
            const uint16_t inverseSize = static_cast<uint16_t>(~blockSize);
            stream.push_back(static_cast<uint8_t>(inverseSize & 0xFFu));
            stream.push_back(static_cast<uint8_t>((inverseSize >> 8u) & 0xFFu));
            stream.insert(stream.end(), data.begin() + offset, data.begin() + offset + blockSize);
            offset += blockSize;
        } while (offset < data.size());

        appendBigEndian32(stream, adler32(data));
        return stream;
    }

    void saveSwapchainPng(const uint8_t *pixels, uint32_t width, uint32_t height,
                          vk::Format format, const std::string &path,
                          std::string_view embeddedPresetJson = {},
                          bool withAlpha = false, bool whiteBg = false)
    {
        if (!isCaptureFormatSupported(format))
        {
            throw std::runtime_error("Unsupported swapchain format for frame capture");
        }

        const bool bgra = format == vk::Format::eB8G8R8A8Unorm || format == vk::Format::eB8G8R8A8Srgb;
        const int rIndex = bgra ? 2 : 0;
        const int gIndex = 1;
        const int bIndex = bgra ? 0 : 2;
        const int aIndex = 3;

        const uint32_t channels = withAlpha ? 4u : 3u;
        std::vector<uint8_t> raw;
        raw.reserve(static_cast<size_t>(height) * (static_cast<size_t>(width) * channels + 1u));
        for (uint32_t y = 0; y < height; y++)
        {
            raw.push_back(0u);
            for (uint32_t x = 0; x < width; x++)
            {
                const uint8_t *src = pixels + (static_cast<size_t>(y) * width + x) * 4;
                if (whiteBg)
                {
                    const float a = src[aIndex] / 255.0f;
                    raw.push_back(static_cast<uint8_t>(std::round(src[rIndex] * a + 255.0f * (1.0f - a))));
                    raw.push_back(static_cast<uint8_t>(std::round(src[gIndex] * a + 255.0f * (1.0f - a))));
                    raw.push_back(static_cast<uint8_t>(std::round(src[bIndex] * a + 255.0f * (1.0f - a))));
                }
                else
                {
                    raw.push_back(src[rIndex]);
                    raw.push_back(src[gIndex]);
                    raw.push_back(src[bIndex]);
                    if (withAlpha)
                        raw.push_back(src[aIndex]);
                }
            }
        }

        std::vector<uint8_t> png = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};

        std::vector<uint8_t> ihdr;
        ihdr.reserve(13);
        appendBigEndian32(ihdr, width);
        appendBigEndian32(ihdr, height);
        ihdr.push_back(8u);                    // bit depth
        ihdr.push_back(withAlpha ? 6u : 2u);   // 6=RGBA, 2=RGB
        ihdr.push_back(0u); // deflate compression
        ihdr.push_back(0u); // adaptive filtering
        ihdr.push_back(0u); // no interlace
        writePngChunk(png, "IHDR", ihdr);
        if (!embeddedPresetJson.empty())
        {
            writePngChunk(png, "iTXt", makePngITextChunkData(kPresetPngKeyword, embeddedPresetJson));
        }
        writePngChunk(png, "IDAT", makeZlibStoredStream(raw));
        writePngChunk(png, "IEND", {});

        std::ofstream out(path, std::ios::binary);
        if (!out)
        {
            throw std::runtime_error("Failed to open frame capture file for writing");
        }
        out.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    }

    void saveRgba32fGrayscalePreviewPng(const float *pixels, uint32_t width, uint32_t height,
                                        const std::filesystem::path &path, uint32_t maxDimension = 1024u)
    {
        if (!pixels || width == 0u || height == 0u)
            return;

        const uint32_t maxWH = std::max(width, height);
        const float scale = maxWH > maxDimension
                                ? static_cast<float>(maxDimension) / static_cast<float>(maxWH)
                                : 1.0f;
        const uint32_t outW = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(width) * scale)));
        const uint32_t outH = std::max(1u, static_cast<uint32_t>(std::round(static_cast<float>(height) * scale)));

        std::vector<uint8_t> rgba(static_cast<size_t>(outW) * outH * 4u, 255u);
        for (uint32_t y = 0; y < outH; y++)
        {
            const uint32_t sy = std::min(height - 1u, static_cast<uint32_t>((static_cast<uint64_t>(y) * height) / outH));
            for (uint32_t x = 0; x < outW; x++)
            {
                const uint32_t sx = std::min(width - 1u, static_cast<uint32_t>((static_cast<uint64_t>(x) * width) / outW));
                const float v = std::clamp(pixels[(static_cast<size_t>(sy) * width + sx) * 4u], 0.0f, 1.0f);
                const uint8_t b = static_cast<uint8_t>(std::round(v * 255.0f));
                uint8_t *dst = rgba.data() + (static_cast<size_t>(y) * outW + x) * 4u;
                dst[0] = b;
                dst[1] = b;
                dst[2] = b;
                dst[3] = 255u;
            }
        }

        std::filesystem::create_directories(path.parent_path());
        saveSwapchainPng(rgba.data(), outW, outH, vk::Format::eR8G8B8A8Unorm, path.string());
    }

    std::string sanitizeCaptureToken(const std::string &value, const std::string &fallback)
    {
        std::string token;
        token.reserve(value.size());
        bool lastWasDash = false;
        for (unsigned char c : value)
        {
            if (std::isalnum(c))
            {
                token.push_back(static_cast<char>(std::tolower(c)));
                lastWasDash = false;
            }
            else if (!lastWasDash)
            {
                token.push_back('-');
                lastWasDash = true;
            }
        }

        while (!token.empty() && token.front() == '-')
            token.erase(token.begin());
        while (!token.empty() && token.back() == '-')
            token.pop_back();

        if (token.empty())
            token = fallback;
        if (token.size() > 64)
            token.resize(64);
        while (!token.empty() && token.back() == '-')
            token.pop_back();
        return token.empty() ? fallback : token;
    }

    const char *materialPreviewModeName(int mode)
    {
        switch (mode)
        {
        case 1:
            return "material-all";
        case 2:
            return "material-roughness";
        case 3:
            return "material-metallic";
        case 4:
            return "material-single";
        default:
            return "material";
        }
    }

    const char *captureViewModeName(const GUIManager &gui)
    {
        if (gui.materialPreviewMode != 0)
            return materialPreviewModeName(gui.materialPreviewMode);
        if (gui.depthVizEnabled)
            return "depth";
        if (gui.litVizEnabled && gui.showLabels)
            return "label";
        if (gui.litVizEnabled)
            return "lit";
        if (gui.normalVizEnabled)
            return "normal";
        return "initial";
    }

    std::string captureDepthModeName(const GUIManager &gui)
    {
        if (gui.radeDepthEnabled && gui.isoDepthEnabled)
            return "depth-rade-iso";
        if (gui.radeDepthEnabled)
            return "depth-rade";
        if (gui.isoDepthEnabled)
            return "depth-iso";
        return "depth-standard";
    }

    const char *captureDepthFilterModeName(int mode)
    {
        switch (mode)
        {
        case 0:
            return "filter-none";
        case 1:
            return "filter-bilateral";
        case 2:
            return "filter-guided";
        default:
            return "filter-unknown";
        }
    }

    const char *captureNormalModeName(int mode)
    {
        switch (mode)
        {
        case 0:
            return "normal-cross";
        case 1:
            return "normal-plane";
        case 2:
            return "normal-rade-grad";
        case 3:
            return "normal-sigma-plane";
        default:
            return "normal-unknown";
        }
    }

    std::string captureShadowModeName(const GUIManager &gui)
    {
        if (!gui.shadowsEnabled)
            return "shadow-off";

        switch (gui.shadowDepthMode)
        {
        case 0:
            return "shadow-weighted";
        case 1:
            return "shadow-rade";
        case 2:
            return "shadow-iso";
        default:
            return "shadow-unknown";
        }
    }

    std::filesystem::path captureDirectoryForScene(const std::string &scenePathText)
    {
        namespace fs = std::filesystem;
        const fs::path repoRoot = fs::path(__FILE__).parent_path().parent_path();
        const fs::path dataRoot = repoRoot / "data";

        if (scenePathText.empty())
            return dataRoot / "captures";

        const fs::path scenePath = fs::absolute(fs::path(scenePathText)).lexically_normal();
        const fs::path dataRootAbs = fs::absolute(dataRoot).lexically_normal();
        std::error_code ec;
        const fs::path sceneRelativeToData = fs::relative(scenePath, dataRootAbs, ec);
        if (!ec && !sceneRelativeToData.empty())
        {
            auto firstPart = sceneRelativeToData.begin();
            if (firstPart != sceneRelativeToData.end() && *firstPart != ".." && *firstPart != ".")
            {
                auto secondPart = firstPart;
                ++secondPart;
                if (secondPart == sceneRelativeToData.end())
                    return dataRootAbs / scenePath.stem() / "captures";

                return dataRootAbs / *firstPart / "captures";
            }
        }

        return scenePath.parent_path() / "captures";
    }

    std::filesystem::path autoLabelDirectoryForScene(const std::string &scenePathText)
    {
        return captureDirectoryForScene(scenePathText).parent_path() / "autolabel";
    }

    std::filesystem::path aoDirectoryForScene(const std::string &scenePathText)
    {
        return captureDirectoryForScene(scenePathText).parent_path() / "ao";
    }

    std::filesystem::path gaussianSSAOCachePathForScene(const std::string &scenePathText)
    {
        return aoDirectoryForScene(scenePathText) / "gaussian_ssao.bin";
    }

    struct GaussianSSAOCacheHeader
    {
        uint32_t magic = 0x4F415347u; // "GSAO"
        uint32_t version = 1u;
        uint32_t numGaussians = 0u;
        uint32_t bakeResolution = 0u;
        uint32_t requestedViews = 0u;
        uint32_t usedViews = 0u;
        uint32_t ssaoSamples = 0u;
        uint32_t normalEstMode = 0u;
        uint32_t depthFilterMode = 0u;
        uint32_t isoDepthMode = 0u;
        float ssaoRadius = 0.0f;
        float ssaoBias = 0.0f;
        float ssaoStrength = 0.0f;
    };

    std::string makeCapturePath(uint32_t index, const GUIManager &gui, const std::string &scenePathText)
    {
        namespace fs = std::filesystem;
        const fs::path captureDir = captureDirectoryForScene(scenePathText);
        fs::create_directories(captureDir);

        const std::string sceneToken = sanitizeCaptureToken(
            fs::path(gui.sceneName).stem().string(),
            gui.sceneLoaded ? "scene" : "no-scene");
        const bool includeDepthMode = gui.depthVizEnabled || gui.normalVizEnabled || gui.litVizEnabled ||
                                      gui.radeDepthEnabled || gui.isoDepthEnabled;
        const bool includeDepthFilterMode = gui.depthVizEnabled || gui.normalVizEnabled || gui.litVizEnabled;
        const bool includeNormalMode = gui.normalVizEnabled || gui.litVizEnabled;
        const bool includeShadowMode = gui.litVizEnabled;
        auto buildPath = [&](uint32_t captureIndex)
        {
            std::ostringstream name;
            name << sceneToken << "_" << captureViewModeName(gui);

            if (includeDepthMode)
                name << "_" << captureDepthModeName(gui);

            if (includeDepthFilterMode)
                name << "_" << captureDepthFilterModeName(gui.depthFilterMode);

            if (includeNormalMode)
                name << "_" << captureNormalModeName(gui.normalEstMode);

            if (includeShadowMode)
                name << "_" << captureShadowModeName(gui);

            name << "_" << std::setw(3) << std::setfill('0') << captureIndex << ".png";
            return captureDir / name.str();
        };

        fs::path path = buildPath(index);
        while (fs::exists(path))
        {
            index++;
            path = buildPath(index);
        }
        return path.string();
    }

    std::filesystem::path numberedAutoLabelPath(const std::filesystem::path &dir,
                                                const char *prefix,
                                                int index,
                                                const char *extension)
    {
        std::ostringstream name;
        name << prefix << std::setw(3) << std::setfill('0') << index << extension;
        return dir / name.str();
    }

    std::string smoothedLabelCachePath(const std::string &scenePath)
    {
        return scenePath + ".labels.bin";
    }

    std::string rawLabelCachePath(const std::string &scenePath)
    {
        return scenePath + ".labels.raw.bin";
    }

    std::string labelCaptureDebugPath(const std::string &scenePath)
    {
        return scenePath + ".label_captures.bin";
    }

    static constexpr uint32_t CAPTURE_DEBUG_MAGIC   = 0x43415053u; // "CAPS"
    static constexpr uint32_t CAPTURE_DEBUG_VERSION = 1u;

    void saveLabelCaptures(const std::string &scenePath,
                           const std::vector<GUIManager::AutoLabelCapture> &caps)
    {
        std::ofstream f(labelCaptureDebugPath(scenePath), std::ios::binary);
        if (!f) return;
        f.write(reinterpret_cast<const char*>(&CAPTURE_DEBUG_MAGIC),   4);
        f.write(reinterpret_cast<const char*>(&CAPTURE_DEBUG_VERSION), 4);
        uint32_t cnt = static_cast<uint32_t>(caps.size());
        f.write(reinterpret_cast<const char*>(&cnt), 4);
        uint32_t stride = sizeof(GUIManager::AutoLabelCapture);
        f.write(reinterpret_cast<const char*>(&stride), 4);
        f.write(reinterpret_cast<const char*>(caps.data()), caps.size() * stride);
    }

    bool loadLabelCaptures(const std::string &scenePath,
                           std::vector<GUIManager::AutoLabelCapture> &caps)
    {
        std::ifstream f(labelCaptureDebugPath(scenePath), std::ios::binary);
        if (!f) return false;
        uint32_t magic, version, cnt, stride;
        f.read(reinterpret_cast<char*>(&magic),   4);
        f.read(reinterpret_cast<char*>(&version), 4);
        f.read(reinterpret_cast<char*>(&cnt),     4);
        f.read(reinterpret_cast<char*>(&stride),  4);
        if (magic != CAPTURE_DEBUG_MAGIC || version != CAPTURE_DEBUG_VERSION)
            return false;
        if (stride != sizeof(GUIManager::AutoLabelCapture))
            return false;
        caps.resize(cnt);
        f.read(reinterpret_cast<char*>(caps.data()), cnt * stride);
        return f.good();
    }

    bool hasExtension(const std::string &path, const char *extension)
    {
        std::string ext = std::filesystem::path(path).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c)
                       { return static_cast<char>(std::tolower(c)); });
        return ext == extension;
    }

    std::string jsonEscape(const std::string &value)
    {
        std::string out;
        out.reserve(value.size());
        for (char c : value)
        {
            switch (c)
            {
            case '\\':
                out += "\\\\";
                break;
            case '"':
                out += "\\\"";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out += c;
                break;
            }
        }
        return out;
    }

    std::string jsonUnescape(const std::string &value)
    {
        std::string out;
        out.reserve(value.size());
        for (size_t i = 0; i < value.size(); i++)
        {
            if (value[i] == '\\' && i + 1 < value.size())
            {
                const char escaped = value[++i];
                switch (escaped)
                {
                case '\\':
                    out += '\\';
                    break;
                case '"':
                    out += '"';
                    break;
                case 'n':
                    out += '\n';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 't':
                    out += '\t';
                    break;
                default:
                    out += escaped;
                    break;
                }
            }
            else
            {
                out += value[i];
            }
        }
        return out;
    }

    bool jsonReadString(const std::string &json, const char *key, std::string &out)
    {
        const std::regex re("\"" + std::string(key) + "\"\\s*:\\s*\"((\\\\.|[^\"])*)\"");
        std::smatch match;
        if (!std::regex_search(json, match, re))
            return false;
        out = jsonUnescape(match[1].str());
        return true;
    }

    bool jsonReadBool(const std::string &json, const char *key, bool &out)
    {
        const std::regex re("\"" + std::string(key) + "\"\\s*:\\s*(true|false)");
        std::smatch match;
        if (!std::regex_search(json, match, re))
            return false;
        out = match[1].str() == "true";
        return true;
    }

    bool jsonReadInt(const std::string &json, const char *key, int &out)
    {
        const std::regex re("\"" + std::string(key) + "\"\\s*:\\s*(-?\\d+)");
        std::smatch match;
        if (!std::regex_search(json, match, re))
            return false;
        out = std::stoi(match[1].str());
        return true;
    }

    bool jsonReadFloat(const std::string &json, const char *key, float &out)
    {
        const std::regex re("\"" + std::string(key) + "\"\\s*:\\s*(-?\\d+(\\.\\d+)?([eE][+-]?\\d+)?)");
        std::smatch match;
        if (!std::regex_search(json, match, re))
            return false;
        out = std::stof(match[1].str());
        return true;
    }

    bool jsonReadFloatArray(const std::string &json, const char *key, float *out, size_t count)
    {
        const std::regex re("\"" + std::string(key) + "\"\\s*:\\s*\\[([^\\]]*)\\]");
        std::smatch match;
        if (!std::regex_search(json, match, re))
            return false;

        std::string values = match[1].str();
        std::replace(values.begin(), values.end(), ',', ' ');
        std::stringstream ss(values);
        for (size_t i = 0; i < count; i++)
        {
            if (!(ss >> out[i]))
                return false;
        }
        return true;
    }

    // Extract the content between the outermost '[' ']' pair at or after startPos.
    std::string extractNestedBrackets(const std::string &s, size_t startPos)
    {
        size_t pos = s.find('[', startPos);
        if (pos == std::string::npos) return "";
        int depth = 0;
        size_t begin = std::string::npos;
        for (size_t i = pos; i < s.size(); i++)
        {
            if (s[i] == '[') { if (depth++ == 0) begin = i + 1; }
            else if (s[i] == ']' && --depth == 0)
                return s.substr(begin, i - begin);
        }
        return "";
    }

    // Extract all floating-point numbers from a string.
    std::vector<float> extractFloatsFromStr(const std::string &s)
    {
        std::vector<float> result;
        const std::regex re(R"(-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)");
        for (auto it = std::sregex_iterator(s.begin(), s.end(), re);
             it != std::sregex_iterator(); ++it)
        {
            try { result.push_back(std::stof((*it)[0].str())); }
            catch (...) {}
        }
        return result;
    }

    void writeJsonArray(std::ostream &out, const char *name, const float *values, size_t count, int indent)
    {
        out << std::string(indent, ' ') << "\"" << name << "\": [";
        for (size_t i = 0; i < count; i++)
        {
            if (i != 0)
                out << ", ";
            out << values[i];
        }
        out << "]";
    }

    void writeJsonVec3(std::ostream &out, const char *name, const glm::vec3 &value, int indent)
    {
        const float values[3] = {value.x, value.y, value.z};
        writeJsonArray(out, name, values, 3, indent);
    }

    std::filesystem::path resolvePresetScenePath(const std::string &presetJson,
                                                 const std::filesystem::path &presetPath)
    {
        std::vector<std::filesystem::path> candidates;
        const char *keys[] = {"scene_path_relative", "scene_path"};
        for (const char *key : keys)
        {
            std::string scenePathText;
            if (!jsonReadString(presetJson, key, scenePathText))
                continue;

            std::filesystem::path scenePath(scenePathText);
            if (scenePath.empty())
                continue;

            if (scenePath.is_relative())
                candidates.push_back(presetPath.parent_path() / scenePath);

            candidates.push_back(scenePath);
        }

        for (const auto &candidate : candidates)
        {
            if (std::filesystem::exists(candidate))
                return candidate;
        }

        return candidates.empty() ? std::filesystem::path{} : candidates.front();
    }

    uint32_t gaussianSSAOBakeResolutionPreset(int requested)
    {
        if (requested >= 4096)
            return 4096u;
        if (requested >= 2048)
            return 2048u;
        if (requested >= 1024)
            return 1024u;
        return 512u;
    }

    uint32_t gaussianSSAOBakeViewPreset(int requested)
    {
        if (requested >= 320)
            return 320u;
        if (requested >= 240)
            return 240u;
        if (requested >= 160)
            return 160u;
        if (requested >= 120)
            return 120u;
        if (requested >= 80)
            return 80u;
        if (requested >= 40)
            return 40u;
        return 24u;
    }

    uint32_t gaussianSSAOPitchCountForViews(uint32_t viewCount)
    {
        if (viewCount <= 24u)
            return 3u;
        if (viewCount >= 224u)
            return 7u;
        return 5u;
    }

    float gaussianSSAOBakeFixedPointScale(uint32_t bakeRes, uint32_t viewCount)
    {
        if (bakeRes >= 4096u || viewCount >= 240u)
            return 1024.0f;
        if (bakeRes >= 2048u || viewCount >= 120u)
            return 4096.0f;
        return 65535.0f;
    }

    // Shared two-tier orbital view generator used by both AO bake and auto label.
    // Tier 1 (up to 40 views): pitch/yaw sweep around captureFocus at user distance.
    // Tier 2 AO   (closeRange=false): AABB-fitted wide-FOV overview at scene-covering distance.
    // Tier 2 label (closeRange=true) : golden-ratio sphere at the same distance as tier 1.
    std::vector<AutoLabeler::LabelCamera> buildOrbitalLabelViews(
        uint32_t viewCount,
        glm::vec3 captureFocus,
        glm::vec3 baseOffset,
        float distance,
        glm::mat4 modelMat,
        const GSScene *scene,
        glm::quat cameraRotation,
        float nearPlane,
        float farPlane,
        float localFov = 60.0f,
        float overviewFov = 28.0f,
        bool closeRangeOverview = false)
    {
        std::vector<AutoLabeler::LabelCamera> cameras;
        cameras.reserve(viewCount);

        auto addOrbitCamera = [&](const glm::vec3 &focus,
                                  const glm::vec3 &seedOffset,
                                  float targetDistance,
                                  float yawDeg,
                                  float pitchDeg,
                                  float fovDeg)
        {
            glm::vec3 offset = glm::vec3(
                glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f)) *
                glm::vec4(seedOffset, 0.0f));

            glm::vec3 viewForward = glm::normalize(-offset);
            glm::vec3 right = glm::cross(viewForward, glm::vec3(0.0f, 1.0f, 0.0f));
            if (glm::dot(right, right) < 1e-6f)
                right = glm::mat3_cast(cameraRotation) * glm::vec3(1.0f, 0.0f, 0.0f);
            right = glm::normalize(right);
            offset = glm::vec3(
                glm::rotate(glm::mat4(1.0f), glm::radians(pitchDeg), right) *
                glm::vec4(offset, 0.0f));
            if (glm::dot(offset, offset) > 1e-6f)
                offset = glm::normalize(offset) * targetDistance;

            cameras.push_back(makeOrbitLabelCamera(focus + offset, focus, fovDeg, nearPlane, farPlane));
        };

        const std::array<float, 7> allPitches = {0.0f, 20.0f, -20.0f, 40.0f, -40.0f, 60.0f, -60.0f};
        const uint32_t localViewCount = std::min(viewCount, 40u);
        const uint32_t localPitchCount = gaussianSSAOPitchCountForViews(localViewCount);
        constexpr uint32_t localYawCount = 8u;
        for (uint32_t pi = 0; pi < localPitchCount && cameras.size() < localViewCount; pi++)
        {
            const float pitchDeg = allPitches[pi];
            for (uint32_t yi = 0; yi < localYawCount && cameras.size() < localViewCount; yi++)
            {
                float yawDeg = 360.0f * static_cast<float>(yi) / static_cast<float>(localYawCount);
                if (yawDeg > 180.0f)
                    yawDeg -= 360.0f;
                addOrbitCamera(captureFocus, baseOffset, distance, yawDeg, pitchDeg, localFov);
            }
        }

        if (cameras.size() < viewCount)
        {
            if (closeRangeOverview)
            {
                // Tier 2 for labeling: moderate zoom-out (2.5x user distance) spread over
                // a full sphere via golden-ratio distribution. Capped at the AABB fitting
                // distance so it never pulls back further than the scene requires.
                float overviewDist = distance * 2.5f;
                if (scene)
                {
                    const glm::vec3 bMin = scene->getBoundsMin();
                    const glm::vec3 bMax = scene->getBoundsMax();
                    glm::vec3 worldMin(0.0f), worldMax(0.0f);
                    bool haveBounds = false;
                    for (uint32_t corner = 0; corner < 8u; corner++)
                    {
                        glm::vec3 p((corner & 1u) ? bMax.x : bMin.x,
                                    (corner & 2u) ? bMax.y : bMin.y,
                                    (corner & 4u) ? bMax.z : bMin.z);
                        p = glm::vec3(modelMat * glm::vec4(p, 1.0f));
                        if (!haveBounds) { worldMin = worldMax = p; haveBounds = true; }
                        else { worldMin = glm::min(worldMin, p); worldMax = glm::max(worldMax, p); }
                    }
                    if (haveBounds)
                    {
                        const float sceneRadius = glm::length(worldMax - worldMin) * 0.5f;
                        const float aabbDist = sceneRadius / std::max(std::tan(glm::radians(localFov * 0.5f)), 1e-3f)
                                               + sceneRadius * 0.5f;
                        overviewDist = std::min(overviewDist, aabbDist);
                        overviewDist = std::max(overviewDist, distance);
                    }
                }

                const uint32_t extra = viewCount - static_cast<uint32_t>(cameras.size());
                for (uint32_t idx = 0; idx < extra; idx++)
                {
                    const float i = static_cast<float>(idx) + 0.5f;
                    const float z = 1.0f - 2.0f * i / static_cast<float>(extra);
                    const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
                    const float theta = 6.28318530718f * i / 1.61803398875f;
                    glm::vec3 dir(std::cos(theta) * r, z, std::sin(theta) * r);
                    if (glm::dot(dir, dir) < 1e-6f)
                        dir = glm::vec3(0.0f, 1.0f, 0.0f);
                    dir = glm::normalize(dir);
                    cameras.push_back(makeOrbitLabelCamera(captureFocus + dir * overviewDist,
                                                           captureFocus, localFov, nearPlane, farPlane));
                }
            }
            else
            {
                // Tier 2 for AO: pull back to fit the whole AABB using a wide overview FOV.
                glm::vec3 worldMin(0.0f);
                glm::vec3 worldMax(0.0f);
                bool haveWorldBounds = false;
                if (scene)
                {
                    const glm::vec3 bMin = scene->getBoundsMin();
                    const glm::vec3 bMax = scene->getBoundsMax();
                    for (uint32_t corner = 0; corner < 8u; corner++)
                    {
                        glm::vec3 p((corner & 1u) ? bMax.x : bMin.x,
                                    (corner & 2u) ? bMax.y : bMin.y,
                                    (corner & 4u) ? bMax.z : bMin.z);
                        p = glm::vec3(modelMat * glm::vec4(p, 1.0f));
                        if (!haveWorldBounds)
                        {
                            worldMin = worldMax = p;
                            haveWorldBounds = true;
                        }
                        else
                        {
                            worldMin = glm::min(worldMin, p);
                            worldMax = glm::max(worldMax, p);
                        }
                    }
                }

                const glm::vec3 sceneFocus = haveWorldBounds ? (worldMin + worldMax) * 0.5f : captureFocus;
                const glm::vec3 sceneExtent = haveWorldBounds ? (worldMax - worldMin) : glm::vec3(distance);
                float sceneRadius = glm::length(sceneExtent) * 0.5f;
                if (!std::isfinite(sceneRadius) || sceneRadius < 0.25f)
                    sceneRadius = std::max(distance, 0.25f);

                const float overviewTan = std::tan(glm::radians(overviewFov) * 0.5f);
                const float overviewDistance = sceneRadius / std::max(overviewTan, 1e-3f) + sceneRadius * 1.35f;
                const std::array<glm::vec3, 14> cardinalDirs = {
                    {{1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, -1.0f},
                     {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {-1.0f, 1.0f, 1.0f},
                     {1.0f, 1.0f, -1.0f}, {-1.0f, 1.0f, -1.0f}, {1.0f, -1.0f, 1.0f}, {-1.0f, -1.0f, 1.0f},
                     {1.0f, -1.0f, -1.0f}, {-1.0f, -1.0f, -1.0f}}};

                for (glm::vec3 dir : cardinalDirs)
                {
                    if (cameras.size() >= viewCount)
                        break;
                    dir = glm::normalize(dir);
                    cameras.push_back(makeOrbitLabelCamera(sceneFocus + dir * overviewDistance,
                                                           sceneFocus, overviewFov, nearPlane, farPlane));
                }

                const uint32_t overviewTotal = std::max(1u, viewCount - localViewCount);
                uint32_t overviewIndex = 0;
                while (cameras.size() < viewCount)
                {
                    const float i = static_cast<float>(overviewIndex++) + 0.5f;
                    const float z = 1.0f - 2.0f * i / static_cast<float>(overviewTotal);
                    const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
                    const float theta = 6.28318530718f * i / 1.61803398875f;
                    glm::vec3 dir(std::cos(theta) * r, z, std::sin(theta) * r);
                    if (glm::dot(dir, dir) < 1e-6f)
                        dir = glm::vec3(0.0f, 1.0f, 0.0f);
                    dir = glm::normalize(dir);
                    cameras.push_back(makeOrbitLabelCamera(sceneFocus + dir * overviewDistance,
                                                           sceneFocus, overviewFov, nearPlane, farPlane));
                }
            }
        }

        return cameras;
    }
}

void Renderer::initialize()
{
    initializeVulkan();
    createGui();
    if (configuration.colorPipeline >= 0)
        guiManager.colorPipeline = configuration.colorPipeline;
    if (configuration.diffuseTransmission >= 0)
        guiManager.hdrDiffuseTransmission = configuration.diffuseTransmission;
    createCommandPool();
    createCubeShadowImages();
    createIblResources();
    if (!configuration.scene.empty() && hasExtension(configuration.scene, ".png"))
    {
        std::string presetPath = configuration.scene;
        configuration.scene.clear();
        loadScene(presetPath);
        return;
    }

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
        createPropertyAccumImage();
        createGaussianIdImage();
        createLabelScratchImage();
        createGaussianMaterialBuffer();
        createShadowDepthAccumImage();
        createShadowAtlas();
        createRenderPipeline();
        createDepthVisualizePipeline();
        createNormalsPipeline();
        createShadowPipelines();
        createAOVolumesPipeline();
        createVoxelizePipeline();
        createGaussianSSAOPipelines();
        createGTAOImages();
        createAODepthPrefilterResources();
        createGTAOPipelines();
        createHBAOpImages();
        createHBAOpPipelines();
        createMXAOPipeline();
        createSSAOStandalonePipeline();
        createLitPipeline();
        createBakeVisibilityPipeline();
        createMaterialLabPipeline();
        recordPreprocessCommandBuffer();
        recordShadowPreprocessCommandBuffer();
        labelRenderCommandBuffer = std::move(context->device->allocateCommandBuffersUnique(
            vk::CommandBufferAllocateInfo(commandPool.get(), vk::CommandBufferLevel::ePrimary, 1))[0]);
        sceneLoaded = true;
        guiManager.sceneLoaded = true;
        auto sep = configuration.scene.find_last_of("\\/");
        guiManager.sceneName = (sep != std::string::npos)
                                   ? configuration.scene.substr(sep + 1)
                                   : configuration.scene;
    }
    else
    {
        createMaterialLabPipeline();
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

    createMaterialLabPipeline();

    if (!sceneLoaded)
        return;

    auto [width, height] = swapchain->swapchainExtent;
    auto tileX = (width + 16 - 1) / 16;
    auto tileY = (height + 16 - 1) / 16;
    tileBoundaryBuffer->realloc(tileX * tileY * sizeof(uint32_t) * 2);

    createDepthAccumImage();
    createColorAccumImage();
    createNormalAccumImage();
    createGTAOImages();
    createAODepthPrefilterResources();
    createGTAOPipelines();
    createHBAOpImages();
    createHBAOpPipelines();
    createMXAOPipeline();
    createSSAOStandalonePipeline();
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

void Renderer::closeScene()
{
    context->device->waitIdle();

    sceneLoaded = false;
    guiManager.sceneLoaded = false;
    guiManager.materialPreviewMode = 0;
    guiManager.pendingReferenceView = false;
    guiManager.autoLabelPending = false;
    guiManager.autoLabelCaptures.clear();
    guiManager.autoLabelDebugSelected = -1;
    guiManager.autoLabelDebugViz = false;
    guiManager.showLabels = false;
    guiManager.sceneName.clear();
    guiManager.gaussianCount = 0;
    rawGaussianLabelMaterials.clear();
    activeLabelMaterialSource = LabelMaterialSource::Default;
    shadowCacheValid = false;
    shadowRenderThisFrame_ = false;
    shadowRefreshPending = false;
    guiManager.shadowBakePending = false;
    guiManager.shadowBaked = false;
    aoBaked = false;
    lastBakedGridRes = 0;
    guiManager.aoBaked = false;
    guiManager.aoEnabled = false;
    guiManager.aoDebugViz = false;
    guiManager.ssaoDebugViz = false;
    guiManager.ssaoEnabled = false;
    gaussianSSAOBaked = false;
    guiManager.gaussianAOBaked = false;
    guiManager.gaussianAOEnabled = false;
    guiManager.gaussianAODebugViz = false;
    guiManager.gaussianAOBakePending = false;
    guiManager.aoVoxelized = false;
    guiManager.aoVoxelizedN = 0;
    sceneVoxelized = false;
    lastVoxelizedN = 0;
    guiManager.aoProbeViz = false;
    guiManager.aoBakedGridResActual = 0;
    configuration.scene.clear();
    sceneShadowGeneration++;

    camera.position = glm::vec3(5.60f, 1.55f, 2.11f);
    camera.rotation = glm::normalize(glm::quat(0.6653047f, -0.0500245f, 0.7427973f, 0.0558512f));
    camera.fov = 45.0f;
    camera.nearPlane = 0.1f;
    camera.farPlane = 1000.0f;
    orbitDistance = glm::length(camera.position);
    orbitTarget = camera.position + glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -orbitDistance);
    syncOrbitFromCamera();
}

void Renderer::resetSceneView()
{
    camera.fov = 60.0f;
    camera.nearPlane = 0.1f;
    camera.farPlane = 2000.0f;

    if (const SceneViewPreset *preset = findSceneViewPreset(configuration.scene))
    {
        setSceneMatrixFromComponents(guiManager.sceneMatrix, preset->scenePosition, preset->sceneRotationDeg);
        camera.position = preset->cameraPosition;
        camera.rotation = glm::normalize(glm::quat(glm::radians(preset->cameraRotationDeg)));
    }
    else
    {
        glm::vec3 boundsMin = scene ? scene->getBoundsMin() : glm::vec3(-1.0f);
        glm::vec3 boundsMax = scene ? scene->getBoundsMax() : glm::vec3(1.0f);
        glm::vec3 sceneCenter = scene ? scene->getCenter() : (boundsMin + boundsMax) * 0.5f;

        glm::mat4 scenePlacement = glm::translate(glm::mat4(1.0f), -sceneCenter) *
                                   glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f),
                                               glm::vec3(1.0f, 0.0f, 0.0f));
        memcpy(guiManager.sceneMatrix, glm::value_ptr(scenePlacement), sizeof(guiManager.sceneMatrix));
        camera.position = glm::vec3(3.25f, 1.25f, -0.32f);
        camera.rotation = glm::normalize(glm::quat(glm::radians(glm::vec3(166.4f, 89.3f, -180.0f))));
    }

    orbitDistance = glm::length(camera.position);
    orbitTarget = camera.position + glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -orbitDistance);

    guiManager.cameraMode = 0;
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

void Renderer::applyPendingCameraPose()
{
    if (!guiManager.cameraPosePending)
    {
        return;
    }

    camera.position = glm::vec3(guiManager.pendingCameraPos[0],
                                guiManager.pendingCameraPos[1],
                                guiManager.pendingCameraPos[2]);
    camera.rotation = glm::normalize(glm::quat(glm::radians(glm::vec3(
        guiManager.pendingCameraEuler[0],
        guiManager.pendingCameraEuler[1],
        guiManager.pendingCameraEuler[2]))));

    guiManager.cameraPosePending = false;

    if (guiManager.cameraMode == 0)
    {
        const float distance = (std::isfinite(orbitDistance) && orbitDistance > 0.001f) ? orbitDistance : 1.0f;
        const glm::vec3 forward = glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
        orbitTarget = camera.position + forward * distance;
        syncOrbitFromCamera();
    }

    const auto euler = glm::degrees(glm::eulerAngles(camera.rotation));
    guiManager.pushCameraInfo(camera.position.x, camera.position.y, camera.position.z,
                              euler.x, euler.y, euler.z);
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
    if (hasExtension(path, ".png"))
    {
        loadScenePresetImage(path);
        return;
    }

    context->device->waitIdle();
    configuration.scene = path;
    sortBufferSizeMultiplier = 1;
    guiManager.materialPreviewMode = 0;

    // Destroy all pipelines (and their UniqueDescriptorSets) before resetDescriptorPool.
    // resetDescriptorPool invalidates existing VkDescriptorSet handles; if UniqueDescriptorSet
    // destructors fire afterwards they call vkFreeDescriptorSets on dead handles → crash.
    inputSet.reset();
    labelOutputSet.reset();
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
    materialLabPipeline.reset();
    shadowPreprocessPipeline.reset();
    shadowPrefixSumPipeline.reset();
    shadowPreprocessSortPipeline.reset();
    shadowTileBoundaryPipeline.reset();
    shadowRenderPipeline.reset();
    bakeVisibilityPipeline.reset();
    bakeGaussianSSAOPipeline.reset();
    finalizeGaussianSSAOPipeline.reset();
    gaussianSSAOBakeRenderOutputSet.reset();
    gtaoPrefilterPipeline.reset();
    gtaoMainPipeline.reset();
    hbaoMainPipeline.reset();
    gtaoDenoiseAtoBPipeline.reset();
    gtaoDenoiseBtoAPipeline.reset();
    gtaoDenoiseFinalFromAPipeline.reset();
    gtaoDenoiseFinalFromBPipeline.reset();
    hbaoDenoisePipeline.reset();
    hbaopAOPipeline.reset();
    hbaopBlurXPipeline.reset();
    hbaopBlurYPipeline.reset();
    mxaoAOPipeline.reset();
    ssaoStandalonePipeline.reset();
    aoDepthPrefilterPipeline.reset();
    // IBL pipelines survive scene reloads (they're re-used), but their descriptor sets
    // must be freed before the pool reset, otherwise vkFreeDescriptorSets on stale handles
    // corrupts the pool and later causes crashes in unrelated pipelines.
    if (prefilterEnvPipeline)
    {
        prefilterEnvPipeline->addDescriptorSet(0, nullptr);
        prefilterEnvPipeline->addDescriptorSet(1, nullptr);
    }
    if (irradianceConvPipeline)
    {
        irradianceConvPipeline->addDescriptorSet(0, nullptr);
        irradianceConvPipeline->addDescriptorSet(1, nullptr);
    }
    sceneShadowGeneration++;
    shadowCacheValid = false;
    shadowRenderThisFrame_ = false;
    shadowRefreshPending = guiManager.litVizEnabled && guiManager.shadowsEnabled;
    guiManager.shadowBakePending = false;
    guiManager.shadowBaked = false;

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
    createPropertyAccumImage();
    createGaussianIdImage();
    createLabelScratchImage();
    createGaussianMaterialBuffer();
    createShadowDepthAccumImage();
    createShadowAtlas();
    createRenderPipeline();
    createDepthVisualizePipeline();
    createNormalsPipeline();
    createShadowPipelines();
    createAOVolumesPipeline();
    createVoxelizePipeline();
    createGaussianSSAOPipelines();
    createGTAOImages();
    createAODepthPrefilterResources();
    createGTAOPipelines();
    createHBAOpImages();
    createHBAOpPipelines();
    createMXAOPipeline();
    createSSAOStandalonePipeline();
    createLitPipeline();
    createBakeVisibilityPipeline();
    createMaterialLabPipeline();
    recordPreprocessCommandBuffer();
    recordShadowPreprocessCommandBuffer();
    if (!labelRenderCommandBuffer)
    {
        labelRenderCommandBuffer = std::move(context->device->allocateCommandBuffersUnique(
            vk::CommandBufferAllocateInfo(commandPool.get(), vk::CommandBufferLevel::ePrimary, 1))[0]);
    }
    sceneLoaded = true;
    guiManager.sceneLoaded = true;
    auto sep = path.find_last_of("\\/");
    guiManager.sceneName = (sep != std::string::npos) ? path.substr(sep + 1) : path;
}

void Renderer::loadScenePresetImage(const std::string &path)
{
    std::string json;
    if (!readPngEmbeddedText(path, kPresetPngKeyword, json))
    {
        spdlog::warn("Viewer preset: image does not contain embedded preset JSON: {}", path);
        return;
    }

    loadScenePresetFromJson(json, std::filesystem::path(path));
}

void Renderer::applyRenderSettingsFromJson(const std::string &json)
{
    // Render quality settings only — does NOT touch scene path, camera, sceneMatrix, or envmap path.
    jsonReadBool(json, "iso_depth_enabled",       guiManager.isoDepthEnabled);
    jsonReadFloat(json, "iso_depth_threshold",    guiManager.isoDepthThreshold);
    jsonReadInt(json, "normal_est_mode",           guiManager.normalEstMode);
    jsonReadInt(json, "depth_filter_mode",         guiManager.depthFilterMode);
    jsonReadFloat(json, "depth_filter_sharpness",  guiManager.depthFilterSharpness);
    jsonReadFloat(json, "depth_filter_epsilon",    guiManager.depthFilterEpsilon);
    jsonReadFloat(json, "env_map_intensity",       guiManager.envMapIntensity);
    jsonReadFloat(json, "env_map_rotation_x",      guiManager.envMapRotationX);
    jsonReadFloat(json, "env_map_rotation_y",      guiManager.envMapRotationY);
    jsonReadFloat(json, "env_map_rotation_z",      guiManager.envMapRotationZ);
    jsonReadFloat(json, "shadow_bias",             guiManager.shadowBias);
    jsonReadBool(json, "ao_enabled",               guiManager.aoEnabled);
    jsonReadFloat(json, "ao_strength",             guiManager.aoStrength);
    jsonReadInt(json, "screen_space_ao_mode",      guiManager.screenSpaceAOMode);
    jsonReadBool(json, "gaussian_ao_enabled",      guiManager.gaussianAOEnabled);
    jsonReadFloat(json, "gaussian_ao_strength",    guiManager.gaussianAOStrength);
    jsonReadFloat(json, "gtao_strength",           guiManager.gtaoStrength);
    jsonReadBool(json, "show_undefined_material",  guiManager.showUndefinedMaterial);
    jsonReadFloat(json, "undefined_roughness",     guiManager.undefinedRoughness);
    jsonReadFloat(json, "undefined_metallic",      guiManager.undefinedMetallic);
    jsonReadFloat(json, "undefined_diffuse",       guiManager.undefinedDiffuse);
    jsonReadFloat(json, "undefined_specular",      guiManager.undefinedSpecular);
    {   // SH bands used for the Gaussian colour (bits 0-3 = L0-L3); absent = keep all bands
        int shMask = static_cast<int>(guiManager.shDegreesMask);
        if (jsonReadInt(json, "sh_degrees_mask", shMask))
            guiManager.shDegreesMask = static_cast<uint32_t>(shMask) & 0xFu;
    }
    readColorPipelineSettings(json);
}

void Renderer::readColorPipelineSettings(const std::string &json)
{
    // Presets saved before the linear-HDR pipeline have no "color_pipeline" key and were
    // tuned for legacy LDR (e.g. env_map_intensity 5): load them as legacy so they
    // render exactly as when they were saved.
    if (!jsonReadInt(json, "color_pipeline", guiManager.colorPipeline))
        guiManager.colorPipeline = 0;
    if (configuration.colorPipeline >= 0)   // --color-pipeline overrides presets
        guiManager.colorPipeline = configuration.colorPipeline;
    jsonReadFloat(json, "exposure",           guiManager.exposure);
    jsonReadInt(json, "output_tonemap",       guiManager.outputTonemap);
    jsonReadInt(json, "hdr_decode_stage",     guiManager.hdrDecodeStage);
    // Older presets retain the current method, even after loading an unclamped ablation.
    if (!jsonReadInt(json, "hdr_gaussian_upper_clamp", guiManager.hdrGaussianUpperClamp))
        guiManager.hdrGaussianUpperClamp = 1;
    jsonReadInt(json, "hdr_composite_space",  guiManager.hdrCompositeSpace);
    jsonReadInt(json, "hdr_diffuse_weight",   guiManager.hdrDiffuseWeight);
    jsonReadInt(json, "hdr_measured_f0",      guiManager.hdrMeasuredF0);
    jsonReadInt(json, "hdr_diffuse_transmission", guiManager.hdrDiffuseTransmission);
    guiManager.colorPipeline     = std::clamp(guiManager.colorPipeline, 0, 1);
    guiManager.outputTonemap     = std::clamp(guiManager.outputTonemap, 0, 1);
    guiManager.hdrDecodeStage    = std::clamp(guiManager.hdrDecodeStage, 1, 2);
    guiManager.hdrGaussianUpperClamp = std::clamp(guiManager.hdrGaussianUpperClamp, 0, 1);
    guiManager.hdrCompositeSpace = std::clamp(guiManager.hdrCompositeSpace, 0, 1);
    guiManager.hdrDiffuseWeight  = std::clamp(guiManager.hdrDiffuseWeight, 0, 1);
    guiManager.hdrMeasuredF0     = std::clamp(guiManager.hdrMeasuredF0, 0, 1);
    guiManager.hdrDiffuseTransmission = std::clamp(guiManager.hdrDiffuseTransmission, 0, 1);
    if (configuration.diffuseTransmission >= 0)   // --diffuse-transmission overrides presets
        guiManager.hdrDiffuseTransmission = configuration.diffuseTransmission;
}

void Renderer::loadScenePresetFromJson(const std::string &json, const std::filesystem::path &presetPath)
{
    const std::string presetName = presetPath.string();
    const std::filesystem::path scenePath = resolvePresetScenePath(json, presetPath);

    if (scenePath.empty())
    {
        spdlog::warn("Viewer preset: {} does not contain a scene_path", presetName);
        return;
    }

    if (!std::filesystem::exists(scenePath))
    {
        spdlog::warn("Viewer preset: scene file does not exist: {}", scenePath.string());
        return;
    }

    loadScene(scenePath.string());

    float cameraPos[3];
    float cameraRot[3];
    if (jsonReadFloatArray(json, "camera_position", cameraPos, 3))
    {
        camera.position = glm::vec3(cameraPos[0], cameraPos[1], cameraPos[2]);
    }
    if (jsonReadFloatArray(json, "camera_rotation_degrees", cameraRot, 3))
    {
        camera.rotation = glm::normalize(glm::quat(glm::radians(glm::vec3(cameraRot[0], cameraRot[1], cameraRot[2]))));
    }
    jsonReadFloat(json, "camera_fov_degrees", camera.fov);
    jsonReadFloat(json, "camera_near_plane", camera.nearPlane);
    jsonReadFloat(json, "camera_far_plane", camera.farPlane);
    jsonReadInt(json, "camera_mode", guiManager.cameraMode);

    float orbitTargetPreset[3];
    if (jsonReadFloatArray(json, "orbit_target", orbitTargetPreset, 3))
    {
        orbitTarget = glm::vec3(orbitTargetPreset[0], orbitTargetPreset[1], orbitTargetPreset[2]);
    }
    jsonReadFloat(json, "orbit_distance", orbitDistance);
    syncOrbitFromCamera();

    jsonReadFloatArray(json, "scene_matrix", guiManager.sceneMatrix, 16);
    jsonReadInt(json, "gizmo_op", guiManager.gizmoOp);
    jsonReadBool(json, "scene_gizmo_enabled", guiManager.sceneGizmoEnabled);
    jsonReadBool(json, "grid_enabled", guiManager.gridEnabled);
    jsonReadFloat(json, "grid_size", guiManager.gridSize);

    jsonReadBool(json, "show_labels", guiManager.showLabels);
    jsonReadBool(json, "show_undefined_material", guiManager.showUndefinedMaterial);
    jsonReadFloat(json, "undefined_roughness", guiManager.undefinedRoughness);
    jsonReadFloat(json, "undefined_metallic",  guiManager.undefinedMetallic);
    jsonReadFloat(json, "undefined_diffuse",   guiManager.undefinedDiffuse);
    jsonReadFloat(json, "undefined_specular",  guiManager.undefinedSpecular);

    jsonReadBool(json, "depth_viz_enabled", guiManager.depthVizEnabled);
    jsonReadFloat(json, "depth_viz_near", guiManager.depthVizNear);
    jsonReadFloat(json, "depth_viz_far", guiManager.depthVizFar);
    jsonReadBool(json, "rade_depth_enabled", guiManager.radeDepthEnabled);
    jsonReadBool(json, "iso_depth_enabled", guiManager.isoDepthEnabled);
    jsonReadFloat(json, "iso_depth_threshold", guiManager.isoDepthThreshold);
    jsonReadBool(json, "normal_viz_enabled", guiManager.normalVizEnabled);
    jsonReadInt(json, "normal_est_mode", guiManager.normalEstMode);
    jsonReadInt(json, "depth_filter_mode", guiManager.depthFilterMode);
    jsonReadFloat(json, "depth_filter_sharpness", guiManager.depthFilterSharpness);
    jsonReadFloat(json, "depth_filter_epsilon", guiManager.depthFilterEpsilon);
    jsonReadBool(json, "lit_viz_enabled", guiManager.litVizEnabled);

    jsonReadBool(json, "shadows_enabled", guiManager.shadowsEnabled);
    jsonReadInt(json, "shadow_update_mode", guiManager.shadowUpdateMode);
    jsonReadBool(json, "shadow_baked", guiManager.shadowBaked);
    jsonReadInt(json, "shadow_depth_mode", guiManager.shadowDepthMode);
    jsonReadFloat(json, "shadow_iso_threshold", guiManager.shadowIsoThreshold);
    jsonReadFloat(json, "shadow_bias", guiManager.shadowBias);

    jsonReadInt(json, "light_type", guiManager.lightType);
    jsonReadBool(json, "light_gizmo_enabled", guiManager.lightGizmoEnabled);
    jsonReadFloatArray(json, "light_matrix", guiManager.lightMatrix, 16);
    jsonReadFloatArray(json, "light_position_world", guiManager.lightPositionWorld, 3);
    jsonReadFloatArray(json, "light_direction", guiManager.lightDirection, 3);
    jsonReadFloat(json, "light_range", guiManager.lightRange);
    jsonReadFloatArray(json, "light_color", guiManager.lightColor, 3);
    jsonReadFloat(json, "light_intensity", guiManager.lightIntensity);
    jsonReadFloatArray(json, "light_ambient_color", guiManager.lightAmbientColor, 3);
    jsonReadFloat(json, "light_ambient_strength", guiManager.lightAmbientStrength);
    jsonReadFloat(json, "light_specular_strength", guiManager.lightSpecularStrength);

    jsonReadInt(json, "material_preview_mode", guiManager.materialPreviewMode);
    jsonReadInt(json, "preview_material_id", guiManager.previewMaterialId);
    jsonReadFloat(json, "preview_roughness_override", guiManager.previewRoughnessOvr);
    jsonReadFloat(json, "preview_metallic_override", guiManager.previewMetallicOvr);
    jsonReadFloat(json, "preview_diffuse_override", guiManager.previewDiffuseOvr);
    jsonReadFloat(json, "preview_specular_override", guiManager.previewSpecularOvr);
    jsonReadBool(json, "ml_analytic_light_enabled", guiManager.mlAnalyticLightEnabled);
    jsonReadFloat(json, "ml_env_map_rotation_x", guiManager.mlEnvMapRotationX);
    jsonReadFloat(json, "ml_env_map_rotation_y", guiManager.mlEnvMapRotationY);
    jsonReadFloat(json, "ml_env_map_rotation_z", guiManager.mlEnvMapRotationZ);

    // Visualization
    {
        uint32_t shMask = guiManager.shDegreesMask;
        if (jsonReadInt(json, "sh_degrees_mask", reinterpret_cast<int&>(shMask)))
            guiManager.shDegreesMask = shMask;
    }

    // Lighting extras
    jsonReadBool(json, "direct_light_enabled", guiManager.directLightEnabled);
    jsonReadFloat(json, "spot_inner_angle", guiManager.spotInnerAngle);
    jsonReadFloat(json, "spot_outer_angle", guiManager.spotOuterAngle);
    jsonReadInt(json, "shadow_debug_mode", guiManager.shadowDebugMode);

    // Multi-light array (overrides single-light legacy fields when present).
    {
        int lc = 0;
        if (jsonReadInt(json, "lights_count", lc) && lc > 0)
        {
            lc = std::min(lc, GUIManager::MAX_LIGHTS);
            std::vector<float> typ(lc, 0), en(lc, 1), cs(lc, 1), rng(lc, 20), inten(lc, 2), si(lc, 20), so(lc, 30);
            std::vector<float> pos(lc * 3, 0), dir(lc * 3, 0), col(lc * 3, 1);
            jsonReadFloatArray(json, "lights_type", typ.data(), lc);
            jsonReadFloatArray(json, "lights_enabled", en.data(), lc);
            jsonReadFloatArray(json, "lights_cast_shadow", cs.data(), lc);
            jsonReadFloatArray(json, "lights_range", rng.data(), lc);
            jsonReadFloatArray(json, "lights_intensity", inten.data(), lc);
            jsonReadFloatArray(json, "lights_spot_inner", si.data(), lc);
            jsonReadFloatArray(json, "lights_spot_outer", so.data(), lc);
            jsonReadFloatArray(json, "lights_position", pos.data(), lc * 3);
            jsonReadFloatArray(json, "lights_direction", dir.data(), lc * 3);
            jsonReadFloatArray(json, "lights_color", col.data(), lc * 3);

            guiManager.lights.clear();
            for (int i = 0; i < lc; i++)
            {
                GUIManager::Light L;
                L.type = static_cast<int>(typ[i]);
                L.enabled = en[i] != 0.0f;
                L.castsShadow = cs[i] != 0.0f;
                L.range = rng[i];
                L.intensity = inten[i];
                L.spotInnerAngle = si[i];
                L.spotOuterAngle = so[i];
                for (int k = 0; k < 3; k++)
                {
                    L.position[k]  = pos[i * 3 + k];
                    L.direction[k] = dir[i * 3 + k];
                    L.color[k]     = col[i * 3 + k];
                }
                guiManager.lights.push_back(L);
            }
            int sel = 0;
            jsonReadInt(json, "selected_light", sel);
            guiManager.selectedLight = std::clamp(sel, 0, static_cast<int>(guiManager.lights.size()) - 1);
        }
        else
        {
            // Legacy single-light preset: build one light from the scalar fields above.
            guiManager.lights.clear();
            GUIManager::Light L;
            L.type = guiManager.lightType;
            L.range = guiManager.lightRange;
            L.intensity = guiManager.lightIntensity;
            L.spotInnerAngle = guiManager.spotInnerAngle;
            L.spotOuterAngle = guiManager.spotOuterAngle;
            for (int k = 0; k < 3; k++)
            {
                L.position[k]  = guiManager.lightPositionWorld[k];
                L.direction[k] = guiManager.lightDirection[k];
                L.color[k]     = guiManager.lightColor[k];
            }
            guiManager.lights.push_back(L);
            guiManager.selectedLight = 0;
        }
        guiManager.syncSelectedToScalars();
    }

    // Environment map
    readColorPipelineSettings(json);
    jsonReadBool(json, "env_map_enabled", guiManager.envMapEnabled);
    jsonReadBool(json, "env_map_skybox_enabled", guiManager.envMapSkyboxEnabled);
    jsonReadFloat(json, "env_map_intensity", guiManager.envMapIntensity);
    jsonReadFloat(json, "env_map_rotation_x", guiManager.envMapRotationX);
    jsonReadFloat(json, "env_map_rotation_y", guiManager.envMapRotationY);
    jsonReadFloat(json, "env_map_rotation_z", guiManager.envMapRotationZ);
    {
        std::string envPath;
        if (jsonReadString(json, "env_map_path", envPath) && !envPath.empty()) {
            strncpy(guiManager.envMapPath, envPath.c_str(), sizeof(guiManager.envMapPath) - 1);
            guiManager.envMapPath[sizeof(guiManager.envMapPath) - 1] = '\0';
            guiManager.pendingEnvMapPath = envPath;
        }
    }

    // Ambient occlusion
    jsonReadInt(json, "screen_space_ao_mode", guiManager.screenSpaceAOMode);
    jsonReadBool(json, "ao_enabled", guiManager.aoEnabled);
    jsonReadBool(json, "ao_baked", guiManager.aoBaked);
    jsonReadInt(json, "ao_grid_res", guiManager.aoGridRes);
    jsonReadFloat(json, "ao_strength", guiManager.aoStrength);
    jsonReadFloat(json, "ao_sharpness", guiManager.aoSharpness);
    jsonReadFloat(json, "ao_dist_threshold", guiManager.aoDistThreshold);
    jsonReadFloat(json, "ao_probe_concentration", guiManager.aoProbeConcentration);
    jsonReadInt(json, "ao_voxel_n", guiManager.aoVoxelN);
    jsonReadInt(json, "ao_voxel_steps", guiManager.aoVoxelSteps);
    jsonReadInt(json, "gtao_quality_level", guiManager.gtaoQualityLevel);
    jsonReadInt(json, "gtao_denoise_passes", guiManager.gtaoDenoisePasses);
    jsonReadFloat(json, "gtao_radius", guiManager.gtaoRadius);
    jsonReadFloat(json, "gtao_radius_mul", guiManager.gtaoRadiusMul);
    jsonReadFloat(json, "gtao_falloff_range", guiManager.gtaoFalloffRange);
    jsonReadFloat(json, "gtao_sample_dist_power", guiManager.gtaoSampleDistPower);
    jsonReadFloat(json, "gtao_thin_occ_compensation", guiManager.gtaoThinOccCompensation);
    jsonReadFloat(json, "gtao_final_power", guiManager.gtaoFinalPower);
    jsonReadFloat(json, "gtao_mip_sampling_offset", guiManager.gtaoMIPSamplingOffset);
    jsonReadFloat(json, "gtao_strength", guiManager.gtaoStrength);
    jsonReadFloat(json, "gtao_albedo", guiManager.gtaoAlbedo);
    jsonReadFloat(json, "hbaop_radius", guiManager.hbaopRadius);
    jsonReadFloat(json, "hbaop_bias", guiManager.hbaopBias);
    jsonReadFloat(json, "hbaop_power_exponent", guiManager.hbaopPowerExponent);
    jsonReadFloat(json, "hbaop_near_ao", guiManager.hbaopNearAO);
    jsonReadFloat(json, "hbaop_far_ao", guiManager.hbaopFarAO);
    jsonReadFloat(json, "hbaop_blur_sharpness", guiManager.hbaopBlurSharpness);
    jsonReadInt(json, "hbaop_blur_radius", guiManager.hbaopBlurRadius);
    jsonReadFloat(json, "hbaop_strength", guiManager.hbaopStrength);
    jsonReadFloat(json, "mxao_radius", guiManager.mxaoRadius);
    jsonReadFloat(json, "mxao_bias", guiManager.mxaoBias);
    jsonReadFloat(json, "mxao_amount", guiManager.mxaoAmount);
    jsonReadInt(json, "mxao_samples", guiManager.mxaoSamples);
    jsonReadFloat(json, "mxao_strength", guiManager.mxaoStrength);
    jsonReadFloat(json, "ssaop_radius", guiManager.ssaopRadius);
    jsonReadFloat(json, "ssaop_bias", guiManager.ssaopBias);
    jsonReadFloat(json, "ssaop_strength", guiManager.ssaopStrength);
    jsonReadInt(json, "ssaop_samples", guiManager.ssaopSamples);
    jsonReadFloat(json, "ssaop_power_exponent", guiManager.ssaopPowerExponent);
    jsonReadFloat(json, "ssaop_blur_sharpness", guiManager.ssaopBlurSharpness);
    jsonReadInt(json, "ssaop_blur_radius", guiManager.ssaopBlurRadius);
    jsonReadBool(json, "gaussian_ao_enabled", guiManager.gaussianAOEnabled);
    jsonReadBool(json, "gaussian_ao_baked", guiManager.gaussianAOBaked);
    jsonReadFloat(json, "gaussian_ao_strength", guiManager.gaussianAOStrength);
    jsonReadInt(json, "gaussian_ao_bake_resolution", guiManager.gaussianAOBakeResolution);
    jsonReadInt(json, "gaussian_ao_bake_views", guiManager.gaussianAOBakeViews);
    jsonReadBool(json, "gaussian_ao_save_bake_captures", guiManager.gaussianAOSaveBakeCaptures);

    guiManager.cameraPosePending = false;
    guiManager.shadowBakePending = false;
    guiManager.shadowDeletePending = false;
    if (guiManager.shadowDepthMode < 0 || guiManager.shadowDepthMode > 2)
        guiManager.shadowDepthMode = 0;
    if (guiManager.shadowUpdateMode < 0 || guiManager.shadowUpdateMode > 2)
        guiManager.shadowUpdateMode = 0;
    guiManager.shadowBaked = guiManager.shadowUpdateMode == 2 && guiManager.shadowBaked;
    shadowCacheValid = false;
    shadowRenderThisFrame_ = false;
    shadowRefreshPending = guiManager.litVizEnabled && guiManager.shadowsEnabled;
    applyLabelMaterialSelection(true, true);
    updateUniforms();

    const auto euler = glm::degrees(glm::eulerAngles(camera.rotation));
    guiManager.pushCameraInfo(camera.position.x, camera.position.y, camera.position.z,
                              euler.x, euler.y, euler.z);

    spdlog::info("Viewer preset: loaded {}", presetName);
}

void Renderer::loadCameraJson(const std::string &path)
{
    std::ifstream in(path);
    if (!in)
    {
        spdlog::warn("Camera JSON: failed to open {}", path);
        return;
    }

    const std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    float pos[3];
    if (!jsonReadFloatArray(json, "position", pos, 3))
    {
        spdlog::warn("Camera JSON: {} does not contain a camera position", path);
        return;
    }

    float targetValues[3];
    if (!jsonReadFloatArray(json, "target", targetValues, 3))
    {
        spdlog::warn("Camera JSON: {} does not contain a camera target", path);
        return;
    }

    camera.position = glm::vec3(pos[0], pos[1], pos[2]);
    const glm::vec3 target(targetValues[0], targetValues[1], targetValues[2]);
    if (glm::dot(target - camera.position, target - camera.position) <= 1e-6f)
    {
        spdlog::warn("Camera JSON: {} camera position and target are too close", path);
        return;
    }

    const glm::mat4 view = glm::lookAt(camera.position, target, lookAtUp(camera.position, target));
    camera.rotation = glm::normalize(glm::quat_cast(glm::mat3(glm::inverse(view))));

    float fov;
    if (jsonReadFloat(json, "fov", fov))
    {
        camera.fov = fov;
    }

    if (guiManager.cameraMode == 0)
    {
        orbitTarget = target;
        orbitDistance = glm::length(camera.position - orbitTarget);
        syncOrbitFromCamera();
    }

    guiManager.cameraPosePending = false;
    const auto euler = glm::degrees(glm::eulerAngles(camera.rotation));
    guiManager.pushCameraInfo(camera.position.x, camera.position.y, camera.position.z,
                              euler.x, euler.y, euler.z);
    spdlog::info("Camera JSON loaded from {}", path);
}

bool Renderer::loadTransformsJson(const std::string &path)
{
    std::ifstream in(path);
    if (!in)
    {
        spdlog::error("loadTransformsJson: cannot open '{}'", path);
        return false;
    }
    const std::string json((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());

    float cameraAngleX = 0.0f;
    if (!jsonReadFloat(json, "camera_angle_x", cameraAngleX))
    {
        spdlog::error("loadTransformsJson: missing camera_angle_x in '{}'", path);
        return false;
    }
    const float fovDeg = glm::degrees(cameraAngleX);

    batchEvalFrames.clear();

    const std::regex fpRe("\"file_path\"\\s*:\\s*\"([^\"]+)\"");
    const std::regex tmRe("\"transform_matrix\"\\s*:\\s*\\[");

    size_t searchFrom = 0;
    std::smatch m;
    while (std::regex_search(json.cbegin() + static_cast<std::ptrdiff_t>(searchFrom),
                             json.cend(), m, fpRe))
    {
        const std::string filePath = m[1].str();
        const size_t fpEnd = searchFrom + static_cast<size_t>(m.position(0)) +
                             static_cast<size_t>(m.length(0));
        searchFrom = fpEnd;

        std::smatch tmm;
        if (!std::regex_search(json.cbegin() + static_cast<std::ptrdiff_t>(fpEnd),
                               json.cend(), tmm, tmRe))
        {
            spdlog::warn("loadTransformsJson: no transform_matrix for '{}'", filePath);
            continue;
        }
        // Position of the opening '[' of the matrix
        const size_t matStart = fpEnd + static_cast<size_t>(tmm.position(0)) +
                                static_cast<size_t>(tmm.length(0)) - 1;

        const std::string matContent = extractNestedBrackets(json, matStart);
        if (matContent.empty())
        {
            spdlog::warn("loadTransformsJson: empty transform_matrix for '{}'", filePath);
            continue;
        }

        const std::vector<float> nums = extractFloatsFromStr(matContent);
        if (nums.size() < 16)
        {
            spdlog::warn("loadTransformsJson: only {} floats in matrix for '{}'",
                         nums.size(), filePath);
            continue;
        }

        // JSON is row-major; GLM is column-major
        glm::mat4 c2w(1.0f);
        for (int row = 0; row < 4; row++)
            for (int col = 0; col < 4; col++)
                c2w[col][row] = nums[row * 4 + col];

        // Extract position and rotation directly from the c2w matrix.
        // Do NOT approximate via lookAt(pos, target, worldUp=(0,1,0)): for the lego
        // scene the camera's actual up (c2w col1) points in -Y world direction, so
        // lookAt with worldUp=+Y produces the exact opposite camera up, causing a
        // vertical flip.  Our renderer internally applies the same Vulkan Y/Z flip as
        // GS-IR's c2w[:3,1:3]*=-1, so the c2w rotation is used as-is.
        const glm::vec3 pos = glm::vec3(c2w[3]);
        const glm::mat3 rotMat = glm::mat3(c2w);

        Camera cam{};
        cam.position  = pos;
        cam.rotation  = glm::normalize(glm::quat_cast(rotMat));
        cam.fov       = fovDeg;
        cam.nearPlane = camera.nearPlane;
        cam.farPlane  = camera.farPlane;

        // TensoIR Synthetic layout: file_path = "./test_NNN/rgba"  → stem "r_N"
        // Flat NeRF-Blender layout:  file_path = "./test/r_0"       → stem "r_0" (fallback)
        std::string stemName;
        {
            const std::string folderName =
                std::filesystem::path(filePath).parent_path().filename().string();
            const std::regex idxRe("(\\d+)$");
            std::smatch im;
            if (std::regex_search(folderName, im, idxRe))
                stemName = "r_" + std::to_string(std::stoi(im[1].str()));
            else
                stemName = std::filesystem::path(filePath).stem().string();
        }
        batchEvalFrames.push_back({cam, stemName});
    }

    spdlog::info("loadTransformsJson: loaded {} frames from '{}'",
                 batchEvalFrames.size(), path);
    return !batchEvalFrames.empty();
}

void Renderer::runBatchEval()
{
    namespace fs = std::filesystem;

    const std::string sceneParent =
        fs::path(configuration.scene).parent_path().filename().string();
    const std::string evalRoot = (configuration.evalOut.empty() ? std::string("evaluation") : configuration.evalOut) +
                                 "/" + (sceneParent.empty() ? "scene" : sceneParent);

    const bool doRelight = std::find(batchEvalModes.begin(), batchEvalModes.end(), "relight")
                           != batchEvalModes.end();
    const bool doNormal  = std::find(batchEvalModes.begin(), batchEvalModes.end(), "normal")
                           != batchEvalModes.end();

    if (doRelight && !batchEvalEnvmapStem.empty())
    {
        fs::create_directories(evalRoot + "/relight/" + batchEvalEnvmapStem);
        fs::create_directories(evalRoot + "/relight_white_bg/" + batchEvalEnvmapStem);
        fs::create_directories(evalRoot + "/relight_sky/" + batchEvalEnvmapStem);
        spdlog::info("runBatchEval: relight -> {}/relight/{}/  + relight_white_bg/{}/ + relight_sky/{}/",
                     evalRoot, batchEvalEnvmapStem, batchEvalEnvmapStem, batchEvalEnvmapStem);
    }
    if (doNormal)
    {
        fs::create_directories(evalRoot + "/normal");
        fs::create_directories(evalRoot + "/normal_nobg");
        spdlog::info("runBatchEval: normal  -> {}/normal/ + normal_nobg/", evalRoot);
    }

    // IBL-only eval: enable envmap, disable direct light and shadows.
    const float savedLightIntensity    = guiManager.lightIntensity;
    const bool  savedShadowsEnabled    = guiManager.shadowsEnabled;
    const bool  savedEnvMapEnabled     = guiManager.envMapEnabled;
    const bool  savedEnvMapSkyboxEnabled = guiManager.envMapSkyboxEnabled;
    const bool  savedDirectLightEnabled = guiManager.directLightEnabled;
    guiManager.lightIntensity = 0.0f;
    // The multi-light lit pass reads per-light lights[].intensity (gated by
    // directLightEnabled), not the legacy scalar above — so the scalar zeroing
    // alone no longer disables the default fill light. Force the master toggle
    // off to keep relight strictly IBL-only.
    guiManager.directLightEnabled = false;
    guiManager.shadowsEnabled = false;
    guiManager.envMapSkyboxEnabled = false;
    // Force envMapEnabled ON so IBL is active — it defaults to false and
    // loadEnvironmentMap() does not flip it automatically.
    if (!envMapLoadedPath.empty())
        guiManager.envMapEnabled = true;

    // Use free-fly mode so camera.rotation (from JSON) drives view direction,
    // not the interactive orbit target which may point the wrong way.
    const int savedCameraMode = guiManager.cameraMode;
    guiManager.cameraMode = 1;

    // Reset sceneMatrix to identity: the JSON cameras are in TensoIR world space
    // (= PLY model space). Any interactive -90° X rotation applied for display
    // would rotate the scene away from where the eval cameras point.
    float savedSceneMatrix[16];
    memcpy(savedSceneMatrix, guiManager.sceneMatrix, sizeof(savedSceneMatrix));
    const glm::mat4 identMat(1.0f);
    memcpy(guiManager.sceneMatrix, glm::value_ptr(identMat), sizeof(guiManager.sceneMatrix));

    // Warmup draw with frame 0's camera so the GPU sort buffers are fully
    // allocated before we start capturing. Frame 0 is otherwise black because
    // the first draw triggers reallocation mid-render.
    if (!batchEvalFrames.empty())
    {
        camera = batchEvalFrames[0].cam;
        guiManager.litVizEnabled    = false;
        guiManager.normalVizEnabled = false;
        if (window->tick())
        {
            guiManager.captureFramePending = false;
            draw();
        }
    }

    for (size_t i = 0; i < batchEvalFrames.size(); i++)
    {
        const TransformFrame &frame = batchEvalFrames[i];
        camera = frame.cam;

        if (!window->tick())
        {
            spdlog::info("runBatchEval: window closed at frame {}/{}", i, batchEvalFrames.size());
            break;
        }

        if (doRelight && !batchEvalEnvmapStem.empty())
        {
            guiManager.litVizEnabled    = true;
            guiManager.normalVizEnabled = false;
            guiManager.depthVizEnabled  = false;

            // Pass 1: transparent bg + white-bg composite
            captureReadbackPath = evalRoot + "/relight/" + batchEvalEnvmapStem +
                                  "/" + frame.stemName + ".png";
            captureReadbackWhiteBgPath = evalRoot + "/relight_white_bg/" + batchEvalEnvmapStem +
                                         "/" + frame.stemName + ".png";
            guiManager.captureFramePending = true;
            draw();

            // Pass 2: sky/environment map as background
            if (!window->tick())
            {
                spdlog::info("runBatchEval: window closed at frame {}/{} (sky pass)", i, batchEvalFrames.size());
                break;
            }
            guiManager.envMapSkyboxEnabled = true;
            captureReadbackPath = evalRoot + "/relight_sky/" + batchEvalEnvmapStem +
                                  "/" + frame.stemName + ".png";
            guiManager.captureFramePending = true;
            draw();
            guiManager.envMapSkyboxEnabled = false;
        }

        if (doNormal)
        {
            if (doRelight && !batchEvalEnvmapStem.empty())
            {
                if (!window->tick())
                {
                    spdlog::info("runBatchEval: window closed at frame {}/{} (normal pass)",
                                 i, batchEvalFrames.size());
                    break;
                }
            }

            guiManager.normalVizEnabled = true;
            guiManager.litVizEnabled    = false;
            guiManager.depthVizEnabled  = false;

            captureReadbackPath = evalRoot + "/normal/" + frame.stemName + ".png";
            guiManager.captureFramePending = true;
            draw();

            if (!window->tick()) break;
            captureReadbackPath  = evalRoot + "/normal_nobg/" + frame.stemName + ".png";
            captureReadbackAlpha = true;
            guiManager.captureFramePending = true;
            draw();
        }

        spdlog::info("runBatchEval: {}/{}: {}", i + 1, batchEvalFrames.size(), frame.stemName);
    }

    guiManager.litVizEnabled    = false;
    guiManager.normalVizEnabled = false;
    guiManager.isoDepthEnabled  = false;
    guiManager.normalEstMode    = 1;   // restore default (plane fit)
    guiManager.lightIntensity      = savedLightIntensity;
    guiManager.directLightEnabled  = savedDirectLightEnabled;
    guiManager.shadowsEnabled      = savedShadowsEnabled;
    guiManager.envMapEnabled       = savedEnvMapEnabled;
    guiManager.envMapSkyboxEnabled = savedEnvMapSkyboxEnabled;
    guiManager.cameraMode          = savedCameraMode;
    memcpy(guiManager.sceneMatrix, savedSceneMatrix, sizeof(savedSceneMatrix));
    spdlog::info("runBatchEval: complete ({} frames)", batchEvalFrames.size());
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
    createProbeAtlas();
    createLightIcon();
}

void Renderer::createPrefixSumPipeline()
{
    spdlog::debug("Creating prefix sum pipeline");
    prefixSumPingBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    prefixSumPongBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    totalSumBufferHost = Buffer::readback(context, sizeof(uint32_t));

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
    outputSet->bindImageToDescriptorSet(4, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                        propertyAccumImage);
    outputSet->bindImageToDescriptorSet(5, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                        gaussianIdImage);
    outputSet->build();

    // labelOutputSet: identical layout but with labelScratchImage at binding 0
    labelOutputSet = std::make_shared<DescriptorSet>(context, 1);
    labelOutputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             labelScratchImage);
    labelOutputSet->bindImageToDescriptorSet(1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             depthAccumImage);
    labelOutputSet->bindImageToDescriptorSet(2, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             colorAccumImage);
    labelOutputSet->bindImageToDescriptorSet(3, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             normalAccumImage);
    labelOutputSet->bindImageToDescriptorSet(4, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             propertyAccumImage);
    labelOutputSet->bindImageToDescriptorSet(5, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute,
                                             gaussianIdImage);
    labelOutputSet->build();

    auto materialSet = std::make_shared<DescriptorSet>(context, 1);
    materialSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                           vk::ShaderStageFlagBits::eCompute, gaussianMaterialBuffer);
    materialSet->build();

    renderPipeline->addDescriptorSet(0, inputSet);
    renderPipeline->addDescriptorSet(1, outputSet);
    renderPipeline->addDescriptorSet(2, materialSet);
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
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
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

// ── helpers shared by propertyAccumImage, gaussianIdImage, labelScratchImage ──

static void createSimpleAccumImage(
    std::shared_ptr<VulkanContext> &context,
    uint32_t width, uint32_t height,
    VkFormat format,
    VkImageUsageFlags usage,
    std::shared_ptr<Image> &outImage,
    VmaAllocation &outAlloc,
    const char *debugName)
{
    if (outAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(outImage->image);
        outImage.reset();
        vmaDestroyImage(context->allocator, raw, outAlloc);
        outAlloc = VK_NULL_HANDLE;
    }

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &info, &allocInfo, &vkImage, &outAlloc, nullptr) != VK_SUCCESS)
        throw std::runtime_error(std::string("Failed to create ") + debugName);

    vk::Format vkFmt = static_cast<vk::Format>(format);
    auto imageView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2D, vkFmt, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    outImage = std::make_shared<Image>(vk::Image(vkImage), std::move(imageView),
                                       vkFmt, vk::Extent2D{width, height});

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

void Renderer::createPropertyAccumImage()
{
    auto [w, h] = swapchain->swapchainExtent;
    createSimpleAccumImage(context, w, h,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT,
                           propertyAccumImage, propertyAccumAllocation, "property accum image");
}

void Renderer::createGaussianIdImage()
{
    auto [w, h] = swapchain->swapchainExtent;
    createSimpleAccumImage(context, w, h,
                           VK_FORMAT_R32_UINT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianIdImage, gaussianIdAllocation, "gaussian id image");
}

void Renderer::createLabelScratchImage()
{
    auto [w, h] = swapchain->swapchainExtent;
    createSimpleAccumImage(context, w, h,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           labelScratchImage, labelScratchAllocation, "label scratch image");
}

void Renderer::createGaussianMaterialBuffer()
{
    uint32_t n = scene->getNumVertices();
    gaussianMaterials.assign(n, {100u, 0.70f, 0.15f, 0.70f, 0.00f});
    rawGaussianLabelMaterials.clear();
    activeLabelMaterialSource = LabelMaterialSource::Default;

    std::string rawCachePath = rawLabelCachePath(configuration.scene);
    if (std::filesystem::exists(rawCachePath))
    {
        std::vector<AutoLabeler::GaussianMaterial> cached;
        if (AutoLabeler::loadCache(rawCachePath, cached, n))
        {
            spdlog::info("AutoLabeler: loaded raw label cache from {}", rawCachePath);
            rawGaussianLabelMaterials = std::move(cached);

            // Restore capture debug records so the debug viz is available immediately
            guiManager.autoLabelCaptures.clear();
            if (loadLabelCaptures(configuration.scene, guiManager.autoLabelCaptures))
                spdlog::info("AutoLabeler: loaded {} capture debug records",
                             guiManager.autoLabelCaptures.size());
        }
        else
            spdlog::warn("AutoLabeler: raw cache mismatch or corrupt at {}", rawCachePath);
    }

    applyLabelMaterialSelection(true, false);

    gaussianMaterialBuffer = Buffer::storage(
        context, n * sizeof(GaussianMaterial), false);
    gaussianMaterialBuffer->upload(
        gaussianMaterials.data(), n * sizeof(GaussianMaterial), 0);
}

void Renderer::uploadGaussianMaterials()
{
    gaussianMaterialBuffer->upload(
        gaussianMaterials.data(),
        gaussianMaterials.size() * sizeof(GaussianMaterial), 0);
}

void Renderer::copyLabelMaterialsToActive(const std::vector<AutoLabeler::GaussianMaterial> &labels)
{
    gaussianMaterials.resize(labels.size());
    for (size_t i = 0; i < labels.size(); i++)
    {
        gaussianMaterials[i].segmentId = labels[i].segmentId;
        gaussianMaterials[i].diffuse = labels[i].diffuse;
        gaussianMaterials[i].specular = labels[i].specular;
        gaussianMaterials[i].roughness = labels[i].roughness;
        gaussianMaterials[i].metallic = labels[i].metallic;
    }
}

bool Renderer::applyLabelMaterialSelection(bool forceApply, bool uploadToGpu)
{
    if (!scene)
    {
        return false;
    }

    const uint32_t n = scene->getNumVertices();
    const bool rawReady = rawGaussianLabelMaterials.size() == n;

    const std::vector<AutoLabeler::GaussianMaterial> *selected = nullptr;
    LabelMaterialSource selectedSource = LabelMaterialSource::Default;

    if (rawReady)
    {
        selected = &rawGaussianLabelMaterials;
        selectedSource = LabelMaterialSource::Raw;
    }

    if (!selected)
    {
        return false;
    }

    if (!forceApply && activeLabelMaterialSource == selectedSource)
    {
        return true;
    }

    copyLabelMaterialsToActive(*selected);
    activeLabelMaterialSource = selectedSource;

    if (uploadToGpu && gaussianMaterialBuffer)
    {
        uploadGaussianMaterials();
    }

    return true;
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

    // set 3: per-light shadow atlas (image2DArray)
    auto shadowDepthSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowDepthSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                             vk::ShaderStageFlagBits::eCompute, shadowAtlasImage);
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

    // set 7: per-pixel material properties (from render.comp property_accum)
    auto litPropertySet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litPropertySet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                             vk::ShaderStageFlagBits::eCompute, propertyAccumImage);
    litPropertySet->build();
    litPipeline->addDescriptorSet(7, litPropertySet);

    // set 8: dominant Gaussian ID image (for segId lookup in label viz)
    auto litGaussianIdSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litGaussianIdSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                               vk::ShaderStageFlagBits::eCompute, gaussianIdImage);
    litGaussianIdSet->build();
    litPipeline->addDescriptorSet(8, litGaussianIdSet);

    // set 9: Gaussian material buffer (for mats[bestGid].segmentId)
    auto litMaterialSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litMaterialSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                              vk::ShaderStageFlagBits::eCompute, gaussianMaterialBuffer);
    litMaterialSet->build();
    litPipeline->addDescriptorSet(9, litMaterialSet);

    // set 10: per-Gaussian baked visibility buffer
    auto litVisibilitySet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litVisibilitySet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                vk::ShaderStageFlagBits::eCompute, gaussianVisibilityBuffer);
    litVisibilitySet->build();
    litPipeline->addDescriptorSet(10, litVisibilitySet);

    // set 11: AO SH volume SSBO
    auto litAOVolumeSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litAOVolumeSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                              vk::ShaderStageFlagBits::eCompute, aoVolumeBuffer);
    litAOVolumeSet->build();
    litPipeline->addDescriptorSet(11, litAOVolumeSet);

    // set 12: AO runtime params UBO
    auto litAOParamsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litAOParamsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                              vk::ShaderStageFlagBits::eCompute, aoRuntimeParamsBuffer);
    litAOParamsSet->build();
    litPipeline->addDescriptorSet(12, litAOParamsSet);

    auto litGaussianAOSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litGaussianAOSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                                vk::ShaderStageFlagBits::eCompute, gaussianAOBuffer);
    litGaussianAOSet->build();
    litPipeline->addDescriptorSet(13, litGaussianAOSet);

    // set 14 – GGX-prefiltered env map (or dummy if none loaded)
    {
        auto img = envMapPrefilteredImage ? envMapPrefilteredImage : envMapDummyImage;
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                           img, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        s->build();
        litPipeline->addDescriptorSet(14, s);
    }

    // set 15 – BRDF LUT
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                           brdfLutImage, brdfLutSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        s->build();
        litPipeline->addDescriptorSet(15, s);
    }

    // set 16 – per-layer shadow atlas view/projection matrices (SSBO)
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                     vk::ShaderStageFlagBits::eCompute, shadowMatricesBuffer);
        s->build();
        litPipeline->addDescriptorSet(16, s);
    }

    // set 17 – legacy cube shadow matrices UBO; unused by lit.comp now but kept
    // bound so descriptor-set indices stay contiguous (see Pipeline::bind).
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, cubeShadowMatricesBuffer);
        s->build();
        litPipeline->addDescriptorSet(17, s);
    }

    // set 18 – Lambertian irradiance map (or dummy if none loaded)
    {
        auto img = envMapIrradianceImage ? envMapIrradianceImage : envMapDummyImage;
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                           img, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        s->build();
        litPipeline->addDescriptorSet(18, s);
    }
    // set 19 – raw env map for background/skybox sampling (full resolution, or dummy)
    {
        auto img = envMapRawImage ? envMapRawImage : envMapDummyImage;
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                           img, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        s->build();
        litPipeline->addDescriptorSet(19, s);
    }

    // set 20 – GTAO final visibility image (r16f: 1.0=lit, 0.0=occluded)
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoFinalImage);
        s->build();
        litPipeline->addDescriptorSet(20, s);
    }

    litPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(LitPushConstants));
    litPipeline->build();
}

void Renderer::createMaterialLabPipeline()
{
    if (!matLabCameraBuffer)
        matLabCameraBuffer = Buffer::uniform(context, sizeof(UniformBuffer));
    if (!matLabLitBuffer)
        matLabLitBuffer = Buffer::uniform(context, sizeof(LitUniformBuffer));

    materialLabPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "material_test", SPV_MATERIAL_TEST, SPV_MATERIAL_TEST_len));

    auto camSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    camSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                      vk::ShaderStageFlagBits::eCompute, matLabCameraBuffer);
    camSet->build();
    materialLabPipeline->addDescriptorSet(0, camSet);

    auto outSet = std::make_shared<DescriptorSet>(context, 1);
    for (auto &image : swapchain->swapchainImages)
    {
        outSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                         vk::ShaderStageFlagBits::eCompute, image);
    }
    outSet->build();
    materialLabPipeline->addDescriptorSet(1, outSet);

    auto litSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    litSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                      vk::ShaderStageFlagBits::eCompute, matLabLitBuffer);
    litSet->build();
    materialLabPipeline->addDescriptorSet(2, litSet);

    // IBL resources (shared with lit.comp). Fall back to the 1×1 dummy when no HDR is loaded.
    auto bindSampled = [&](uint32_t set, std::shared_ptr<Image> img, vk::Sampler smp) {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                           img ? img : envMapDummyImage, smp,
                                           vk::ImageLayout::eShaderReadOnlyOptimal);
        s->build();
        materialLabPipeline->addDescriptorSet(set, s);
    };
    bindSampled(3, envMapPrefilteredImage, envMapSampler.get());  // GGX-prefiltered env
    bindSampled(4, brdfLutImage,           brdfLutSampler.get()); // split-sum BRDF LUT
    bindSampled(5, envMapIrradianceImage,  envMapSampler.get());  // irradiance map
    bindSampled(6, envMapRawImage,         envMapSampler.get());  // raw env for skybox

    materialLabPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(MatLabPushConstants));
    materialLabPipeline->build();
}

// ── helpers ───────────────────────────────────────────────────────────────────

// Creates a 2D image (no mip-level image view) and transitions it.
static std::shared_ptr<Image> makeImage2D(
    std::shared_ptr<VulkanContext> ctx,
    uint32_t w, uint32_t h,
    VkFormat fmt,
    VkImageUsageFlags usage,
    VmaAllocation &outAlloc,
    vk::ImageLayout dstLayout)
{
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = fmt;
    info.extent = {w, h, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    VkImage vkImg = VK_NULL_HANDLE;
    if (vmaCreateImage(ctx->allocator, &info, &allocInfo, &vkImg, &outAlloc, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create image");
    auto view = ctx->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format(fmt), {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});
    auto img = std::make_shared<Image>(vk::Image(vkImg), std::move(view),
                                       vk::Format(fmt), vk::Extent2D{w, h});

    vk::AccessFlags dstAccess = (dstLayout == vk::ImageLayout::eGeneral)
                                    ? (vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite)
                                    : vk::AccessFlagBits::eShaderRead;
    auto cmd = ctx->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.oldLayout = vk::ImageLayout::eUndefined;
    b.newLayout = dstLayout;
    b.image = vk::Image(vkImg);
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    b.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    b.dstAccessMask = dstAccess;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, b);
    ctx->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    return img;
}

// Creates a mipmapped 2D image with all mip-level views and transitions all mips to dstLayout.
static std::shared_ptr<Image> makeImage2DMip(
    std::shared_ptr<VulkanContext> ctx,
    uint32_t w, uint32_t h, uint32_t mipLevels,
    VkFormat fmt, VkImageUsageFlags usage,
    VmaAllocation &outAlloc,
    vk::ImageLayout dstLayout)
{
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = fmt;
    info.extent = {w, h, 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    VkImage vkImg = VK_NULL_HANDLE;
    if (vmaCreateImage(ctx->allocator, &info, &allocInfo, &vkImg, &outAlloc, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create mipmapped image");
    // Main image view covers all mip levels (for sampled access)
    auto view = ctx->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format(fmt), {}, {vk::ImageAspectFlagBits::eColor, 0, mipLevels, 0, 1}});
    auto img = std::make_shared<Image>(vk::Image(vkImg), std::move(view),
                                       vk::Format(fmt), vk::Extent2D{w, h});

    vk::AccessFlags dstAccess = (dstLayout == vk::ImageLayout::eGeneral)
                                    ? (vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite)
                                    : vk::AccessFlagBits::eShaderRead;
    auto cmd = ctx->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.oldLayout = vk::ImageLayout::eUndefined;
    b.newLayout = dstLayout;
    b.image = vk::Image(vkImg);
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, mipLevels, 0, 1};
    b.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    b.dstAccessMask = dstAccess;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, b);
    ctx->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    return img;
}

// ── createCubeShadowImages ────────────────────────────────────────────────────

void Renderer::createCubeShadowImages()
{
    // Dummy 1×1 face image used when shadows are bound for directional/spot
    shadowDummyFaceImage = makeImage2D(context, 1, 1,
                                       VK_FORMAT_R32G32B32A32_SFLOAT,
                                       VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                       shadowDummyFaceAllocation, vk::ImageLayout::eGeneral);

    // Upload {1,1,1,1} so unsampled faces return lit
    {
        float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        auto stg = Buffer::staging(context, sizeof(white));
        stg->upload(white, sizeof(white));
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eTransferDstOptimal;
        b.image = shadowDummyFaceImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, b);
        vk::BufferImageCopy r{};
        r.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
        r.imageExtent = vk::Extent3D{1, 1, 1};
        cmd->copyBufferToImage(stg->buffer, shadowDummyFaceImage->image, vk::ImageLayout::eTransferDstOptimal, r);
        b.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        b.newLayout = vk::ImageLayout::eGeneral;
        b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    // Six SHADOW_MAP_SIZE face images
    for (int i = 0; i < 6; i++)
    {
        shadowCubeFaceImages[i] = makeImage2D(context, SHADOW_MAP_SIZE, SHADOW_MAP_SIZE,
                                              VK_FORMAT_R32G32B32A32_SFLOAT,
                                              VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                              shadowCubeFaceAllocations[i], vk::ImageLayout::eGeneral);
    }

    // CubeShadowMatrices uniform buffer (identity matrices by default)
    cubeShadowMatricesBuffer = Buffer::uniform(context, sizeof(CubeShadowMatrices));
    CubeShadowMatrices identity{};
    for (int i = 0; i < 6; i++)
        identity.faceViewProj[i] = glm::mat4(1.0f);
    identity.lightNear = 0.1f;
    identity.lightFar = 100.0f;
    cubeShadowMatricesBuffer->upload(&identity, sizeof(CubeShadowMatrices), 0);
}

// ── per-light shadow atlas rendering ──────────────────────────────────────────

// Renders one light's shadow map(s) into atlas layers [baseLayer ..]. A spot or
// directional light uses one layer; a point light uses six (cube faces). Each
// layer is rendered exactly like a 2D perspective/ortho shadow map, and its
// view/proj is recorded in shadowLayerMatrices so lit.comp can sample it.
void Renderer::renderShadowForLight(int lightIdx, int baseLayer)
{
    constexpr float shadowNear = 0.1f;
    const auto& L = guiManager.lights[lightIdx];

    const glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    const glm::mat4 modelInv = glm::inverse(modelMat);
    const glm::vec3 sceneOriginWorld = glm::vec3(modelMat * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    const glm::vec3 targetWorld = sceneOriginWorld + glm::vec3(0.0f, 1.0f, 0.0f);

    const glm::vec3 lightPosWorld(L.position[0], L.position[1], L.position[2]);
    const glm::vec3 lightDirWorld = glm::normalize(glm::vec3(L.direction[0], L.direction[1], L.direction[2]));

    const float sx = glm::length(glm::vec3(modelMat[0]));
    const float sy = glm::length(glm::vec3(modelMat[1]));
    const float sz = glm::length(glm::vec3(modelMat[2]));
    const float avgScale = std::max((sx + sy + sz) / 3.0f, 1e-6f);

    const auto iters = static_cast<uint32_t>(
        std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));

    // Per-layer camera setup. view = model→light view (Vulkan Y/Z-flipped),
    // proj = light projection (Vulkan Y-flipped); render uses proj_mat = proj*view.
    struct LayerCam { glm::mat4 view, proj; glm::vec3 camPosModel; float tanFov; uint32_t ortho; };
    std::vector<LayerCam> cams;

    if (L.type == 0)
    {
        // Point light: six 90° cube faces, built entirely in model space.
        const glm::vec3 lightPosModel = glm::vec3(modelInv * glm::vec4(lightPosWorld, 1.0f));
        const float shadowFar = std::max(10.0f, L.range / avgScale + 4.0f);
        const glm::vec3 faceDirs[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        const glm::vec3 faceUps[6]  = {{0,-1,0},{0,-1,0},{0,0,1},{0,0,-1},{0,-1,0},{0,-1,0}};
        for (int fi = 0; fi < 6; fi++)
        {
            glm::mat4 v = glm::lookAt(lightPosModel, lightPosModel + faceDirs[fi], faceUps[fi]);
            glm::mat4 p = glm::perspective(glm::radians(90.0f), 1.0f, shadowNear, shadowFar);
            for (int c = 0; c < 4; c++) { v[c][1] *= -1.0f; v[c][2] *= -1.0f; p[c][1] *= -1.0f; }
            cams.push_back({v, p, lightPosModel, 1.0f, 0u});  // tan(45°) = 1
        }
    }
    else
    {
        // Spot / directional: single 2D layer (same math as updateLitUniforms).
        glm::vec3 lightPosW;
        float fovDeg, shadowFar, tanFov;
        if (L.type == 2) {
            lightPosW = lightPosWorld;
            fovDeg    = glm::clamp(L.spotOuterAngle * 2.0f, 1.0f, 170.0f);
            shadowFar = std::max(10.0f, L.range + 4.0f);
        } else {
            lightPosW = targetWorld - lightDirWorld * 20.0f;
            fovDeg    = 0.0f;
            shadowFar = 70.0f;
        }
        glm::vec3 up(0.0f, 1.0f, 0.0f);
        glm::vec3 lookTarget = (L.type == 2) ? lightPosW + lightDirWorld : targetWorld;
        glm::vec3 toTarget = glm::normalize(lookTarget - lightPosW);
        if (std::abs(glm::dot(toTarget, up)) > 0.99f) up = glm::vec3(0.0f, 0.0f, 1.0f);

        glm::mat4 v = glm::lookAt(lightPosW, lookTarget, up) * modelMat;  // model→view
        glm::mat4 p;
        if (L.type == 1) {
            constexpr float r = 6.5f;
            p = glm::ortho(-r, r, -r, r, shadowNear, shadowFar);
            tanFov = r;            // ortho half-width
        } else {
            p = glm::perspective(glm::radians(fovDeg), 1.0f, shadowNear, shadowFar);
            tanFov = std::tan(glm::radians(fovDeg) * 0.5f);
        }
        for (int c = 0; c < 4; c++) { v[c][1] *= -1.0f; v[c][2] *= -1.0f; p[c][1] *= -1.0f; }
        cams.push_back({v, p, glm::vec3(modelInv * glm::vec4(lightPosW, 1.0f)), tanFov,
                        (L.type == 1) ? 1u : 0u});
    }

    for (size_t vi = 0; vi < cams.size(); vi++)
    {
        const int layer = baseLayer + static_cast<int>(vi);
        if (layer >= static_cast<int>(SHADOW_ATLAS_LAYERS)) break;
        const LayerCam& c = cams[vi];

        UniformBuffer shadowData{};
        shadowData.width  = SHADOW_MAP_SIZE;
        shadowData.height = SHADOW_MAP_SIZE;
        shadowData.camera_position = glm::vec4(c.camPosModel, 1.0f);
        shadowData.view_mat = c.view;
        shadowData.proj_mat = c.proj * c.view;
        shadowData.tan_fovx = c.tanFov;
        shadowData.tan_fovy = c.tanFov;
        shadowData.isOrthographic = c.ortho;
        shadowUniformBuffer->upload(&shadowData, sizeof(UniformBuffer), 0);

        auto shadowSubmitInfo = vk::SubmitInfo{}.setCommandBuffers(shadowPreprocessCommandBuffer.get());
        context->queues[VulkanContext::Queue::COMPUTE].queue.submit(shadowSubmitInfo, inflightFences[0].get());
        if (context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
            throw std::runtime_error("Failed to wait for shadow preprocess fence");
        context->device->resetFences(inflightFences[0].get());

        uint32_t shadowNumInstances = shadowTotalSumBufferHost->readOne<uint32_t>();
        dispatchShadowRender(shadowAtlasLayerViews[layer], static_cast<uint32_t>(layer),
                             shadowNumInstances, guiManager.shadowDepthMode,
                             guiManager.shadowIsoThreshold, iters);

        // Record this layer's view/proj for lit.comp sampling.
        shadowLayerMatrices[layer].view = c.view;
        shadowLayerMatrices[layer].proj = c.proj;
    }
}

// Synchronous pre-pass: refreshes the shadow atlas for every shadow-casting light
// whose parameters changed (or every frame in real-time mode). Layer assignment is
// done in updateLitUniforms() (lightShadowSlot). Returns true if anything rendered.
void Renderer::renderAllShadows()
{
    if (!guiManager.shadowsEnabled) return;

    const glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    const bool realtime = (guiManager.shadowUpdateMode == 0);

    if (lastShadowKeys.size() != guiManager.lights.size())
        lastShadowKeys.assign(guiManager.lights.size(), ShadowCacheKey{});

    bool anyRendered = false;
    for (size_t i = 0; i < guiManager.lights.size(); i++)
    {
        const auto& L = guiManager.lights[i];
        const int slot = (i < lightShadowSlot.size()) ? lightShadowSlot[i] : -1;
        if (!L.castsShadow || slot < 0) continue;

        // Build a cache key from this light's shadow-affecting parameters.
        ShadowCacheKey key{};
        key.sceneGeneration = sceneShadowGeneration;
        key.numGaussians    = scene ? scene->getNumVertices() : 0u;
        key.lightPos[0] = L.position[0]; key.lightPos[1] = L.position[1]; key.lightPos[2] = L.position[2];
        key.lightDir[0] = L.direction[0]; key.lightDir[1] = L.direction[1]; key.lightDir[2] = L.direction[2];
        key.lightType   = L.type;
        std::memcpy(key.sceneMatrix, guiManager.sceneMatrix, sizeof(key.sceneMatrix));
        key.shadowDepthMode    = guiManager.shadowDepthMode;
        key.shadowIsoThreshold = guiManager.shadowIsoThreshold;
        key.lightRange         = L.range;
        key.spotOuterAngle     = L.spotOuterAngle;
        key.atlasSlot          = slot;

        const bool changed = realtime || shadowRefreshPending || !(key == lastShadowKeys[i]);
        if (!changed) continue;

        renderShadowForLight(static_cast<int>(i), slot);
        lastShadowKeys[i] = key;
        anyRendered = true;
    }

    if (anyRendered)
        shadowMatricesBuffer->upload(shadowLayerMatrices.data(),
                                     shadowLayerMatrices.size() * sizeof(ShadowLayerGPU), 0);
    shadowCacheValid = true;
    shadowRenderThisFrame_ = anyRendered;
    shadowRefreshPending = false;
}

void Renderer::dispatchShadowRender(
    std::shared_ptr<Image> target, uint32_t atlasLayer, uint32_t shadowNumInstances,
    int shadowDepthMode, float shadowIsoThreshold,
    uint32_t iters)
{
    const auto numGroups = (scene->getNumVertices() + 255) / 256;
    // target->imageView is a single-layer 2D view of the atlas (shadow render output);
    // target->image is the whole array image — clears/barriers index layer atlasLayer.
    const vk::ImageSubresourceRange layerRange{vk::ImageAspectFlagBits::eColor, 0, 1, atlasLayer, 1};

    // Rebind shadow render pipeline set 1 to this layer's 2D view
    {
        auto faceOutSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        faceOutSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                             vk::ShaderStageFlagBits::eCompute, target);
        faceOutSet->build();
        shadowRenderPipeline->addDescriptorSet(1, faceOutSet);
    }

    auto cmd = context->beginOneTimeCommandBuffer();

    // Clear target layer: eGeneral → eTransferDstOptimal → eGeneral
    vk::ImageMemoryBarrier cb{};
    cb.srcQueueFamilyIndex = cb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cb.image = target->image;
    cb.subresourceRange = layerRange;
    cb.srcAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
    cb.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    cb.oldLayout = vk::ImageLayout::eGeneral;
    cb.newLayout = vk::ImageLayout::eTransferDstOptimal;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                         vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, cb);
    cmd->clearColorImage(target->image,
                         vk::ImageLayout::eTransferDstOptimal,
                         vk::ClearColorValue(std::array<float, 4>{0.f, 0.f, 0.f, 0.f}),
                         layerRange);
    cb.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    cb.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
    cb.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    cb.newLayout = vk::ImageLayout::eGeneral;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                         vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, cb);

    // Shadow vertex attributes written by shadowPreprocessCommandBuffer
    shadowVertexAttributeBuffer->computeWriteReadBarrier(cmd.get());

    // Shadow preprocess sort → sortKBufferEven / sortVBufferEven
    shadowPreprocessSortPipeline->bind(cmd, 0, iters % 2 == 0 ? 0 : 1);
    const uint32_t shadowTileX = SHADOW_MAP_SIZE / 16;
    cmd->pushConstants(shadowPreprocessSortPipeline->pipelineLayout.get(),
                       vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &shadowTileX);
    cmd->dispatch(numGroups, 1, 1);
    sortKBufferEven->computeWriteReadBarrier(cmd.get());

    // Radix sort (8 passes)
    for (int i = 0; i < 8; i++)
    {
        sortHistPipeline->bind(cmd, 0, i % 2 == 0 ? 0 : 1);
        auto invSize = (shadowNumInstances + numRadixSortBlocksPerWorkgroup - 1) / numRadixSortBlocksPerWorkgroup;
        invSize = (invSize + 255) / 256;
        if (invSize == 0)
            invSize = 1;

        RadixSortPushConstants spc{};
        spc.g_num_elements = shadowNumInstances;
        spc.g_num_blocks_per_workgroup = numRadixSortBlocksPerWorkgroup;
        spc.g_shift = static_cast<uint32_t>(i) * 8;
        spc.g_num_workgroups = invSize;

        cmd->pushConstants(sortHistPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &spc);
        cmd->dispatch(invSize, 1, 1);
        sortHistBuffer->computeWriteReadBarrier(cmd.get());

        sortPipeline->bind(cmd, 0, i % 2 == 0 ? 0 : 1);
        cmd->pushConstants(sortPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &spc);
        cmd->dispatch(invSize, 1, 1);

        if (i % 2 == 0)
        {
            sortKBufferOdd->computeWriteReadBarrier(cmd.get());
            sortVBufferOdd->computeWriteReadBarrier(cmd.get());
        }
        else
        {
            sortKBufferEven->computeWriteReadBarrier(cmd.get());
            sortVBufferEven->computeWriteReadBarrier(cmd.get());
        }
    }

    // Shadow tile boundary
    cmd->fillBuffer(shadowTileBoundaryBuffer->buffer, 0, VK_WHOLE_SIZE, 0);
    Utils::BarrierBuilder()
        .queueFamilyIndex(context->queues[VulkanContext::Queue::COMPUTE].queueFamily)
        .addBufferBarrier(shadowTileBoundaryBuffer,
                          vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderWrite)
        .build(cmd.get(), vk::PipelineStageFlagBits::eTransfer,
               vk::PipelineStageFlagBits::eComputeShader);

    shadowTileBoundaryPipeline->bind(cmd, 0, 0);
    cmd->pushConstants(shadowTileBoundaryPipeline->pipelineLayout.get(),
                       vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &shadowNumInstances);
    cmd->dispatch((shadowNumInstances + 255) / 256, 1, 1);
    shadowTileBoundaryBuffer->computeWriteReadBarrier(cmd.get());

    // Shadow render → face image
    shadowRenderPipeline->bind(cmd, 0, std::vector<uint32_t>{0, 0});
    ShadowRenderPushConstants srpc{static_cast<uint32_t>(shadowDepthMode), shadowIsoThreshold};
    cmd->pushConstants(shadowRenderPipeline->pipelineLayout.get(),
                       vk::ShaderStageFlagBits::eCompute, 0, sizeof(ShadowRenderPushConstants), &srpc);
    cmd->dispatch(SHADOW_MAP_SIZE / TILE_WIDTH, SHADOW_MAP_SIZE / TILE_HEIGHT, 1);

    // Barrier: atlas layer write → lit read
    vk::ImageMemoryBarrier shadowBarrier{};
    shadowBarrier.oldLayout = vk::ImageLayout::eGeneral;
    shadowBarrier.newLayout = vk::ImageLayout::eGeneral;
    shadowBarrier.image = target->image;
    shadowBarrier.subresourceRange = layerRange;
    shadowBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
    shadowBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    shadowBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    shadowBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, shadowBarrier);

    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

// ── createIblResources ────────────────────────────────────────────────────────

void Renderer::createIblResources()
{
    // Samplers
    {
        vk::SamplerCreateInfo si{};
        si.magFilter = vk::Filter::eLinear;
        si.minFilter = vk::Filter::eLinear;
        si.mipmapMode = vk::SamplerMipmapMode::eLinear;
        si.addressModeU = vk::SamplerAddressMode::eRepeat;
        si.addressModeV = vk::SamplerAddressMode::eClampToEdge;
        si.addressModeW = vk::SamplerAddressMode::eClampToEdge;
        si.minLod = 0.0f;
        si.maxLod = VK_LOD_CLAMP_NONE;
        si.anisotropyEnable = VK_FALSE;
        envMapSampler = context->device->createSamplerUnique(si);
    }
    {
        vk::SamplerCreateInfo si{};
        si.magFilter = vk::Filter::eLinear;
        si.minFilter = vk::Filter::eLinear;
        si.mipmapMode = vk::SamplerMipmapMode::eLinear;
        si.addressModeU = vk::SamplerAddressMode::eClampToEdge;
        si.addressModeV = vk::SamplerAddressMode::eClampToEdge;
        si.addressModeW = vk::SamplerAddressMode::eClampToEdge;
        si.minLod = 0.0f;
        si.maxLod = 0.0f;
        brdfLutSampler = context->device->createSamplerUnique(si);
    }

    // Dummy 1×1 white image (fallback when no HDR is loaded)
    envMapDummyImage = makeImage2D(context, 1, 1,
                                   VK_FORMAT_R32G32B32A32_SFLOAT,
                                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                   envMapDummyAllocation, vk::ImageLayout::eShaderReadOnlyOptimal);
    {
        float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        auto stg = Buffer::staging(context, sizeof(white));
        stg->upload(white, sizeof(white));
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        b.newLayout = vk::ImageLayout::eTransferDstOptimal;
        b.image = envMapDummyImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderRead;
        b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, b);
        vk::BufferImageCopy r{};
        r.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
        r.imageExtent = vk::Extent3D{1, 1, 1};
        cmd->copyBufferToImage(stg->buffer, envMapDummyImage->image, vk::ImageLayout::eTransferDstOptimal, r);
        b.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    // BRDF LUT: 256×256 RG32F — compute once at startup
    brdfLutImage = makeImage2D(context, BRDF_LUT_SIZE, BRDF_LUT_SIZE,
                               VK_FORMAT_R32G32_SFLOAT,
                               VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               brdfLutAllocation, vk::ImageLayout::eGeneral);

    {
        brdfLutPipeline = std::make_shared<ComputePipeline>(
            context, std::make_shared<Shader>(context, "brdf_lut", SPV_BRDF_LUT, SPV_BRDF_LUT_len));
        auto ds = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        ds->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                     vk::ShaderStageFlagBits::eCompute, brdfLutImage);
        ds->build();
        brdfLutPipeline->addDescriptorSet(0, ds);
        brdfLutPipeline->build();

        auto cmd = context->beginOneTimeCommandBuffer();
        brdfLutPipeline->bind(cmd, 0, 0);
        cmd->dispatch((BRDF_LUT_SIZE + 15) / 16, (BRDF_LUT_SIZE + 15) / 16, 1);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);

        // Transition to shader read
        auto cmd2 = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        b.image = brdfLutImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd2->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                              vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd2), VulkanContext::Queue::COMPUTE);
        // BRDF LUT is baked; free the descriptor set so it's not stale after a pool reset.
        brdfLutPipeline->addDescriptorSet(0, nullptr);
    }

    // Build prefilter + irradiance pipelines (dispatched on HDR load).
    // Descriptor sets must be added before build() so the pipeline layout includes them.
    // Use dummy images as placeholders — the actual images are bound per-dispatch.
    {
        auto dummySampled = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        dummySampled->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                                      envMapDummyImage, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        dummySampled->build();

        auto dummyStorage = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        dummyStorage->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                               vk::ShaderStageFlagBits::eCompute, envMapDummyImage);
        dummyStorage->build();

        prefilterEnvPipeline = std::make_shared<ComputePipeline>(
            context, std::make_shared<Shader>(context, "prefilter_env", SPV_PREFILTER_ENV, SPV_PREFILTER_ENV_len));
        prefilterEnvPipeline->addDescriptorSet(0, dummySampled);
        prefilterEnvPipeline->addDescriptorSet(1, dummyStorage);
        prefilterEnvPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, 5 * sizeof(uint32_t));
        prefilterEnvPipeline->build();
        // Pipeline layout is now built; free the dummy descriptor sets immediately so they
        // don't become stale if the descriptor pool is reset before the first HDR load.
        prefilterEnvPipeline->addDescriptorSet(0, nullptr);
        prefilterEnvPipeline->addDescriptorSet(1, nullptr);

        auto dummySampled2 = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        dummySampled2->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                                       envMapDummyImage, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        dummySampled2->build();

        auto dummyStorage2 = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        dummyStorage2->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                                vk::ShaderStageFlagBits::eCompute, envMapDummyImage);
        dummyStorage2->build();

        irradianceConvPipeline = std::make_shared<ComputePipeline>(
            context, std::make_shared<Shader>(context, "irradiance_conv", SPV_IRRADIANCE_CONV, SPV_IRRADIANCE_CONV_len));
        irradianceConvPipeline->addDescriptorSet(0, dummySampled2);
        irradianceConvPipeline->addDescriptorSet(1, dummyStorage2);
        irradianceConvPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, 5 * sizeof(uint32_t));
        irradianceConvPipeline->build();
        // Same as above — free dummy sets while pool is still valid.
        irradianceConvPipeline->addDescriptorSet(0, nullptr);
        irradianceConvPipeline->addDescriptorSet(1, nullptr);
    }

    // Persistent IBL images (filled on first HDR load)
    envMapPrefilteredImage = makeImage2DMip(context, PREFILTER_W, PREFILTER_H, NUM_ENV_MIPS,
                                            VK_FORMAT_R32G32B32A32_SFLOAT,
                                            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                            envMapPrefilteredAlloc, vk::ImageLayout::eShaderReadOnlyOptimal);

    envMapIrradianceImage = makeImage2D(context, IRRADIANCE_W, IRRADIANCE_H,
                                        VK_FORMAT_R32G32B32A32_SFLOAT,
                                        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                        envMapIrradianceAlloc, vk::ImageLayout::eShaderReadOnlyOptimal);
}

// ── IBL cache helpers ─────────────────────────────────────────────────────────

// Returns the base path prefix for IBL cache files (no extension).
// Files are placed alongside the HDR: <parent>/<stem>_ibl_*
// e.g. for grasslands_sunset_2k/grasslands_sunset_2k.hdr →
//      grasslands_sunset_2k/grasslands_sunset_2k_ibl_prefiltered.bin
// The linear-HDR colour pipeline uses its own cache (<stem>_ibl_hdr_*) so the legacy
// Reinhard caches stay untouched.
static std::filesystem::path iblCacheBase(const std::string &hdrPath, bool linearHdr)
{
    std::filesystem::path p(hdrPath);
    return p.parent_path() / (p.stem().string() + (linearHdr ? "_ibl_hdr" : "_ibl"));
}

// Exact solid angle of one texel in equirect row `row` of a W×H map (CPU mirror of
// equirectRowSolidAngle in ibl_utils.glsl).
static double equirectRowSolidAngle(uint32_t row, uint32_t W, uint32_t H)
{
    const double pi = 3.14159265358979323846;
    const double lat0 = (double(row) / H - 0.5) * pi;
    const double lat1 = (double(row + 1) / H - 0.5) * pi;
    return (2.0 * pi / W) * (std::sin(lat1) - std::sin(lat0));
}

// Builds the raw-env mip chain (RGBA float) down to 1×1. Each parent texel is the
// solid-angle-weighted mean of its 2×2 children: rows are weighted by their exact band
// area, so for even sizes the parent's area equals its children's and the chain
// conserves radiant energy (a plain box average over-weights the rows near the poles).
static std::vector<std::vector<float>> buildEquirectMipChain(const float *pixels, uint32_t w, uint32_t h)
{
    std::vector<std::vector<float>> levels;
    levels.emplace_back(pixels, pixels + (size_t)w * h * 4);
    while (w > 1 || h > 1)
    {
        const uint32_t nw = std::max(1u, w >> 1), nh = std::max(1u, h >> 1);
        const std::vector<float> &src = levels.back();
        std::vector<float> dst((size_t)nw * nh * 4, 0.0f);
        for (uint32_t y = 0; y < nh; y++)
        {
            const uint32_t y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
            const double wy0 = equirectRowSolidAngle(y0, w, h);
            const double wy1 = (y1 != y0) ? equirectRowSolidAngle(y1, w, h) : 0.0;
            for (uint32_t x = 0; x < nw; x++)
            {
                const uint32_t x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
                const double wx1 = (x1 != x0) ? 1.0 : 0.0;
                const double wsum = (wy0 + wy1) * (1.0 + wx1);
                for (int c = 0; c < 4; c++)
                {
                    auto at = [&](uint32_t xx, uint32_t yy) { return (double)src[((size_t)yy * w + xx) * 4 + c]; };
                    const double s = wy0 * (at(x0, y0) + wx1 * at(x1, y0)) + wy1 * (at(x0, y1) + wx1 * at(x1, y1));
                    dst[((size_t)y * nw + x) * 4 + c] = static_cast<float>(s / wsum);
                }
            }
        }
        levels.push_back(std::move(dst));
        w = nw;
        h = nh;
    }
    return levels;
}

// Download one mip level from a GPU image (must be in eShaderReadOnlyOptimal) to CPU.
static std::vector<float> downloadImageMip(
    std::shared_ptr<VulkanContext> ctx,
    vk::Image image, uint32_t mipW, uint32_t mipH, uint32_t mip)
{
    size_t byteSize = (size_t)mipW * mipH * 4 * sizeof(float);
    auto rb = Buffer::readback(ctx, byteSize);

    auto cmd = ctx->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.image = image;
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, mip, 1, 0, 1};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.newLayout = vk::ImageLayout::eTransferSrcOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eShaderRead;
    b.dstAccessMask = vk::AccessFlagBits::eTransferRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                         vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, b);
    vk::BufferImageCopy region{};
    region.imageSubresource = {vk::ImageAspectFlagBits::eColor, mip, 0, 1};
    region.imageExtent = vk::Extent3D{mipW, mipH, 1};
    cmd->copyImageToBuffer(image, vk::ImageLayout::eTransferSrcOptimal, rb->buffer, region);
    b.oldLayout = vk::ImageLayout::eTransferSrcOptimal;
    b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eTransferRead;
    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                         vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
    ctx->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);

    std::vector<float> data(mipW * mipH * 4);
    memcpy(data.data(), rb->allocation_info.pMappedData, byteSize);
    return data;
}

// Upload CPU float data to one mip level of a GPU image, leaving it in eShaderReadOnlyOptimal.
static void uploadImageMip(
    std::shared_ptr<VulkanContext> ctx,
    const float *data, size_t byteSize,
    vk::Image image, uint32_t mipW, uint32_t mipH, uint32_t mip)
{
    auto stg = Buffer::staging(ctx, byteSize);
    stg->upload(data, (uint32_t)byteSize);

    auto cmd = ctx->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.image = image;
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, mip, 1, 0, 1};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.oldLayout = vk::ImageLayout::eUndefined;
    b.newLayout = vk::ImageLayout::eTransferDstOptimal;
    b.srcAccessMask = {};
    b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, b);
    vk::BufferImageCopy region{};
    region.imageSubresource = {vk::ImageAspectFlagBits::eColor, mip, 0, 1};
    region.imageExtent = vk::Extent3D{mipW, mipH, 1};
    cmd->copyBufferToImage(stg->buffer, image, vk::ImageLayout::eTransferDstOptimal, region);
    b.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                         vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
    ctx->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

static constexpr uint32_t IBL_CACHE_MAGIC_PREF = 0xC4C4ED02u; // v2: Reinhard tone-map
static constexpr uint32_t IBL_CACHE_MAGIC_IRR = 0xC4C4ED03u;  // v2: Reinhard tone-map
static constexpr uint32_t IBL_CACHE_MAGIC_PREF_HDR = 0xC4C4ED12u; // linear HDR, filtered importance sampling
static constexpr uint32_t IBL_CACHE_MAGIC_IRR_HDR  = 0xC4C4ED13u; // linear HDR, full-texel quadrature

bool Renderer::loadIblCache(const std::string &hdrPath, bool linearHdr)
{
    auto base = iblCacheBase(hdrPath, linearHdr);
    const uint32_t magicPref = linearHdr ? IBL_CACHE_MAGIC_PREF_HDR : IBL_CACHE_MAGIC_PREF;
    const uint32_t magicIrr  = linearHdr ? IBL_CACHE_MAGIC_IRR_HDR  : IBL_CACHE_MAGIC_IRR;
    auto prefPath = std::filesystem::path(base.string() + "_prefiltered.bin");
    auto irrPath = std::filesystem::path(base.string() + "_irradiance.bin");

    if (!std::filesystem::exists(prefPath) || !std::filesystem::exists(irrPath))
        return false;

    // Validate file sizes and magic
    size_t expectedPref = 4;
    for (uint32_t m = 0; m < NUM_ENV_MIPS; m++)
    {
        uint32_t mw = std::max(1u, PREFILTER_W >> m);
        uint32_t mh = std::max(1u, PREFILTER_H >> m);
        expectedPref += (size_t)mw * mh * 4 * sizeof(float);
    }
    size_t expectedIrr = 4 + (size_t)IRRADIANCE_W * IRRADIANCE_H * 4 * sizeof(float);

    {
        std::error_code ec;
        if (std::filesystem::file_size(prefPath, ec) != expectedPref ||
            std::filesystem::file_size(irrPath, ec) != expectedIrr || ec)
        {
            spdlog::warn("loadIblCache: cache size mismatch, will recompute");
            return false;
        }
    }
    {
        std::ifstream f(prefPath, std::ios::binary);
        uint32_t magic = 0;
        f.read(reinterpret_cast<char *>(&magic), 4);
        if (magic != magicPref)
        {
            spdlog::warn("loadIblCache: prefiltered magic mismatch");
            return false;
        }
    }
    {
        std::ifstream f(irrPath, std::ios::binary);
        uint32_t magic = 0;
        f.read(reinterpret_cast<char *>(&magic), 4);
        if (magic != magicIrr)
        {
            spdlog::warn("loadIblCache: irradiance magic mismatch");
            return false;
        }
    }

    spdlog::info("loadIblCache: loading from '{}'", prefPath.string());

    {
        std::ifstream f(prefPath, std::ios::binary);
        f.seekg(4);
        for (uint32_t m = 0; m < NUM_ENV_MIPS; m++)
        {
            uint32_t mw = std::max(1u, PREFILTER_W >> m);
            uint32_t mh = std::max(1u, PREFILTER_H >> m);
            size_t byteSize = (size_t)mw * mh * 4 * sizeof(float);
            std::vector<float> data(mw * mh * 4);
            f.read(reinterpret_cast<char *>(data.data()), (std::streamsize)byteSize);
            uploadImageMip(context, data.data(), byteSize, envMapPrefilteredImage->image, mw, mh, m);
        }
    }
    {
        std::ifstream f(irrPath, std::ios::binary);
        f.seekg(4);
        size_t byteSize = (size_t)IRRADIANCE_W * IRRADIANCE_H * 4 * sizeof(float);
        std::vector<float> data(IRRADIANCE_W * IRRADIANCE_H * 4);
        f.read(reinterpret_cast<char *>(data.data()), (std::streamsize)byteSize);
        uploadImageMip(context, data.data(), byteSize, envMapIrradianceImage->image, IRRADIANCE_W, IRRADIANCE_H, 0);
    }

    spdlog::info("loadIblCache: loaded successfully");
    return true;
}

// Converts float [0,1] data to RGBA8 and writes a PNG preview.
static void savePng(const std::filesystem::path &path,
                    const std::vector<float> &data, uint32_t w, uint32_t h)
{
    std::vector<uint8_t> px(w * h * 4);
    for (size_t i = 0; i < px.size(); i++)
        px[i] = static_cast<uint8_t>(std::clamp(data[i] * 255.0f + 0.5f, 0.0f, 255.0f));
    stbi_write_png(path.string().c_str(), (int)w, (int)h, 4, px.data(), (int)(w * 4));
    spdlog::info("saveIblCache: wrote PNG '{}'", path.string());
}

void Renderer::saveIblCache(const std::string &hdrPath, bool linearHdr)
{
    auto base = iblCacheBase(hdrPath, linearHdr);
    auto prefBin = std::filesystem::path(base.string() + "_prefiltered.bin");
    auto irrBin = std::filesystem::path(base.string() + "_irradiance.bin");
    auto prefPng = std::filesystem::path(base.string() + "_prefiltered.png");
    auto irrPng = std::filesystem::path(base.string() + "_irradiance.png");

    // Save prefiltered env map (all mips in one binary, mip 0 as PNG preview)
    {
        std::ofstream f(prefBin, std::ios::binary);
        if (!f)
        {
            spdlog::warn("saveIblCache: cannot write '{}'", prefBin.string());
            return;
        }
        uint32_t magic = linearHdr ? IBL_CACHE_MAGIC_PREF_HDR : IBL_CACHE_MAGIC_PREF;
        f.write(reinterpret_cast<const char *>(&magic), 4);
        for (uint32_t m = 0; m < NUM_ENV_MIPS; m++)
        {
            uint32_t mw = std::max(1u, PREFILTER_W >> m);
            uint32_t mh = std::max(1u, PREFILTER_H >> m);
            auto data = downloadImageMip(context, envMapPrefilteredImage->image, mw, mh, m);
            f.write(reinterpret_cast<const char *>(data.data()),
                    (std::streamsize)(data.size() * sizeof(float)));
            if (m == 0)
                savePng(prefPng, data, mw, mh);
        }
        spdlog::info("saveIblCache: wrote '{}'", prefBin.string());
    }

    // Save irradiance map
    {
        std::ofstream f(irrBin, std::ios::binary);
        if (!f)
        {
            spdlog::warn("saveIblCache: cannot write '{}'", irrBin.string());
            return;
        }
        uint32_t magic = linearHdr ? IBL_CACHE_MAGIC_IRR_HDR : IBL_CACHE_MAGIC_IRR;
        f.write(reinterpret_cast<const char *>(&magic), 4);
        auto data = downloadImageMip(context, envMapIrradianceImage->image, IRRADIANCE_W, IRRADIANCE_H, 0);
        f.write(reinterpret_cast<const char *>(data.data()),
                (std::streamsize)(data.size() * sizeof(float)));
        savePng(irrPng, data, IRRADIANCE_W, IRRADIANCE_H);
        spdlog::info("saveIblCache: wrote '{}'", irrBin.string());
    }
}

// ── loadEnvironmentMap ────────────────────────────────────────────────────────

void Renderer::loadEnvironmentMap(const std::string &path)
{
    spdlog::info("loadEnvironmentMap: loading '{}'", path);

    // Always decode the raw HDR — needed for the skybox background (set 19).
    // Cache check comes after upload so envMapRawImage is always valid.
    int w = 0, h = 0, channels = 0;
    float *pixels = stbi_loadf(path.c_str(), &w, &h, &channels, 4);
    if (!pixels)
    {
        spdlog::warn("loadEnvironmentMap: failed to load '{}'", path);
        return;
    }
    spdlog::info("loadEnvironmentMap: decoded {}x{} HDR ({} MB)", w, h,
                 (size_t)w * h * 4 * sizeof(float) / (1024 * 1024));

    // Upload HDR to raw image
    if (envMapRawAllocation != VK_NULL_HANDLE)
    {
        spdlog::info("loadEnvironmentMap: destroying previous raw image");
        auto rawVk = static_cast<VkImage>(envMapRawImage->image);
        envMapRawImage.reset();
        vmaDestroyImage(context->allocator, rawVk, envMapRawAllocation);
        envMapRawAllocation = VK_NULL_HANDLE;
    }

    // Full mip chain: the skybox and the legacy IBL path sample lod 0 only; the linear-HDR
    // prefilter/irradiance passes read the lower (solid-angle-weighted) mips.
    spdlog::info("loadEnvironmentMap: building raw mip chain + creating GPU image");
    auto rawLevels = buildEquirectMipChain(pixels, (uint32_t)w, (uint32_t)h);
    stbi_image_free(pixels);
    envMapRawW = (uint32_t)w;
    envMapRawH = (uint32_t)h;
    envMapRawMips = (uint32_t)rawLevels.size();
    envMapRawImage = makeImage2DMip(context, envMapRawW, envMapRawH, envMapRawMips,
                                    VK_FORMAT_R32G32B32A32_SFLOAT,
                                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                    envMapRawAllocation, vk::ImageLayout::eShaderReadOnlyOptimal);
    for (uint32_t m = 0; m < envMapRawMips; m++)
    {
        const uint32_t mw = std::max(1u, envMapRawW >> m), mh = std::max(1u, envMapRawH >> m);
        uploadImageMip(context, rawLevels[m].data(), rawLevels[m].size() * sizeof(float),
                       envMapRawImage->image, mw, mh, m);
    }
    rawLevels.clear();
    spdlog::info("loadEnvironmentMap: raw image upload complete ({} mips)", envMapRawMips);

    envMapLoadedPath = path;
    const bool linearHdr = guiManager.colorPipeline == 1;
    envMapIblPipeline = linearHdr ? 1 : 0;

    // Try loading pre-computed IBL from disk cache — skip expensive GPU dispatches.
    // envMapRawImage is already uploaded above so the skybox background will work.
    if (loadIblCache(path, linearHdr))
    {
        spdlog::info("loadEnvironmentMap: cache hit ({}), skipping compute dispatches",
                     linearHdr ? "linear HDR" : "legacy LDR");
        return;
    }

    spdlog::info("loadEnvironmentMap: transitioning prefiltered image to eGeneral");
    // Transition prefiltered image (all mips) → eGeneral for storage write
    // Use eUndefined as src so we don't need to track current layout across reloads.
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eUndefined;
        b.newLayout = vk::ImageLayout::eGeneral;
        b.image = envMapPrefilteredImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, NUM_ENV_MIPS, 0, 1};
        b.srcAccessMask = {};
        b.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    spdlog::info("loadEnvironmentMap: starting prefilter dispatches ({} mips)", NUM_ENV_MIPS);
    // Dispatch prefilterEnvPipeline for each mip
    for (uint32_t mip = 0; mip < NUM_ENV_MIPS; mip++)
    {
        uint32_t mipW = std::max(1u, PREFILTER_W >> mip);
        uint32_t mipH = std::max(1u, PREFILTER_H >> mip);
        spdlog::info("loadEnvironmentMap: prefilter mip {} ({}x{})", mip, mipW, mipH);

        // Create per-mip single-level image view
        auto mipViewHandle = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
            {}, envMapPrefilteredImage->image, vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {}, {vk::ImageAspectFlagBits::eColor, mip, 1, 0, 1}});
        auto mipImg = std::make_shared<Image>(
            envMapPrefilteredImage->image, std::move(mipViewHandle),
            vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{mipW, mipH});

        // Set 0: envMapRaw sampler2D
        auto rawSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        rawSet->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                                envMapRawImage, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        rawSet->build();

        // Set 1: mip-level output storage image
        auto outSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        outSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                         vk::ShaderStageFlagBits::eCompute, mipImg);
        outSet->build();

        prefilterEnvPipeline->addDescriptorSet(0, rawSet);
        prefilterEnvPipeline->addDescriptorSet(1, outSet);

        float roughness = static_cast<float>(mip) / static_cast<float>(NUM_ENV_MIPS - 1);
        uint32_t numSamples = linearHdr ? 1024u : 512u;
        struct
        {
            float r;
            uint32_t n, ow, oh, hdr;
        } pc{roughness, numSamples, mipW, mipH, linearHdr ? 1u : 0u};

        auto cmd = context->beginOneTimeCommandBuffer();
        prefilterEnvPipeline->bind(cmd, 0, 0);
        cmd->pushConstants(prefilterEnvPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(pc), &pc);
        cmd->dispatch((mipW + 15) / 16, (mipH + 15) / 16, 1);

        // Barrier between mips
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eGeneral;
        b.image = envMapPrefilteredImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, mip, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        spdlog::info("loadEnvironmentMap: prefilter mip {} done", mip);
    }

    spdlog::info("loadEnvironmentMap: transitioning prefiltered image to eShaderReadOnlyOptimal");
    // Transition prefiltered → shader read
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        b.image = envMapPrefilteredImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, NUM_ENV_MIPS, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    spdlog::info("loadEnvironmentMap: transitioning irradiance image to eGeneral");
    // Transition irradiance image → eGeneral
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eUndefined;
        b.newLayout = vk::ImageLayout::eGeneral;
        b.image = envMapIrradianceImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = {};
        b.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    spdlog::info("loadEnvironmentMap: dispatching irradiance convolution");
    // Dispatch irradiance convolution
    {
        auto rawSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        rawSet->bindSampledImageToDescriptorSet(0, vk::ShaderStageFlagBits::eCompute,
                                                envMapRawImage, envMapSampler.get(), vk::ImageLayout::eShaderReadOnlyOptimal);
        rawSet->build();

        auto outSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        outSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                         vk::ShaderStageFlagBits::eCompute, envMapIrradianceImage);
        outSet->build();

        irradianceConvPipeline->addDescriptorSet(0, rawSet);
        irradianceConvPipeline->addDescriptorSet(1, outSet);

        // Linear HDR integrates every texel of the first raw mip that is <= 128 wide.
        uint32_t srcMip = 0;
        while (srcMip + 1 < envMapRawMips && (envMapRawW >> srcMip) > 128u)
            srcMip++;
        struct
        {
            uint32_t n, ow, oh, hdr, srcMip;
        } pc{2048u, IRRADIANCE_W, IRRADIANCE_H, linearHdr ? 1u : 0u, srcMip};
        auto cmd = context->beginOneTimeCommandBuffer();
        irradianceConvPipeline->bind(cmd, 0, 0);
        cmd->pushConstants(irradianceConvPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(pc), &pc);
        cmd->dispatch((IRRADIANCE_W + 7) / 8, (IRRADIANCE_H + 7) / 8, 1);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        spdlog::info("loadEnvironmentMap: irradiance dispatch complete");
    }

    spdlog::info("loadEnvironmentMap: transitioning irradiance to eShaderReadOnlyOptimal");
    // Transition irradiance → shader read
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        b.image = envMapIrradianceImage->image;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, b);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }
    spdlog::info("loadEnvironmentMap: saving IBL cache");
    saveIblCache(path, linearHdr);
    spdlog::info("loadEnvironmentMap: DONE");
}

void Renderer::updateMatLabUniforms()
{
    UniformBuffer camData{};
    const auto viewportExtent = getRenderExtent();
    camData.width = viewportExtent.width;
    camData.height = viewportExtent.height;

    camData.camera_position = glm::vec4(camera.position, 1.0f);

    auto rotation = glm::mat4_cast(camera.rotation);
    auto translation = glm::translate(glm::mat4(1.0f), camera.position);
    glm::mat4 camView = (guiManager.cameraMode == 0)
                            ? glm::lookAt(camera.position, orbitTarget, glm::vec3(0.0f, 1.0f, 0.0f))
                            : glm::inverse(translation * rotation);

    float tan_fovx = std::tan(glm::radians(camera.fov) / 2.0f);
    float tan_fovy = tan_fovx * static_cast<float>(viewportExtent.height) / static_cast<float>(viewportExtent.width);

    auto proj = glm::perspective(std::atan(tan_fovy) * 2.0f,
                                 static_cast<float>(viewportExtent.width) / static_cast<float>(viewportExtent.height),
                                 camera.nearPlane, camera.farPlane);

    camData.view_mat = camView;
    camData.proj_mat = proj * camView;

    for (int c = 0; c < 4; c++)
    {
        camData.view_mat[c][1] *= -1.0f;
        camData.view_mat[c][2] *= -1.0f;
        camData.proj_mat[c][1] *= -1.0f;
    }

    camData.tan_fovx = tan_fovx;
    camData.tan_fovy = tan_fovy;

    matLabCameraBuffer->upload(&camData, sizeof(UniformBuffer), 0);

    // Feed gizmo matrices (pre-flip, OpenGL convention) so ImGuizmo can draw in Material Lab
    memcpy(guiManager.gizmoView, glm::value_ptr(camView), sizeof(float) * 16);
    memcpy(guiManager.gizmoProj, glm::value_ptr(proj), sizeof(float) * 16);

    LitUniformBuffer litData{};
    litData.lightPositionWorld = glm::vec4(
        guiManager.lightPositionWorld[0], guiManager.lightPositionWorld[1],
        guiManager.lightPositionWorld[2], guiManager.lightRange);
    litData.lightColorIntensity = glm::vec4(
        guiManager.lightColor[0], guiManager.lightColor[1],
        guiManager.lightColor[2],
        guiManager.mlAnalyticLightEnabled ? guiManager.lightIntensity : 0.0f);
    litData.ambientColorStrength = glm::vec4(
        guiManager.lightAmbientColor[0], guiManager.lightAmbientColor[1],
        guiManager.lightAmbientColor[2], guiManager.lightAmbientStrength);
    {
        float outerRad = glm::radians(guiManager.spotOuterAngle);
        float innerRad = glm::radians(guiManager.spotInnerAngle);
        litData.lightDirection = glm::vec4(
            guiManager.lightDirection[0], guiManager.lightDirection[1],
            guiManager.lightDirection[2], std::cos(outerRad));
        litData.specularStrength = guiManager.lightSpecularStrength;
        litData.lightType = static_cast<uint32_t>(guiManager.lightType);
        litData.shadowBias = 0.0f;
        litData.spotInnerAngleCos = std::cos(innerRad);
        // Mirror the main lit path: only enable IBL/skybox when an HDR is actually loaded.
        litData.envMapEnabled = (guiManager.envMapEnabled && !envMapLoadedPath.empty()) ? 1u : 0u;
        litData.skyboxEnabled = (!envMapLoadedPath.empty() && guiManager.envMapSkyboxEnabled) ? 1u : 0u;
        litData.envMapIntensity = guiManager.envMapIntensity;
        litData.shadowDebugMode = 0u;
    }

    matLabLitBuffer->upload(&litData, sizeof(LitUniformBuffer), 0);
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
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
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
    barrier.newLayout = vk::ImageLayout::eTransferDstOptimal;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eTransfer,
                         {}, nullptr, nullptr, barrier);
    cmd->clearColorImage(vk::Image(vkImage), vk::ImageLayout::eTransferDstOptimal,
                         vk::ClearColorValue(std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f}),
                         vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    barrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
}

void Renderer::createShadowAtlas()
{
    if (shadowAtlasAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(shadowAtlasImage->image);
        shadowAtlasLayerViews.clear();
        shadowAtlasImage.reset();
        vmaDestroyImage(context->allocator, rawImage, shadowAtlasAllocation);
        shadowAtlasAllocation = VK_NULL_HANDLE;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    imageInfo.extent = {SHADOW_MAP_SIZE, SHADOW_MAP_SIZE, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = SHADOW_ATLAS_LAYERS;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imageInfo, &allocInfo,
                       &vkImage, &shadowAtlasAllocation, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create shadow atlas image");

    // Array view (all layers) for lit.comp set 3.
    auto arrayView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImage), vk::ImageViewType::e2DArray, vk::Format::eR32G32B32A32Sfloat, {},
        {vk::ImageAspectFlagBits::eColor, 0, 1, 0, SHADOW_ATLAS_LAYERS}});
    shadowAtlasImage = std::make_shared<Image>(
        vk::Image(vkImage), std::move(arrayView),
        vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{SHADOW_MAP_SIZE, SHADOW_MAP_SIZE});

    // Per-layer 2D views (shadow render output target), sharing the same VkImage.
    shadowAtlasLayerViews.clear();
    for (uint32_t l = 0; l < SHADOW_ATLAS_LAYERS; l++)
    {
        auto layerView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
            {}, vk::Image(vkImage), vk::ImageViewType::e2D, vk::Format::eR32G32B32A32Sfloat, {},
            {vk::ImageAspectFlagBits::eColor, 0, 1, l, 1}});
        shadowAtlasLayerViews.push_back(std::make_shared<Image>(
            vk::Image(vkImage), std::move(layerView),
            vk::Format::eR32G32B32A32Sfloat, vk::Extent2D{SHADOW_MAP_SIZE, SHADOW_MAP_SIZE}));
    }

    // Clear all layers to 0 (g==0 → "lit" in lit.comp) and transition to eGeneral.
    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    vk::ImageSubresourceRange fullRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, SHADOW_ATLAS_LAYERS};
    barrier.oldLayout = vk::ImageLayout::eUndefined;
    barrier.newLayout = vk::ImageLayout::eTransferDstOptimal;
    barrier.image = vk::Image(vkImage);
    barrier.subresourceRange = fullRange;
    barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                         {}, nullptr, nullptr, barrier);
    cmd->clearColorImage(vk::Image(vkImage), vk::ImageLayout::eTransferDstOptimal,
                         vk::ClearColorValue(std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f}), fullRange);
    barrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    barrier.newLayout = vk::ImageLayout::eGeneral;
    barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    barrier.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);

    // CPU mirror + SSBO of per-layer matrices (identity until each layer renders).
    shadowLayerMatrices.assign(SHADOW_ATLAS_LAYERS, ShadowLayerGPU{glm::mat4(1.0f), glm::mat4(1.0f)});
    if (!shadowMatricesBuffer)
        shadowMatricesBuffer = Buffer::storage(context, SHADOW_ATLAS_LAYERS * sizeof(ShadowLayerGPU), false);
    shadowMatricesBuffer->upload(shadowLayerMatrices.data(),
                                 shadowLayerMatrices.size() * sizeof(ShadowLayerGPU), 0);
}

void Renderer::createShadowPipelines()
{
    constexpr uint32_t shadowTileCount = (SHADOW_MAP_SIZE / 16) * (SHADOW_MAP_SIZE / 16);

    gaussianVisibilityBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(float), false);
    {
        // Initialize to 1.0f (fully lit) so baked mode shows no shadows before first bake
        auto cmd = context->beginOneTimeCommandBuffer();
        cmd->fillBuffer(gaussianVisibilityBuffer->buffer, 0, VK_WHOLE_SIZE, 0x3F800000u);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    shadowVertexAttributeBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(VertexAttributeBuffer), false);
    shadowTileOverlapBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowPrefixSumPingBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowPrefixSumPongBuffer = Buffer::storage(context, scene->getNumVertices() * sizeof(uint32_t), false);
    shadowTotalSumBufferHost = Buffer::readback(context, sizeof(uint32_t));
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
    shadowDepthAccumOutputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    shadowDepthAccumOutputSet->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                                        vk::ShaderStageFlagBits::eCompute, shadowDepthAccumImage);
    shadowDepthAccumOutputSet->build();
    shadowRenderPipeline->addDescriptorSet(0, shadowRenderInputSet);
    shadowRenderPipeline->addDescriptorSet(1, shadowDepthAccumOutputSet);
    shadowRenderPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(ShadowRenderPushConstants));
    shadowRenderPipeline->build();
}

void Renderer::createBakeVisibilityPipeline()
{
    bakeVisibilityPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "bake_visibility",
                                          SPV_BAKE_VISIBILITY, SPV_BAKE_VISIBILITY_len));

    auto bakeSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                       vk::ShaderStageFlagBits::eCompute, shadowVertexAttributeBuffer);
    bakeSet->bindImageToDescriptorSet(1, vk::DescriptorType::eStorageImage,
                                      vk::ShaderStageFlagBits::eCompute, shadowDepthAccumImage);
    bakeSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                       vk::ShaderStageFlagBits::eCompute, gaussianVisibilityBuffer);
    bakeSet->build();

    bakeVisibilityPipeline->addDescriptorSet(0, bakeSet);
    struct BakePushConstants
    {
        uint32_t numGaussians;
        float shadowBias;
    };
    bakeVisibilityPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(BakePushConstants));
    bakeVisibilityPipeline->build();
}

void Renderer::createAOVolumesPipeline()
{
    // Buffers sized for maximum possible grid resolution, allocated once to avoid
    // descriptor invalidation when aoGridRes changes between bakes.
    constexpr uint32_t MAX_AO_GRID_RES = 16;
    const size_t maxProbes = (size_t)MAX_AO_GRID_RES * MAX_AO_GRID_RES * MAX_AO_GRID_RES;
    const size_t maxCoeffs = maxProbes * 16;
    aoVolumeBuffer = Buffer::storage(context, maxCoeffs * sizeof(float), false);
    aoProbeValidityBuffer = Buffer::storage(context, maxProbes * sizeof(float), false);
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        cmd->fillBuffer(aoVolumeBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        cmd->fillBuffer(aoProbeValidityBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    aoBakeParamsBuffer = Buffer::uniform(context, sizeof(AOBakeParamsUBO));
    aoRuntimeParamsBuffer = Buffer::uniform(context, sizeof(AOUniformBuffer));

    bakeAOVolumesPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "bake_ao_volumes",
                                          SPV_BAKE_AO_VOLUMES, SPV_BAKE_AO_VOLUMES_len));

    // set 0: Gaussian vertex data (position + scale_opacity) — binding 0 only
    auto bakeVertexSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeVertexSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                             vk::ShaderStageFlagBits::eCompute, scene->vertexBuffer);
    bakeVertexSet->build();
    bakeAOVolumesPipeline->addDescriptorSet(0, bakeVertexSet);

    // set 1: bake parameters UBO
    auto bakePmsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakePmsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                          vk::ShaderStageFlagBits::eCompute, aoBakeParamsBuffer);
    bakePmsSet->build();
    bakeAOVolumesPipeline->addDescriptorSet(1, bakePmsSet);

    // set 2: output AO SH coefficients SSBO
    auto bakeOutSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeOutSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                          vk::ShaderStageFlagBits::eCompute, aoVolumeBuffer);
    bakeOutSet->build();
    bakeAOVolumesPipeline->addDescriptorSet(2, bakeOutSet);

    // set 3: per-probe validity flags (isotropic density check, written by thread 0)
    auto bakeValiditySet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeValiditySet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                               vk::ShaderStageFlagBits::eCompute, aoProbeValidityBuffer);
    bakeValiditySet->build();
    bakeAOVolumesPipeline->addDescriptorSet(3, bakeValiditySet);

    bakeAOVolumesPipeline->build();
}

void Renderer::createVoxelizePipeline()
{
    const size_t maxVoxels = (size_t)MAX_VOXEL_N * MAX_VOXEL_N * MAX_VOXEL_N;

    voxelGridUintBuffer = Buffer::storage(context, maxVoxels * sizeof(uint32_t), false);
    voxelGridFloatBuffer = Buffer::storage(context, maxVoxels * sizeof(float), false);
    voxelizeParamsBuffer = Buffer::uniform(context, sizeof(VoxelizeParamsUBO));
    bakeFromVoxelsParamsBuffer = Buffer::uniform(context, sizeof(BakeFromVoxelsParamsUBO));

    // ── voxelizePipeline: Gaussian → uint voxel grid ─────────────────────────
    voxelizePipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "voxelize_gaussians",
                                          SPV_VOXELIZE_GAUSSIANS, SPV_VOXELIZE_GAUSSIANS_len));

    auto voxVertSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    voxVertSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                          vk::ShaderStageFlagBits::eCompute, scene->vertexBuffer);
    voxVertSet->build();
    voxelizePipeline->addDescriptorSet(0, voxVertSet);

    auto voxParamsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    voxParamsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                            vk::ShaderStageFlagBits::eCompute, voxelizeParamsBuffer);
    voxParamsSet->build();
    voxelizePipeline->addDescriptorSet(1, voxParamsSet);

    auto voxGridSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    voxGridSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                          vk::ShaderStageFlagBits::eCompute, voxelGridUintBuffer);
    voxGridSet->build();
    voxelizePipeline->addDescriptorSet(2, voxGridSet);

    voxelizePipeline->build();

    // ── bakeFromVoxelsPipeline: voxel ray march → probe SH ───────────────────
    bakeFromVoxelsPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "bake_ao_from_voxels",
                                          SPV_BAKE_AO_FROM_VOXELS, SPV_BAKE_AO_FROM_VOXELS_len));

    auto bfvGridSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bfvGridSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                          vk::ShaderStageFlagBits::eCompute, voxelGridFloatBuffer);
    bfvGridSet->build();
    bakeFromVoxelsPipeline->addDescriptorSet(0, bfvGridSet);

    auto bfvParamsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bfvParamsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                            vk::ShaderStageFlagBits::eCompute, bakeFromVoxelsParamsBuffer);
    bfvParamsSet->build();
    bakeFromVoxelsPipeline->addDescriptorSet(1, bfvParamsSet);

    auto bfvCoeffsSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bfvCoeffsSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                            vk::ShaderStageFlagBits::eCompute, aoVolumeBuffer);
    bfvCoeffsSet->build();
    bakeFromVoxelsPipeline->addDescriptorSet(2, bfvCoeffsSet);

    auto bfvValiditySet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bfvValiditySet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                              vk::ShaderStageFlagBits::eCompute, aoProbeValidityBuffer);
    bfvValiditySet->build();
    bakeFromVoxelsPipeline->addDescriptorSet(3, bfvValiditySet);

    bakeFromVoxelsPipeline->build();
}

void Renderer::createGaussianSSAOBakeTargets(uint32_t resolution)
{
    resolution = std::max(1u, resolution);

    bakeGaussianSSAOPipeline.reset();
    gaussianSSAOBakeRenderOutputSet.reset();

    const uint32_t R = resolution;
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakeOutputImage, gaussianSSAOBakeOutputAllocation,
                           "gaussian ssao bake output image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakeDepthImage, gaussianSSAOBakeDepthAllocation,
                           "gaussian ssao bake depth image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakeColorImage, gaussianSSAOBakeColorAllocation,
                           "gaussian ssao bake color image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakeNormalImage, gaussianSSAOBakeNormalAllocation,
                           "gaussian ssao bake normal image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakePropertyImage, gaussianSSAOBakePropertyAllocation,
                           "gaussian ssao bake property image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32_UINT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           gaussianSSAOBakeIdImage, gaussianSSAOBakeIdAllocation,
                           "gaussian ssao bake id image");
    createSimpleAccumImage(context, R, R,
                           VK_FORMAT_R32G32B32A32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           gaussianSSAOBakeAOImage, gaussianSSAOBakeAOAllocation,
                           "gaussian ssao bake ao preview image");

    gaussianSSAOBakeRenderOutputSet = std::make_shared<DescriptorSet>(context, 1);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        0, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeOutputImage);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeDepthImage);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        2, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeColorImage);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        3, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeNormalImage);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        4, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakePropertyImage);
    gaussianSSAOBakeRenderOutputSet->bindImageToDescriptorSet(
        5, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeIdImage);
    gaussianSSAOBakeRenderOutputSet->build();

    gaussianSSAOBakeResolution = R;
}

void Renderer::createGaussianSSAOBakePipeline()
{
    bakeGaussianSSAOPipeline.reset();

    bakeGaussianSSAOPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "bake_gaussian_ssao",
                                          SPV_BAKE_GAUSSIAN_SSAO, SPV_BAKE_GAUSSIAN_SSAO_len));

    auto bakeInputSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeInputSet->bindImageToDescriptorSet(
        0, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeDepthImage);
    bakeInputSet->bindImageToDescriptorSet(
        1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeNormalImage);
    bakeInputSet->bindImageToDescriptorSet(
        2, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeIdImage);
    bakeInputSet->bindImageToDescriptorSet(
        3, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute, gaussianSSAOBakeAOImage);
    bakeInputSet->build();
    bakeGaussianSSAOPipeline->addDescriptorSet(0, bakeInputSet);

    auto bakeUniformSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeUniformSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                              vk::ShaderStageFlagBits::eCompute, uniformBuffer);
    bakeUniformSet->build();
    bakeGaussianSSAOPipeline->addDescriptorSet(1, bakeUniformSet);

    auto bakeAccumSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    bakeAccumSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                            vk::ShaderStageFlagBits::eCompute, gaussianAOSumUintBuffer);
    bakeAccumSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                            vk::ShaderStageFlagBits::eCompute, gaussianAOWeightUintBuffer);
    bakeAccumSet->build();
    bakeGaussianSSAOPipeline->addDescriptorSet(2, bakeAccumSet);
    bakeGaussianSSAOPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0,
                                              sizeof(GaussianSSAOBakePushConstants));
    bakeGaussianSSAOPipeline->build();
}

void Renderer::ensureGaussianSSAOBakeResolution(uint32_t resolution)
{
    resolution = gaussianSSAOBakeResolutionPreset(static_cast<int>(resolution));
    if (gaussianSSAOBakeResolution == resolution &&
        gaussianSSAOBakeOutputImage && gaussianSSAOBakeDepthImage &&
        gaussianSSAOBakeNormalImage && gaussianSSAOBakeIdImage &&
        gaussianSSAOBakeAOImage &&
        gaussianSSAOBakeRenderOutputSet && bakeGaussianSSAOPipeline)
    {
        return;
    }

    context->device->waitIdle();
    createGaussianSSAOBakeTargets(resolution);
    createGaussianSSAOBakePipeline();
}

void Renderer::createGaussianSSAOPipelines()
{
    const uint32_t numGaussians = static_cast<uint32_t>(scene->getNumVertices());

    gaussianAOBuffer = Buffer::storage(context, numGaussians * sizeof(float), false);
    gaussianAOSumUintBuffer = Buffer::storage(context, numGaussians * sizeof(uint32_t), false);
    gaussianAOWeightUintBuffer = Buffer::storage(context, numGaussians * sizeof(uint32_t), false);
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        cmd->fillBuffer(gaussianAOBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        cmd->fillBuffer(gaussianAOSumUintBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        cmd->fillBuffer(gaussianAOWeightUintBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }
    gaussianSSAOBaked = false;
    guiManager.gaussianAOBaked = false;

    createGaussianSSAOBakeTargets(DEFAULT_GAUSSIAN_SSAO_BAKE_RES);
    createGaussianSSAOBakePipeline();

    finalizeGaussianSSAOPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "finalize_gaussian_ssao",
                                          SPV_FINALIZE_GAUSSIAN_SSAO, SPV_FINALIZE_GAUSSIAN_SSAO_len));

    auto finalizeSet = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
    finalizeSet->bindBufferToDescriptorSet(0, vk::DescriptorType::eStorageBuffer,
                                           vk::ShaderStageFlagBits::eCompute, gaussianAOSumUintBuffer);
    finalizeSet->bindBufferToDescriptorSet(1, vk::DescriptorType::eStorageBuffer,
                                           vk::ShaderStageFlagBits::eCompute, gaussianAOWeightUintBuffer);
    finalizeSet->bindBufferToDescriptorSet(2, vk::DescriptorType::eStorageBuffer,
                                           vk::ShaderStageFlagBits::eCompute, gaussianAOBuffer);
    finalizeSet->build();
    finalizeGaussianSSAOPipeline->addDescriptorSet(0, finalizeSet);
    finalizeGaussianSSAOPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0,
                                                  sizeof(GaussianSSAOFinalizePushConstants));
    finalizeGaussianSSAOPipeline->build();

    loadGaussianSSAOCache();
}

void Renderer::createGTAOImages()
{
    auto [W, H] = swapchain->swapchainExtent;

    // Destroy existing images
    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++)
    {
        if (gtaoDepthMipAlloc[i] != VK_NULL_HANDLE)
        {
            auto raw = static_cast<VkImage>(gtaoDepthMip[i]->image);
            gtaoDepthMip[i].reset();
            vmaDestroyImage(context->allocator, raw, gtaoDepthMipAlloc[i]);
            gtaoDepthMipAlloc[i] = VK_NULL_HANDLE;
        }
    }
    if (gtaoEdgesAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoEdgesImage->image);
        gtaoEdgesImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoEdgesAlloc);
        gtaoEdgesAlloc = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 2; i++)
    {
        if (gtaoWorkingAOAlloc[i] != VK_NULL_HANDLE)
        {
            auto raw = static_cast<VkImage>(gtaoWorkingAO[i]->image);
            gtaoWorkingAO[i].reset();
            vmaDestroyImage(context->allocator, raw, gtaoWorkingAOAlloc[i]);
            gtaoWorkingAOAlloc[i] = VK_NULL_HANDLE;
        }
    }
    if (gtaoRawAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoRawImage->image);
        gtaoRawImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoRawAlloc);
        gtaoRawAlloc = VK_NULL_HANDLE;
    }
    if (gtaoFinalAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoFinalImage->image);
        gtaoFinalImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoFinalAlloc);
        gtaoFinalAlloc = VK_NULL_HANDLE;
    }

    auto makeGTAOImage = [&](uint32_t w, uint32_t h, VkFormat fmt, VmaAllocation &alloc) -> std::shared_ptr<Image>
    {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = fmt;
        info.extent = {w, h, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

        VkImage vkImg = VK_NULL_HANDLE;
        if (vmaCreateImage(context->allocator, &info, &allocInfo, &vkImg, &alloc, nullptr) != VK_SUCCESS)
            throw std::runtime_error("Failed to create GTAO image");

        vk::Format vkFmt;
        switch (fmt) {
            case VK_FORMAT_R32_SFLOAT:        vkFmt = vk::Format::eR32Sfloat;     break;
            case VK_FORMAT_R16_SFLOAT:        vkFmt = vk::Format::eR16Sfloat;     break;
            case VK_FORMAT_R8G8B8A8_UNORM:    vkFmt = vk::Format::eR8G8B8A8Unorm; break;
            default:                           vkFmt = vk::Format::eR16Sfloat;     break;
        }
        auto view = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
            {}, vk::Image(vkImg), vk::ImageViewType::e2D, vkFmt, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

        auto img = std::make_shared<Image>(vk::Image(vkImg), std::move(view), vkFmt, vk::Extent2D{w, h});

        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier barrier{};
        barrier.oldLayout = vk::ImageLayout::eUndefined;
        barrier.newLayout = vk::ImageLayout::eGeneral;
        barrier.image = vk::Image(vkImg);
        barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
        barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                             vk::PipelineStageFlagBits::eComputeShader,
                             {}, nullptr, nullptr, barrier);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);

        return img;
    };

    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++)
    {
        uint32_t mW = std::max(W >> i, 1u);
        uint32_t mH = std::max(H >> i, 1u);
        gtaoDepthMip[i] = makeGTAOImage(mW, mH, VK_FORMAT_R32_SFLOAT, gtaoDepthMipAlloc[i]);
    }
    gtaoEdgesImage = makeGTAOImage(W, H, VK_FORMAT_R16_SFLOAT, gtaoEdgesAlloc);
    // rgba8 working AO ping-pong (XeGTAO packed bent normal + visibility/1.5)
    gtaoWorkingAO[0] = makeGTAOImage(W, H, VK_FORMAT_R8G8B8A8_UNORM, gtaoWorkingAOAlloc[0]);
    gtaoWorkingAO[1] = makeGTAOImage(W, H, VK_FORMAT_R8G8B8A8_UNORM, gtaoWorkingAOAlloc[1]);
    // r16f scalar raw AO (used by HBAO mode only)
    gtaoRawImage   = makeGTAOImage(W, H, VK_FORMAT_R16_SFLOAT, gtaoRawAlloc);
    // r16f final visibility (consumed by lit.comp)
    gtaoFinalImage = makeGTAOImage(W, H, VK_FORMAT_R16_SFLOAT, gtaoFinalAlloc);
}

void Renderer::createGTAOPipelines()
{
    // ── Main GTAO pipeline — reads G-buffer depthAccum directly (no MIP pyramid) ──
    // ── Prefilter pipeline: depthAccum → 5 MIP depth images ──────────────────
    gtaoPrefilterPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "gtao_prefilter",
                                          SPV_GTAO_PREFILTER, SPV_GTAO_PREFILTER_len));
    { // set 0: depthAccum (rgba32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, depthAccumImage);
        s->build();
        gtaoPrefilterPipeline->addDescriptorSet(0, s);
    }
    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++) // sets 1–5: mip0–mip4 (r32f write)
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoDepthMip[i]);
        s->build();
        gtaoPrefilterPipeline->addDescriptorSet(1 + i, s);
    }
    gtaoPrefilterPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0,
                                           sizeof(GTAOPrefilterPushConstants));
    gtaoPrefilterPipeline->build();

    // ── Main GTAO pipeline: normalAccum + camera + 5 MIPs → edges + workingAO[0]
    gtaoMainPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "gtao_main",
                                          SPV_GTAO_MAIN, SPV_GTAO_MAIN_len));
    { // set 0: normalAccum (rgba32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, normalAccumImage);
        s->build();
        gtaoMainPipeline->addDescriptorSet(0, s);
    }
    { // set 1: camera UBO
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, uniformBuffer);
        s->build();
        gtaoMainPipeline->addDescriptorSet(1, s);
    }
    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++) // sets 2–6: mip0–mip4 (r32f read)
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoDepthMip[i]);
        s->build();
        gtaoMainPipeline->addDescriptorSet(2 + i, s);
    }
    { // set 7: edges output (r16f write)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoEdgesImage);
        s->build();
        gtaoMainPipeline->addDescriptorSet(7, s);
    }
    { // set 8: workingAO[0] (rgba8 write — XeGTAO packed bent normal + visibility/1.5)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoWorkingAO[0]);
        s->build();
        gtaoMainPipeline->addDescriptorSet(8, s);
    }
    gtaoMainPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(GTAOMainPushConstants));
    gtaoMainPipeline->build();

    // ── HBAO main pipeline — reads prefiltered r32f depth (no MIP pyramid) ─────
    hbaoMainPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "hbao_main",
                                          SPV_HBAO_MAIN, SPV_HBAO_MAIN_len));
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
        s->build();
        hbaoMainPipeline->addDescriptorSet(0, s);
    }
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, normalAccumImage);
        s->build();
        hbaoMainPipeline->addDescriptorSet(1, s);
    }
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, uniformBuffer);
        s->build();
        hbaoMainPipeline->addDescriptorSet(2, s);
    }
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoRawImage);
        s->build();
        hbaoMainPipeline->addDescriptorSet(3, s);
    }
    hbaoMainPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(GTAOPushConstants));
    hbaoMainPipeline->build();

    // ── GTAO denoise pipelines (XeGTAO 1:1: 4 variants for rgba8 ping-pong + final apply) ──
    auto buildGTAODenoise = [&](const char *shaderName, const uint8_t *spv, size_t spvLen,
                                std::shared_ptr<Image> srcAO, std::shared_ptr<Image> dstAO,
                                bool dstIsRGBA8) -> std::shared_ptr<ComputePipeline>
    {
        auto p = std::make_shared<ComputePipeline>(
            context, std::make_shared<Shader>(context, shaderName, spv, spvLen));
        { // set 0: source AO term (rgba8 read)
            auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
            s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                        vk::ShaderStageFlagBits::eCompute, srcAO);
            s->build();
            p->addDescriptorSet(0, s);
        }
        { // set 1: packed edges (r16f read)
            auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
            s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                        vk::ShaderStageFlagBits::eCompute, gtaoEdgesImage);
            s->build();
            p->addDescriptorSet(1, s);
        }
        { // set 2: destination (rgba8 working OR r16f final)
            auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
            s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                        vk::ShaderStageFlagBits::eCompute, dstAO);
            s->build();
            p->addDescriptorSet(2, s);
        }
        (void)dstIsRGBA8;
        p->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(GTAODenoisePushConstants));
        p->build();
        return p;
    };

    // Intermediate denoise pipelines: rgba8 → rgba8 (gtao_denoise.comp)
    gtaoDenoiseAtoBPipeline = buildGTAODenoise("gtao_denoise", SPV_GTAO_DENOISE, SPV_GTAO_DENOISE_len,
                                               gtaoWorkingAO[0], gtaoWorkingAO[1], true);
    gtaoDenoiseBtoAPipeline = buildGTAODenoise("gtao_denoise", SPV_GTAO_DENOISE, SPV_GTAO_DENOISE_len,
                                               gtaoWorkingAO[1], gtaoWorkingAO[0], true);
    // Final apply denoise pipelines: rgba8 → r16f (gtao_denoise_final.comp)
    gtaoDenoiseFinalFromAPipeline = buildGTAODenoise("gtao_denoise_final",
                                                     SPV_GTAO_DENOISE_FINAL, SPV_GTAO_DENOISE_FINAL_len,
                                                     gtaoWorkingAO[0], gtaoFinalImage, false);
    gtaoDenoiseFinalFromBPipeline = buildGTAODenoise("gtao_denoise_final",
                                                     SPV_GTAO_DENOISE_FINAL, SPV_GTAO_DENOISE_FINAL_len,
                                                     gtaoWorkingAO[1], gtaoFinalImage, false);

    // ── HBAO denoise (r16f → r16f scalar blur) ─────────────────────────────
    hbaoDenoisePipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "hbao_denoise",
                                          SPV_HBAO_DENOISE, SPV_HBAO_DENOISE_len));
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoRawImage);
        s->build();
        hbaoDenoisePipeline->addDescriptorSet(0, s);
    }
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoEdgesImage);
        s->build();
        hbaoDenoisePipeline->addDescriptorSet(1, s);
    }
    {
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoFinalImage);
        s->build();
        hbaoDenoisePipeline->addDescriptorSet(2, s);
    }
    hbaoDenoisePipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(HBAODenoisePushConstants));
    hbaoDenoisePipeline->build();
}

void Renderer::createHBAOpImages()
{
    auto [W, H] = swapchain->swapchainExtent;

    auto destroyIfValid = [&](std::shared_ptr<Image> &img, VmaAllocation &alloc)
    {
        if (alloc != VK_NULL_HANDLE)
        {
            VkImage raw = static_cast<VkImage>(img->image);
            img.reset();
            vmaDestroyImage(context->allocator, raw, alloc);
            alloc = VK_NULL_HANDLE;
        }
    };
    destroyIfValid(hbaopDepthArray, hbaopDepthArrayAlloc);
    destroyIfValid(hbaopAOArray, hbaopAOArrayAlloc);
    destroyIfValid(hbaopRawImage, hbaopRawAlloc);
    destroyIfValid(hbaopBlurTemp, hbaopBlurTempAlloc);

    auto makeR16f = [&](VmaAllocation &alloc) -> std::shared_ptr<Image>
    {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R16_SFLOAT;
        info.extent = {W, H, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
        VkImage vkImg = VK_NULL_HANDLE;
        if (vmaCreateImage(context->allocator, &info, &allocInfo, &vkImg, &alloc, nullptr) != VK_SUCCESS)
            throw std::runtime_error("Failed to create HBAO+ image");
        auto view = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
            {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format::eR16Sfloat, {},
            {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});
        auto img = std::make_shared<Image>(vk::Image(vkImg), std::move(view),
                                           vk::Format::eR16Sfloat, vk::Extent2D{W, H});
        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier barrier{};
        barrier.oldLayout = vk::ImageLayout::eUndefined;
        barrier.newLayout = vk::ImageLayout::eGeneral;
        barrier.image = vk::Image(vkImg);
        barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
        barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                             vk::PipelineStageFlagBits::eComputeShader,
                             {}, nullptr, nullptr, barrier);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        return img;
    };

    hbaopRawImage = makeR16f(hbaopRawAlloc);
    hbaopBlurTemp = makeR16f(hbaopBlurTempAlloc);
}

void Renderer::createHBAOpPipelines()
{
    // Single full-res pass: reads depthAccum directly, reconstructs normals internally,
    // writes visibility to gtaoFinalImage (consumed by lit.comp at set 20).
    hbaopAOPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "hbaop_ao",
                                          SPV_HBAOP_AO, SPV_HBAOP_AO_len));
    { // set 0: aoDepthPrefilterImage (r32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
        s->build();
        hbaopAOPipeline->addDescriptorSet(0, s);
    }
    { // set 1: camera UBO
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, uniformBuffer);
        s->build();
        hbaopAOPipeline->addDescriptorSet(1, s);
    }
    { // set 2: hbaopRawImage (r16f write — blur follows)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, hbaopRawImage);
        s->build();
        hbaopAOPipeline->addDescriptorSet(2, s);
    }
    hbaopAOPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(HBAOpAOPushConstants));
    hbaopAOPipeline->build();

    auto buildBlur = [&](const char *name, const uint8_t *spv, size_t spvLen,
                         std::shared_ptr<Image> src, std::shared_ptr<Image> dst)
        -> std::shared_ptr<ComputePipeline>
    {
        auto p = std::make_shared<ComputePipeline>(
            context, std::make_shared<Shader>(context, name, spv, spvLen));
        { auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
          s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                      vk::ShaderStageFlagBits::eCompute, src);
          s->build(); p->addDescriptorSet(0, s); }
        { auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
          s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                      vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
          s->build(); p->addDescriptorSet(1, s); }
        { auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
          s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                      vk::ShaderStageFlagBits::eCompute, dst);
          s->build(); p->addDescriptorSet(2, s); }
        p->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(HBAOpBlurPushConstants));
        p->build();
        return p;
    };
    hbaopBlurXPipeline = buildBlur("hbaop_blur_x", SPV_HBAOP_BLUR_X, SPV_HBAOP_BLUR_X_len,
                                   hbaopRawImage, hbaopBlurTemp);
    hbaopBlurYPipeline = buildBlur("hbaop_blur_y", SPV_HBAOP_BLUR_Y, SPV_HBAOP_BLUR_Y_len,
                                   hbaopBlurTemp, gtaoFinalImage);
}

void Renderer::createMXAOPipeline()
{
    // Single full-res pass: MXAO-style spiral sampling.
    // Same 3-set layout as hbaopAOPipeline.
    mxaoAOPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "mxao_ao",
                                          SPV_MXAO_AO, SPV_MXAO_AO_len));
    { // set 0: aoDepthPrefilterImage (r32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
        s->build();
        mxaoAOPipeline->addDescriptorSet(0, s);
    }
    { // set 1: camera UBO
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, uniformBuffer);
        s->build();
        mxaoAOPipeline->addDescriptorSet(1, s);
    }
    { // set 2: gtaoFinalImage (r16f write)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, gtaoFinalImage);
        s->build();
        mxaoAOPipeline->addDescriptorSet(2, s);
    }
    mxaoAOPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(MXAOPushConstants));
    mxaoAOPipeline->build();
}

void Renderer::createAODepthPrefilterResources()
{
    auto [W, H] = swapchain->swapchainExtent;

    if (aoDepthPrefilterAlloc != VK_NULL_HANDLE)
    {
        VkImage raw = static_cast<VkImage>(aoDepthPrefilterImage->image);
        aoDepthPrefilterImage.reset();
        vmaDestroyImage(context->allocator, raw, aoDepthPrefilterAlloc);
        aoDepthPrefilterAlloc = VK_NULL_HANDLE;
    }

    // r32f, W×H storage image
    VkImageCreateInfo info{};
    info.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType     = VK_IMAGE_TYPE_2D;
    info.format        = VK_FORMAT_R32_SFLOAT;
    info.extent        = {W, H, 1};
    info.mipLevels     = 1;
    info.arrayLayers   = 1;
    info.samples       = VK_SAMPLE_COUNT_1_BIT;
    info.tiling        = VK_IMAGE_TILING_OPTIMAL;
    info.usage         = VK_IMAGE_USAGE_STORAGE_BIT;
    info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
    VkImage vkImg = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &info, &allocInfo, &vkImg, &aoDepthPrefilterAlloc, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create AO depth prefilter image");
    auto view = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format::eR32Sfloat, {},
        {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});
    aoDepthPrefilterImage = std::make_shared<Image>(vk::Image(vkImg), std::move(view),
                                                    vk::Format::eR32Sfloat, vk::Extent2D{W, H});
    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier barrier{};
    barrier.oldLayout          = vk::ImageLayout::eUndefined;
    barrier.newLayout          = vk::ImageLayout::eGeneral;
    barrier.image              = vk::Image(vkImg);
    barrier.subresourceRange   = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    barrier.srcAccessMask      = vk::AccessFlagBits::eNoneKHR;
    barrier.dstAccessMask      = vk::AccessFlagBits::eShaderWrite;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eComputeShader,
                         {}, nullptr, nullptr, barrier);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);

    // Pipeline: reads depthAccum (set 0), writes aoDepthPrefilterImage (set 1)
    aoDepthPrefilterPipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "ao_depth_prefilter",
                                          SPV_AO_DEPTH_PREFILTER, SPV_AO_DEPTH_PREFILTER_len));
    { auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
      s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                   vk::ShaderStageFlagBits::eCompute, depthAccumImage);
      s->build(); aoDepthPrefilterPipeline->addDescriptorSet(0, s); }
    { auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
      s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                   vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
      s->build(); aoDepthPrefilterPipeline->addDescriptorSet(1, s); }
    aoDepthPrefilterPipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(AODepthPrefilterPushConstants));
    aoDepthPrefilterPipeline->build();
}

void Renderer::createSSAOStandalonePipeline()
{
    ssaoStandalonePipeline = std::make_shared<ComputePipeline>(
        context, std::make_shared<Shader>(context, "ssao_main",
                                          SPV_SSAO_MAIN, SPV_SSAO_MAIN_len));
    { // set 0: aoDepthPrefilterImage (r32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, aoDepthPrefilterImage);
        s->build();
        ssaoStandalonePipeline->addDescriptorSet(0, s);
    }
    { // set 1: normalAccum (rgba32f read)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, normalAccumImage);
        s->build();
        ssaoStandalonePipeline->addDescriptorSet(1, s);
    }
    { // set 2: camera UBO
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindBufferToDescriptorSet(0, vk::DescriptorType::eUniformBuffer,
                                     vk::ShaderStageFlagBits::eCompute, uniformBuffer);
        s->build();
        ssaoStandalonePipeline->addDescriptorSet(2, s);
    }
    { // set 3: hbaopRawImage (r16f write — blur chain follows)
        auto s = std::make_shared<DescriptorSet>(context, FRAMES_IN_FLIGHT);
        s->bindImageToDescriptorSet(0, vk::DescriptorType::eStorageImage,
                                    vk::ShaderStageFlagBits::eCompute, hbaopRawImage);
        s->build();
        ssaoStandalonePipeline->addDescriptorSet(3, s);
    }
    ssaoStandalonePipeline->addPushConstant(vk::ShaderStageFlagBits::eCompute, 0, sizeof(SSAOStandalonePushConstants));
    ssaoStandalonePipeline->build();
}

bool Renderer::loadGaussianSSAOCache()
{
    if (!scene || !gaussianAOBuffer)
        return false;

    const uint32_t numGaussians = static_cast<uint32_t>(scene->getNumVertices());
    const auto cachePath = gaussianSSAOCachePathForScene(configuration.scene);
    if (!std::filesystem::exists(cachePath))
        return false;

    std::ifstream in(cachePath, std::ios::binary);
    if (!in)
        return false;

    GaussianSSAOCacheHeader header{};
    in.read(reinterpret_cast<char *>(&header), sizeof(header));
    if (!in || header.magic != 0x4F415347u || header.version != 1u ||
        header.numGaussians != numGaussians)
    {
        spdlog::warn("Gaussian SSAO cache ignored: incompatible cache at {}", cachePath.string());
        return false;
    }

    const size_t payloadBytes = static_cast<size_t>(numGaussians) * sizeof(float);
    std::vector<float> ao(numGaussians);
    in.read(reinterpret_cast<char *>(ao.data()), static_cast<std::streamsize>(payloadBytes));
    if (!in)
    {
        spdlog::warn("Gaussian SSAO cache ignored: truncated cache at {}", cachePath.string());
        return false;
    }

    gaussianAOBuffer->upload(ao.data(), static_cast<uint32_t>(payloadBytes), 0);
    gaussianSSAOBaked = true;
    guiManager.gaussianAOBaked = true;
    spdlog::info("Loaded Gaussian SSAO cache: {} Gaussians from {}",
                 numGaussians, cachePath.string());
    return true;
}

void Renderer::saveGaussianSSAOCache(uint32_t bakeResolution, uint32_t requestedViews, uint32_t usedViews)
{
    if (!scene || !gaussianAOBuffer)
        return;

    try
    {
        const uint32_t numGaussians = static_cast<uint32_t>(scene->getNumVertices());
        const size_t payloadBytes = static_cast<size_t>(numGaussians) * sizeof(float);
        auto readback = Buffer::readback(context, static_cast<unsigned long>(payloadBytes));
        gaussianAOBuffer->downloadTo(readback, 0, 0);

        GaussianSSAOCacheHeader header{};
        header.numGaussians = numGaussians;
        header.bakeResolution = bakeResolution;
        header.requestedViews = requestedViews;
        header.usedViews = usedViews;
        header.ssaoSamples = static_cast<uint32_t>(std::clamp(guiManager.ssaoSamples, 4, 128));
        header.normalEstMode = static_cast<uint32_t>(guiManager.normalEstMode);
        header.depthFilterMode = static_cast<uint32_t>(guiManager.depthFilterMode);
        header.isoDepthMode = guiManager.isoDepthEnabled ? 1u : 0u;
        header.ssaoRadius = guiManager.ssaoRadius;
        header.ssaoBias = guiManager.ssaoBias;
        header.ssaoStrength = guiManager.ssaoStrength;

        const auto cachePath = gaussianSSAOCachePathForScene(configuration.scene);
        std::filesystem::create_directories(cachePath.parent_path());
        std::ofstream out(cachePath, std::ios::binary);
        if (!out)
            throw std::runtime_error("failed to open cache file");

        out.write(reinterpret_cast<const char *>(&header), sizeof(header));
        out.write(static_cast<const char *>(readback->allocation_info.pMappedData),
                  static_cast<std::streamsize>(payloadBytes));
        spdlog::info("Saved Gaussian SSAO cache: {}", cachePath.string());
    }
    catch (const std::exception &e)
    {
        spdlog::warn("Failed to save Gaussian SSAO cache: {}", e.what());
    }
}

void Renderer::saveGaussianSSAOCapture(uint32_t viewIndex, uint32_t bakeResolution)
{
    if (!guiManager.gaussianAOSaveBakeCaptures || !gaussianSSAOBakeAOImage)
        return;

    try
    {
        const size_t bytes = static_cast<size_t>(bakeResolution) * bakeResolution * 4u * sizeof(float);
        auto readback = Buffer::readback(context, static_cast<unsigned long>(bytes));

        auto cmd = context->beginOneTimeCommandBuffer();
        vk::ImageMemoryBarrier toTransfer{};
        toTransfer.oldLayout = toTransfer.newLayout = vk::ImageLayout::eGeneral;
        toTransfer.image = gaussianSSAOBakeAOImage->image;
        toTransfer.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        toTransfer.srcAccessMask = vk::AccessFlagBits::eShaderWrite | vk::AccessFlagBits::eTransferWrite;
        toTransfer.dstAccessMask = vk::AccessFlagBits::eTransferRead;
        toTransfer.srcQueueFamilyIndex = toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer,
                             vk::PipelineStageFlagBits::eTransfer,
                             {}, nullptr, nullptr, toTransfer);

        vk::BufferImageCopy region{};
        region.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
        region.imageOffset = vk::Offset3D{0, 0, 0};
        region.imageExtent = vk::Extent3D{bakeResolution, bakeResolution, 1};
        cmd->copyImageToBuffer(gaussianSSAOBakeAOImage->image, vk::ImageLayout::eGeneral,
                               readback->buffer, region);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        readback->invalidate(0, VK_WHOLE_SIZE);

        const auto captureDir = aoDirectoryForScene(configuration.scene);
        std::ostringstream name;
        name << "gaussian_ssao_view_" << std::setw(4) << std::setfill('0') << viewIndex << ".png";
        saveRgba32fGrayscalePreviewPng(static_cast<const float *>(readback->allocation_info.pMappedData),
                                       bakeResolution, bakeResolution, captureDir / name.str());
    }
    catch (const std::exception &e)
    {
        spdlog::warn("Failed to save Gaussian SSAO bake capture {}: {}", viewIndex, e.what());
    }
}

void Renderer::runVoxelize()
{
    guiManager.aoVoxelizePending = false;

    uint32_t voxelN = (uint32_t)std::clamp(guiManager.aoVoxelN, 16, (int)MAX_VOXEL_N);

    glm::vec3 bMin = scene->getBoundsMin();
    glm::vec3 bMax = scene->getBoundsMax();
    float pad = 0.05f * glm::length(bMax - bMin);
    bMin -= pad;
    bMax += pad;

    uint32_t numGaussians = (uint32_t)scene->getNumVertices();
    uint32_t totalVoxels = voxelN * voxelN * voxelN;

    // Clear the uint accumulation buffer.
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        cmd->fillBuffer(voxelGridUintBuffer->buffer, 0, totalVoxels * sizeof(uint32_t), 0u);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    // Upload voxelization parameters.
    VoxelizeParamsUBO params{};
    params.aabbMin = glm::vec4(bMin, 0.0f);
    params.aabbMax = glm::vec4(bMax, 0.0f);
    params.numGaussians = numGaussians;
    params.gridN = voxelN;
    voxelizeParamsBuffer->upload(&params, sizeof(VoxelizeParamsUBO), 0);

    // Dispatch: one thread per Gaussian.
    {
        auto cmd = context->beginOneTimeCommandBuffer();
        voxelizePipeline->bind(cmd, 0, 0);
        cmd->dispatch((numGaussians + 255) / 256, 1, 1);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    // Download uint grid, convert fixed-point → float, upload to float buffer.
    {
        auto rbuf = Buffer::readback(context, totalVoxels * sizeof(uint32_t));
        voxelGridUintBuffer->downloadTo(rbuf, 0, 0);
        const uint32_t *uptr = static_cast<const uint32_t *>(rbuf->allocation_info.pMappedData);

        std::vector<float> fdata(totalVoxels);
        for (size_t i = 0; i < totalVoxels; i++)
            fdata[i] = static_cast<float>(uptr[i]) / 1000.0f;

        voxelGridFloatBuffer->upload(fdata.data(), totalVoxels * sizeof(float), 0);
    }

    sceneVoxelized = true;
    lastVoxelizedN = voxelN;
    guiManager.aoVoxelized = true;
    guiManager.aoVoxelizedN = (int)voxelN;

    spdlog::info("Voxelized: {}^3 = {} voxels from {} Gaussians", voxelN, totalVoxels, numGaussians);
}

void Renderer::createProbeAtlas()
{
    constexpr uint32_t A = (uint32_t)PROBE_ATLAS_SZ;

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imgInfo.extent = {A, A, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImg = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imgInfo, &allocInfo,
                       &vkImg, &probeAtlasAlloc, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create probe atlas image");

    auto imgView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm, {}, {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});

    probeAtlasImage = std::make_shared<Image>(
        vk::Image(vkImg), std::move(imgView),
        vk::Format::eR8G8B8A8Unorm, vk::Extent2D{A, A});

    // Transition to shader-read layout so ImGui can sample it immediately (content
    // is all-zero / transparent until the first bake updates it).
    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = probeAtlasImage->image;
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    b.oldLayout = vk::ImageLayout::eUndefined;
    b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.srcAccessMask = {};
    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                         vk::PipelineStageFlagBits::eFragmentShader, {}, nullptr, nullptr, b);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::GRAPHICS);

    vk::SamplerCreateInfo sampInfo{};
    sampInfo.magFilter = vk::Filter::eLinear;
    sampInfo.minFilter = vk::Filter::eLinear;
    sampInfo.mipmapMode = vk::SamplerMipmapMode::eLinear;
    sampInfo.addressModeU = vk::SamplerAddressMode::eClampToEdge;
    sampInfo.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    sampInfo.addressModeW = vk::SamplerAddressMode::eClampToEdge;
    probeAtlasSampler = context->device->createSamplerUnique(sampInfo);

    probeAtlasTexId = ImGui_ImplVulkan_AddTexture(
        static_cast<VkSampler>(*probeAtlasSampler),
        static_cast<VkImageView>(probeAtlasImage->imageView.get()),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    guiManager.probeAtlasTexId = probeAtlasTexId;
}

void Renderer::createLightIcon()
{
    // Resolve point_light.png by walking up from the working directory, so it is
    // found whether launched from the repo root or any build subdirectory under it.
    std::string iconPath;
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path dir = fs::current_path(ec);
        for (int up = 0; up < 12 && !dir.empty(); up++)
        {
            fs::path cand = dir / "point_light.png";
            if (fs::exists(cand, ec)) { iconPath = cand.string(); break; }
            if (dir.parent_path() == dir) break;
            dir = dir.parent_path();
        }
    }
    if (iconPath.empty())
    {
        spdlog::warn("point_light.png not found (searched up from '{}'); light icon disabled",
                     std::filesystem::current_path().string());
        return;
    }
    int w = 0, h = 0, ch = 0;
    stbi_uc *pixels = stbi_load(iconPath.c_str(), &w, &h, &ch, 4);
    if (!pixels)
    {
        spdlog::warn("Failed to decode '{}'; light icon disabled", iconPath);
        return;
    }
    spdlog::info("Light icon resolved to '{}'", iconPath);

    // The icon is black line-art (bulb outline + base + separate spark strokes,
    // hollow interior). Build a single texture that, when multiplied by a light's
    // color at draw time, shows: black bulb outline/base, light-colored glass fill,
    // and light-colored sparks. White texels tint to the color; black texels stay black.
    //   • bulb body  = the largest connected ink blob  → kept BLACK
    //   • sparks     = the other (small) ink strokes    → WHITE (→ color)
    //   • glass fill = large enclosed empty region       → WHITE (→ color)
    {
        const int N = w * h;
        std::vector<float> ink(N);          // 0 = background, 1 = solid ink
        for (int i = 0; i < N; i++)
        {
            float a   = pixels[i * 4 + 3] / 255.0f;
            float lum = (0.299f * pixels[i * 4 + 0] + 0.587f * pixels[i * 4 + 1] +
                         0.114f * pixels[i * 4 + 2]) / 255.0f;
            ink[i] = a * (1.0f - lum);       // handles black-on-transparent and black-on-white
        }
        const float BARRIER = 0.35f;        // interior flood barrier
        const float INKMIN  = 0.12f;        // stroke membership (includes antialiased edges)

        auto bfsLabel = [&](std::vector<int> &comp, std::vector<int> &sizes,
                            const std::function<bool(int)> &member) {
            for (int i = 0; i < N; i++)
            {
                if (comp[i] != -1 || !member(i)) continue;
                int label = static_cast<int>(sizes.size());
                int size = 0;
                std::vector<int> st{i};
                comp[i] = label;
                while (!st.empty())
                {
                    int idx = st.back(); st.pop_back(); size++;
                    int x = idx % w, y = idx / w;
                    auto nb = [&](int nx, int ny) {
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) return;
                        int j = ny * w + nx;
                        if (comp[j] != -1 || !member(j)) return;
                        comp[j] = label; st.push_back(j);
                    };
                    nb(x + 1, y); nb(x - 1, y); nb(x, y + 1); nb(x, y - 1);
                }
                sizes.push_back(size);
            }
        };

        // Background = empty pixels reachable from the border (blocked by ink).
        std::vector<uint8_t> bg(N, 0);
        {
            std::vector<int> stack;
            auto tryPush = [&](int x, int y) {
                if (x < 0 || y < 0 || x >= w || y >= h) return;
                int idx = y * w + x;
                if (bg[idx] || ink[idx] > BARRIER) return;
                bg[idx] = 1; stack.push_back(idx);
            };
            for (int x = 0; x < w; x++) { tryPush(x, 0); tryPush(x, h - 1); }
            for (int y = 0; y < h; y++) { tryPush(0, y); tryPush(w - 1, y); }
            while (!stack.empty())
            {
                int idx = stack.back(); stack.pop_back();
                int x = idx % w, y = idx / w;
                tryPush(x + 1, y); tryPush(x - 1, y); tryPush(x, y + 1); tryPush(x, y - 1);
            }
        }

        // Enclosed empty regions (glass interior); fill only sizeable ones.
        std::vector<int> ecomp(N, -1), esize;
        bfsLabel(ecomp, esize, [&](int i) { return !bg[i] && ink[i] <= BARRIER; });
        int eLargest = 0;
        for (int s : esize) eLargest = std::max(eLargest, s);
        const int fillMin = std::max(1, static_cast<int>(0.2f * eLargest));

        // Ink strokes (outline / base / filament / sparks).
        std::vector<int> icomp(N, -1), isize;
        bfsLabel(icomp, isize, [&](int i) { return ink[i] > INKMIN; });
        const int numInk = static_cast<int>(isize.size());

        // Glass-fill bounding box + per-stroke centroids (for the "is bulb" tests).
        int gMinX = w, gMinY = h, gMaxX = -1, gMaxY = -1;
        std::vector<double> cx(numInk, 0.0), cy(numInk, 0.0);
        auto isFillPix = [&](int j) { return ecomp[j] >= 0 && esize[ecomp[j]] >= fillMin; };
        for (int i = 0; i < N; i++)
        {
            int x = i % w, y = i / w;
            if (isFillPix(i)) { gMinX = std::min(gMinX, x); gMaxX = std::max(gMaxX, x);
                                gMinY = std::min(gMinY, y); gMaxY = std::max(gMaxY, y); }
            if (icomp[i] >= 0) { cx[icomp[i]] += x; cy[icomp[i]] += y; }
        }

        // A stroke is part of the bulb (kept BLACK) if it is the largest blob, touches
        // the glass fill, or lies in the bulb's horizontal span at/below it (the base).
        // The remaining detached strokes are sparks → take the light color.
        std::vector<uint8_t> bulbComp(numInk, 0);
        int bulbLabel = -1, bulbSize = -1;
        for (int k = 0; k < numInk; k++)
            if (isize[k] > bulbSize) { bulbSize = isize[k]; bulbLabel = k; }
        if (bulbLabel >= 0) bulbComp[bulbLabel] = 1;

        for (int i = 0; i < N; i++)   // mark strokes adjacent to the glass fill
        {
            if (!isFillPix(i)) continue;
            int x = i % w, y = i / w;
            const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto &d : nb)
            {
                int nx = x + d[0], ny = y + d[1];
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                if (icomp[ny * w + nx] >= 0) bulbComp[icomp[ny * w + nx]] = 1;
            }
        }
        if (gMaxX >= 0)               // strokes in the bulb's column at/below it (base)
        {
            const float gH = static_cast<float>(gMaxY - gMinY + 1);
            for (int k = 0; k < numInk; k++)
            {
                if (isize[k] <= 0) continue;
                float ccx = static_cast<float>(cx[k] / isize[k]);
                float ccy = static_cast<float>(cy[k] / isize[k]);
                if (ccx >= gMinX && ccx <= gMaxX && ccy >= gMinY && ccy <= gMaxY + 0.45f * gH)
                    bulbComp[k] = 1;
            }
        }

        for (int i = 0; i < N; i++)
        {
            if (ink[i] > INKMIN)
            {
                float a = glm::clamp(ink[i], 0.0f, 1.0f);
                bool isBulb = (icomp[i] >= 0 && bulbComp[icomp[i]]);
                stbi_uc v = isBulb ? 0 : 255;     // bulb outline/base black; sparks white (→ color)
                pixels[i * 4 + 0] = v; pixels[i * 4 + 1] = v; pixels[i * 4 + 2] = v;
                pixels[i * 4 + 3] = static_cast<stbi_uc>(a * 255.0f);
            }
            else if (isFillPix(i))
            {
                pixels[i * 4 + 0] = 255; pixels[i * 4 + 1] = 255; pixels[i * 4 + 2] = 255; // glass → color
                pixels[i * 4 + 3] = 255;
            }
            else
            {
                pixels[i * 4 + 3] = 0;            // transparent background
            }
        }
    }

    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imgInfo.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    VkImage vkImg = VK_NULL_HANDLE;
    if (vmaCreateImage(context->allocator, &imgInfo, &allocInfo, &vkImg, &lightIconAlloc, nullptr) != VK_SUCCESS)
    {
        stbi_image_free(pixels);
        spdlog::warn("Failed to create light icon image; light icon disabled");
        return;
    }

    auto imgView = context->device->createImageViewUnique(vk::ImageViewCreateInfo{
        {}, vk::Image(vkImg), vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm, {},
        {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});
    lightIconImage = std::make_shared<Image>(
        vk::Image(vkImg), std::move(imgView),
        vk::Format::eR8G8B8A8Unorm, vk::Extent2D{static_cast<uint32_t>(w), static_cast<uint32_t>(h)});

    auto stg = Buffer::staging(context, bytes);
    stg->upload(pixels, static_cast<uint32_t>(bytes));
    // Keep a CPU copy for the light-experiment video (composited onto frames).
    lightIconW = w; lightIconH = h;
    lightIconRGBA.assign(pixels, pixels + (size_t)w * h * 4);
    stbi_image_free(pixels);

    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = vk::Image(vkImg);
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    b.oldLayout = vk::ImageLayout::eUndefined;
    b.newLayout = vk::ImageLayout::eTransferDstOptimal;
    b.srcAccessMask = {};
    b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                         {}, nullptr, nullptr, b);
    vk::BufferImageCopy region{};
    region.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
    region.imageExtent = vk::Extent3D{static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
    cmd->copyBufferToImage(stg->buffer, vk::Image(vkImg), vk::ImageLayout::eTransferDstOptimal, region);
    b.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader,
                         {}, nullptr, nullptr, b);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::GRAPHICS);

    vk::SamplerCreateInfo sampInfo{};
    sampInfo.magFilter = vk::Filter::eLinear;
    sampInfo.minFilter = vk::Filter::eLinear;
    sampInfo.mipmapMode = vk::SamplerMipmapMode::eLinear;
    sampInfo.addressModeU = vk::SamplerAddressMode::eClampToEdge;
    sampInfo.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    sampInfo.addressModeW = vk::SamplerAddressMode::eClampToEdge;
    lightIconSampler = context->device->createSamplerUnique(sampInfo);

    if (imguiManager)   // GUI-only: register the texture with ImGui (skipped in headless)
    {
        lightIconTexId = ImGui_ImplVulkan_AddTexture(
            static_cast<VkSampler>(*lightIconSampler),
            static_cast<VkImageView>(lightIconImage->imageView.get()),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        guiManager.lightIconTexId = lightIconTexId;
    }
    spdlog::info("Loaded light icon point_light.png ({}x{})", w, h);
}

void Renderer::updateProbeAtlas(const float *coeffs, uint32_t numProbes)
{
    // SH constants matching common.glsl
    constexpr float C0 = 0.28209479177387814f;
    constexpr float C1 = 0.4886025119029199f;
    constexpr float C2a = 1.0925484305920792f;
    constexpr float C2b = -1.0925484305920792f;
    constexpr float C2c = 0.31539156525252005f;
    constexpr float C2d = -1.0925484305920792f;
    constexpr float C2e = 0.5462742152960396f;
    constexpr float C3a = -0.5900435899266435f;
    constexpr float C3b = 2.890611442640554f;
    constexpr float C3c = -0.4570457994644658f;
    constexpr float C3d = 0.3731763325901154f;
    constexpr float C3e = -0.4570457994644658f;
    constexpr float C3f = 1.445305721320277f;
    constexpr float C3g = -0.5900435899266435f;

    constexpr int T = PROBE_TILE_SZ;
    constexpr int W = PROBE_ATLAS_TILES;
    constexpr int A = PROBE_ATLAS_SZ;

    std::vector<uint8_t> pixels((size_t)A * A * 4, 0);

    for (uint32_t p = 0; p < numProbes; p++)
    {
        const float *c = &coeffs[p * 16u];
        int tileCol = (int)(p % (uint32_t)W);
        int tileRow = (int)(p / (uint32_t)W);

        for (int ty = 0; ty < T; ty++)
        {
            for (int tx = 0; tx < T; tx++)
            {
                float u = 2.0f * tx / (T - 1.0f) - 1.0f;
                float v = 2.0f * ty / (T - 1.0f) - 1.0f;
                float r2 = u * u + v * v;
                if (r2 > 1.0f)
                    continue;

                float z = std::sqrt(1.0f - r2);
                float x2 = u * u, y2 = v * v, z2 = z * z;

                // Evaluate SH16 at sphere-surface direction (u, v, z).
                // dir.x=u, dir.y=v, dir.z=z (screen-space sphere normal).
                float ao = c[0] * C0 + c[1] * C1 * v + c[2] * C1 * z + c[3] * C1 * u + c[4] * C2a * u * v + c[5] * C2b * v * z + c[6] * C2c * (2.0f * z2 - x2 - y2) + c[7] * C2d * u * z + c[8] * C2e * (x2 - y2) + c[9] * C3a * v * (3.0f * x2 - y2) + c[10] * C3b * u * v * z + c[11] * C3c * v * (4.0f * z2 - x2 - y2) + c[12] * C3d * z * (2.0f * z2 - 3.0f * x2 - 3.0f * y2) + c[13] * C3e * u * (4.0f * z2 - x2 - y2) + c[14] * C3f * (x2 - y2) * z + c[15] * C3g * u * (x2 - 3.0f * y2);

                // ao ∈ [0,1]: 0=open sky (bright), 1=fully occluded (dark).
                // Sphere shading: ambient keeps silhouette visible, diffuse gives 3D roundness.
                // The SH value drives OVERALL brightness; shading is purely a shape cue.
                float brightness = std::clamp(1.0f - ao, 0.0f, 1.0f);
                float shading = 0.30f + 0.70f * z; // 30% ambient + 70% viewer-facing diffuse
                float bri = brightness * shading;

                // Small specular pop at sphere centre for 3D depth cue.
                float spec = std::pow(z, 12.0f) * 0.25f;
                bri = std::min(bri + spec, 1.0f);

                // Soft feathered edge (smooth alpha falloff over last ~12% of radius).
                float alpha = std::clamp((1.0f - r2) * 8.0f, 0.0f, 1.0f);

                int px = tileCol * T + tx;
                int py = tileRow * T + ty;
                uint8_t *pix = &pixels[((size_t)py * A + px) * 4];
                pix[0] = pix[1] = pix[2] = uint8_t(bri * 255.0f + 0.5f);
                pix[3] = uint8_t(alpha * 255.0f + 0.5f);
            }
        }
    }

    auto staging = Buffer::staging(context, (unsigned long)((size_t)A * A * 4));
    staging->upload(pixels.data(), (uint32_t)((size_t)A * A * 4));

    auto cmd = context->beginOneTimeCommandBuffer();
    vk::ImageMemoryBarrier b{};
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = probeAtlasImage->image;
    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    b.oldLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.newLayout = vk::ImageLayout::eTransferDstOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eShaderRead;
    b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader,
                         vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, b);

    vk::BufferImageCopy region{};
    region.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
    region.imageExtent = vk::Extent3D{(uint32_t)A, (uint32_t)A, 1u};
    cmd->copyBufferToImage(staging->buffer, probeAtlasImage->image,
                           vk::ImageLayout::eTransferDstOptimal, region);

    b.oldLayout = vk::ImageLayout::eTransferDstOptimal;
    b.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
    cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                         vk::PipelineStageFlagBits::eFragmentShader, {}, nullptr, nullptr, b);
    context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::GRAPHICS);
}

void Renderer::dilateAOProbes(std::vector<float> &coeffs, const std::vector<float> &validity, uint32_t gRes)
{
    // validity[p] == 1.0 → probe is in open space; 0.0 → probe is inside solid geometry.
    // Written by the bake shader using an isotropic density sum (no t>0 condition),
    // so it reliably catches probes exactly at a Gaussian centre.
    const int N = static_cast<int>(gRes);
    const int numProbes = N * N * N;

    std::vector<bool> valid(numProbes);
    int invalidCount = 0;
    for (int p = 0; p < numProbes; p++)
    {
        valid[p] = (validity[p] > 0.5f);
        if (!valid[p])
            invalidCount++;
    }
    if (invalidCount == 0)
        return;

    spdlog::info("AO dilation: {}/{} probes inside geometry — dilating from neighbors",
                 invalidCount, numProbes);

    // Iterative 6-connected dilation. Each pass expands the valid frontier by one cell.
    // At most N iterations needed to reach a probe N steps from the nearest valid probe.
    static const int D[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int iter = 0; iter < N; iter++)
    {
        bool anyFixed = false;
        for (int iz = 0; iz < N; iz++)
            for (int iy = 0; iy < N; iy++)
                for (int ix = 0; ix < N; ix++)
                {
                    int p = iz * N * N + iy * N + ix;
                    if (valid[p])
                        continue;
                    for (const auto &d : D)
                    {
                        int nx = ix + d[0], ny = iy + d[1], nz = iz + d[2];
                        if (nx < 0 || nx >= N || ny < 0 || ny >= N || nz < 0 || nz >= N)
                            continue;
                        int np = nz * N * N + ny * N + nx;
                        if (!valid[np])
                            continue;
                        std::copy_n(&coeffs[np * 16], 16, &coeffs[p * 16]);
                        valid[p] = true;
                        anyFixed = true;
                        break;
                    }
                }
        if (!anyFixed)
            break;
    }
}

void Renderer::runAOBake()
{
    guiManager.aoBakePending = false;

    uint32_t gRes = static_cast<uint32_t>(std::max(guiManager.aoGridRes, 2));

    // Model-space AABB with 5% padding so edge probes are never on the boundary.
    glm::vec3 bMin = scene->getBoundsMin();
    glm::vec3 bMax = scene->getBoundsMax();
    float pad = 0.05f * glm::length(bMax - bMin);
    bMin -= pad;
    bMax += pad;

    // Camera position in model space (orbit target → model space via inverse scene matrix).
    glm::mat4 modelInv = glm::inverse(glm::make_mat4(guiManager.sceneMatrix));
    glm::vec3 camPos_model = glm::vec3(modelInv * glm::vec4(orbitTarget, 1.0f));
    // Clamp camera to AABB so asymmetric extents are always non-negative.
    camPos_model = glm::clamp(camPos_model, bMin, bMax);

    float probeConc = guiManager.aoProbeConcentration;
    uint32_t numGaussians = static_cast<uint32_t>(scene->getNumVertices());
    // Scale stride so total GPU work (probes × dirs × gaussians/stride) stays constant
    // regardless of gridRes. Baseline: gRes=8 (512 probes) with 50K Gaussians/thread.
    // At gRes=16 (4096 probes) the unscaled formula would be 8× slower → GPU TDR.
    uint32_t numProbes = gRes * gRes * gRes;
    uint32_t stride = static_cast<uint32_t>(
        (std::max)(1ULL, static_cast<uint64_t>(numGaussians) * numProbes / (50000ULL * 512ULL)));

    AOBakeParamsUBO bakeData{};
    bakeData.aabbMin = glm::vec4(bMin, 0.0f);
    bakeData.aabbMax = glm::vec4(bMax, 0.0f);
    bakeData.cameraPos = glm::vec4(camPos_model, 0.0f);
    bakeData.numGaussians = numGaussians;
    bakeData.gridRes = gRes;
    bakeData.distThreshold = guiManager.aoDistThreshold;
    bakeData.probeConcentration = probeConc;
    bakeData.gaussianStride = stride;
    bakeData.sharpness = guiManager.aoSharpness;
    bakeData.densityThreshold = 0.5f; // isotropic opacity sum; >0.5 → inside solid geometry
    bakeData._pad = 0.0f;
    if (sceneVoxelized)
    {
        // Fast voxel ray-march bake (camera-independent, ~100x faster than Gaussian iteration).
        BakeFromVoxelsParamsUBO vd{};
        vd.aabbMin = glm::vec4(bMin, 0.0f);
        vd.aabbMax = glm::vec4(bMax, 0.0f);
        vd.cameraPos = glm::vec4(camPos_model, 0.0f);
        vd.gridRes = gRes;
        vd.voxelN = lastVoxelizedN;
        vd.distThreshold = guiManager.aoDistThreshold;
        vd.probeConcentration = probeConc;
        vd.numSteps = (uint32_t)std::max(guiManager.aoVoxelSteps, 4);
        vd.sharpness = guiManager.aoSharpness;
        vd.densityThreshold = 0.5f;
        vd._pad = 0.0f;
        bakeFromVoxelsParamsBuffer->upload(&vd, sizeof(BakeFromVoxelsParamsUBO), 0);

        auto cmd = context->beginOneTimeCommandBuffer();
        bakeFromVoxelsPipeline->bind(cmd, 0, 0);
        cmd->dispatch(numProbes, 1, 1);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }
    else
    {
        // Fallback: Gaussian iteration bake.
        aoBakeParamsBuffer->upload(&bakeData, sizeof(AOBakeParamsUBO), 0);
        auto cmd = context->beginOneTimeCommandBuffer();
        bakeAOVolumesPipeline->bind(cmd, 0, 0);
        cmd->dispatch(numProbes, 1, 1);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    lastBakedGridRes = gRes;
    aoBaked = true;
    guiManager.aoBaked = true;

    // Cache baked params for visualization and runtime lookup.
    guiManager.aoBakedCameraPos[0] = camPos_model.x;
    guiManager.aoBakedCameraPos[1] = camPos_model.y;
    guiManager.aoBakedCameraPos[2] = camPos_model.z;
    guiManager.aoBakedAabbMin[0] = bMin.x;
    guiManager.aoBakedAabbMin[1] = bMin.y;
    guiManager.aoBakedAabbMin[2] = bMin.z;
    guiManager.aoBakedAabbMax[0] = bMax.x;
    guiManager.aoBakedAabbMax[1] = bMax.y;
    guiManager.aoBakedAabbMax[2] = bMax.z;
    guiManager.aoBakedConcentration = probeConc;
    guiManager.aoBakedGridResActual = static_cast<int>(gRes);

    // Read back validity flags (from isotropic density check in bake shader).
    std::vector<float> validity(numProbes);
    {
        auto vbuf = Buffer::readback(context, numProbes * sizeof(float));
        aoProbeValidityBuffer->downloadTo(vbuf, 0, 0);
        const float *vptr = static_cast<const float *>(vbuf->allocation_info.pMappedData);
        std::copy(vptr, vptr + numProbes, validity.begin());
    }

    // Read back SH coefficients, dilate invalid probes, re-upload, then build atlas.
    {
        const size_t totalBytes = (size_t)numProbes * 16u * sizeof(float);
        auto rbuf = Buffer::readback(context, (unsigned long)totalBytes);
        aoVolumeBuffer->downloadTo(rbuf, 0, 0);
        const float *raw = static_cast<const float *>(rbuf->allocation_info.pMappedData);

        std::vector<float> coeffs(raw, raw + numProbes * 16u);
        dilateAOProbes(coeffs, validity, gRes);
        aoVolumeBuffer->upload(coeffs.data(), static_cast<uint32_t>(totalBytes), 0);

        updateProbeAtlas(coeffs.data(), numProbes);
    }

    spdlog::info("AO bake complete: {}^3 = {} probes, {} Gaussians (stride {})",
                 gRes, numProbes, numGaussians, stride);
}

void Renderer::runGaussianSSAOBake()
{
    guiManager.gaussianAOBakePending = false;
    gaussianSSAOBaked = false;
    guiManager.gaussianAOBaked = false;

    const uint32_t bakeRes = gaussianSSAOBakeResolutionPreset(guiManager.gaussianAOBakeResolution);
    const uint32_t viewCount = gaussianSSAOBakeViewPreset(guiManager.gaussianAOBakeViews);
    guiManager.gaussianAOBakeResolution = static_cast<int>(bakeRes);
    guiManager.gaussianAOBakeViews = static_cast<int>(viewCount);

    const uint32_t numGaussians = static_cast<uint32_t>(scene->getNumVertices());
    if (numGaussians == 0)
    {
        spdlog::warn("Gaussian SSAO bake skipped: scene has no Gaussians");
        return;
    }

    ensureGaussianSSAOBakeResolution(bakeRes);

    const uint32_t tileX = (bakeRes + TILE_WIDTH - 1) / TILE_WIDTH;
    const uint32_t tileY = (bakeRes + TILE_HEIGHT - 1) / TILE_HEIGHT;
    const vk::DeviceSize requiredTileBytes =
        static_cast<vk::DeviceSize>(tileX) * tileY * sizeof(uint32_t) * 2u;
    if (tileBoundaryBuffer->size < requiredTileBytes)
    {
        tileBoundaryBuffer->realloc(requiredTileBytes);
    }

    {
        auto cmd = context->beginOneTimeCommandBuffer();
        cmd->fillBuffer(gaussianAOBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        cmd->fillBuffer(gaussianAOSumUintBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        cmd->fillBuffer(gaussianAOWeightUintBuffer->buffer, 0, VK_WHOLE_SIZE, 0u);
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    const float localFov = 60.0f;
    const float overviewFov = 28.0f;
    constexpr float bakeNearPlane = 0.01f;
    constexpr float bakeFarPlane = 5000.0f;

    glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    const glm::vec3 cameraForward = glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
    float captureDistance = orbitDistance;
    if (!std::isfinite(captureDistance) || captureDistance < 0.05f)
    {
        captureDistance = std::max(glm::length(camera.position), 0.5f);
    }

    glm::vec3 captureFocus = camera.position + cameraForward * captureDistance;
    if (guiManager.cameraMode == 0 && glm::dot(camera.position - orbitTarget, camera.position - orbitTarget) > 1e-6f)
    {
        captureFocus = orbitTarget;
        captureDistance = glm::length(camera.position - captureFocus);
    }

    glm::vec3 baseOffset = camera.position - captureFocus;
    if (!std::isfinite(glm::length(baseOffset)) || glm::dot(baseOffset, baseOffset) < 1e-6f)
    {
        baseOffset = -cameraForward * std::max(captureDistance, 0.5f);
    }
    float distance = glm::length(baseOffset);
    if (distance < 0.25f)
    {
        baseOffset = glm::normalize(baseOffset) * 0.25f;
        distance = 0.25f;
    }

    std::vector<AutoLabeler::LabelCamera> cameras = buildOrbitalLabelViews(
        viewCount, captureFocus, baseOffset, distance, modelMat, scene.get(),
        camera.rotation, bakeNearPlane, bakeFarPlane, localFov, overviewFov);

    auto ensureSortCapacity = [&]()
    {
        if (uint32_t numInstances = totalSumBufferHost->readOne<uint32_t>();
            numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
        {
            auto old = sortBufferSizeMultiplier;
            while (numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
            {
                sortBufferSizeMultiplier++;
            }
            spdlog::info("Gaussian SSAO bake: reallocating sort buffers. {} -> {}",
                         old, sortBufferSizeMultiplier);
            sortKBufferEven->realloc(scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier);
            sortKBufferOdd->realloc(scene->getNumVertices() * sizeof(uint64_t) * sortBufferSizeMultiplier);
            sortVBufferEven->realloc(scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier);
            sortVBufferOdd->realloc(scene->getNumVertices() * sizeof(uint32_t) * sortBufferSizeMultiplier);

            uint32_t globalInvocationSize = scene->getNumVertices() * sortBufferSizeMultiplier /
                                            numRadixSortBlocksPerWorkgroup;
            uint32_t remainder = scene->getNumVertices() * sortBufferSizeMultiplier %
                                 numRadixSortBlocksPerWorkgroup;
            globalInvocationSize += remainder > 0 ? 1 : 0;

            auto numWorkgroups = (globalInvocationSize + 256 - 1) / 256;
            sortHistBuffer->realloc(numWorkgroups * 256 * sizeof(uint32_t));
            recordPreprocessCommandBuffer();
        }
    };

    glm::mat4 modelInv = glm::inverse(modelMat);
    uint32_t usedViews = 0;

    spdlog::info("Gaussian SSAO bake: {} views at {}x{}", cameras.size(), bakeRes, bakeRes);
    if (guiManager.gaussianAOSaveBakeCaptures)
    {
        const auto aoDir = aoDirectoryForScene(configuration.scene);
        std::filesystem::create_directories(aoDir);
        removeGeneratedAutoLabelFiles(aoDir, {"gaussian_ssao_view_"});
    }

    for (uint32_t vi = 0; vi < cameras.size(); vi++)
    {
        const auto &cam = cameras[vi];

        {
            glm::mat4 view = cam.view * modelMat;
            const float camFov = std::isfinite(cam.fov) && cam.fov > 1.0f ? cam.fov : localFov;
            float tanFov = std::tan(glm::radians(camFov) / 2.0f);
            glm::mat4 proj = glm::perspective(glm::radians(camFov), 1.0f, bakeNearPlane, bakeFarPlane);

            UniformBuffer ub{};
            ub.width = bakeRes;
            ub.height = bakeRes;
            ub.camera_position = modelInv * glm::vec4(cam.position, 1.0f);
            ub.view_mat = view;
            ub.proj_mat = proj * view;
            for (int c = 0; c < 4; c++)
            {
                ub.view_mat[c][1] *= -1.0f;
                ub.view_mat[c][2] *= -1.0f;
                ub.proj_mat[c][1] *= -1.0f;
            }
            ub.tan_fovx = tanFov;
            ub.tan_fovy = tanFov;
            uniformBuffer->upload(&ub, sizeof(UniformBuffer), 0);
        }

        {
            auto submitInfo = vk::SubmitInfo{}.setCommandBuffers(preprocessCommandBuffer.get());
            context->queues[VulkanContext::Queue::COMPUTE].queue.submit(submitInfo, inflightFences[0].get());
            if (context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
                throw std::runtime_error("Gaussian SSAO bake: preprocess fence failed");
            context->device->resetFences(inflightFences[0].get());
        }

        uint32_t numInstances = totalSumBufferHost->readOne<uint32_t>();
        if (numInstances == 0)
        {
            spdlog::warn("Gaussian SSAO bake: view {} has 0 visible splats, skipping", vi);
            continue;
        }
        ensureSortCapacity();

        auto cmd = context->beginOneTimeCommandBuffer();

        vk::ImageSubresourceRange fullRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        auto makeClearBarrier = [](vk::Image img)
        {
            vk::ImageMemoryBarrier b{};
            b.oldLayout = b.newLayout = vk::ImageLayout::eGeneral;
            b.image = img;
            b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            b.srcAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite |
                              vk::AccessFlagBits::eTransferWrite;
            b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            return b;
        };
        auto makeRenderBarrier = [](vk::Image img)
        {
            vk::ImageMemoryBarrier b{};
            b.oldLayout = b.newLayout = vk::ImageLayout::eGeneral;
            b.image = img;
            b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
            b.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            return b;
        };
        auto makeReadBarrier = [](vk::Image img)
        {
            vk::ImageMemoryBarrier b{};
            b.oldLayout = b.newLayout = vk::ImageLayout::eGeneral;
            b.image = img;
            b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
            b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            return b;
        };

        std::array<vk::ImageMemoryBarrier, 7> toClear = {
            makeClearBarrier(gaussianSSAOBakeOutputImage->image),
            makeClearBarrier(gaussianSSAOBakeDepthImage->image),
            makeClearBarrier(gaussianSSAOBakeColorImage->image),
            makeClearBarrier(gaussianSSAOBakeNormalImage->image),
            makeClearBarrier(gaussianSSAOBakePropertyImage->image),
            makeClearBarrier(gaussianSSAOBakeIdImage->image),
            makeClearBarrier(gaussianSSAOBakeAOImage->image)};
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer,
                             vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, toClear);

        vk::ClearColorValue clearBlack{std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f}};
        vk::ClearColorValue clearWhite{std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f}};
        vk::ClearColorValue clearId{std::array<uint32_t, 4>{0xFFFFFFFFu, 0u, 0u, 0u}};
        cmd->clearColorImage(gaussianSSAOBakeOutputImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        cmd->clearColorImage(gaussianSSAOBakeDepthImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        cmd->clearColorImage(gaussianSSAOBakeColorImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        cmd->clearColorImage(gaussianSSAOBakeNormalImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        cmd->clearColorImage(gaussianSSAOBakePropertyImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        cmd->clearColorImage(gaussianSSAOBakeIdImage->image, vk::ImageLayout::eGeneral, clearId, fullRange);
        cmd->clearColorImage(gaussianSSAOBakeAOImage->image, vk::ImageLayout::eGeneral, clearWhite, fullRange);

        std::array<vk::ImageMemoryBarrier, 7> toRender = {
            makeRenderBarrier(gaussianSSAOBakeOutputImage->image),
            makeRenderBarrier(gaussianSSAOBakeDepthImage->image),
            makeRenderBarrier(gaussianSSAOBakeColorImage->image),
            makeRenderBarrier(gaussianSSAOBakeNormalImage->image),
            makeRenderBarrier(gaussianSSAOBakePropertyImage->image),
            makeRenderBarrier(gaussianSSAOBakeIdImage->image),
            makeRenderBarrier(gaussianSSAOBakeAOImage->image)};
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                             vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, toRender);

        vertexAttributeBuffer->computeWriteReadBarrier(cmd.get());

        const auto iters = static_cast<uint32_t>(std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));
        preprocessSortPipeline->bind(cmd, 0, iters % 2 == 0 ? 0 : 1);
        cmd->pushConstants(preprocessSortPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &tileX);
        cmd->dispatch((numGaussians + 255) / 256, 1, 1);
        sortKBufferEven->computeWriteReadBarrier(cmd.get());

        for (int i = 0; i < 8; i++)
        {
            sortHistPipeline->bind(cmd, 0, i % 2 == 0 ? 0 : 1);
            auto invSize = (numInstances + numRadixSortBlocksPerWorkgroup - 1) / numRadixSortBlocksPerWorkgroup;
            invSize = (invSize + 255) / 256;
            if (invSize == 0)
                invSize = 1;

            RadixSortPushConstants rpc{};
            rpc.g_num_elements = numInstances;
            rpc.g_num_blocks_per_workgroup = numRadixSortBlocksPerWorkgroup;
            rpc.g_shift = static_cast<uint32_t>(i) * 8;
            rpc.g_num_workgroups = invSize;
            cmd->pushConstants(sortHistPipeline->pipelineLayout.get(),
                               vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &rpc);
            cmd->dispatch(invSize, 1, 1);
            sortHistBuffer->computeWriteReadBarrier(cmd.get());

            sortPipeline->bind(cmd, 0, i % 2 == 0 ? 0 : 1);
            cmd->pushConstants(sortPipeline->pipelineLayout.get(),
                               vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &rpc);
            cmd->dispatch(invSize, 1, 1);

            if (i % 2 == 0)
            {
                sortKBufferOdd->computeWriteReadBarrier(cmd.get());
                sortVBufferOdd->computeWriteReadBarrier(cmd.get());
            }
            else
            {
                sortKBufferEven->computeWriteReadBarrier(cmd.get());
                sortVBufferEven->computeWriteReadBarrier(cmd.get());
            }
        }

        cmd->fillBuffer(tileBoundaryBuffer->buffer, 0, requiredTileBytes, 0);
        Utils::BarrierBuilder()
            .queueFamilyIndex(context->queues[VulkanContext::Queue::COMPUTE].queueFamily)
            .addBufferBarrier(tileBoundaryBuffer, vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderWrite)
            .build(cmd.get(), vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader);
        tileBoundaryPipeline->bind(cmd, 0, 0);
        cmd->pushConstants(tileBoundaryPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &numInstances);
        cmd->dispatch((numInstances + 255) / 256, 1, 1);
        tileBoundaryBuffer->computeWriteReadBarrier(cmd.get());

        renderPipeline->bind(cmd, 0, std::vector<uint32_t>{0, 0, 0});
        auto rawSet = gaussianSSAOBakeRenderOutputSet->getDescriptorSet(0, 0);
        cmd->bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                renderPipeline->pipelineLayout.get(), 1, rawSet, {});

        RenderPushConstants rpc{};
        rpc.width = bakeRes;
        rpc.height = bakeRes;
        rpc.depthVizEnabled = 0u;
        rpc.depthVizNear = guiManager.depthVizNear;
        rpc.depthVizFar = guiManager.depthVizFar;
        rpc.radeDepthMode = guiManager.radeDepthEnabled ? 1u : 0u;
        rpc.isoDepthEnabled = guiManager.isoDepthEnabled ? 1u : 0u;
        rpc.isoDepthThreshold = guiManager.isoDepthThreshold;
        rpc.accumulateNormals = (guiManager.normalEstMode == 3) ? 1u : 0u;
        cmd->pushConstants(renderPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0, sizeof(RenderPushConstants), &rpc);
        cmd->dispatch((bakeRes + TILE_WIDTH - 1) / TILE_WIDTH,
                      (bakeRes + TILE_HEIGHT - 1) / TILE_HEIGHT, 1);

        std::array<vk::ImageMemoryBarrier, 3> toBake = {
            makeReadBarrier(gaussianSSAOBakeDepthImage->image),
            makeReadBarrier(gaussianSSAOBakeNormalImage->image),
            makeReadBarrier(gaussianSSAOBakeIdImage->image)};
        cmd->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                             vk::PipelineStageFlagBits::eComputeShader,
                             vk::DependencyFlagBits::eByRegion,
                             nullptr, nullptr, toBake);

        bakeGaussianSSAOPipeline->bind(cmd, 0, std::vector<uint32_t>{0, 0, 0});
        GaussianSSAOBakePushConstants bpc{};
        bpc.width = bakeRes;
        bpc.height = bakeRes;
        bpc.normalEstMode = static_cast<uint32_t>(guiManager.normalEstMode);
        bpc.depthFilterMode = static_cast<uint32_t>(guiManager.depthFilterMode);
        bpc.depthFilterSharpness = guiManager.depthFilterSharpness;
        bpc.depthFilterEpsilon = guiManager.depthFilterEpsilon;
        bpc.isoDepthMode = guiManager.isoDepthEnabled ? 1u : 0u;
        bpc.ssaoSamples = static_cast<uint32_t>(std::clamp(guiManager.ssaoSamples, 4, 128));
        bpc.ssaoRadius = guiManager.ssaoRadius;
        bpc.ssaoBias = guiManager.ssaoBias;
        bpc.ssaoStrength = guiManager.ssaoStrength;
        bpc.numGaussians = numGaussians;
        bpc.fixedPointScale = gaussianSSAOBakeFixedPointScale(bakeRes, viewCount);
        cmd->pushConstants(bakeGaussianSSAOPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0,
                           sizeof(GaussianSSAOBakePushConstants), &bpc);
        cmd->dispatch((bakeRes + TILE_WIDTH - 1) / TILE_WIDTH,
                      (bakeRes + TILE_HEIGHT - 1) / TILE_HEIGHT, 1);

        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        usedViews++;
        saveGaussianSSAOCapture(vi + 1u, bakeRes);
        spdlog::info("Gaussian SSAO bake: view {}/{} done", vi + 1, cameras.size());
    }

    {
        auto cmd = context->beginOneTimeCommandBuffer();
        gaussianAOSumUintBuffer->computeWriteReadBarrier(cmd.get());
        gaussianAOWeightUintBuffer->computeWriteReadBarrier(cmd.get());
        finalizeGaussianSSAOPipeline->bind(cmd, 0, 0);
        GaussianSSAOFinalizePushConstants fpc{numGaussians};
        cmd->pushConstants(finalizeGaussianSSAOPipeline->pipelineLayout.get(),
                           vk::ShaderStageFlagBits::eCompute, 0,
                           sizeof(GaussianSSAOFinalizePushConstants), &fpc);
        cmd->dispatch((numGaussians + 255) / 256, 1, 1);
        gaussianAOBuffer->computeWriteReadBarrier(cmd.get());
        context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
    }

    gaussianSSAOBaked = usedViews > 0;
    guiManager.gaussianAOBaked = gaussianSSAOBaked;
    if (gaussianSSAOBaked)
    {
        saveGaussianSSAOCache(bakeRes, viewCount, usedViews);
    }
    updateUniforms();

    spdlog::info("Gaussian SSAO bake complete: {} usable views, {} Gaussians",
                 usedViews, numGaussians);
}

void Renderer::updateAOUniforms()
{
    if (!sceneLoaded)
        return;

    // Invalidate stale bake if grid resolution changed.
    if (aoBaked && lastBakedGridRes != static_cast<uint32_t>(guiManager.aoGridRes))
    {
        aoBaked = false;
        guiManager.aoBaked = false;
    }

    // Always use baked params — not the current UI values — so runtime lookup matches bake.
    AOUniformBuffer aoData{};
    aoData.aoAabbMin = glm::vec4(guiManager.aoBakedAabbMin[0],
                                 guiManager.aoBakedAabbMin[1],
                                 guiManager.aoBakedAabbMin[2], 0.0f);
    aoData.aoAabbMax = glm::vec4(guiManager.aoBakedAabbMax[0],
                                 guiManager.aoBakedAabbMax[1],
                                 guiManager.aoBakedAabbMax[2], 0.0f);
    aoData.aoCameraPos = glm::vec4(guiManager.aoBakedCameraPos[0],
                                   guiManager.aoBakedCameraPos[1],
                                   guiManager.aoBakedCameraPos[2], 0.0f);
    aoData.gridRes = lastBakedGridRes;
    aoData.aoStrength = guiManager.aoStrength;
    aoData.aoEnabled = (guiManager.aoEnabled && aoBaked) ? 1u : 0u;
    aoData.aoConcentration = guiManager.aoBakedConcentration;
    // Sync ssaoEnabled from screenSpaceAOMode
    guiManager.ssaoEnabled = (guiManager.screenSpaceAOMode == 1);
    aoData.ssaoEnabled = (guiManager.screenSpaceAOMode == 1) ? 1u : 0u;
    aoData.ssaoSamples = static_cast<uint32_t>(std::clamp(guiManager.ssaoSamples, 4, 128));
    aoData.ssaoRadius = guiManager.ssaoRadius;
    aoData.ssaoBias = guiManager.ssaoBias;
    aoData.ssaoStrength = guiManager.ssaoStrength;
    aoData.gaussianAOEnabled = (guiManager.gaussianAOEnabled && gaussianSSAOBaked) ? 1u : 0u;
    aoData.gaussianAOStrength = guiManager.gaussianAOStrength;
    aoData.gtaoEnabled = (guiManager.screenSpaceAOMode >= 2) ? 1u : 0u;
    aoData.gtaoStrength = (guiManager.screenSpaceAOMode == 4) ? guiManager.hbaopStrength
                        : (guiManager.screenSpaceAOMode == 5) ? guiManager.mxaoStrength
                        : (guiManager.screenSpaceAOMode == 6) ? guiManager.ssaopStrength
                        : guiManager.gtaoStrength;
    aoData.gtaoAlbedo = guiManager.gtaoAlbedo;
    aoRuntimeParamsBuffer->upload(&aoData, sizeof(AOUniformBuffer), 0);
}

void Renderer::updateLitUniforms()
{
    glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    glm::mat4 modelInv = glm::inverse(modelMat);

    // Average model scale, used to convert light ranges into model space.
    const float sx = glm::length(glm::vec3(modelMat[0]));
    const float sy = glm::length(glm::vec3(modelMat[1]));
    const float sz = glm::length(glm::vec3(modelMat[2]));
    const float avgScale = std::max((sx + sy + sz) / 3.0f, 1e-6f);

    LitUniformBuffer litData{};   // zero-inits the (now unused) primary-shadow legacy fields

    // Global / ambient / environment parameters.
    litData.ambientColorStrength = glm::vec4(
        guiManager.lightAmbientColor[0], guiManager.lightAmbientColor[1],
        guiManager.lightAmbientColor[2], guiManager.lightAmbientStrength);
    litData.specularStrength = guiManager.lightSpecularStrength;
    litData.shadowBias       = guiManager.shadowBias;
    litData.envMapEnabled    = (guiManager.envMapEnabled && !envMapLoadedPath.empty()) ? 1u : 0u;
    litData.skyboxEnabled    = (!envMapLoadedPath.empty() && guiManager.envMapSkyboxEnabled) ? 1u : 0u;
    litData.envMapIntensity  = guiManager.envMapIntensity;
    litData.shadowDebugMode  = static_cast<uint32_t>(guiManager.shadowDebugMode);
    litData.envMapRotationX  = guiManager.envMapRotationX;
    litData.envMapRotationY  = guiManager.envMapRotationY;
    litData.envMapRotationZ  = guiManager.envMapRotationZ;

    // ── multi-light array + shadow-atlas layer allocation ────────────────────
    const uint32_t numLights = std::min<uint32_t>(
        static_cast<uint32_t>(guiManager.lights.size()), MAX_LIGHTS);
    litData.numLights = numLights;

    lightShadowSlot.assign(guiManager.lights.size(), -1);
    uint32_t nextLayer = 0;

    for (uint32_t i = 0; i < numLights; i++)
    {
        const auto& L = guiManager.lights[i];

        glm::vec3 posWorld(L.position[0], L.position[1], L.position[2]);
        glm::vec3 dirWorld = glm::normalize(glm::vec3(L.direction[0], L.direction[1], L.direction[2]));
        glm::vec3 posModel = glm::vec3(modelInv * glm::vec4(posWorld, 1.0f));
        glm::vec3 dirModel = glm::normalize(glm::mat3(modelInv) * dirWorld);
        float     rangeModel = L.range / avgScale;

        // Allocate atlas layers: spot/dir = 1 layer, point = 6 (cube faces).
        int slot = -1;
        if (guiManager.shadowsEnabled && L.castsShadow && L.enabled)
        {
            uint32_t need = (L.type == 0) ? 6u : 1u;
            if (nextLayer + need <= SHADOW_ATLAS_LAYERS)
            {
                slot = static_cast<int>(nextLayer);
                nextLayer += need;
            }
        }
        lightShadowSlot[i] = slot;

        const float effInt = (guiManager.directLightEnabled && L.enabled) ? L.intensity : 0.0f;
        litData.lights[i].posRange     = glm::vec4(posModel, rangeModel);
        litData.lights[i].colorInt     = glm::vec4(L.color[0], L.color[1], L.color[2], effInt);
        litData.lights[i].dirSpotOuter = glm::vec4(dirModel, std::cos(glm::radians(L.spotOuterAngle)));
        litData.lights[i].typeSpotInner = glm::vec4(
            static_cast<float>(L.type), std::cos(glm::radians(L.spotInnerAngle)),
            L.castsShadow ? 1.0f : 0.0f, static_cast<float>(slot));
    }

    litUniformBuffer->upload(&litData, sizeof(LitUniformBuffer), 0);

    updateAOUniforms();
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
    auto ret = context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX);
    if (ret != vk::Result::eSuccess)
    {
        throw std::runtime_error("Failed to wait for fence");
    }
    context->device->resetFences(inflightFences[0].get());

    if (guiManager.pendingCloseScene)
    {
        guiManager.pendingCloseScene = false;
        guiManager.pendingScenePath.clear();
        guiManager.pendingCameraJsonPath.clear();
        closeScene();
    }

    // Pick up file load requested from GUI (safe here: GPU idle from previous frame fence)
    if (!guiManager.pendingScenePath.empty())
    {
        std::string path = guiManager.pendingScenePath;
        guiManager.pendingScenePath.clear();
        loadScene(path);
    }
    if (!guiManager.pendingCameraJsonPath.empty())
    {
        std::string path = guiManager.pendingCameraJsonPath;
        guiManager.pendingCameraJsonPath.clear();
        loadCameraJson(path);
    }
    applyPendingCameraPose();

    if (guiManager.pendingReferenceView)
    {
        guiManager.pendingReferenceView = false;
        if (sceneLoaded)
        {
            resetSceneView();
        }
    }
    if (guiManager.autoLabelPending && sceneLoaded)
    {
        guiManager.autoLabelPending = false;
        runAutoLabeling();
    }
    if (guiManager.aoVoxelizePending && sceneLoaded)
    {
        runVoxelize();
    }
    if (guiManager.aoBakePending && sceneLoaded)
    {
        runAOBake();
    }
    if (guiManager.gaussianAOBakePending && sceneLoaded)
    {
        runGaussianSSAOBake();
    }
    // The IBL maps depend on the colour pipeline (Reinhard vs linear HDR): rebuild them
    // (or load that mode's cache) when the mode changes, e.g. from the GUI or a preset.
    if (guiManager.pendingEnvMapPath.empty() && !envMapLoadedPath.empty() &&
        envMapIblPipeline != guiManager.colorPipeline)
    {
        guiManager.pendingEnvMapPath = envMapLoadedPath;
    }
    if (!guiManager.pendingEnvMapPath.empty())
    {
        try
        {
            loadEnvironmentMap(guiManager.pendingEnvMapPath);
            guiManager.pendingEnvMapPath.clear();
            guiManager.envMapLoaded = true;
            if (sceneLoaded)
            {
                createLitPipeline();
            }
            // Rebuild Material Lab too so its set-6 binding picks up the freshly
            // created raw env image (the prefiltered/irradiance images are persistent).
            if (materialLabPipeline)
            {
                createMaterialLabPipeline();
            }
        }
        catch (const std::exception &e)
        {
            spdlog::error("loadEnvironmentMap EXCEPTION: {}", e.what());
            guiManager.pendingEnvMapPath.clear();
        }
        catch (...)
        {
            spdlog::error("loadEnvironmentMap UNKNOWN EXCEPTION");
            guiManager.pendingEnvMapPath.clear();
        }
    }
    if (sceneLoaded)
    {
        applyLabelMaterialSelection(false, true);
    }
    // Update gaussianMaterialBuffer with fallback values for class-0/100 Gaussians.
    // This drives property_accum so diffuse/specular/roughness/metallic reach the PBR pipeline.
    if (sceneLoaded && gaussianMaterialBuffer)
    {
        static bool  s_prevActive  = false;
        static float s_prevDiff    = -1.f, s_prevSpec = -1.f,
                     s_prevRough   = -1.f, s_prevMeta = -1.f;

        bool  active = guiManager.showUndefinedMaterial;
        float diff   = guiManager.undefinedDiffuse,  spec = guiManager.undefinedSpecular;
        float rough  = guiManager.undefinedRoughness, meta = guiManager.undefinedMetallic;

        bool changed = (active != s_prevActive) ||
                       (active && (diff != s_prevDiff || spec != s_prevSpec ||
                                   rough != s_prevRough || meta != s_prevMeta));
        if (changed)
        {
            s_prevActive = active;
            s_prevDiff = diff; s_prevSpec = spec; s_prevRough = rough; s_prevMeta = meta;

            if (active)
            {
                std::vector<GaussianMaterial> effective = gaussianMaterials;
                for (auto& mat : effective)
                {
                    mat.diffuse   = diff;
                    mat.specular  = spec;
                    mat.roughness = rough;
                    mat.metallic  = meta;
                }
                gaussianMaterialBuffer->upload(
                    effective.data(), effective.size() * sizeof(GaussianMaterial), 0);
            }
            else
            {
                uploadGaussianMaterials(); // restore original properties
            }
        }
    }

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
            // Per-light shadow atlas pre-pass (synchronous, cached per light).
            renderAllShadows();
        }
        else
        {
            shadowRenderThisFrame_ = false;
        }
    }
    else if (guiManager.materialPreviewMode != 0)
    {
        updateMatLabUniforms();
    }

    if (!recordRenderCommandBuffer(0))
    {
        goto startOfRenderLoop;
    }
    vk::PipelineStageFlags waitStage = vk::PipelineStageFlagBits::eComputeShader;
    auto renderSubmitInfo = vk::SubmitInfo{}.setWaitSemaphores(swapchain->imageAvailableSemaphores[0].get()).setCommandBuffers(renderCommandBuffer.get()).setSignalSemaphores(renderFinishedSemaphores[0].get()).setWaitDstStageMask(waitStage);
    context->queues[VulkanContext::Queue::COMPUTE].queue.submit(renderSubmitInfo, inflightFences[0].get());

    if (captureFrameInFlight)
    {
        ret = context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX);
        if (ret != vk::Result::eSuccess)
        {
            throw std::runtime_error("Failed to wait for frame capture fence");
        }
        saveCapturedFrame();
    }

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
    if (!configuration.evalJson.empty())
    {
        loadTransformsJson(configuration.evalJson);

        batchEvalModes.clear();
        {
            std::stringstream ss(configuration.evalModes.empty() ? "relight" : configuration.evalModes);
            std::string token;
            while (std::getline(ss, token, ','))
                if (!token.empty()) batchEvalModes.push_back(token);
        }

        // Preset first: it sets color_pipeline, which decides how loadEnvironmentMap
        // builds (or which cache it loads for) the IBL maps.
        if (!configuration.evalPreset.empty())
        {
            namespace fs = std::filesystem;
            std::string presetJson;
            const std::string ext = fs::path(configuration.evalPreset).extension().string();
            if (ext == ".json")
            {
                std::ifstream f(configuration.evalPreset);
                if (f) presetJson.assign(std::istreambuf_iterator<char>(f), {});
                else   spdlog::warn("runBatchEval: cannot open preset JSON '{}'", configuration.evalPreset);
            }
            else
            {
                if (!readPngEmbeddedText(configuration.evalPreset, kPresetPngKeyword, presetJson))
                    spdlog::warn("runBatchEval: preset '{}' has no embedded JSON – ignored", configuration.evalPreset);
            }
            if (!presetJson.empty())
            {
                applyRenderSettingsFromJson(presetJson);
                spdlog::info("runBatchEval: applied render settings from preset '{}'", configuration.evalPreset);
            }
        }

        if (!configuration.evalEnvmap.empty())
        {
            loadEnvironmentMap(configuration.evalEnvmap);
            if (sceneLoaded) createLitPipeline();
            batchEvalEnvmapStem = std::filesystem::path(configuration.evalEnvmap).stem().string();
        }

        // Uniform eval mode: override ALL Gaussians with the same material so that
        // labeled scenes (segmentId 1–56) also get the fallback values, not just
        // unlabeled (segmentId 0/100) ones. Clear raw labels so the draw loop won't
        // re-upload them on top.
        if (sceneLoaded && gaussianMaterialBuffer && guiManager.showUndefinedMaterial) {
            const float diff  = guiManager.undefinedDiffuse,  spec  = guiManager.undefinedSpecular;
            const float rough = guiManager.undefinedRoughness, meta  = guiManager.undefinedMetallic;
            spdlog::info("eval: uniform material override — diff={:.3f} spec={:.3f} rough={:.3f} meta={:.3f} ({} gaussians)",
                         diff, spec, rough, meta, gaussianMaterials.size());
            for (auto& mat : gaussianMaterials) {
                mat.diffuse   = diff;
                mat.specular  = spec;
                mat.roughness = rough;
                mat.metallic  = meta;
            }
            uploadGaussianMaterials();
            rawGaussianLabelMaterials.clear();
        }

        if (!batchEvalFrames.empty()) runBatchEval();

        // Skip destructors — the OS reclaims GPU resources on process exit.
        std::exit(0);
    }

    if (!configuration.videoCapture.empty())
    {
        runVideoCapture();
        std::exit(0);
    }

    if (!configuration.lightDemo.empty())
    {
        runLightExperimentCapture();
        std::exit(0);
    }

    if (!configuration.compareDemo.empty())
    {
        runComparisonCapture();
        std::exit(0);
    }

    if (!configuration.snapshot.empty())
    {
        // Let deferred work (env map / IBL build, shadows, AO) settle, capture one frame,
        // then keep drawing until the asynchronous readback has written the file.
        for (int w = 0; w < 30 && window->tick(); w++) { guiManager.captureFramePending = false; draw(); }
        captureReadbackPath = configuration.snapshot;
        guiManager.captureFramePending = true;
        draw();
        for (int w = 0; w < 10 && (captureFrameInFlight || !captureReadbackPath.empty()) && window->tick(); w++) draw();
        context->device->waitIdle();
        std::exit(0);
    }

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
        barrier.image = swapchain->swapchainImages[currentImageIndex]->image;
        barrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

        if (guiManager.materialPreviewMode != 0 && materialLabPipeline)
        {
            barrier.oldLayout = vk::ImageLayout::eUndefined;
            barrier.newLayout = vk::ImageLayout::eGeneral;
            barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
            barrier.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                                 vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);

            // indices: cam(0), swapchain image, lit(0), prefiltered(0), brdfLUT(0), irradiance(0), rawEnv(0)
            materialLabPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, currentImageIndex, 0, 0, 0, 0, 0});
            const auto [mlW, mlH] = getRenderExtent();
            MatLabPushConstants mlpc{
                static_cast<uint32_t>(guiManager.materialPreviewMode),
                static_cast<uint32_t>(guiManager.previewMaterialId),
                guiManager.previewRoughnessOvr,
                guiManager.previewMetallicOvr,
                guiManager.previewDiffuseOvr,
                guiManager.previewSpecularOvr,
                guiManager.mlEnvMapRotationX,
                guiManager.mlEnvMapRotationY,
                guiManager.mlEnvMapRotationZ,
                guiManager.showUndefinedMaterial ? 1u : 0u,
                guiManager.colorPipeline == 1 ? 1u : 0u,
                guiManager.exposure,
                static_cast<uint32_t>(guiManager.outputTonemap)};
            renderCommandBuffer->pushConstants(materialLabPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(MatLabPushConstants), &mlpc);
            renderCommandBuffer->dispatch((mlW + TILE_WIDTH - 1) / TILE_WIDTH,
                                          (mlH + TILE_HEIGHT - 1) / TILE_HEIGHT, 1);

            barrier.oldLayout = vk::ImageLayout::eGeneral;
            barrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
            barrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
            barrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);
        }
        else
        {
            barrier.oldLayout = vk::ImageLayout::eUndefined;
            barrier.newLayout = vk::ImageLayout::eTransferDstOptimal;
            barrier.srcAccessMask = vk::AccessFlagBits::eNoneKHR;
            barrier.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                                 vk::PipelineStageFlagBits::eTransfer,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);

            const vk::ClearColorValue clearColor(std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f});
            const vk::ImageSubresourceRange colorRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            renderCommandBuffer->clearColorImage(swapchain->swapchainImages[currentImageIndex]->image,
                                                 vk::ImageLayout::eTransferDstOptimal,
                                                 clearColor, colorRange);

            barrier.oldLayout = vk::ImageLayout::eTransferDstOptimal;
            barrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
            barrier.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
            barrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                                 vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, barrier);
        }

        if (configuration.enableGui)
        {
            recordFrameCapture(renderCommandBuffer.get(),
                               vk::ImageLayout::eColorAttachmentOptimal,
                               vk::AccessFlagBits::eColorAttachmentWrite,
                               vk::PipelineStageFlagBits::eColorAttachmentOutput,
                               vk::ImageLayout::eColorAttachmentOptimal,
                               vk::AccessFlagBits::eColorAttachmentWrite,
                               vk::PipelineStageFlagBits::eColorAttachmentOutput);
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

    // Delete bake: clear the frozen shadow map and reset state
    if (guiManager.shadowDeletePending)
    {
        guiManager.shadowDeletePending = false;
        guiManager.shadowBaked = false;
        shadowCacheValid = false;

        vk::ImageMemoryBarrier cb{};
        cb.srcAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
        cb.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
        cb.oldLayout = vk::ImageLayout::eGeneral;
        cb.newLayout = vk::ImageLayout::eTransferDstOptimal;
        cb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cb.image = shadowDepthAccumImage->image;
        cb.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                             vk::PipelineStageFlagBits::eTransfer,
                                             {}, nullptr, nullptr, cb);

        renderCommandBuffer->clearColorImage(shadowDepthAccumImage->image,
                                             vk::ImageLayout::eTransferDstOptimal,
                                             vk::ClearColorValue(std::array<float, 4>{0.f, 0.f, 0.f, 0.f}),
                                             vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});

        cb.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
        cb.dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite;
        cb.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        cb.newLayout = vk::ImageLayout::eGeneral;
        renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                             vk::PipelineStageFlagBits::eComputeShader,
                                             {}, nullptr, nullptr, cb);
    }

    const auto iters = static_cast<uint32_t>(std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));
    auto numGroups = (scene->getNumVertices() + 255) / 256;

    // Per-light shadow maps are rendered synchronously in renderAllShadows()
    // (called from draw()) before this command buffer is recorded.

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
        applyLabelMaterialSelection(false, true);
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

    const bool captureFrameRequested = guiManager.captureFramePending || guiManager.captureFrameInProgress;
    const bool drawSceneGrid = configuration.enableGui && guiManager.gridEnabled && !captureFrameRequested;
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

    renderPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, currentImageIndex, 0});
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
    renderConstants.accumulateNormals = (guiManager.normalEstMode == 3 || guiManager.screenSpaceAOMode == 2 || guiManager.screenSpaceAOMode == 3 || guiManager.screenSpaceAOMode == 6) ? 1u : 0u;
    renderConstants.colorAccumMode = colorAccumMode();
    renderConstants.materialModel = materialModel();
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
        const bool runNormalViz = !runDepthViz && !runLitViz && guiManager.normalVizEnabled;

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

        // property_accum: write → read (needed for lit pass)
        vk::ImageMemoryBarrier propertyBarrier{};
        propertyBarrier.oldLayout = vk::ImageLayout::eGeneral;
        propertyBarrier.newLayout = vk::ImageLayout::eGeneral;
        propertyBarrier.image = propertyAccumImage->image;
        propertyBarrier.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        propertyBarrier.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        propertyBarrier.dstAccessMask = vk::AccessFlagBits::eShaderRead;
        propertyBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        propertyBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;

        if (runLitViz)
        {
            std::array<vk::ImageMemoryBarrier, 4> barriers = {depthBarrier, colorBarrier, normalBarrier, propertyBarrier};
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
            // ── GTAO passes (mode 2): prefilter → main → N denoise ────────────
            // 1:1 XeGTAO: QualityLevel → (slice,step), DenoisePasses → blur passes.
            if (guiManager.screenSpaceAOMode == 2)
            {
                float tanHalfFovX = std::tan(glm::radians(camera.fov) / 2.0f);
                float tanHalfFovY = tanHalfFovX * static_cast<float>(height) / static_cast<float>(width);

                // XeGTAO QualityLevel → slice/step preset
                int qLevel = std::clamp(guiManager.gtaoQualityLevel, 0, 3);
                uint32_t qSlices = (qLevel == 0) ? 1u : (qLevel == 1) ? 2u : (qLevel == 2) ? 3u : 9u;
                uint32_t qSteps  = (qLevel == 0) ? 2u : (qLevel == 1) ? 2u : (qLevel == 2) ? 3u : 3u;

                int denoisePasses = std::clamp(guiManager.gtaoDenoisePasses, 0, 3);
                // XeGTAO blur beta: 1.2 when denoising, 1e4 to effectively disable it.
                float blurBeta = (denoisePasses == 0) ? 1.0e4f : 1.2f;

                // Pass 1: depth MIP pyramid (prefilter)
                {
                    GTAOPrefilterPushConstants pfPC{
                        width, height,
                        guiManager.isoDepthEnabled ? 1u : 0u,
                        guiManager.gtaoRadius,
                        guiManager.gtaoRadiusMul,
                        guiManager.gtaoFalloffRange};
                    gtaoPrefilterPipeline->bind(renderCommandBuffer, 0,
                                                std::vector<uint32_t>{0, 0, 0, 0, 0, 0});
                    renderCommandBuffer->pushConstants(gtaoPrefilterPipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(pfPC), &pfPC);
                    renderCommandBuffer->dispatch((width + 15) / 16, (height + 15) / 16, 1);
                }

                // Barrier: all MIP images write → read
                {
                    std::vector<vk::ImageMemoryBarrier> mipBarriers;
                    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++)
                    {
                        vk::ImageMemoryBarrier b{};
                        b.oldLayout           = vk::ImageLayout::eGeneral;
                        b.newLayout           = vk::ImageLayout::eGeneral;
                        b.image               = gtaoDepthMip[i]->image;
                        b.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                        b.srcAccessMask       = vk::AccessFlagBits::eShaderWrite;
                        b.dstAccessMask       = vk::AccessFlagBits::eShaderRead;
                        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        mipBarriers.push_back(b);
                    }
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, mipBarriers);
                }

                // Pass 2: XeGTAO main — writes packed AO term (bent normal + visibility/1.5) to workingAO[0]
                {
                    GTAOMainPushConstants pc{
                        guiManager.gtaoRadius,
                        guiManager.gtaoRadiusMul,
                        guiManager.gtaoFalloffRange,
                        guiManager.gtaoSampleDistPower,
                        guiManager.gtaoThinOccCompensation,
                        guiManager.gtaoFinalPower,
                        qSlices,
                        qSteps,
                        (denoisePasses > 0) ? (gtaoFrameCounter % 64u) : 0u,
                        width, height,
                        tanHalfFovX, tanHalfFovY,
                        guiManager.gtaoMIPSamplingOffset};
                    gtaoMainPipeline->bind(renderCommandBuffer, 0,
                                           std::vector<uint32_t>{0, 0, 0, 0, 0, 0, 0, 0, 0});
                    renderCommandBuffer->pushConstants(gtaoMainPipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(GTAOMainPushConstants), &pc);
                    renderCommandBuffer->dispatch((width + 7) / 8, (height + 7) / 8, 1);
                }

                // Barrier: workingAO[0] + edges write → read
                auto computeShaderBarrier = [&](vk::Image img) {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout = vk::ImageLayout::eGeneral;
                    b.newLayout = vk::ImageLayout::eGeneral;
                    b.image = img;
                    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    return b;
                };

                {
                    std::vector<vk::ImageMemoryBarrier> barriers = {
                        computeShaderBarrier(gtaoWorkingAO[0]->image),
                        computeShaderBarrier(gtaoEdgesImage->image),
                    };
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, barriers);
                }

                // Pass 3+: XeGTAO denoise — N total passes; last has finalApply=true.
                // Total passes = max(DenoisePasses, 1). All but last are intermediate
                // (rgba8 → rgba8); last is final (rgba8 → r16f, multiplies by 1.5).
                int totalPasses = std::max(denoisePasses, 1);
                GTAODenoisePushConstants dnPC{width, height, blurBeta};
                int currentSrc = 0; // which side of ping-pong currently holds the data

                for (int pass = 0; pass < totalPasses; pass++)
                {
                    bool isFinal = (pass == totalPasses - 1);
                    std::shared_ptr<ComputePipeline> pipeline;
                    if (!isFinal) {
                        // Intermediate: A→B or B→A (rgba8 → rgba8)
                        pipeline = (currentSrc == 0) ? gtaoDenoiseAtoBPipeline
                                                     : gtaoDenoiseBtoAPipeline;
                    } else {
                        // Final apply: A→final or B→final (rgba8 → r16f, *1.5)
                        pipeline = (currentSrc == 0) ? gtaoDenoiseFinalFromAPipeline
                                                     : gtaoDenoiseFinalFromBPipeline;
                    }
                    pipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                    renderCommandBuffer->pushConstants(pipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(GTAODenoisePushConstants), &dnPC);
                    renderCommandBuffer->dispatch(((width + 1) / 2 + 7) / 8, (height + 7) / 8, 1);

                    // Barrier between passes — write becomes read for next pass.
                    vk::Image dstImg = isFinal
                        ? gtaoFinalImage->image
                        : gtaoWorkingAO[1 - currentSrc]->image;
                    auto b = computeShaderBarrier(dstImg);
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);

                    if (!isFinal) currentSrc = 1 - currentSrc;
                }

                gtaoFrameCounter++;
            }

            // ── AO depth prefilter (modes 3-6): bilateral iso-depth → r32f ─────
            if (guiManager.screenSpaceAOMode >= 3 && aoDepthPrefilterPipeline)
            {
                AODepthPrefilterPushConstants pc{
                    guiManager.isoDepthEnabled ? 1u : 0u,
                    width, height};
                aoDepthPrefilterPipeline->bind(renderCommandBuffer, 0,
                                               std::vector<uint32_t>{0, 0});
                renderCommandBuffer->pushConstants(
                    aoDepthPrefilterPipeline->pipelineLayout.get(),
                    vk::ShaderStageFlagBits::eCompute, 0,
                    sizeof(AODepthPrefilterPushConstants), &pc);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                vk::ImageMemoryBarrier b{};
                b.oldLayout           = vk::ImageLayout::eGeneral;
                b.newLayout           = vk::ImageLayout::eGeneral;
                b.image               = aoDepthPrefilterImage->image;
                b.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                b.srcAccessMask       = vk::AccessFlagBits::eShaderWrite;
                b.dstAccessMask       = vk::AccessFlagBits::eShaderRead;
                b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                renderCommandBuffer->pipelineBarrier(
                    vk::PipelineStageFlagBits::eComputeShader,
                    vk::PipelineStageFlagBits::eComputeShader,
                    vk::DependencyFlagBits::eByRegion,
                    nullptr, nullptr, b);
            }

            // ── HBAO pass (mode 3): reads filteredDepth ───────────────────────
            if (guiManager.screenSpaceAOMode == 3)
            {
                float tanHalfFovX = std::tan(glm::radians(camera.fov) / 2.0f);
                float tanHalfFovY = tanHalfFovX * static_cast<float>(height) / static_cast<float>(width);
                GTAOPushConstants pc{
                    guiManager.gtaoRadius,
                    guiManager.gtaoRadiusMul,
                    guiManager.gtaoFalloffRange,
                    guiManager.gtaoSampleDistPower,
                    guiManager.gtaoFinalPower,
                    guiManager.isoDepthEnabled ? 1u : 0u,
                    static_cast<uint32_t>(std::clamp(guiManager.gtaoSliceCount, 1, 9)),
                    static_cast<uint32_t>(std::clamp(guiManager.gtaoStepsPerSlice, 1, 6)),
                    gtaoFrameCounter % 64u,
                    width, height,
                    tanHalfFovX, tanHalfFovY,
                    guiManager.gtaoMIPSamplingOffset};
                hbaoMainPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0, 0});
                renderCommandBuffer->pushConstants(hbaoMainPipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(GTAOPushConstants), &pc);
                renderCommandBuffer->dispatch((width + 7) / 8, (height + 7) / 8, 1);

                // Barrier: rawAO write → read
                {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout           = vk::ImageLayout::eGeneral;
                    b.newLayout           = vk::ImageLayout::eGeneral;
                    b.image               = gtaoRawImage->image;
                    b.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask       = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask       = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);
                }

                // HBAO denoise — scalar r16f bilateral edge-aware blur.
                {
                    HBAODenoisePushConstants dnPC{width, height};
                    hbaoDenoisePipeline->bind(renderCommandBuffer, 0,
                                              std::vector<uint32_t>{0, 0, 0});
                    renderCommandBuffer->pushConstants(hbaoDenoisePipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(HBAODenoisePushConstants), &dnPC);
                    renderCommandBuffer->dispatch(((width + 1) / 2 + 7) / 8, (height + 7) / 8, 1);
                }

                // Barrier: finalAO write → read
                {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout           = vk::ImageLayout::eGeneral;
                    b.newLayout           = vk::ImageLayout::eGeneral;
                    b.image               = gtaoFinalImage->image;
                    b.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask       = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask       = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);
                }

                gtaoFrameCounter++;
            }

            // ── HBAO+ pass (mode == 4, full-res single pass) ─────────────────
            if (guiManager.screenSpaceAOMode == 4)
            {
                const uint32_t isoEnabled = guiManager.isoDepthEnabled ? 1u : 0u;
                float tanHalfFovX = std::tan(glm::radians(camera.fov) / 2.0f);
                float tanHalfFovY = tanHalfFovX * static_cast<float>(height) / static_cast<float>(width);

                HBAOpAOPushConstants pc{
                    guiManager.hbaopRadius,
                    guiManager.hbaopBias,
                    guiManager.hbaopNearAO,
                    guiManager.hbaopFarAO,
                    isoEnabled,
                    gtaoFrameCounter % 64u,
                    width, height,
                    tanHalfFovX, tanHalfFovY,
                    guiManager.hbaopPowerExponent,
                    0.0f};
                hbaopAOPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                renderCommandBuffer->pushConstants(hbaopAOPipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(pc), &pc);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                auto imgBarrier = [&](vk::Image img) {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout = vk::ImageLayout::eGeneral;
                    b.newLayout = vk::ImageLayout::eGeneral;
                    b.image = img;
                    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);
                };

                // Blur X: hbaopRawImage → hbaopBlurTemp
                imgBarrier(hbaopRawImage->image);
                HBAOpBlurPushConstants blurPC{
                    guiManager.hbaopBlurSharpness,
                    static_cast<uint32_t>(std::clamp(guiManager.hbaopBlurRadius, 2, 4)),
                    isoEnabled, width, height};
                hbaopBlurXPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                renderCommandBuffer->pushConstants(hbaopBlurXPipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(blurPC), &blurPC);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                // Blur Y: hbaopBlurTemp → gtaoFinalImage
                imgBarrier(hbaopBlurTemp->image);
                hbaopBlurYPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                renderCommandBuffer->pushConstants(hbaopBlurYPipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(blurPC), &blurPC);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                // Final barrier: gtaoFinalImage write → read (for lit.comp)
                imgBarrier(gtaoFinalImage->image);
            }

            // ── MXAO pass (mode == 5, full-res single pass) ───────────────────
            if (guiManager.screenSpaceAOMode == 5)
            {
                const uint32_t isoEnabled = guiManager.isoDepthEnabled ? 1u : 0u;
                float tanHalfFovX = std::tan(glm::radians(camera.fov) / 2.0f);
                float tanHalfFovY = tanHalfFovX * static_cast<float>(height) / static_cast<float>(width);

                MXAOPushConstants pc{
                    guiManager.mxaoRadius,
                    guiManager.mxaoBias,
                    guiManager.mxaoAmount,
                    static_cast<uint32_t>(std::clamp(guiManager.mxaoSamples, 4, 64)),
                    isoEnabled,
                    width, height,
                    tanHalfFovX, tanHalfFovY};
                mxaoAOPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                renderCommandBuffer->pushConstants(mxaoAOPipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(pc), &pc);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                // Barrier: gtaoFinalImage write → read (for lit.comp)
                {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout = vk::ImageLayout::eGeneral;
                    b.newLayout = vk::ImageLayout::eGeneral;
                    b.image = gtaoFinalImage->image;
                    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);
                }
            }

            // ── SSAO+ pass (mode == 6, view-space SSAO + bilateral blur) ─────
            if (guiManager.screenSpaceAOMode == 6)
            {
                const uint32_t isoEnabled = guiManager.isoDepthEnabled ? 1u : 0u;
                float tanHalfFovX = std::tan(glm::radians(camera.fov) / 2.0f);
                float tanHalfFovY = tanHalfFovX * static_cast<float>(height) / static_cast<float>(width);

                SSAOStandalonePushConstants pc{
                    guiManager.ssaopRadius,
                    guiManager.ssaopBias,
                    guiManager.ssaopPowerExponent,
                    static_cast<uint32_t>(std::clamp(guiManager.ssaopSamples, 4, 128)),
                    gtaoFrameCounter % 64u,
                    isoEnabled,
                    width, height,
                    tanHalfFovX, tanHalfFovY,
                    0.0f, 0.0f};
                ssaoStandalonePipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0, 0});
                renderCommandBuffer->pushConstants(ssaoStandalonePipeline->pipelineLayout.get(),
                                                   vk::ShaderStageFlagBits::eCompute, 0,
                                                   sizeof(pc), &pc);
                renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                auto imgBarrier = [&](vk::Image img) {
                    vk::ImageMemoryBarrier b{};
                    b.oldLayout = vk::ImageLayout::eGeneral;
                    b.newLayout = vk::ImageLayout::eGeneral;
                    b.image = img;
                    b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                    b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
                    b.dstAccessMask = vk::AccessFlagBits::eShaderRead;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::PipelineStageFlagBits::eComputeShader,
                                                         vk::DependencyFlagBits::eByRegion,
                                                         nullptr, nullptr, b);
                };

                if (guiManager.ssaopBlurRadius > 0)
                {
                    // Blur X: hbaopRawImage → hbaopBlurTemp
                    imgBarrier(hbaopRawImage->image);
                    HBAOpBlurPushConstants blurPC{
                        guiManager.ssaopBlurSharpness,
                        static_cast<uint32_t>(std::clamp(guiManager.ssaopBlurRadius, 2, 4)),
                        isoEnabled, width, height};
                    hbaopBlurXPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                    renderCommandBuffer->pushConstants(hbaopBlurXPipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(blurPC), &blurPC);
                    renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                    // Blur Y: hbaopBlurTemp → gtaoFinalImage
                    imgBarrier(hbaopBlurTemp->image);
                    hbaopBlurYPipeline->bind(renderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
                    renderCommandBuffer->pushConstants(hbaopBlurYPipeline->pipelineLayout.get(),
                                                       vk::ShaderStageFlagBits::eCompute, 0,
                                                       sizeof(blurPC), &blurPC);
                    renderCommandBuffer->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);

                    imgBarrier(gtaoFinalImage->image);
                }
                else
                {
                    // No blur: copy hbaopRawImage → gtaoFinalImage directly
                    auto fillB = [](vk::ImageMemoryBarrier& b, vk::Image img,
                                    vk::AccessFlags src, vk::AccessFlags dst) {
                        b.oldLayout = vk::ImageLayout::eGeneral;
                        b.newLayout = vk::ImageLayout::eGeneral;
                        b.image = img;
                        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
                        b.srcAccessMask = src;
                        b.dstAccessMask = dst;
                        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    };
                    std::array<vk::ImageMemoryBarrier, 2> pre{};
                    fillB(pre[0], hbaopRawImage->image,
                          vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eTransferRead);
                    fillB(pre[1], gtaoFinalImage->image,
                          vk::AccessFlagBits::eShaderWrite | vk::AccessFlagBits::eShaderRead,
                          vk::AccessFlagBits::eTransferWrite);
                    renderCommandBuffer->pipelineBarrier(
                        vk::PipelineStageFlagBits::eComputeShader,
                        vk::PipelineStageFlagBits::eTransfer,
                        vk::DependencyFlagBits::eByRegion,
                        nullptr, nullptr, pre);

                    vk::ImageCopy cp{};
                    cp.srcSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
                    cp.dstSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
                    cp.extent         = vk::Extent3D{width, height, 1};
                    renderCommandBuffer->copyImage(
                        hbaopRawImage->image, vk::ImageLayout::eGeneral,
                        gtaoFinalImage->image, vk::ImageLayout::eGeneral, cp);

                    vk::ImageMemoryBarrier post{};
                    fillB(post, gtaoFinalImage->image,
                          vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderRead);
                    renderCommandBuffer->pipelineBarrier(
                        vk::PipelineStageFlagBits::eTransfer,
                        vk::PipelineStageFlagBits::eComputeShader,
                        vk::DependencyFlagBits::eByRegion,
                        nullptr, nullptr, post);
                }

                gtaoFrameCounter++;
            }

            // ── lit.comp dispatch ─────────────────────────────────────────────
            litPipeline->bind(renderCommandBuffer, 0,
                              std::vector<uint32_t>{0, 0, 0, 0, 0, currentImageIndex, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
            LitPushConstants npc{
                static_cast<uint32_t>(guiManager.normalEstMode),
                static_cast<uint32_t>(guiManager.depthFilterMode),
                guiManager.depthFilterSharpness,
                guiManager.depthFilterEpsilon,
                guiManager.isoDepthEnabled ? 1u : 0u,
                guiManager.showLabels ? 1u : 0u,
                guiManager.shadowsEnabled ? 1u : 0u,
                static_cast<uint32_t>(guiManager.shadowUpdateMode),
                (guiManager.gtaoDebugViz || guiManager.hbaoDebugViz || guiManager.hbaopDebugViz || guiManager.mxaoDebugViz || guiManager.ssaopDebugViz) ? 5u : guiManager.gaussianAODebugViz ? 4u
                                                                                                    : guiManager.ssaoDebugViz         ? 2u
                                                                                                    : guiManager.aoDebugViz           ? 1u
                                                                                                                                      : 0u,
                guiManager.colorPipeline == 1 ? 1u : 0u,
                guiManager.exposure,
                static_cast<uint32_t>(guiManager.outputTonemap),
                colorAccumMode(),
                static_cast<uint32_t>(guiManager.hdrCompositeSpace),
                static_cast<uint32_t>(guiManager.hdrDiffuseWeight),
                static_cast<uint32_t>(guiManager.hdrDiffuseTransmission)};
            renderCommandBuffer->pushConstants(litPipeline->pipelineLayout.get(),
                                               vk::ShaderStageFlagBits::eCompute, 0,
                                               sizeof(LitPushConstants), &npc);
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
                guiManager.isoDepthEnabled ? 1u : 0u,
                0u};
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
        if (!recordFrameCapture(renderCommandBuffer.get(),
                                vk::ImageLayout::eGeneral,
                                vk::AccessFlagBits::eShaderWrite,
                                vk::PipelineStageFlagBits::eComputeShader,
                                vk::ImageLayout::eColorAttachmentOptimal,
                                vk::AccessFlagBits::eColorAttachmentWrite,
                                vk::PipelineStageFlagBits::eColorAttachmentOutput))
        {
            imageMemoryBarrier.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
            imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eColorAttachmentWrite;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
        }
    }
    else
    {
        if (!recordFrameCapture(renderCommandBuffer.get(),
                                vk::ImageLayout::eGeneral,
                                vk::AccessFlagBits::eShaderWrite,
                                vk::PipelineStageFlagBits::eComputeShader,
                                vk::ImageLayout::ePresentSrcKHR,
                                vk::AccessFlagBits::eMemoryRead,
                                vk::PipelineStageFlagBits::eBottomOfPipe))
        {
            imageMemoryBarrier.newLayout = vk::ImageLayout::ePresentSrcKHR;
            imageMemoryBarrier.dstAccessMask = vk::AccessFlagBits::eMemoryRead;
            renderCommandBuffer->pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
                                                 vk::PipelineStageFlagBits::eBottomOfPipe,
                                                 vk::DependencyFlagBits::eByRegion, nullptr, nullptr, imageMemoryBarrier);
        }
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
    data.shDegreesMask = guiManager.shDegreesMask;

    // Pre-flip matrices for the ImGuizmo gizmo (standard OpenGL/GLM convention)
    memcpy(guiManager.gizmoView, glm::value_ptr(camView), sizeof(float) * 16);
    memcpy(guiManager.gizmoProj, glm::value_ptr(proj), sizeof(float) * 16);

    uniformBuffer->upload(&data, sizeof(UniformBuffer), 0);
}

void Renderer::recordLabelRenderCommandBuffer(uint32_t numInstances, uint32_t width, uint32_t height)
{
    const auto numGroups = (scene->getNumVertices() + 255) / 256;
    const auto iters = static_cast<uint32_t>(
        std::ceil(std::log2(static_cast<float>(scene->getNumVertices()))));

    labelRenderCommandBuffer->reset({});
    labelRenderCommandBuffer->begin(vk::CommandBufferBeginInfo{});

    // Clear both output images so previous view render doesn't bleed through.
    {
        vk::ImageSubresourceRange fullRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};

        auto makeClearBarrier = [](vk::Image img, vk::AccessFlags src)
        {
            vk::ImageMemoryBarrier b{};
            b.oldLayout = b.newLayout = vk::ImageLayout::eGeneral;
            b.image = img;
            b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            b.srcAccessMask = src;
            b.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            return b;
        };
        auto makeRenderBarrier = [](vk::Image img)
        {
            vk::ImageMemoryBarrier b{};
            b.oldLayout = b.newLayout = vk::ImageLayout::eGeneral;
            b.image = img;
            b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
            b.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
            b.dstAccessMask = vk::AccessFlagBits::eShaderWrite;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            return b;
        };

        std::array<vk::ImageMemoryBarrier, 2> toClear = {
            makeClearBarrier(labelScratchImage->image,
                             vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eShaderWrite),
            makeClearBarrier(gaussianIdImage->image,
                             vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eShaderWrite),
        };
        labelRenderCommandBuffer->pipelineBarrier(
            vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eTransfer, {}, nullptr, nullptr, toClear);

        vk::ClearColorValue clearBlack{std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f}};
        vk::ClearColorValue clearId{std::array<uint32_t, 4>{0xFFFFFFFFu, 0u, 0u, 0u}};
        labelRenderCommandBuffer->clearColorImage(
            labelScratchImage->image, vk::ImageLayout::eGeneral, clearBlack, fullRange);
        labelRenderCommandBuffer->clearColorImage(
            gaussianIdImage->image, vk::ImageLayout::eGeneral, clearId, fullRange);

        std::array<vk::ImageMemoryBarrier, 2> toRender = {
            makeRenderBarrier(labelScratchImage->image),
            makeRenderBarrier(gaussianIdImage->image),
        };
        labelRenderCommandBuffer->pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eComputeShader, {}, nullptr, nullptr, toRender);
    }

    vertexAttributeBuffer->computeWriteReadBarrier(labelRenderCommandBuffer.get());

    // preprocessSort
    const uint32_t tileX = (width + TILE_WIDTH - 1) / TILE_WIDTH;
    preprocessSortPipeline->bind(labelRenderCommandBuffer, 0, iters % 2 == 0 ? 0 : 1);
    labelRenderCommandBuffer->pushConstants(preprocessSortPipeline->pipelineLayout.get(),
                                            vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &tileX);
    labelRenderCommandBuffer->dispatch(numGroups, 1, 1);
    sortKBufferEven->computeWriteReadBarrier(labelRenderCommandBuffer.get());

    // radix sort (8 passes, 64-bit keys → result always in even buffers)
    for (int i = 0; i < 8; i++)
    {
        sortHistPipeline->bind(labelRenderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
        auto invSize = (numInstances + numRadixSortBlocksPerWorkgroup - 1) / numRadixSortBlocksPerWorkgroup;
        invSize = (invSize + 255) / 256;
        if (invSize == 0)
            invSize = 1;

        RadixSortPushConstants rpc{};
        rpc.g_num_elements = numInstances;
        rpc.g_num_blocks_per_workgroup = numRadixSortBlocksPerWorkgroup;
        rpc.g_shift = static_cast<uint32_t>(i) * 8;
        rpc.g_num_workgroups = invSize;
        labelRenderCommandBuffer->pushConstants(sortHistPipeline->pipelineLayout.get(),
                                                vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &rpc);
        labelRenderCommandBuffer->dispatch(invSize, 1, 1);
        sortHistBuffer->computeWriteReadBarrier(labelRenderCommandBuffer.get());

        sortPipeline->bind(labelRenderCommandBuffer, 0, i % 2 == 0 ? 0 : 1);
        labelRenderCommandBuffer->pushConstants(sortPipeline->pipelineLayout.get(),
                                                vk::ShaderStageFlagBits::eCompute, 0, sizeof(RadixSortPushConstants), &rpc);
        labelRenderCommandBuffer->dispatch(invSize, 1, 1);

        if (i % 2 == 0)
        {
            sortKBufferOdd->computeWriteReadBarrier(labelRenderCommandBuffer.get());
            sortVBufferOdd->computeWriteReadBarrier(labelRenderCommandBuffer.get());
        }
        else
        {
            sortKBufferEven->computeWriteReadBarrier(labelRenderCommandBuffer.get());
            sortVBufferEven->computeWriteReadBarrier(labelRenderCommandBuffer.get());
        }
    }

    // tile boundary
    labelRenderCommandBuffer->fillBuffer(tileBoundaryBuffer->buffer, 0, VK_WHOLE_SIZE, 0);
    Utils::BarrierBuilder()
        .queueFamilyIndex(context->queues[VulkanContext::Queue::COMPUTE].queueFamily)
        .addBufferBarrier(tileBoundaryBuffer, vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderWrite)
        .build(labelRenderCommandBuffer.get(),
               vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eComputeShader);
    tileBoundaryPipeline->bind(labelRenderCommandBuffer, 0, 0);
    labelRenderCommandBuffer->pushConstants(tileBoundaryPipeline->pipelineLayout.get(),
                                            vk::ShaderStageFlagBits::eCompute, 0, sizeof(uint32_t), &numInstances);
    labelRenderCommandBuffer->dispatch((numInstances + 255) / 256, 1, 1);
    tileBoundaryBuffer->computeWriteReadBarrier(labelRenderCommandBuffer.get());

    // render with Set 1 overridden by labelOutputSet (writes to labelScratchImage + gaussianIdImage)
    renderPipeline->bind(labelRenderCommandBuffer, 0, std::vector<uint32_t>{0, 0, 0});
    auto rawSet = labelOutputSet->getDescriptorSet(0, 0);
    labelRenderCommandBuffer->bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                                 renderPipeline->pipelineLayout.get(), 1, rawSet, {});

    RenderPushConstants rpc{};
    rpc.width = width;
    rpc.height = height;
    rpc.depthVizEnabled = 0;
    rpc.depthVizNear = 0.1f;
    rpc.depthVizFar = 1000.0f;
    rpc.radeDepthMode = 0;
    rpc.isoDepthEnabled = 0;
    rpc.isoDepthThreshold = 0.7f;
    rpc.accumulateNormals = 0;
    labelRenderCommandBuffer->pushConstants(renderPipeline->pipelineLayout.get(),
                                            vk::ShaderStageFlagBits::eCompute, 0, sizeof(RenderPushConstants), &rpc);
    labelRenderCommandBuffer->dispatch((width + TILE_WIDTH - 1) / TILE_WIDTH,
                                       (height + TILE_HEIGHT - 1) / TILE_HEIGHT, 1);

    // Transition both output images from shader-write to transfer-read
    auto makeBarrier = [](vk::Image img)
    {
        vk::ImageMemoryBarrier b{};
        b.oldLayout = vk::ImageLayout::eGeneral;
        b.newLayout = vk::ImageLayout::eGeneral;
        b.image = img;
        b.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        b.srcAccessMask = vk::AccessFlagBits::eShaderWrite;
        b.dstAccessMask = vk::AccessFlagBits::eTransferRead;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        return b;
    };
    std::array<vk::ImageMemoryBarrier, 2> readBarriers = {
        makeBarrier(labelScratchImage->image),
        makeBarrier(gaussianIdImage->image)};
    labelRenderCommandBuffer->pipelineBarrier(
        vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eTransfer,
        {}, nullptr, nullptr, readBarriers);

    labelRenderCommandBuffer->end();
}

bool Renderer::recordFrameCapture(vk::CommandBuffer commandBuffer,
                                  vk::ImageLayout oldLayout,
                                  vk::AccessFlags srcAccessMask,
                                  vk::PipelineStageFlags srcStageMask,
                                  vk::ImageLayout restoreLayout,
                                  vk::AccessFlags restoreAccessMask,
                                  vk::PipelineStageFlags restoreStageMask)
{
    if (!guiManager.captureFramePending || captureFrameInFlight)
    {
        return false;
    }

    guiManager.captureFramePending = false;

    if (!swapchain->transferSrcSupported)
    {
        guiManager.captureFrameStatus = "Frame capture is not supported by this swapchain.";
        spdlog::warn("Frame capture requested, but swapchain transfer-src usage is unavailable");
        return false;
    }

    if (!isCaptureFormatSupported(swapchain->swapchainFormat))
    {
        guiManager.captureFrameStatus = "Frame capture format is unsupported.";
        spdlog::warn("Frame capture requested with unsupported swapchain format {}",
                     static_cast<int>(swapchain->swapchainFormat));
        return false;
    }

    captureReadbackExtent = getRenderExtent();
    captureReadbackFormat = swapchain->swapchainFormat;
    if (captureReadbackPath.empty())
    {
        captureReadbackPath = makeCapturePath(captureFrameCounter++, guiManager, configuration.scene);
    }
    captureCameraPosition = camera.position;
    captureCameraRotationDeg = glm::degrees(glm::eulerAngles(camera.rotation));
    captureCameraFov = camera.fov;
    captureCameraNearPlane = camera.nearPlane;
    captureCameraFarPlane = camera.farPlane;
    captureReadbackBuffer = Buffer::readback(
        context, static_cast<unsigned long>(captureReadbackExtent.width) *
                     captureReadbackExtent.height * 4u);
    captureFrameInFlight = true;
    guiManager.captureFrameInProgress = true;
    guiManager.captureFrameStatus = "Capturing...";

    vk::ImageMemoryBarrier toTransfer{};
    toTransfer.oldLayout = oldLayout;
    toTransfer.newLayout = vk::ImageLayout::eTransferSrcOptimal;
    toTransfer.image = swapchain->swapchainImages[currentImageIndex]->image;
    toTransfer.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    toTransfer.srcAccessMask = srcAccessMask;
    toTransfer.dstAccessMask = vk::AccessFlagBits::eTransferRead;
    toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    commandBuffer.pipelineBarrier(srcStageMask, vk::PipelineStageFlagBits::eTransfer,
                                  vk::DependencyFlagBits::eByRegion, nullptr, nullptr, toTransfer);

    vk::BufferImageCopy region{};
    region.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
    region.imageOffset = vk::Offset3D{0, 0, 0};
    region.imageExtent = vk::Extent3D{captureReadbackExtent.width, captureReadbackExtent.height, 1};
    commandBuffer.copyImageToBuffer(swapchain->swapchainImages[currentImageIndex]->image,
                                    vk::ImageLayout::eTransferSrcOptimal,
                                    captureReadbackBuffer->buffer, region);

    vk::ImageMemoryBarrier restore{};
    restore.oldLayout = vk::ImageLayout::eTransferSrcOptimal;
    restore.newLayout = restoreLayout;
    restore.image = swapchain->swapchainImages[currentImageIndex]->image;
    restore.subresourceRange = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    restore.srcAccessMask = vk::AccessFlagBits::eTransferRead;
    restore.dstAccessMask = restoreAccessMask;
    restore.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    restore.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, restoreStageMask,
                                  vk::DependencyFlagBits::eByRegion, nullptr, nullptr, restore);

    return true;
}

void Renderer::saveCapturedFrame()
{
    if (!captureFrameInFlight || !captureReadbackBuffer)
    {
        return;
    }

    try
    {
        captureReadbackBuffer->invalidate(0, VK_WHOLE_SIZE);
        const std::string presetJson = buildCapturePresetJson(captureReadbackPath);
        const auto *pPixels = static_cast<const uint8_t *>(captureReadbackBuffer->allocation_info.pMappedData);

        // Light-experiment markers: composite the real point_light.png icon (tinted by
        // the light's colour) at each light's screen position, straight into the
        // readback pixels. Only set by the light demo, so other captures are unaffected.
        if (!captureMarkers.empty() || captureCursorVisible || capturePickerAlpha > 0.003f)
        {
            const int W = (int)captureReadbackExtent.width, H = (int)captureReadbackExtent.height;
            const bool bgra = captureReadbackFormat == vk::Format::eB8G8R8A8Unorm ||
                              captureReadbackFormat == vk::Format::eB8G8R8A8Srgb;
            const int rI = bgra ? 2 : 0, bI = bgra ? 0 : 2;
            auto *px = static_cast<uint8_t *>(captureReadbackBuffer->allocation_info.pMappedData);
            const bool haveIcon = !lightIconRGBA.empty() && lightIconW > 0 && lightIconH > 0;
            auto blendPx = [&](int xx, int yy, float cr, float cg, float cb, float a) {
                if (xx < 0 || yy < 0 || xx >= W || yy >= H || a <= 0.0f) return;
                uint8_t *p = px + ((size_t)yy * W + xx) * 4u;
                p[rI] = (uint8_t)std::clamp(p[rI] * (1.0f - a) + cr * a, 0.0f, 255.0f);
                p[1]  = (uint8_t)std::clamp(p[1]  * (1.0f - a) + cg * a, 0.0f, 255.0f);
                p[bI] = (uint8_t)std::clamp(p[bI] * (1.0f - a) + cb * a, 0.0f, 255.0f);
            };
            auto fillRect = [&](int rx, int ry, int rw, int rh, float cr, float cg, float cb, float a) {
                for (int yy = ry; yy < ry + rh; yy++)
                for (int xx = rx; xx < rx + rw; xx++) blendPx(xx, yy, cr, cg, cb, a);
            };
            auto fillTri = [&](glm::vec2 va, glm::vec2 vb, glm::vec2 vc, float cr, float cg, float cb, float al) {
                const int minx = (int)std::floor(std::min({va.x, vb.x, vc.x})), maxx = (int)std::ceil(std::max({va.x, vb.x, vc.x}));
                const int miny = (int)std::floor(std::min({va.y, vb.y, vc.y})), maxy = (int)std::ceil(std::max({va.y, vb.y, vc.y}));
                auto edge = [](glm::vec2 p, glm::vec2 u, glm::vec2 v) {
                    return (p.x - v.x) * (u.y - v.y) - (u.x - v.x) * (p.y - v.y); };
                for (int yy = miny; yy <= maxy; yy++)
                for (int xx = minx; xx <= maxx; xx++) {
                    glm::vec2 pt(xx + 0.5f, yy + 0.5f);
                    const float d1 = edge(pt, va, vb), d2 = edge(pt, vb, vc), d3 = edge(pt, vc, va);
                    if (!(((d1 < 0) || (d2 < 0) || (d3 < 0)) && ((d1 > 0) || (d2 > 0) || (d3 > 0))))
                        blendPx(xx, yy, cr, cg, cb, al);
                }
            };
            for (const auto &m : captureMarkers)
            {
                if (haveIcon)
                {
                    // Upright, bilinearly-sampled, sub-pixel-positioned composite — the
                    // icon stays crisp and does not crawl/"tilt" as the camera moves.
                    const int   dh = m.radius * 2;                                     // drawn icon height
                    const int   dw = std::max(1, (int)std::round(dh * (float)lightIconW / (float)lightIconH));
                    const float left = m.cx - dw * 0.5f, top = m.cy - dh * 0.5f;
                    const int x0 = (int)std::floor(left), x1 = (int)std::ceil(left + dw);
                    const int y0 = (int)std::floor(top),  y1 = (int)std::ceil(top + dh);
                    auto S = [&](int sx, int sy, int c) -> float {
                        return (float)lightIconRGBA[((size_t)sy * lightIconW + sx) * 4 + c]; };
                    for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++)
                    {
                        if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                        float fsx = (xx + 0.5f - left) / (float)dw * lightIconW - 0.5f;
                        float fsy = (yy + 0.5f - top)  / (float)dh * lightIconH - 0.5f;
                        fsx = glm::clamp(fsx, 0.0f, (float)(lightIconW - 1));
                        fsy = glm::clamp(fsy, 0.0f, (float)(lightIconH - 1));
                        const int ix = (int)fsx, iy = (int)fsy;
                        const int ix1 = std::min(lightIconW - 1, ix + 1), iy1 = std::min(lightIconH - 1, iy + 1);
                        const float fx = fsx - ix, fy = fsy - iy;
                        auto bil = [&](int c) {
                            return (S(ix,iy,c)*(1-fx)+S(ix1,iy,c)*fx)*(1-fy) +
                                   (S(ix,iy1,c)*(1-fx)+S(ix1,iy1,c)*fx)*fy; };
                        const float ia = bil(3) / 255.0f * m.alpha;
                        if (ia <= 0.003f) continue;
                        // White glass/sparks → light colour; black bulb stays black.
                        const float tr = bil(0) / 255.0f * m.r;
                        const float tg = bil(1) / 255.0f * m.g;
                        const float tb = bil(2) / 255.0f * m.b;
                        uint8_t *p = px + ((size_t)yy * W + xx) * 4u;
                        p[rI] = (uint8_t)std::clamp(p[rI] * (1.0f - ia) + tr * ia, 0.0f, 255.0f);
                        p[1]  = (uint8_t)std::clamp(p[1]  * (1.0f - ia) + tg * ia, 0.0f, 255.0f);
                        p[bI] = (uint8_t)std::clamp(p[bI] * (1.0f - ia) + tb * ia, 0.0f, 255.0f);
                    }
                }
                else   // fallback: simple glow dot
                {
                    const int cx = (int)std::lround(m.cx), cy = (int)std::lround(m.cy);
                    const int r2 = m.radius * m.radius;
                    for (int dy = -m.radius; dy <= m.radius; dy++)
                    for (int dx = -m.radius; dx <= m.radius; dx++)
                    {
                        const int d2 = dx * dx + dy * dy; if (d2 > r2) continue;
                        const int xx = cx + dx, yy = cy + dy;
                        if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                        const float a = std::clamp(1.0f - std::sqrt((float)d2) / (float)std::max(1, m.radius), 0.0f, 1.0f) * m.alpha;
                        if (a <= 0.0f) continue;
                        uint8_t *p = px + ((size_t)yy * W + xx) * 4u;
                        p[rI] = (uint8_t)std::clamp(p[rI] * (1.0f - a) + m.r * a, 0.0f, 255.0f);
                        p[1]  = (uint8_t)std::clamp(p[1]  * (1.0f - a) + m.g * a, 0.0f, 255.0f);
                        p[bI] = (uint8_t)std::clamp(p[bI] * (1.0f - a) + m.b * a, 0.0f, 255.0f);
                    }
                }
            }

            auto hsv2rgb = [](float h, float s, float v) -> glm::vec3 {
                h -= std::floor(h);
                const float i = std::floor(h * 6.0f), f = h * 6.0f - i;
                const float p = v*(1-s), q = v*(1-f*s), t = v*(1-(1-f)*s);
                switch (((int)i) % 6) {
                    case 0: return {v,t,p}; case 1: return {q,v,p}; case 2: return {p,v,t};
                    case 3: return {p,q,v}; case 4: return {t,p,v}; default: return {v,p,q};
                }
            };
            auto ring = [&](float cx, float cy, float r, float cr, float cg, float cb, float a) {
                const int ri = (int)std::ceil(r + 2.0f);
                for (int dy = -ri; dy <= ri; dy++) for (int dx = -ri; dx <= ri; dx++)
                    if (std::abs(std::sqrt((float)(dx*dx + dy*dy)) - r) <= 1.6f)
                        blendPx((int)cx + dx, (int)cy + dy, cr, cg, cb, a);
            };

            // Colour-picker panel (SV square + hue bar + Current/Original) like the app UI
            if (capturePickerAlpha > 0.003f)
            {
                const float pa = glm::clamp(capturePickerAlpha, 0.0f, 1.0f);
                const int sq = (int)(H * 0.34f);
                const int px0 = 48, py0 = H - sq - 64;
                const int hueX = px0 + sq + 18, hueW = std::max(14, (int)(H * 0.035f));
                const int swX = hueX + hueW + 26, swW = (int)(sq * 0.34f), swH = (int)(sq * 0.34f);
                const int curY = py0, origY = py0 + swH + 26, pad = 16;
                fillRect(px0 - pad, py0 - pad, (swX + swW + pad) - (px0 - pad), sq + 2 * pad, 22, 22, 26, pa * 0.92f);
                for (int j = 0; j < sq; j++) for (int i = 0; i < sq; i++) {     // SV square
                    const glm::vec3 c = hsv2rgb(capturePickerHue, (float)i / sq, 1.0f - (float)j / sq);
                    blendPx(px0 + i, py0 + j, c.x * 255, c.y * 255, c.z * 255, pa);
                }
                for (int j = 0; j < sq; j++) {                                  // hue bar
                    const glm::vec3 c = hsv2rgb((float)j / sq, 1.0f, 1.0f);
                    for (int i = 0; i < hueW; i++) blendPx(hueX + i, py0 + j, c.x * 255, c.y * 255, c.z * 255, pa);
                }
                ring(px0 + sq - 3.0f, py0 + 3.0f, sq * 0.028f + 2.0f, 0, 0, 0, pa * 0.6f);  // SV marker (s=1,v=1)
                ring(px0 + sq - 3.0f, py0 + 3.0f, sq * 0.028f, 255, 255, 255, pa);
                const float hy = (float)py0 + capturePickerHue * sq;            // hue marker
                fillTri({(float)hueX - 9, hy - 7}, {(float)hueX - 9, hy + 7}, {(float)hueX, hy}, 255, 255, 255, pa);
                fillTri({(float)hueX + hueW + 9, hy - 7}, {(float)hueX + hueW + 9, hy + 7}, {(float)hueX + hueW, hy}, 255, 255, 255, pa);
                const glm::vec3 cur = hsv2rgb(capturePickerHue, 1.0f, 1.0f);     // Current / Original swatches
                fillRect(swX, curY,  swW, swH, cur.x * 255, cur.y * 255, cur.z * 255, pa);
                fillRect(swX, origY, swW, swH, capturePickerOriginal.x * 255, capturePickerOriginal.y * 255, capturePickerOriginal.z * 255, pa);
            }
            // Mouse cursor — Windows arrow pointer (filled white, black outline)
            if (captureCursorVisible)
            {
                const float s = H * 0.033f / 16.0f;   // ~3.3% of frame height (real Windows-cursor size)
                const glm::vec2 t = captureCursorPos;
                const glm::vec2 P[7] = {
                    t + glm::vec2(0.0f,  0.0f) * s, t + glm::vec2(0.0f, 16.0f) * s, t + glm::vec2(3.6f, 12.0f) * s,
                    t + glm::vec2(6.0f, 17.0f) * s, t + glm::vec2(7.7f, 16.2f) * s, t + glm::vec2(5.2f, 11.2f) * s,
                    t + glm::vec2(9.6f, 11.2f) * s };
                auto inPoly = [&](float qx, float qy) {
                    bool in = false;
                    for (int i = 0, j = 6; i < 7; j = i++)
                        if (((P[i].y > qy) != (P[j].y > qy)) &&
                            (qx < (P[j].x - P[i].x) * (qy - P[i].y) / (P[j].y - P[i].y) + P[i].x)) in = !in;
                    return in;
                };
                auto distPoly = [&](float qx, float qy) {
                    float md = 1e9f;
                    for (int i = 0, j = 6; i < 7; j = i++) {
                        const glm::vec2 a = P[i], ab = P[j] - P[i], ap = glm::vec2(qx, qy) - a;
                        const float tt = glm::clamp(glm::dot(ap, ab) / std::max(1e-6f, glm::dot(ab, ab)), 0.0f, 1.0f);
                        md = std::min(md, glm::length(glm::vec2(qx, qy) - (a + ab * tt)));
                    }
                    return md;
                };
                float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
                for (auto& p : P) { mnx = std::min(mnx, p.x); mny = std::min(mny, p.y); mxx = std::max(mxx, p.x); mxy = std::max(mxy, p.y); }
                for (int yy = (int)mny - 3; yy <= (int)mxy + 3; yy++)
                for (int xx = (int)mnx - 3; xx <= (int)mxx + 3; xx++) {
                    const float qx = xx + 0.5f, qy = yy + 0.5f;
                    const float sd = (inPoly(qx, qy) ? -1.0f : 1.0f) * distPoly(qx, qy);  // signed distance
                    const float aa = 1.1f, ot = 0.9f;        // edge softness / outline thickness (px)
                    const float blackCov = glm::clamp(0.5f - sd / aa, 0.0f, 1.0f);        // full silhouette (AA)
                    if (blackCov <= 0.004f) continue;
                    const float whiteCov = glm::clamp(0.5f - (sd + ot) / aa, 0.0f, 1.0f); // inset white fill (AA)
                    blendPx(xx, yy, 0, 0, 0, blackCov);
                    if (whiteCov > 0.004f) blendPx(xx, yy, 255, 255, 255, whiteCov);
                }
            }
        }
        saveSwapchainPng(pPixels, captureReadbackExtent.width, captureReadbackExtent.height,
                         captureReadbackFormat, captureReadbackPath, presetJson,
                         captureReadbackAlpha);

        if (!captureReadbackWhiteBgPath.empty())
        {
            saveSwapchainPng(pPixels, captureReadbackExtent.width, captureReadbackExtent.height,
                             captureReadbackFormat, captureReadbackWhiteBgPath, {},
                             false, true);
            spdlog::info("Captured frame to {}", captureReadbackWhiteBgPath);
            captureReadbackWhiteBgPath.clear();
        }

        const std::string filename = std::filesystem::path(captureReadbackPath).filename().string();
        guiManager.captureFrameStatus = "Saved " + filename;
        spdlog::info("Captured frame to {}", captureReadbackPath);
    }
    catch (const std::exception &e)
    {
        guiManager.captureFrameStatus = std::string("Capture failed: ") + e.what();
        spdlog::warn("Frame capture failed: {}", e.what());
    }

    captureReadbackBuffer.reset();
    captureReadbackPath.clear();
    captureReadbackAlpha = false;
    captureFrameInFlight = false;
    guiManager.captureFrameInProgress = false;
}

std::string Renderer::buildCapturePresetJson(const std::string &imagePath)
{
    const std::filesystem::path imageFilePath = imagePath;

    std::filesystem::path scenePath = configuration.scene.empty()
                                          ? std::filesystem::path{}
                                          : std::filesystem::absolute(configuration.scene);
    std::filesystem::path scenePathRelative;
    if (!scenePath.empty())
    {
        std::error_code ec;
        scenePathRelative = std::filesystem::relative(scenePath, imageFilePath.parent_path(), ec);
        if (ec)
            scenePathRelative.clear();
    }

    std::ostringstream f;
    f << std::fixed << std::setprecision(6);
    f << "{\n";
    f << "  \"preset_type\": \"ReLightGS Viewer Preset\",\n";
    f << "  \"version\": 1,\n";
    f << "  \"image\": \"" << jsonEscape(std::filesystem::path(imagePath).filename().string()) << "\",\n";
    f << "  \"scene_path\": \"" << jsonEscape(scenePath.string()) << "\",\n";
    f << "  \"scene_path_relative\": \"" << jsonEscape(scenePathRelative.string()) << "\",\n";
    f << "  \"camera\": {\n";
    writeJsonVec3(f, "camera_position", captureCameraPosition, 4);
    f << ",\n";
    writeJsonVec3(f, "camera_rotation_degrees", captureCameraRotationDeg, 4);
    f << ",\n";
    f << "    \"camera_fov_degrees\": " << captureCameraFov << ",\n";
    f << "    \"camera_near_plane\": " << captureCameraNearPlane << ",\n";
    f << "    \"camera_far_plane\": " << captureCameraFarPlane << ",\n";
    f << "    \"camera_mode\": " << guiManager.cameraMode << ",\n";
    writeJsonVec3(f, "orbit_target", orbitTarget, 4);
    f << ",\n";
    f << "    \"orbit_distance\": " << orbitDistance << "\n";
    f << "  },\n";
    f << "  \"scene\": {\n";
    writeJsonArray(f, "scene_matrix", guiManager.sceneMatrix, 16, 4);
    f << ",\n";
    f << "    \"gizmo_op\": " << guiManager.gizmoOp << ",\n";
    f << "    \"scene_gizmo_enabled\": " << (guiManager.sceneGizmoEnabled ? "true" : "false") << ",\n";
    f << "    \"grid_enabled\": " << (guiManager.gridEnabled ? "true" : "false") << ",\n";
    f << "    \"grid_size\": " << guiManager.gridSize << "\n";
    f << "  },\n";
    f << "  \"labeling\": {\n";
    f << "    \"show_labels\": " << (guiManager.showLabels ? "true" : "false") << ",\n";
    f << "    \"show_undefined_material\": " << (guiManager.showUndefinedMaterial ? "true" : "false") << ",\n";
    f << "    \"undefined_roughness\": " << guiManager.undefinedRoughness << ",\n";
    f << "    \"undefined_metallic\": " << guiManager.undefinedMetallic << ",\n";
    f << "    \"undefined_diffuse\": " << guiManager.undefinedDiffuse << ",\n";
    f << "    \"undefined_specular\": " << guiManager.undefinedSpecular << "\n";
    f << "  },\n";
    f << "  \"visualization\": {\n";
    f << "    \"depth_viz_enabled\": " << (guiManager.depthVizEnabled ? "true" : "false") << ",\n";
    f << "    \"depth_viz_near\": " << guiManager.depthVizNear << ",\n";
    f << "    \"depth_viz_far\": " << guiManager.depthVizFar << ",\n";
    f << "    \"rade_depth_enabled\": " << (guiManager.radeDepthEnabled ? "true" : "false") << ",\n";
    f << "    \"iso_depth_enabled\": " << (guiManager.isoDepthEnabled ? "true" : "false") << ",\n";
    f << "    \"iso_depth_threshold\": " << guiManager.isoDepthThreshold << ",\n";
    f << "    \"normal_viz_enabled\": " << (guiManager.normalVizEnabled ? "true" : "false") << ",\n";
    f << "    \"normal_est_mode\": " << guiManager.normalEstMode << ",\n";
    f << "    \"depth_filter_mode\": " << guiManager.depthFilterMode << ",\n";
    f << "    \"depth_filter_sharpness\": " << guiManager.depthFilterSharpness << ",\n";
    f << "    \"depth_filter_epsilon\": " << guiManager.depthFilterEpsilon << ",\n";
    f << "    \"lit_viz_enabled\": " << (guiManager.litVizEnabled ? "true" : "false") << ",\n";
    f << "    \"sh_degrees_mask\": " << guiManager.shDegreesMask << "\n";
    f << "  },\n";
    f << "  \"lighting\": {\n";
    f << "    \"direct_light_enabled\": " << (guiManager.directLightEnabled ? "true" : "false") << ",\n";
    f << "    \"light_type\": " << guiManager.lightType << ",\n";
    f << "    \"light_gizmo_enabled\": " << (guiManager.lightGizmoEnabled ? "true" : "false") << ",\n";
    writeJsonArray(f, "light_matrix", guiManager.lightMatrix, 16, 4);
    f << ",\n";
    writeJsonArray(f, "light_position_world", guiManager.lightPositionWorld, 3, 4);
    f << ",\n";
    writeJsonArray(f, "light_direction", guiManager.lightDirection, 3, 4);
    f << ",\n";
    f << "    \"light_range\": " << guiManager.lightRange << ",\n";
    writeJsonArray(f, "light_color", guiManager.lightColor, 3, 4);
    f << ",\n";
    f << "    \"light_intensity\": " << guiManager.lightIntensity << ",\n";
    writeJsonArray(f, "light_ambient_color", guiManager.lightAmbientColor, 3, 4);
    f << ",\n";
    f << "    \"light_ambient_strength\": " << guiManager.lightAmbientStrength << ",\n";
    f << "    \"light_specular_strength\": " << guiManager.lightSpecularStrength << ",\n";
    f << "    \"spot_inner_angle\": " << guiManager.spotInnerAngle << ",\n";
    f << "    \"spot_outer_angle\": " << guiManager.spotOuterAngle << ",\n";

    // Multi-light array (parallel flat arrays). The single-light fields above
    // describe the selected light for backward compatibility with old presets.
    {
        const auto& Ls = guiManager.lights;
        f << "    \"lights_count\": " << Ls.size() << ",\n";
        f << "    \"selected_light\": " << guiManager.selectedLight << ",\n";
        f << "    \"lights_type\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << Ls[i].type;
        f << "],\n    \"lights_enabled\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << (Ls[i].enabled ? 1 : 0);
        f << "],\n    \"lights_cast_shadow\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << (Ls[i].castsShadow ? 1 : 0);
        f << "],\n    \"lights_range\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << Ls[i].range;
        f << "],\n    \"lights_intensity\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << Ls[i].intensity;
        f << "],\n    \"lights_spot_inner\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << Ls[i].spotInnerAngle;
        f << "],\n    \"lights_spot_outer\": [";
        for (size_t i = 0; i < Ls.size(); i++) f << (i ? ", " : "") << Ls[i].spotOuterAngle;
        f << "],\n    \"lights_position\": [";
        for (size_t i = 0; i < Ls.size(); i++)
            f << (i ? ", " : "") << Ls[i].position[0] << ", " << Ls[i].position[1] << ", " << Ls[i].position[2];
        f << "],\n    \"lights_direction\": [";
        for (size_t i = 0; i < Ls.size(); i++)
            f << (i ? ", " : "") << Ls[i].direction[0] << ", " << Ls[i].direction[1] << ", " << Ls[i].direction[2];
        f << "],\n    \"lights_color\": [";
        for (size_t i = 0; i < Ls.size(); i++)
            f << (i ? ", " : "") << Ls[i].color[0] << ", " << Ls[i].color[1] << ", " << Ls[i].color[2];
        f << "],\n";
    }

    f << "    \"shadows_enabled\": " << (guiManager.shadowsEnabled ? "true" : "false") << ",\n";
    f << "    \"shadow_update_mode\": " << guiManager.shadowUpdateMode << ",\n";
    f << "    \"shadow_baked\": " << (guiManager.shadowBaked ? "true" : "false") << ",\n";
    f << "    \"shadow_depth_mode\": " << guiManager.shadowDepthMode << ",\n";
    f << "    \"shadow_iso_threshold\": " << guiManager.shadowIsoThreshold << ",\n";
    f << "    \"shadow_debug_mode\": " << guiManager.shadowDebugMode << ",\n";
    f << "    \"shadow_bias\": " << guiManager.shadowBias << "\n";
    f << "  },\n";
    f << "  \"env_map\": {\n";
    f << "    \"env_map_enabled\": " << (guiManager.envMapEnabled ? "true" : "false") << ",\n";
    f << "    \"env_map_skybox_enabled\": " << (guiManager.envMapSkyboxEnabled ? "true" : "false") << ",\n";
    f << "    \"env_map_intensity\": " << guiManager.envMapIntensity << ",\n";
    f << "    \"env_map_path\": \"" << jsonEscape(std::string(guiManager.envMapPath)) << "\",\n";
    f << "    \"env_map_rotation_x\": " << guiManager.envMapRotationX << ",\n";
    f << "    \"env_map_rotation_y\": " << guiManager.envMapRotationY << ",\n";
    f << "    \"env_map_rotation_z\": " << guiManager.envMapRotationZ << ",\n";
    f << "    \"color_pipeline\": " << guiManager.colorPipeline << ",\n";
    f << "    \"exposure\": " << guiManager.exposure << ",\n";
    f << "    \"output_tonemap\": " << guiManager.outputTonemap << ",\n";
    f << "    \"hdr_decode_stage\": " << guiManager.hdrDecodeStage << ",\n";
    f << "    \"hdr_gaussian_upper_clamp\": " << guiManager.hdrGaussianUpperClamp << ",\n";
    f << "    \"hdr_composite_space\": " << guiManager.hdrCompositeSpace << ",\n";
    f << "    \"hdr_diffuse_weight\": " << guiManager.hdrDiffuseWeight << ",\n";
    f << "    \"hdr_measured_f0\": " << guiManager.hdrMeasuredF0 << ",\n";
    f << "    \"hdr_diffuse_transmission\": " << guiManager.hdrDiffuseTransmission << "\n";
    f << "  },\n";
    f << "  \"ambient_occlusion\": {\n";
    f << "    \"screen_space_ao_mode\": " << guiManager.screenSpaceAOMode << ",\n";
    f << "    \"ao_enabled\": " << (guiManager.aoEnabled ? "true" : "false") << ",\n";
    f << "    \"ao_baked\": " << (guiManager.aoBaked ? "true" : "false") << ",\n";
    f << "    \"ao_grid_res\": " << guiManager.aoGridRes << ",\n";
    f << "    \"ao_strength\": " << guiManager.aoStrength << ",\n";
    f << "    \"ao_sharpness\": " << guiManager.aoSharpness << ",\n";
    f << "    \"ao_dist_threshold\": " << guiManager.aoDistThreshold << ",\n";
    f << "    \"ao_probe_concentration\": " << guiManager.aoProbeConcentration << ",\n";
    f << "    \"ao_voxel_n\": " << guiManager.aoVoxelN << ",\n";
    f << "    \"ao_voxel_steps\": " << guiManager.aoVoxelSteps << ",\n";
    f << "    \"gtao_quality_level\": " << guiManager.gtaoQualityLevel << ",\n";
    f << "    \"gtao_denoise_passes\": " << guiManager.gtaoDenoisePasses << ",\n";
    f << "    \"gtao_radius\": " << guiManager.gtaoRadius << ",\n";
    f << "    \"gtao_radius_mul\": " << guiManager.gtaoRadiusMul << ",\n";
    f << "    \"gtao_falloff_range\": " << guiManager.gtaoFalloffRange << ",\n";
    f << "    \"gtao_sample_dist_power\": " << guiManager.gtaoSampleDistPower << ",\n";
    f << "    \"gtao_thin_occ_compensation\": " << guiManager.gtaoThinOccCompensation << ",\n";
    f << "    \"gtao_final_power\": " << guiManager.gtaoFinalPower << ",\n";
    f << "    \"gtao_mip_sampling_offset\": " << guiManager.gtaoMIPSamplingOffset << ",\n";
    f << "    \"gtao_strength\": " << guiManager.gtaoStrength << ",\n";
    f << "    \"gtao_albedo\": " << guiManager.gtaoAlbedo << ",\n";
    f << "    \"hbaop_radius\": " << guiManager.hbaopRadius << ",\n";
    f << "    \"hbaop_bias\": " << guiManager.hbaopBias << ",\n";
    f << "    \"hbaop_power_exponent\": " << guiManager.hbaopPowerExponent << ",\n";
    f << "    \"hbaop_near_ao\": " << guiManager.hbaopNearAO << ",\n";
    f << "    \"hbaop_far_ao\": " << guiManager.hbaopFarAO << ",\n";
    f << "    \"hbaop_blur_sharpness\": " << guiManager.hbaopBlurSharpness << ",\n";
    f << "    \"hbaop_blur_radius\": " << guiManager.hbaopBlurRadius << ",\n";
    f << "    \"hbaop_strength\": " << guiManager.hbaopStrength << ",\n";
    f << "    \"mxao_radius\": " << guiManager.mxaoRadius << ",\n";
    f << "    \"mxao_bias\": " << guiManager.mxaoBias << ",\n";
    f << "    \"mxao_amount\": " << guiManager.mxaoAmount << ",\n";
    f << "    \"mxao_samples\": " << guiManager.mxaoSamples << ",\n";
    f << "    \"mxao_strength\": " << guiManager.mxaoStrength << ",\n";
    f << "    \"ssaop_radius\": " << guiManager.ssaopRadius << ",\n";
    f << "    \"ssaop_bias\": " << guiManager.ssaopBias << ",\n";
    f << "    \"ssaop_strength\": " << guiManager.ssaopStrength << ",\n";
    f << "    \"ssaop_samples\": " << guiManager.ssaopSamples << ",\n";
    f << "    \"ssaop_power_exponent\": " << guiManager.ssaopPowerExponent << ",\n";
    f << "    \"ssaop_blur_sharpness\": " << guiManager.ssaopBlurSharpness << ",\n";
    f << "    \"ssaop_blur_radius\": " << guiManager.ssaopBlurRadius << ",\n";
    f << "    \"gaussian_ao_enabled\": " << (guiManager.gaussianAOEnabled ? "true" : "false") << ",\n";
    f << "    \"gaussian_ao_baked\": " << (guiManager.gaussianAOBaked ? "true" : "false") << ",\n";
    f << "    \"gaussian_ao_strength\": " << guiManager.gaussianAOStrength << ",\n";
    f << "    \"gaussian_ao_bake_resolution\": " << guiManager.gaussianAOBakeResolution << ",\n";
    f << "    \"gaussian_ao_bake_views\": " << guiManager.gaussianAOBakeViews << ",\n";
    f << "    \"gaussian_ao_save_bake_captures\": " << (guiManager.gaussianAOSaveBakeCaptures ? "true" : "false") << "\n";
    f << "  },\n";
    f << "  \"material_lab\": {\n";
    f << "    \"material_preview_mode\": " << guiManager.materialPreviewMode << ",\n";
    f << "    \"preview_material_id\": " << guiManager.previewMaterialId << ",\n";
    f << "    \"preview_roughness_override\": " << guiManager.previewRoughnessOvr << ",\n";
    f << "    \"preview_metallic_override\": " << guiManager.previewMetallicOvr << ",\n";
    f << "    \"preview_diffuse_override\": " << guiManager.previewDiffuseOvr << ",\n";
    f << "    \"preview_specular_override\": " << guiManager.previewSpecularOvr << ",\n";
    f << "    \"ml_analytic_light_enabled\": " << (guiManager.mlAnalyticLightEnabled ? "true" : "false") << ",\n";
    f << "    \"ml_env_map_rotation_x\": " << guiManager.mlEnvMapRotationX << ",\n";
    f << "    \"ml_env_map_rotation_y\": " << guiManager.mlEnvMapRotationY << ",\n";
    f << "    \"ml_env_map_rotation_z\": " << guiManager.mlEnvMapRotationZ << "\n";
    f << "  }\n";
    f << "}\n";
    return f.str();
}

void Renderer::runVideoCapture()
{
    namespace fs = std::filesystem;

    const std::string outDir  = configuration.videoCapture;
    const int         numFrames = static_cast<int>(configuration.videoFramesPerStage);

    fs::create_directories(outDir + "/frames");

    // Wipe leftover frames from any previous capture: a run with a different
    // frame count would otherwise leave stale frames behind (this capture only
    // overwrites the ones it writes), and those stale frames — captured under a
    // different stage layout — would end up mismatched with their captions in
    // the assembled video.
    {
        std::error_code ec;
        for (auto& e : fs::directory_iterator(outDir + "/frames", ec))
            if (e.path().extension() == ".png") fs::remove(e.path(), ec);
    }

    // ── Save full state ───────────────────────────────────────────────────────
    const bool  savedLit                 = guiManager.litVizEnabled;
    const bool  savedDepth               = guiManager.depthVizEnabled;
    const bool  savedNormal              = guiManager.normalVizEnabled;
    const bool  savedShowLabels          = guiManager.showLabels;
    const bool  savedSsaopDebugViz       = guiManager.ssaopDebugViz;
    const int   savedScreenSpaceAOMode   = guiManager.screenSpaceAOMode;
    const float savedShadowIsoThreshold  = guiManager.shadowIsoThreshold;
    const int   savedShadowDepthMode     = guiManager.shadowDepthMode;
    const int   savedShadowDebugMode     = guiManager.shadowDebugMode;
    const int   savedShadowUpdateMode    = guiManager.shadowUpdateMode;
    const bool  savedShadowsEnabled      = guiManager.shadowsEnabled;
    const int   savedCameraMode          = guiManager.cameraMode;
    const bool  savedIsoDepth            = guiManager.isoDepthEnabled;
    const float savedIsoDepthThreshold   = guiManager.isoDepthThreshold;
    const int   savedNormalEstMode       = guiManager.normalEstMode;
    const int   savedDepthFilterMode     = guiManager.depthFilterMode;
    const float savedDepthFilterSharp    = guiManager.depthFilterSharpness;
    const float savedDepthFilterEps      = guiManager.depthFilterEpsilon;
    const float savedDepthVizNear        = guiManager.depthVizNear;
    const float savedDepthVizFar         = guiManager.depthVizFar;
    const float savedOrbitYaw            = orbitYaw;
    const float savedOrbitPitch          = orbitPitch;
    const float savedOrbitDistance       = orbitDistance;
    const glm::vec3 savedOrbitTarget     = orbitTarget;
    float savedSceneMatrix[16];
    memcpy(savedSceneMatrix, guiManager.sceneMatrix, sizeof(savedSceneMatrix));
    auto savedLights       = guiManager.lights;
    const int savedSelLight = guiManager.selectedLight;

    // ── Default: garden preset values (from embedded preset JSON) ─────────────
    // Scene matrix (column-major, from preset):
    //   rotation = -30° around X (cos150=-0.866, sin150=0.5), translation=(0.03,0,-1.78)
    const float gardenMat[16] = {
        1.000000f, 0.000000f, 0.000000f, 0.000000f,
        0.000000f,-0.866025f, 0.500000f, 0.000000f,
        0.000000f,-0.500000f,-0.866025f, 0.000000f,
        0.030000f, 0.000000f,-1.780000f, 1.000000f
    };
    memcpy(guiManager.sceneMatrix, gardenMat, sizeof(gardenMat));

    // Orbit camera — starting view (from preset camera_position + orbit_target).
    // syncOrbitFromCamera() derives orbitYaw/orbitPitch/orbitDistance from these,
    // giving distance≈3.91, pitch≈24.1°, yaw≈-7.23°.
    guiManager.cameraMode = 0;
    camera.position = glm::vec3(-0.423145f,  0.600076f,  2.652879f);
    orbitTarget     = glm::vec3( 0.026406f, -0.995244f, -0.888482f);
    syncOrbitFromCamera();

    // Render quality (from preset)
    guiManager.normalEstMode        = 3;       // max-density plane normals
    guiManager.depthFilterMode      = 2;       // guided filter
    guiManager.depthFilterSharpness = 10.0f;
    guiManager.depthFilterEpsilon   = 0.0001f;
    guiManager.isoDepthEnabled      = true;
    guiManager.isoDepthThreshold    = 0.7f;    // depth reconstruction threshold
    guiManager.depthVizNear         = 0.01f;
    guiManager.depthVizFar          = 19.24f;
    guiManager.shadowDepthMode      = 2;       // iso-opacity shadow depth
    guiManager.shadowIsoThreshold   = 0.1f;
    guiManager.shadowsEnabled       = true;
    // Light & scene are static during the orbit, only the camera moves — cache the
    // shadow atlas so it renders once instead of every frame (big capture speedup).
    guiManager.shadowUpdateMode     = 1;       // 1 = cached

    // Spot light (from preset)
    {
        GUIManager::Light L;
        L.type           = 2;      // spot
        L.enabled        = true;
        L.castsShadow    = true;
        L.position[0]    =  2.31f; L.position[1]  =  1.29f;  L.position[2]  = -3.45f;
        L.direction[0]   = -0.85f; L.direction[1] = -0.76f;  L.direction[2] =  0.38f;
        L.range          = 23.5f;
        L.color[0]       =  1.0f;  L.color[1]     =  1.0f;   L.color[2]     =  1.0f;
        L.intensity      =  2.0f;
        L.spotInnerAngle = 34.6f;
        L.spotOuterAngle = 36.3f;
        guiManager.lights    = { L };
        guiManager.selectedLight = 0;
        guiManager.syncSelectedToScalars();
    }

    // ── Optional: override camera/settings from a preset PNG ─────────────────
    if (!configuration.videoPreset.empty())
    {
        std::string json;
        if (readPngEmbeddedText(configuration.videoPreset, kPresetPngKeyword, json) && !json.empty())
        {
            // Camera / orbit
            float camPos[3] = {};
            if (jsonReadFloatArray(json, "camera_position", camPos, 3))
                camera.position = glm::vec3(camPos[0], camPos[1], camPos[2]);
            float ot[3] = {};
            if (jsonReadFloatArray(json, "orbit_target", ot, 3))
                orbitTarget = glm::vec3(ot[0], ot[1], ot[2]);
            jsonReadFloat(json, "orbit_distance", orbitDistance);
            jsonReadFloatArray(json, "scene_matrix", guiManager.sceneMatrix, 16);
            // Render quality
            jsonReadInt(json, "normal_est_mode",         guiManager.normalEstMode);
            jsonReadInt(json, "depth_filter_mode",       guiManager.depthFilterMode);
            jsonReadFloat(json, "depth_filter_sharpness",guiManager.depthFilterSharpness);
            jsonReadFloat(json, "depth_filter_epsilon",  guiManager.depthFilterEpsilon);
            jsonReadBool(json, "iso_depth_enabled",      guiManager.isoDepthEnabled);
            jsonReadFloat(json, "iso_depth_threshold",   guiManager.isoDepthThreshold);
            jsonReadFloat(json, "depth_viz_near",        guiManager.depthVizNear);
            jsonReadFloat(json, "depth_viz_far",         guiManager.depthVizFar);
            jsonReadInt(json, "shadow_depth_mode",       guiManager.shadowDepthMode);
            jsonReadFloat(json, "shadow_iso_threshold",  guiManager.shadowIsoThreshold);
            jsonReadBool(json, "shadows_enabled",        guiManager.shadowsEnabled);
            // Lights
            int lc = 0;
            if (jsonReadInt(json, "lights_count", lc) && lc > 0)
            {
                lc = std::min(lc, GUIManager::MAX_LIGHTS);
                std::vector<float> typ(lc,0), en(lc,1), cs(lc,1), rng(lc,20), inten(lc,2);
                std::vector<float> si(lc,20), so(lc,30), pos(lc*3,0), dir(lc*3,0), col(lc*3,1);
                jsonReadFloatArray(json, "lights_type",        typ.data(),  lc);
                jsonReadFloatArray(json, "lights_enabled",     en.data(),   lc);
                jsonReadFloatArray(json, "lights_cast_shadow", cs.data(),   lc);
                jsonReadFloatArray(json, "lights_range",       rng.data(),  lc);
                jsonReadFloatArray(json, "lights_intensity",   inten.data(),lc);
                jsonReadFloatArray(json, "lights_spot_inner",  si.data(),   lc);
                jsonReadFloatArray(json, "lights_spot_outer",  so.data(),   lc);
                jsonReadFloatArray(json, "lights_position",    pos.data(),  lc*3);
                jsonReadFloatArray(json, "lights_direction",   dir.data(),  lc*3);
                jsonReadFloatArray(json, "lights_color",       col.data(),  lc*3);
                guiManager.lights.clear();
                for (int i = 0; i < lc; i++)
                {
                    GUIManager::Light L;
                    L.type = static_cast<int>(typ[i]);
                    L.enabled = en[i] != 0.0f;  L.castsShadow = cs[i] != 0.0f;
                    L.range = rng[i];            L.intensity = inten[i];
                    L.spotInnerAngle = si[i];    L.spotOuterAngle = so[i];
                    for (int k = 0; k < 3; k++) {
                        L.position[k] = pos[i*3+k];
                        L.direction[k]= dir[i*3+k];
                        L.color[k]    = col[i*3+k];
                    }
                    guiManager.lights.push_back(L);
                }
                int sel = 0;
                jsonReadInt(json, "selected_light", sel);
                guiManager.selectedLight = std::min(sel, static_cast<int>(guiManager.lights.size()) - 1);
                guiManager.syncSelectedToScalars();
            }
            syncOrbitFromCamera();
            spdlog::info("runVideoCapture: applied preset '{}'", configuration.videoPreset);
        }
        else
        {
            spdlog::warn("runVideoCapture: could not read preset '{}', using garden defaults",
                         configuration.videoPreset);
        }
    }

    // Position camera from orbit params (immediately overridden by the path below)
    updateCameraFromOrbit();

    // ── Pipeline stages ───────────────────────────────────────────────────────
    struct Stage { std::string name; std::function<void()> setup; };
    const std::vector<Stage> stages = {
        { "1_initial", [&]() {
            guiManager.litVizEnabled     = false;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = false;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 0;
            guiManager.shadowDebugMode   = 0;
        }},
        { "2_depth", [&]() {
            guiManager.litVizEnabled     = false;
            guiManager.depthVizEnabled   = true;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = false;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 0;
            guiManager.shadowDebugMode   = 0;
        }},
        { "3_normal", [&]() {
            guiManager.litVizEnabled     = false;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = true;
            guiManager.showLabels        = false;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 0;
            guiManager.shadowDebugMode   = 0;
        }},
        { "4_material", [&]() {
            guiManager.litVizEnabled     = true;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = true;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 0;
            guiManager.shadowDebugMode   = 0;
        }},
        { "5_shadow", [&]() {                  // VISIBILITY (1/2) — shadow map
            guiManager.litVizEnabled     = true;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = false;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 0;
            guiManager.shadowsEnabled    = true;
            guiManager.shadowDebugMode   = 1;   // 1=shadow factor → grayscale shadow map
        }},
        { "6_ssao", [&]() {                    // VISIBILITY (2/2) — screen-space AO
            guiManager.litVizEnabled     = true;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = false;
            guiManager.shadowDebugMode   = 0;
            guiManager.screenSpaceAOMode = 6;   // SSAO+
            guiManager.ssaopDebugViz     = true;
        }},
        { "7_lit", [&]() {                     // RELIGHTING — final composite
            guiManager.litVizEnabled     = true;
            guiManager.depthVizEnabled   = false;
            guiManager.normalVizEnabled  = false;
            guiManager.showLabels        = false;
            guiManager.ssaopDebugViz     = false;
            guiManager.screenSpaceAOMode = 6;   // SSAO+ active in final lit pass
            guiManager.shadowDebugMode   = 0;
        }},
    };

    // ── Per-stage capture lengths ───────────────────────────────────────────────
    // Every stage — including shadow + SSAO — gets a full, equal duration.
    auto stageFrames = [&](size_t) -> int { return numFrames; };
    int totalCaptureFrames = 0;
    for (size_t s = 0; s < stages.size(); s++) totalCaptureFrames += stageFrames(s);

    // Frame map log (cumulative — stages no longer all share one length)
    {
        std::ofstream info(outDir + "/stage_info.txt");
        int start = 0;
        for (size_t s = 0; s < stages.size(); s++)
        {
            const int sf = stageFrames(s);
            info << stages[s].name << ": frames " << start << " - " << (start + sf - 1) << "\n";
            start += sf;
        }
    }

    uint32_t globalFrame = 0;
    bool     aborted     = false;

    // ── Single smooth orbit that travels the whole scene ────────────────────────
    // The camera makes a big ~334° orbit around the table (showing it from every
    // side at ~4.4–4.5 units out) and comes to rest EXACTLY on the lit hero shot
    // (from garden_lit_…_012). It starts well to the left (~garden_depth_…_000) and
    // ends on the finale; < 360°, so it never returns to the start view (no
    // "repeat"). Yaw moves monotonically through the front (steady orbit, no
    // reversal), rising gently in pitch with a smooth deceleration onto the finale.
    const glm::vec3 endTarget(0.304856f, -1.117716f, -1.239482f);    // LIT hero shot (garden_lit_…_012)
    const float endYawA     = glm::radians(159.46f);
    const float endPitchA   = glm::radians(24.07f);
    const float endDist     = 4.50312f;

    const glm::vec3 startTarget(0.623079f, -1.577320f, -1.263099f);  // start pose (~garden_depth_…_000), well to the left
    const float startYawA   = glm::radians(-175.0f);                 // far left → ~334° sweep to the finale
    const float startPitchA = glm::radians(11.12f);                  // gentle rise toward the finale
    const float startDist   = 4.433631f;                             // preset distance; dollies in to ~4.50

    // Ease: CONSTANT speed for the first 80% (consistent motion — no slow-fast-slow
    // stutter), then a smooth deceleration to rest exactly on the end pose at u=1.
    auto ease = [](float x) {
        x = glm::clamp(x, 0.0f, 1.0f);
        const float k = 0.80f;                 // constant-speed fraction
        const float m = 2.0f / (k + 1.0f);     // slope chosen so ease(1) == 1
        if (x < k) return m * x;
        const float d = 1.0f - k, t = x - k;
        return m * k + m * t - (m / (2.0f * d)) * t * t;
    };

    // u = global progress in [0,1] across the WHOLE capture (continuous across
    // stage boundaries, so there is never a jump between stages). Denominator is
    // (frames-1) so the very last captured frame lands exactly on the end pose.
    const float uDenom = std::max(1.0f, static_cast<float>(totalCaptureFrames - 1));
    auto applyOrbitGlobal = [&](float u) {
        const float e = ease(u);
        orbitTarget   = startTarget + (endTarget - startTarget) * e;
        orbitYaw      = startYawA   + (endYawA   - startYawA)   * e;
        orbitPitch    = startPitchA + (endPitchA - startPitchA) * e;
        orbitDistance = startDist   + (endDist   - startDist)   * e;
    };

    for (size_t si = 0; si < stages.size(); si++)
    {
        if (aborted) break;
        stages[si].setup();

        const int   sf          = stageFrames(si);
        const float uStageStart = static_cast<float>(globalFrame) / uDenom;

        // Two warm-up draws at this stage's starting position (lets a viz-mode
        // switch settle so the first saved frame is already correct)
        for (int w = 0; w < 2 && !aborted; w++)
        {
            applyOrbitGlobal(uStageStart);
            updateCameraFromOrbit();
            if (!window->tick()) { aborted = true; break; }
            guiManager.captureFramePending = false;
            draw();
        }

        for (int f = 0; f < sf && !aborted; f++)
        {
            applyOrbitGlobal(static_cast<float>(globalFrame) / uDenom);
            updateCameraFromOrbit();

            if (!window->tick()) { aborted = true; break; }

            char fname[32];
            snprintf(fname, sizeof(fname), "%04d.png", globalFrame);
            captureReadbackPath            = outDir + "/frames/" + fname;
            guiManager.captureFramePending = true;
            draw();
            globalFrame++;
        }

        spdlog::info("runVideoCapture: '{}' done  ({} frames total)", stages[si].name, globalFrame);
    }

    // ── Restore state ─────────────────────────────────────────────────────────
    guiManager.litVizEnabled        = savedLit;
    guiManager.depthVizEnabled      = savedDepth;
    guiManager.normalVizEnabled     = savedNormal;
    guiManager.showLabels           = savedShowLabels;
    guiManager.ssaopDebugViz        = savedSsaopDebugViz;
    guiManager.screenSpaceAOMode    = savedScreenSpaceAOMode;
    guiManager.shadowIsoThreshold   = savedShadowIsoThreshold;
    guiManager.shadowDepthMode      = savedShadowDepthMode;
    guiManager.shadowDebugMode      = savedShadowDebugMode;
    guiManager.shadowUpdateMode     = savedShadowUpdateMode;
    guiManager.shadowsEnabled       = savedShadowsEnabled;
    guiManager.cameraMode           = savedCameraMode;
    guiManager.isoDepthEnabled      = savedIsoDepth;
    guiManager.isoDepthThreshold    = savedIsoDepthThreshold;
    guiManager.normalEstMode        = savedNormalEstMode;
    guiManager.depthFilterMode      = savedDepthFilterMode;
    guiManager.depthFilterSharpness = savedDepthFilterSharp;
    guiManager.depthFilterEpsilon   = savedDepthFilterEps;
    guiManager.depthVizNear         = savedDepthVizNear;
    guiManager.depthVizFar          = savedDepthVizFar;
    orbitYaw      = savedOrbitYaw;
    orbitPitch    = savedOrbitPitch;
    orbitDistance = savedOrbitDistance;
    orbitTarget   = savedOrbitTarget;
    memcpy(guiManager.sceneMatrix, savedSceneMatrix, sizeof(savedSceneMatrix));
    guiManager.lights        = savedLights;
    guiManager.selectedLight = savedSelLight;
    guiManager.syncSelectedToScalars();

    if (aborted)
    {
        spdlog::warn("runVideoCapture: aborted after {} frames", globalFrame);
        return;
    }

    spdlog::info("runVideoCapture: {} frames captured, assembling video...", globalFrame);

    // ── Assemble with ffmpeg ──────────────────────────────────────────────────
    const std::string absFrameDir = fs::absolute(outDir + "/frames").string();
    std::string fwdFrameDir = absFrameDir;
    std::replace(fwdFrameDir.begin(), fwdFrameDir.end(), '\\', '/');

    const std::string videoPath = fs::absolute(outDir).string() + "/pipeline_demo.mp4";
    std::string fwdVideoPath = videoPath;
    std::replace(fwdVideoPath.begin(), fwdVideoPath.end(), '\\', '/');

    // Fallback batch script
    {
        std::ofstream bat(outDir + "/make_video.bat");
        bat << "@echo off\n";
        bat << "ffmpeg -y -framerate 30 -i frames\\%%04d.png"
               " -c:v libx264 -pix_fmt yuv420p -crf 18 pipeline_demo.mp4\n";
        bat << "echo.\necho Done: pipeline_demo.mp4\n";
    }

    const std::string cmd =
        "ffmpeg -y -framerate 30"
        " -i \"" + fwdFrameDir + "/%04d.png\""
        " -c:v libx264 -pix_fmt yuv420p -crf 18"
        " \"" + fwdVideoPath + "\"";
    spdlog::info("runVideoCapture: {}", cmd);
    const int ret = std::system(cmd.c_str());
    if (ret == 0)
        spdlog::info("runVideoCapture: video saved to {}", videoPath);
    else
        spdlog::warn("runVideoCapture: ffmpeg returned {} – run make_video.bat in '{}' manually", ret, outDir);

    spdlog::info("runVideoCapture: complete");
}

void Renderer::runLightExperimentCapture()
{
    namespace fs = std::filesystem;
    const std::string outDir = configuration.lightDemo;
    fs::create_directories(outDir + "/frames");
    {   // wipe leftover frames
        std::error_code ec;
        for (auto& e : fs::directory_iterator(outDir + "/frames", ec))
            if (e.path().extension() == ".png") fs::remove(e.path(), ec);
    }

    // The light icon is normally loaded only when the GUI is created; in headless
    // capture the GUI is off, so load point_light.png now (CPU copy used for markers).
    if (lightIconRGBA.empty()) createLightIcon();

    // ── Save state ──────────────────────────────────────────────────────────────
    const bool  sLit = guiManager.litVizEnabled, sDepth = guiManager.depthVizEnabled,
                sNorm = guiManager.normalVizEnabled, sLabels = guiManager.showLabels,
                sSsaop = guiManager.ssaopDebugViz, sShadows = guiManager.shadowsEnabled,
                sEnv = guiManager.envMapEnabled, sDirect = guiManager.directLightEnabled,
                sIso = guiManager.isoDepthEnabled;
    const int   sAO = guiManager.screenSpaceAOMode, sNormEst = guiManager.normalEstMode,
                sDepthFilt = guiManager.depthFilterMode, sCamMode = guiManager.cameraMode,
                sSel = guiManager.selectedLight;
    const float sIsoT = guiManager.isoDepthThreshold, sAmbStr = guiManager.lightAmbientStrength,
                sYaw = orbitYaw, sPitch = orbitPitch, sDist = orbitDistance,
                sFov = camera.fov, sNear = camera.nearPlane, sFar = camera.farPlane;
    const float sAmbCol[3] = { guiManager.lightAmbientColor[0], guiManager.lightAmbientColor[1], guiManager.lightAmbientColor[2] };
    const glm::vec3 sTarget = orbitTarget;
    float sSceneMat[16]; memcpy(sSceneMat, guiManager.sceneMatrix, sizeof(sSceneMat));
    auto sLights = guiManager.lights;

    // ── Setup ────────────────────────────────────────────────────────────────---
    const float gardenMat[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,  0.0f,-0.866025f, 0.5f, 0.0f,
        0.0f,-0.5f,-0.866025f, 0.0f,  0.03f, 0.0f,-1.78f, 1.0f };
    memcpy(guiManager.sceneMatrix, gardenMat, sizeof(gardenMat));

    guiManager.litVizEnabled = true;  guiManager.depthVizEnabled = false;
    guiManager.normalVizEnabled = false; guiManager.showLabels = false;
    guiManager.ssaopDebugViz = false; guiManager.screenSpaceAOMode = 0;
    guiManager.shadowsEnabled = false; guiManager.envMapEnabled = false;
    guiManager.directLightEnabled = true;
    guiManager.normalEstMode = 3; guiManager.depthFilterMode = 2;
    guiManager.isoDepthEnabled = true; guiManager.isoDepthThreshold = 0.7f;
    guiManager.lightAmbientStrength = 0.04f;   // dark base so the build-up reads dramatically
    guiManager.lightAmbientColor[0] = guiManager.lightAmbientColor[1] = guiManager.lightAmbientColor[2] = 1.0f;
    camera.fov = 60.0f; camera.nearPlane = 0.1f; camera.farPlane = 2000.0f;

    // 4 coloured point lights (positions + colours from the chosen preset)
    struct LD { glm::vec3 pos, col; };
    const LD lds[4] = {
        {{ 0.035349f,-0.710509f,-1.431901f},{0.133333f,0.826667f,1.000000f}}, // cyan
        {{-2.706978f,-2.124819f,-2.714250f},{0.921739f,0.000000f,1.000000f}}, // magenta
        {{ 4.193122f,-2.124819f,-2.714250f},{1.000000f,0.000000f,0.295652f}}, // pink
        {{-3.338890f,-2.124819f, 0.087600f},{1.000000f,0.850000f,0.100000f}}, // yellow (was blue)
    };
    guiManager.lights.clear();
    for (int i = 0; i < 4; i++) {
        GUIManager::Light L;
        L.type = 0; L.enabled = false; L.castsShadow = false;
        L.position[0]=lds[i].pos.x; L.position[1]=lds[i].pos.y; L.position[2]=lds[i].pos.z;
        L.direction[0]=0.0f; L.direction[1]=-1.0f; L.direction[2]=-1.0f;
        L.range = 20.0f; L.intensity = 2.0f;
        L.color[0]=lds[i].col.x; L.color[1]=lds[i].col.y; L.color[2]=lds[i].col.z;
        L.spotInnerAngle = 20.0f; L.spotOuterAngle = 30.0f;
        guiManager.lights.push_back(L);
    }
    guiManager.selectedLight = 0; guiManager.syncSelectedToScalars();

    // Camera: gentle orbit centred on the preset front view.
    guiManager.cameraMode = 0;
    orbitTarget   = glm::vec3(0.316190f, -0.571090f, -0.767385f);
    orbitPitch    = glm::radians(16.5f);
    const float startDist = 7.4f, endDist = 3.6f;   // travel TOWARD the scene (dolly in)
    orbitDistance = startDist;
    const float presetYaw = glm::radians(-0.45f);
    const float yawSweep  = glm::radians(150.0f);
    const float startYaw  = presetYaw - yawSweep * 0.5f;
    orbitYaw = startYaw;
    updateCameraFromOrbit();

    // ── Timeline ────────────────────────────────────────────────────────────────
    // PART 1 (no pulsing): 4 lights pop on one-by-one (fade in), then a steady hold;
    //         camera orbits + dollies in.
    // PART 2 (simulated interaction): a cursor drags light #ACT to a new spot (light +
    //         illumination + icon follow), then a colour-picker panel opens and the
    //         cursor slides down the hue bar, sweeping that light through the spectrum.
    const int introF = 14, popF = 28, steadyF = 120, rampF = 9;
    const float baseInt = 2.0f;
    const int birth[4]  = { introF, introF + popF, introF + 2*popF, introF + 3*popF };
    const int buildEnd  = introF + 4 * popF;
    const int part1End  = buildEnd + steadyF;

    const int estabF = 50, curInF = 20, dragF = 50, gapF = 14, palInF = 40, recolF = 100, holdBlueF = 10, palOutF = 18, endHoldF = 70;
    const int p2_estab   = part1End;                 // smooth dolly-out to the centred front view (BEFORE interaction)
    const int p2_cur     = p2_estab + estabF;
    const int p2_drag    = p2_cur   + curInF;
    const int p2_gap     = p2_drag  + dragF;
    const int p2_palIn   = p2_gap   + gapF;
    const int p2_recol   = p2_palIn + palInF;
    const int p2_recolEnd= p2_recol + recolF;        // hue has reached blue
    const int p2_palOut  = p2_recolEnd + holdBlueF;  // tiny hold on blue (GUI still up) before it fades
    const int p2_hold    = p2_palOut + palOutF;
    const int total      = p2_hold + endHoldF;

    const float part1EndYaw = startYaw + yawSweep;  // yaw at the end of Part 1 (side view)
    const float imageYaw    = presetYaw;            // front establishing view — swing here for the interaction
    const float imageDist   = 6.26f;

    const int ACT = 0;                              // the manipulated light (cyan)
    const glm::vec3 dragDelta(2.4f, 0.4f, 0.6f);    // where light #ACT is dragged to (world)
    const float hueStart = 0.0f, hueEnd = 0.60f;    // hue swept across the recolour — STOPS at blue

    const auto ext = getRenderExtent();
    const float W = (float)ext.width, H = (float)ext.height;
    const int markerR = std::max(28, (int)(H / 22.0f));
    auto ease = [](float x){ x = glm::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    auto hsv2rgb = [](float h, float s, float v) -> glm::vec3 {
        h -= std::floor(h);
        const float i = std::floor(h*6.0f), f = h*6.0f - i;
        const float p = v*(1-s), q = v*(1-f*s), t = v*(1-(1-f)*s);
        switch (((int)i)%6){case 0:return{v,t,p};case 1:return{q,v,p};case 2:return{p,v,t};
                            case 3:return{p,q,v};case 4:return{t,p,v};default:return{v,p,q};}
    };

    auto projectToScreen = [&](const glm::vec3& wp, glm::vec2& out) -> bool {
        glm::mat4 camView = glm::lookAt(camera.position, orbitTarget, glm::vec3(0,1,0));
        const float tfx = std::tan(glm::radians(camera.fov)/2.0f), tfy = tfx * H / W;
        glm::mat4 proj = glm::perspective(std::atan(tfy)*2.0f, W/H, camera.nearPlane, camera.farPlane);
        glm::mat4 M = proj * camView; for (int c=0;c<4;c++) M[c][1] *= -1.0f;
        glm::vec4 clip = M * glm::vec4(wp, 1.0f);
        if (clip.w <= 0.0001f) return false;
        out.x = (clip.x/clip.w*0.5f+0.5f)*W; out.y = (clip.y/clip.w*0.5f+0.5f)*H;
        return true;
    };
    auto hueBarPos = [&](float h) -> glm::vec2 {      // matches the picker layout in saveCapturedFrame
        const int sq = (int)(H*0.34f), px0 = 48, py0 = H - sq - 64;
        const int hueX = px0 + sq + 18, hueW = std::max(14,(int)(H*0.035f));
        return glm::vec2(hueX + hueW*0.5f, py0 + h*sq);
    };

    capturePickerOriginal = lds[ACT].col;             // "Original" swatch = the starting colour

    uint32_t globalFrame = 0;
    bool aborted = false;
    for (int w = 0; w < 2 && !aborted; w++) {   // warm-up
        updateCameraFromOrbit();
        if (!window->tick()) { aborted = true; break; }
        guiManager.captureFramePending = false;
        captureMarkers.clear(); captureCursorVisible = false; capturePickerAlpha = 0.0f; draw();
    }

    for (int f = 0; f < total && !aborted; f++)
    {
        // Camera: orbit + dolly-in through Part 1 (ends at a side close-up); then BEFORE
        // any interaction it swings around to the wide front establishing view and holds it.
        orbitYaw      = startYaw  + yawSweep             * ease((float)std::min(f, part1End) / (float)part1End);
        orbitPitch    = glm::radians(16.5f);
        orbitDistance = startDist + (endDist - startDist)* ease((float)std::min(f, buildEnd) / (float)buildEnd);
        if (f >= p2_estab) {                                 // swing around to the front establishing view (held for the interaction)
            const float et = ease((float)glm::clamp(f - p2_estab, 0, estabF) / (float)estabF);
            orbitYaw      = glm::mix(part1EndYaw, imageYaw, et);
            orbitDistance = glm::mix(endDist, imageDist, et);
        }
        updateCameraFromOrbit();

        // Light states (no pulsing). Light ACT may be dragged + recoloured in Part 2.
        float lit[4]; glm::vec3 pos[4], col[4];
        for (int i = 0; i < 4; i++) {
            lit[i] = glm::clamp((float)(f - birth[i]) / (float)rampF, 0.0f, 1.0f);
            pos[i] = lds[i].pos; col[i] = lds[i].col;
        }

        captureCursorVisible = false; capturePickerAlpha = 0.0f;
        float hueNow = hueStart;
        // Outro: fade ALL overlays (light icons + cursor + picker) out as the picker closes,
        // so the final hold is a clean beauty shot with no GUI.
        const float ovf = (f >= p2_palOut) ? glm::clamp(1.0f - (float)(f - p2_palOut) / (float)palOutF, 0.0f, 1.0f) : 1.0f;
        if (f >= part1End)
        {
            captureCursorVisible = (f >= p2_cur) && (ovf > 0.02f);   // gone by the final hold
            const float dragT = (f < p2_drag) ? 0.0f : (f < p2_gap ? ease((float)(f - p2_drag)/(float)dragF) : 1.0f);
            pos[ACT] = lds[ACT].pos + dragDelta * dragT;
            if (f >= p2_recol && f < p2_recolEnd) {          // slide down the hue bar
                hueNow = hueStart + (hueEnd - hueStart) * ((float)(f - p2_recol) / (float)recolF);
                col[ACT] = hsv2rgb(hueNow, 1.0f, 1.0f);
            } else if (f >= p2_recolEnd) {                   // reached blue — hold it (tiny pause + outro)
                hueNow = hueEnd; col[ACT] = hsv2rgb(hueEnd, 1.0f, 1.0f);
            }
            capturePickerHue = hueNow;
            if (f >= p2_palIn && f < p2_recol)       capturePickerAlpha = (float)(f - p2_palIn) / (float)palInF;
            else if (f >= p2_recol && f < p2_palOut) capturePickerAlpha = 1.0f;
            else if (f >= p2_palOut && f < p2_hold)  capturePickerAlpha = 1.0f - (float)(f - p2_palOut) / (float)palOutF;
        }

        for (int i = 0; i < 4; i++) {
            guiManager.lights[i].enabled   = true;
            guiManager.lights[i].intensity = baseInt * lit[i];
            guiManager.lights[i].position[0]=pos[i].x; guiManager.lights[i].position[1]=pos[i].y; guiManager.lights[i].position[2]=pos[i].z;
            guiManager.lights[i].color[0]=col[i].x; guiManager.lights[i].color[1]=col[i].y; guiManager.lights[i].color[2]=col[i].z;
        }

        // Markers (project each born light at its current pos + colour)
        captureMarkers.clear();
        glm::vec2 actScreen(W * 0.5f, H * 0.5f);
        for (int i = 0; i < 4; i++) {
            glm::vec2 sp;
            const bool ok = projectToScreen(pos[i], sp);
            if (i == ACT && ok) actScreen = sp;
            if (lit[i] * ovf <= 0.01f) continue;                 // not born yet, or faded out for the outro
            if (!ok || sp.x < 0 || sp.y < 0 || sp.x >= W || sp.y >= H) continue;
            CaptureMarker m; m.cx = sp.x; m.cy = sp.y; m.radius = markerR; m.alpha = lit[i] * ovf;
            m.r = (uint8_t)std::clamp(col[i].x*255.0f, 0.0f, 255.0f);
            m.g = (uint8_t)std::clamp(col[i].y*255.0f, 0.0f, 255.0f);
            m.b = (uint8_t)std::clamp(col[i].z*255.0f, 0.0f, 255.0f);
            captureMarkers.push_back(m);
        }

        // Cursor position per Part-2 segment
        if (f >= p2_cur) {
            if (f < p2_drag)        captureCursorPos = glm::mix(glm::vec2(W*0.80f, H*0.86f), actScreen, ease((float)(f - p2_cur)/(float)curInF));
            else if (f < p2_palIn)  captureCursorPos = actScreen;                                                          // drag/hold
            else if (f < p2_recol)  captureCursorPos = glm::mix(actScreen, hueBarPos(hueStart), ease((float)(f - p2_palIn)/(float)palInF)); // to hue bar
            else if (f < p2_palOut) captureCursorPos = hueBarPos(hueNow);                                                  // slide the hue bar / hold on blue
            else                    captureCursorPos = hueBarPos(hueEnd);                                                  // stay on the palette and vanish there (no fly-away)
        }

        if (!window->tick()) { aborted = true; break; }
        char fname[32]; snprintf(fname, sizeof(fname), "%04d.png", globalFrame);
        captureReadbackPath = outDir + "/frames/" + fname;
        guiManager.captureFramePending = true;
        draw();
        globalFrame++;
    }
    captureMarkers.clear(); captureCursorVisible = false; capturePickerAlpha = 0.0f;
    spdlog::info("runLightExperimentCapture: {} frames captured", globalFrame);

    // ── Restore state ────────────────────────────────────────────────────────---
    guiManager.litVizEnabled = sLit; guiManager.depthVizEnabled = sDepth;
    guiManager.normalVizEnabled = sNorm; guiManager.showLabels = sLabels;
    guiManager.ssaopDebugViz = sSsaop; guiManager.shadowsEnabled = sShadows;
    guiManager.envMapEnabled = sEnv; guiManager.directLightEnabled = sDirect;
    guiManager.isoDepthEnabled = sIso; guiManager.screenSpaceAOMode = sAO;
    guiManager.normalEstMode = sNormEst; guiManager.depthFilterMode = sDepthFilt;
    guiManager.cameraMode = sCamMode; guiManager.isoDepthThreshold = sIsoT;
    guiManager.lightAmbientStrength = sAmbStr;
    guiManager.lightAmbientColor[0] = sAmbCol[0]; guiManager.lightAmbientColor[1] = sAmbCol[1]; guiManager.lightAmbientColor[2] = sAmbCol[2];
    orbitYaw = sYaw; orbitPitch = sPitch; orbitDistance = sDist; orbitTarget = sTarget;
    camera.fov = sFov; camera.nearPlane = sNear; camera.farPlane = sFar;
    memcpy(guiManager.sceneMatrix, sSceneMat, sizeof(sSceneMat));
    guiManager.lights = sLights; guiManager.selectedLight = sSel; guiManager.syncSelectedToScalars();

    if (aborted) { spdlog::warn("runLightExperimentCapture: aborted after {} frames", globalFrame); return; }

    // ── Assemble ─────────────────────────────────────────────────────────────---
    const std::string absFrameDir = fs::absolute(outDir + "/frames").string();
    std::string fwd = absFrameDir; std::replace(fwd.begin(), fwd.end(), '\\', '/');
    const std::string videoPath = fs::absolute(outDir).string() + "/light_demo.mp4";
    std::string fwdVid = videoPath; std::replace(fwdVid.begin(), fwdVid.end(), '\\', '/');
    const std::string cmd = "ffmpeg -y -framerate 30 -i \"" + fwd + "/%04d.png\""
                            " -c:v libx264 -pix_fmt yuv420p -crf 18 \"" + fwdVid + "\"";
    spdlog::info("runLightExperimentCapture: {} frames captured, assembling...", globalFrame);
    if (std::system(cmd.c_str()) == 0) spdlog::info("runLightExperimentCapture: saved {}", videoPath);
    else spdlog::warn("runLightExperimentCapture: ffmpeg failed — frames in {}", outDir);
    spdlog::info("runLightExperimentCapture: complete");
}

void Renderer::runComparisonCapture()
{
    namespace fs = std::filesystem;
    const std::string outDir = configuration.compareDemo;
    fs::create_directories(outDir + "/orig");
    fs::create_directories(outDir + "/relit");
    for (auto sub : { std::string("/orig"), std::string("/relit") }) {
        std::error_code ec;
        for (auto& e : fs::directory_iterator(outDir + sub, ec))
            if (e.path().extension() == ".png") fs::remove(e.path(), ec);
    }

    // ── Save state ──
    const bool  sLit=guiManager.litVizEnabled, sDepth=guiManager.depthVizEnabled, sNorm=guiManager.normalVizEnabled,
                sLabels=guiManager.showLabels, sSsaop=guiManager.ssaopDebugViz, sShadows=guiManager.shadowsEnabled,
                sEnv=guiManager.envMapEnabled, sDirect=guiManager.directLightEnabled, sIso=guiManager.isoDepthEnabled;
    const int   sAO=guiManager.screenSpaceAOMode, sNormEst=guiManager.normalEstMode, sDepthFilt=guiManager.depthFilterMode,
                sCamMode=guiManager.cameraMode, sSel=guiManager.selectedLight;
    const float sIsoT=guiManager.isoDepthThreshold, sAmbStr=guiManager.lightAmbientStrength,
                sYaw=orbitYaw, sPitch=orbitPitch, sDist=orbitDistance, sFov=camera.fov, sNear=camera.nearPlane, sFar=camera.farPlane;
    const float sAmbCol[3]={guiManager.lightAmbientColor[0],guiManager.lightAmbientColor[1],guiManager.lightAmbientColor[2]};
    const glm::vec3 sTarget=orbitTarget;
    float sSceneMat[16]; memcpy(sSceneMat, guiManager.sceneMatrix, sizeof(sSceneMat));
    auto sLights=guiManager.lights;

    // ── Setup: garden scene, relight quality, 4 coloured lights (all on for the relit side) ──
    const float gardenMat[16]={1.0f,0.0f,0.0f,0.0f, 0.0f,-0.866025f,0.5f,0.0f, 0.0f,-0.5f,-0.866025f,0.0f, 0.03f,0.0f,-1.78f,1.0f};
    memcpy(guiManager.sceneMatrix, gardenMat, sizeof(gardenMat));
    guiManager.depthVizEnabled=false; guiManager.normalVizEnabled=false; guiManager.showLabels=false;
    guiManager.ssaopDebugViz=false; guiManager.screenSpaceAOMode=6; guiManager.shadowsEnabled=true;
    guiManager.shadowDepthMode=2; guiManager.shadowIsoThreshold=0.1f; guiManager.shadowUpdateMode=1;
    guiManager.envMapEnabled=false; guiManager.directLightEnabled=true;
    guiManager.normalEstMode=3; guiManager.depthFilterMode=2; guiManager.depthFilterSharpness=10.0f; guiManager.depthFilterEpsilon=0.0001f;
    guiManager.isoDepthEnabled=true; guiManager.isoDepthThreshold=0.7f;
    // Fill (ambient) and spot intensity. Legacy LDR never sRGB-encoded its output, so its 0.08
    // fill displayed near-black. The linear-HDR values were fitted so the README teaser keeps the
    // legacy cover's on-screen brightness (mean of the spot-lit area and of the shadows).
    float coverAmbient   = (guiManager.colorPipeline == 1) ? 0.008f : 0.08f;
    float coverIntensity = (guiManager.colorPipeline == 1) ? 3.6f : 2.0f;
    if (!configuration.compareLighting.empty() &&
        std::sscanf(configuration.compareLighting.c_str(), "%f,%f", &coverAmbient, &coverIntensity) != 2)
        spdlog::warn("--compare-lighting expects \"ambient,intensity\"; got '{}'", configuration.compareLighting);
    spdlog::info("compare demo lighting: ambient {:.4f}, spot intensity {:.4f}", coverAmbient, coverIntensity);
    guiManager.lightAmbientStrength = coverAmbient;
    guiManager.lightAmbientColor[0]=guiManager.lightAmbientColor[1]=guiManager.lightAmbientColor[2]=1.0f;
    camera.fov=60.0f; camera.nearPlane=0.1f; camera.farPlane=2000.0f;

    // Single white spot light — exactly the pipeline's RELIGHTING (deferred) hero setup.
    {
        GUIManager::Light L;
        L.type=2; L.enabled=true; L.castsShadow=true;
        L.position[0]=2.31f;  L.position[1]=1.29f;  L.position[2]=-3.45f;
        L.direction[0]=-0.85f; L.direction[1]=-0.76f; L.direction[2]=0.38f;
        L.range=23.5f; L.color[0]=1.0f; L.color[1]=1.0f; L.color[2]=1.0f;
        L.intensity = coverIntensity;
        L.spotInnerAngle=34.6f; L.spotOuterAngle=36.3f;
        guiManager.lights = { L }; guiManager.selectedLight=0; guiManager.syncSelectedToScalars();
    }

    // Camera: gentle orbit around the pipeline's relighting hero pose (matches the image).
    guiManager.cameraMode=0;
    orbitTarget=glm::vec3(0.304856f,-1.117716f,-1.239482f);
    orbitPitch=glm::radians(24.07f);
    orbitDistance=4.5f;
    const float cYaw=glm::radians(159.46f), halfSweep=glm::radians(22.0f);
    orbitYaw=cYaw; updateCameraFromOrbit();

    const int N=210;   // matched frame pairs (~7 s @ 30 fps) — room for the full sweep + holds
    uint32_t gf=0; bool aborted=false;

    for (int w=0; w<2 && !aborted; w++){ updateCameraFromOrbit();
        if(!window->tick()){aborted=true;break;} guiManager.captureFramePending=false; draw(); }

    for (int f=0; f<N && !aborted; f++){
        // Gentle pan out-and-back so the clip loops seamlessly (yaw starts and ends at cYaw).
        orbitYaw = cYaw + halfSweep * std::sin(3.14159265f * (float)f/(float)(N-1));
        updateCameraFromOrbit();
        char fn[32]; snprintf(fn,sizeof(fn),"%04d.png",f);
        // Original 3DGS: raw splat appearance (lit-viz off)
        guiManager.litVizEnabled=false;
        if(!window->tick()){aborted=true;break;}
        captureReadbackPath = outDir + "/orig/" + fn; guiManager.captureFramePending=true; draw();
        // Relit: same camera, lit-viz on with the single spot light (deferred relighting)
        guiManager.litVizEnabled=true;
        if(!window->tick()){aborted=true;break;}
        captureReadbackPath = outDir + "/relit/" + fn; guiManager.captureFramePending=true; draw();
        gf++;
    }

    // ── Restore ──
    guiManager.litVizEnabled=sLit; guiManager.depthVizEnabled=sDepth; guiManager.normalVizEnabled=sNorm;
    guiManager.showLabels=sLabels; guiManager.ssaopDebugViz=sSsaop; guiManager.shadowsEnabled=sShadows;
    guiManager.envMapEnabled=sEnv; guiManager.directLightEnabled=sDirect; guiManager.isoDepthEnabled=sIso;
    guiManager.screenSpaceAOMode=sAO; guiManager.normalEstMode=sNormEst; guiManager.depthFilterMode=sDepthFilt;
    guiManager.cameraMode=sCamMode; guiManager.isoDepthThreshold=sIsoT; guiManager.lightAmbientStrength=sAmbStr;
    guiManager.lightAmbientColor[0]=sAmbCol[0]; guiManager.lightAmbientColor[1]=sAmbCol[1]; guiManager.lightAmbientColor[2]=sAmbCol[2];
    orbitYaw=sYaw; orbitPitch=sPitch; orbitDistance=sDist; orbitTarget=sTarget;
    camera.fov=sFov; camera.nearPlane=sNear; camera.farPlane=sFar;
    memcpy(guiManager.sceneMatrix, sSceneMat, sizeof(sSceneMat));
    guiManager.lights=sLights; guiManager.selectedLight=sSel; guiManager.syncSelectedToScalars();

    spdlog::info("runComparisonCapture: {} matched orig/relit frame pairs in {}", gf, outDir);
}

void Renderer::runAutoLabeling()
{
    spdlog::info("AutoLabeler: starting");

    const auto renderExtent = getRenderExtent();
    const uint32_t renderW = renderExtent.width;
    const uint32_t renderH = renderExtent.height;
    const float fov = 60.0f;
    constexpr float labelNearPlane = 0.01f;
    constexpr float labelFarPlane = 5000.0f;

    glm::mat4 modelMat = glm::make_mat4(guiManager.sceneMatrix);
    glm::mat4 modelInv = glm::inverse(modelMat);

    const glm::vec3 cameraForward = glm::mat3_cast(camera.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
    float captureDistance = orbitDistance;
    if (!std::isfinite(captureDistance) || captureDistance < 0.05f)
    {
        captureDistance = std::max(glm::length(camera.position), 0.5f);
    }

    glm::vec3 captureFocus = camera.position + cameraForward * captureDistance;
    if (guiManager.cameraMode == 0 && glm::dot(camera.position - orbitTarget, camera.position - orbitTarget) > 1e-6f)
    {
        captureFocus = orbitTarget;
        captureDistance = glm::length(camera.position - captureFocus);
    }

    glm::vec3 baseOffset = camera.position - captureFocus;
    if (!std::isfinite(glm::length(baseOffset)) || glm::dot(baseOffset, baseOffset) < 1e-6f)
        baseOffset = -cameraForward * std::max(captureDistance, 0.5f);
    float distance = glm::length(baseOffset);
    if (distance < 0.25f)
    {
        baseOffset = glm::normalize(baseOffset) * 0.25f;
        distance = 0.25f;
    }

    const uint32_t labelViewCount = static_cast<uint32_t>(std::max(guiManager.autoLabelViewCount, 1));
    std::vector<AutoLabeler::LabelCamera> cameras = buildOrbitalLabelViews(
        labelViewCount, captureFocus, baseOffset, distance, modelMat, scene.get(),
        camera.rotation, labelNearPlane, labelFarPlane, fov, 28.0f, true);
    spdlog::info("AutoLabeler: orbital sweep from current camera focus (distance {:.3f}, {} views)",
                 captureDistance, cameras.size());
    spdlog::info("AutoLabeler: {} label views", cameras.size());

    guiManager.autoLabelCaptures.clear();
    guiManager.autoLabelDebugSelected = -1;
    guiManager.autoLabelCaptures.reserve(cameras.size());

    const std::filesystem::path autoLabelDir = autoLabelDirectoryForScene(configuration.scene);
    const std::filesystem::path autoLabelViewsDir = autoLabelDir / "views";
    const std::filesystem::path autoLabelMasksDir = autoLabelDir / "masks";
    std::filesystem::create_directories(autoLabelViewsDir);
    std::filesystem::create_directories(autoLabelMasksDir);
    removeGeneratedAutoLabelFiles(autoLabelViewsDir, {"view_", "ids_", "cam_"});
    removeGeneratedAutoLabelFiles(autoLabelMasksDir, {"mask_"});

    // Staging buffers reused each view
    auto colorStaging = Buffer::readback(context, static_cast<unsigned long>(renderW) * renderH * 4 * sizeof(float));
    auto idStaging = Buffer::readback(context, static_cast<unsigned long>(renderW) * renderH * sizeof(uint32_t));

    std::vector<AutoLabeler::LabelViewResult> labelViews(cameras.size());

    for (int vi = 0; vi < static_cast<int>(cameras.size()); vi++)
    {
        const auto &cam = cameras[vi];

        // Build and upload label camera uniform
        {
            glm::mat4 view = cam.view * modelMat;
            float tan_fovx = std::tan(glm::radians(fov) / 2.0f);
            float tan_fovy = tan_fovx * static_cast<float>(renderH) / static_cast<float>(renderW);
            glm::mat4 proj = glm::perspective(std::atan(tan_fovy) * 2.0f,
                                              static_cast<float>(renderW) / static_cast<float>(renderH), 0.01f, 5000.0f);

            UniformBuffer ub{};
            ub.width = renderW;
            ub.height = renderH;
            ub.camera_position = modelInv * glm::vec4(cam.position, 1.0f);
            ub.view_mat = view;
            ub.proj_mat = proj * view;
            for (int c = 0; c < 4; c++)
            {
                ub.view_mat[c][1] *= -1.0f;
                ub.view_mat[c][2] *= -1.0f;
                ub.proj_mat[c][1] *= -1.0f;
            }
            ub.tan_fovx = tan_fovx;
            ub.tan_fovy = tan_fovy;
            ub.shDegreesMask = guiManager.shDegreesMask;
            uniformBuffer->upload(&ub, sizeof(UniformBuffer), 0);
        }

        // Submit preprocess
        {
            auto submitInfo = vk::SubmitInfo{}.setCommandBuffers(preprocessCommandBuffer.get());
            context->queues[VulkanContext::Queue::COMPUTE].queue.submit(submitInfo, inflightFences[0].get());
            if (context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
                throw std::runtime_error("AutoLabeler: preprocess fence failed");
            context->device->resetFences(inflightFences[0].get());
        }

        uint32_t numInstances = totalSumBufferHost->readOne<uint32_t>();

        {
            GUIManager::AutoLabelCapture rec{};
            rec.position[0] = cam.position.x; rec.position[1] = cam.position.y; rec.position[2] = cam.position.z;
            rec.target[0]   = cam.target.x;   rec.target[1]   = cam.target.y;   rec.target[2]   = cam.target.z;
            rec.index        = vi;
            rec.numGaussians = numInstances;
            rec.numLabels    = -1;
            guiManager.autoLabelCaptures.push_back(rec);
        }

        if (numInstances == 0)
        {
            spdlog::warn("AutoLabeler: view {} has 0 visible splats, skipping", vi);
            continue;
        }
        if (numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
        {
            auto old = sortBufferSizeMultiplier;
            while (numInstances > scene->getNumVertices() * sortBufferSizeMultiplier)
            {
                sortBufferSizeMultiplier++;
            }
            spdlog::info("AutoLabeler: reallocating sort buffers. {} -> {}", old, sortBufferSizeMultiplier);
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
        }

        // Record + submit label render (sort → tile boundary → render)
        recordLabelRenderCommandBuffer(numInstances, renderW, renderH);
        {
            auto submitInfo = vk::SubmitInfo{}.setCommandBuffers(labelRenderCommandBuffer.get());
            context->queues[VulkanContext::Queue::COMPUTE].queue.submit(submitInfo, inflightFences[0].get());
            if (context->device->waitForFences(inflightFences[0].get(), VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
                throw std::runtime_error("AutoLabeler: render fence failed");
            context->device->resetFences(inflightFences[0].get());
        }

        // Copy images → staging (synchronous one-time command buffer)
        {
            auto cmd = context->beginOneTimeCommandBuffer();
            vk::BufferImageCopy colorRegion{};
            colorRegion.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
            colorRegion.imageExtent = vk::Extent3D{renderW, renderH, 1};
            cmd->copyImageToBuffer(labelScratchImage->image, vk::ImageLayout::eGeneral,
                                   colorStaging->buffer, colorRegion);
            vk::BufferImageCopy idRegion{};
            idRegion.imageSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
            idRegion.imageExtent = vk::Extent3D{renderW, renderH, 1};
            cmd->copyImageToBuffer(gaussianIdImage->image, vk::ImageLayout::eGeneral,
                                   idStaging->buffer, idRegion);
            context->endOneTimeCommandBuffer(std::move(cmd), VulkanContext::Queue::COMPUTE);
        }
        colorStaging->invalidate(0, VK_WHOLE_SIZE);
        idStaging->invalidate(0, VK_WHOLE_SIZE);

        // Save BMP for Python.
        const std::string viewPath = numberedAutoLabelPath(autoLabelViewsDir, "view_", vi, ".bmp").string();
        AutoLabeler::saveRgbBmp(
            static_cast<const float *>(colorStaging->allocation_info.pMappedData),
            static_cast<int>(renderW), static_cast<int>(renderH), viewPath);

        // Save Gaussian-ID binary + store for lifting
        const std::string idsPath = numberedAutoLabelPath(autoLabelViewsDir, "ids_", vi, ".bin").string();
        const auto *ids = static_cast<const uint32_t *>(idStaging->allocation_info.pMappedData);
        AutoLabeler::saveIdBin(ids, static_cast<int>(renderW), static_cast<int>(renderH), idsPath);
        labelViews[vi].width = renderW;
        labelViews[vi].height = renderH;
        labelViews[vi].gaussianIds.assign(ids, ids + renderW * renderH);

        AutoLabeler::saveCameraJson(cam, vi, autoLabelViewsDir.string());
        spdlog::info("AutoLabeler: view {}/{} done", vi + 1, static_cast<int>(cameras.size()));
    }

    // Call Python segmentation
    autoLabeler.callPython(autoLabelViewsDir.string(), autoLabelMasksDir.string());

    // Load Python masks and count unique labels per view for debug visualization
    for (int vi = 0; vi < static_cast<int>(cameras.size()); vi++)
    {
        const std::string maskPath = numberedAutoLabelPath(autoLabelMasksDir, "mask_", vi, ".bin").string();
        if (AutoLabeler::loadMaskBin(labelViews[vi], maskPath))
        {
            std::unordered_set<uint16_t> seen;
            for (uint16_t lbl : labelViews[vi].labels)
                if (lbl != 0 && lbl != 100)
                    seen.insert(lbl);
            // autoLabelCaptures may have fewer entries than cameras if early views were skipped
            // Match by index field
            for (auto &rec : guiManager.autoLabelCaptures)
                if (rec.index == vi) { rec.numLabels = static_cast<int>(seen.size()); break; }
        }
    }

    // Lift labels to per-Gaussian assignments
    std::vector<AutoLabeler::GaussianMaterial> labeled;
    autoLabeler.buildLabels(scene->getNumVertices(), labelViews, labeled);
    rawGaussianLabelMaterials = labeled;

    // Save cache + upload to GPU
    AutoLabeler::saveCache(rawLabelCachePath(configuration.scene), rawGaussianLabelMaterials);
    saveLabelCaptures(configuration.scene, guiManager.autoLabelCaptures);
    applyLabelMaterialSelection(true, true);

    // Restore main camera uniforms so next frame renders correctly
    updateUniforms();

    spdlog::info("AutoLabeler: done — {} Gaussians labeled", scene->getNumVertices());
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
    if (shadowAtlasAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(shadowAtlasImage->image);
        shadowAtlasLayerViews.clear();
        shadowAtlasImage.reset();
        vmaDestroyImage(context->allocator, rawImage, shadowAtlasAllocation);
        shadowAtlasAllocation = VK_NULL_HANDLE;
    }
    if (propertyAccumAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(propertyAccumImage->image);
        propertyAccumImage.reset();
        vmaDestroyImage(context->allocator, rawImage, propertyAccumAllocation);
        propertyAccumAllocation = VK_NULL_HANDLE;
    }
    if (gaussianIdAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianIdImage->image);
        gaussianIdImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianIdAllocation);
        gaussianIdAllocation = VK_NULL_HANDLE;
    }
    if (labelScratchAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(labelScratchImage->image);
        labelScratchImage.reset();
        vmaDestroyImage(context->allocator, rawImage, labelScratchAllocation);
        labelScratchAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeOutputAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeOutputImage->image);
        gaussianSSAOBakeOutputImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeOutputAllocation);
        gaussianSSAOBakeOutputAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeDepthAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeDepthImage->image);
        gaussianSSAOBakeDepthImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeDepthAllocation);
        gaussianSSAOBakeDepthAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeColorAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeColorImage->image);
        gaussianSSAOBakeColorImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeColorAllocation);
        gaussianSSAOBakeColorAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeNormalAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeNormalImage->image);
        gaussianSSAOBakeNormalImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeNormalAllocation);
        gaussianSSAOBakeNormalAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakePropertyAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakePropertyImage->image);
        gaussianSSAOBakePropertyImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakePropertyAllocation);
        gaussianSSAOBakePropertyAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeIdAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeIdImage->image);
        gaussianSSAOBakeIdImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeIdAllocation);
        gaussianSSAOBakeIdAllocation = VK_NULL_HANDLE;
    }
    if (gaussianSSAOBakeAOAllocation != VK_NULL_HANDLE)
    {
        auto rawImage = static_cast<VkImage>(gaussianSSAOBakeAOImage->image);
        gaussianSSAOBakeAOImage.reset();
        vmaDestroyImage(context->allocator, rawImage, gaussianSSAOBakeAOAllocation);
        gaussianSSAOBakeAOAllocation = VK_NULL_HANDLE;
    }
    // GTAO images
    for (uint32_t i = 0; i < GTAO_MIP_COUNT; i++)
    {
        if (gtaoDepthMipAlloc[i] != VK_NULL_HANDLE)
        {
            auto raw = static_cast<VkImage>(gtaoDepthMip[i]->image);
            gtaoDepthMip[i].reset();
            vmaDestroyImage(context->allocator, raw, gtaoDepthMipAlloc[i]);
            gtaoDepthMipAlloc[i] = VK_NULL_HANDLE;
        }
    }
    if (gtaoEdgesAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoEdgesImage->image);
        gtaoEdgesImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoEdgesAlloc);
        gtaoEdgesAlloc = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 2; i++)
    {
        if (gtaoWorkingAOAlloc[i] != VK_NULL_HANDLE)
        {
            auto raw = static_cast<VkImage>(gtaoWorkingAO[i]->image);
            gtaoWorkingAO[i].reset();
            vmaDestroyImage(context->allocator, raw, gtaoWorkingAOAlloc[i]);
            gtaoWorkingAOAlloc[i] = VK_NULL_HANDLE;
        }
    }
    if (gtaoRawAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoRawImage->image);
        gtaoRawImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoRawAlloc);
        gtaoRawAlloc = VK_NULL_HANDLE;
    }
    if (gtaoFinalAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(gtaoFinalImage->image);
        gtaoFinalImage.reset();
        vmaDestroyImage(context->allocator, raw, gtaoFinalAlloc);
        gtaoFinalAlloc = VK_NULL_HANDLE;
    }

    if (probeAtlasTexId)
    {
        context->device->waitIdle();
        ImGui_ImplVulkan_RemoveTexture(static_cast<VkDescriptorSet>(probeAtlasTexId));
        probeAtlasTexId = nullptr;
        guiManager.probeAtlasTexId = nullptr;
    }
    if (probeAtlasAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(probeAtlasImage->image);
        probeAtlasImage.reset();
        vmaDestroyImage(context->allocator, raw, probeAtlasAlloc);
        probeAtlasAlloc = VK_NULL_HANDLE;
    }

    if (lightIconTexId)
    {
        context->device->waitIdle();
        ImGui_ImplVulkan_RemoveTexture(static_cast<VkDescriptorSet>(lightIconTexId));
        lightIconTexId = nullptr;
        guiManager.lightIconTexId = nullptr;
    }
    if (lightIconAlloc != VK_NULL_HANDLE)
    {
        auto raw = static_cast<VkImage>(lightIconImage->image);
        lightIconImage.reset();
        vmaDestroyImage(context->allocator, raw, lightIconAlloc);
        lightIconAlloc = VK_NULL_HANDLE;
    }
}
