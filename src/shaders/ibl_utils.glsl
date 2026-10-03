#ifndef IBL_UTILS_GLSL
#define IBL_UTILS_GLSL

#define PI 3.14159265358979323846

float RadicalInverse_VdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec2 Hammersley(uint i, uint N) {
    return vec2(float(i) / float(N), RadicalInverse_VdC(i));
}

// GGX importance sampling — returns H in world space around N
vec3 ImportanceSampleGGX(vec2 Xi, float roughness, vec3 N) {
    float a   = roughness * roughness;
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (a * a - 1.0) * Xi.y));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    vec3 H = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T  = normalize(cross(up, N));
    vec3 B  = cross(N, T);
    return normalize(T * H.x + B * H.y + N * H.z);
}

// Equirectangular direction → UV
vec2 dirToEquirect(vec3 d) {
    float phi   = atan(d.x, d.z);
    float theta = asin(clamp(d.y, -1.0, 1.0));
    return vec2(phi / (2.0 * PI) + 0.5, theta / PI + 0.5);
}

// Exact solid angle of one texel in equirect row `row` of a W×H map. Row j spans
// latitude [(j/H - 0.5)π, ((j+1)/H - 0.5)π]; its band area is 2π·(sin lat1 - sin lat0),
// split over W texels. Mirrored on the CPU for the raw-env mip weights.
float equirectRowSolidAngle(int row, int W, int H) {
    float lat0 = (float(row)       / float(H) - 0.5) * PI;
    float lat1 = (float(row + 1)   / float(H) - 0.5) * PI;
    return (2.0 * PI / float(W)) * (sin(lat1) - sin(lat0));
}

// Solid angle of the W×H texel that direction d falls in.
float equirectTexelSolidAngleAt(vec3 d, int W, int H) {
    int row = clamp(int(floor(dirToEquirect(d).y * float(H))), 0, H - 1);
    return equirectRowSolidAngle(row, W, H);
}

// ── colour transforms (linear-HDR pipeline) ──────────────────────────────────

vec3 srgbToLinear(vec3 c) {
    c = max(c, vec3(0.0));   // keep pow() off negatives: mix() would propagate its NaN
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 linearToSrgb(vec3 c) {
    c = max(c, vec3(0.0));
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// Final display tonemap on exposed linear radiance: 0 = clip (TensoIR/GS-IR protocol),
// 1 = ACES fitted curve (Narkowicz 2015), for interactive viewing only.
vec3 applyOutputTonemap(vec3 c, uint op) {
    c = max(c, vec3(0.0));
    if (op == 1u)
        c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return clamp(c, 0.0, 1.0);
}

#endif
