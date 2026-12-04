#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Eye-tracked foveated rendering for the immersive eyes: the shading rate image (webgpu/vrs.hpp) or the
// fragment density map (webgpu/fdm.hpp) an eye's render pass runs under. Each texel says how finely the
// framebuffer area it covers is shaded: fully around the point the eyes look at, more coarsely in two
// rings around it.
//
// The ring model, its presets and its rates are ported from Azahar VR (src/video_core/renderer_vulkan/
// vk_foveation.h, tag v1.5.0; Copyright 2026 AzaharVR contributors, licensed under GPLv3 or any later
// version), which shades the same rings with a shading rate image. There is no fixed centre: without a
// gaze the eyes are drawn at full rate (aurora.cpp foveated_eye_view).
namespace aurora::gfx::foveation {

inline constexpr uint32_t kLevelCount = 4; // Off, Low, Medium, High

// Ranges of the ring controls (Azahar VR's settings): radii in percent of half the eye image's width
// (across) and height (up and down), rates as indexes into kRateNames.
inline constexpr uint32_t kMinInnerPct = 10;
inline constexpr uint32_t kMaxInnerPct = 80;
inline constexpr uint32_t kMinMiddlePct = 20;
inline constexpr uint32_t kMaxMiddlePct = 100;
inline constexpr uint32_t kMaxRateIndex = 4;

// level 0 Off, 1 Low, 2 Medium, 3 High. The rings are ellipses of the eye image around the gaze point:
// radius 100 % reaches half the image's width across and half its height up and down. Inside the inner
// ring every pixel is shaded; between the rings at middleRate; beyond the middle ring at outerRate.
// Rates: 0 = 1x1 (full), 1 = 1x2 (1/2), 2 = 2x2 (1/4), 3 = 2x4 (1/8), 4 = 4x4 (1/16), as fragment width x
// height in pixels. The Frame's Turnip has no 2x4 for the shading rate attachment and shades rate 3 as 2x2
// (Vulkan clamps a size the device lacks to a smaller one it has; mkw_vrs_attachment_tests on the Frame).
struct Params {
  uint32_t level = 0;
  uint32_t innerPct = 40;
  uint32_t middlePct = 70;
  uint32_t middleRate = 2;
  uint32_t outerRate = 4;
  bool operator==(const Params&) const = default;
};

// Azahar VR's presets: Low 55 %/85 % at 1/2 and 1/4, Medium 40 %/70 % at 1/4 and 1/16, High 20 %/45 % at
// 1/4 and 1/16. Off keeps Medium's rings (the ring controls' defaults).
inline constexpr Params preset(uint32_t level) noexcept {
  switch (level) {
  case 1:
    return {1, 55, 85, 1, 2};
  case 2:
    return {2, 40, 70, 2, 4};
  case 3:
    return {3, 20, 45, 2, 4};
  default:
    return {0, 40, 70, 2, 4};
  }
}

inline constexpr Params clamped(const Params& p) noexcept {
  return {std::min(p.level, kLevelCount - 1), std::clamp(p.innerPct, kMinInnerPct, kMaxInnerPct),
          std::clamp(p.middlePct, kMinMiddlePct, kMaxMiddlePct), std::min(p.middleRate, kMaxRateIndex),
          std::min(p.outerRate, kMaxRateIndex)};
}

// One 32-bit word, for an atomic: level 2 bits, radii 7 bits each, rates 3 bits each.
inline constexpr uint32_t pack(const Params& params) noexcept {
  const Params p = clamped(params);
  return p.level | p.innerPct << 2 | p.middlePct << 9 | p.middleRate << 16 | p.outerRate << 19;
}
inline constexpr Params unpack(uint32_t word) noexcept {
  return clamped(
      {word & 3u, (word >> 2) & 127u, (word >> 9) & 127u, (word >> 16) & 7u, (word >> 19) & 7u});
}

// A texel's density is its byte over 255 and a fragment covers 1/density pixels in that direction,
// rounded down to a size the GPU supports. A half is therefore written just below 128 and a quarter
// just below 64, so that they cannot round back up.
inline constexpr uint8_t kFullDensity = 255;
inline constexpr uint8_t kHalfDensity = 127;
inline constexpr uint8_t kQuarterDensity = 63;

// Across (x) and up and down (y): FDM's RG texels take the two directions apart, so 1x2 and 2x4 keep
// their shapes (Azahar VR's DensityFromRates: 255 >> log2 of the fragment's side).
struct Density {
  uint8_t x = kFullDensity;
  uint8_t y = kFullDensity;
  bool operator==(const Density&) const = default;
};
inline constexpr Density rate_density(uint32_t rate) noexcept {
  switch (rate) {
  case 0:
    return {kFullDensity, kFullDensity};
  case 1:
    return {kFullDensity, kHalfDensity};
  case 2:
    return {kHalfDensity, kHalfDensity};
  case 3:
    return {kHalfDensity, kQuarterDensity};
  default:
    return {kQuarterDensity, kQuarterDensity};
  }
}

// The density at a normalised ellipse distance `d` from the gaze point (1 = half the image's side).
inline Density density_at(const Params& p, float d) noexcept {
  if (p.level == 0) {
    return {};
  }
  const float inner = static_cast<float>(p.innerPct) * 0.01f;
  const float middle = std::max(inner, static_cast<float>(p.middlePct) * 0.01f);
  if (d <= inner) {
    return {};
  }
  return rate_density(d <= middle ? p.middleRate : p.outerRate);
}

// Tangents of an eye's field of view, left and down negative.
struct EyeFov {
  float tanLeft = -1.0f;
  float tanRight = 1.0f;
  float tanDown = -1.0f;
  float tanUp = 1.0f;
};

// From AuroraStereoEye::projection, row-major: [0] = 2/(r-l), [2] = (r+l)/(r-l), [5] = 2/(u-d),
// [6] = (u+d)/(u-d), with l, r, d, u the tangents (openxr_integration.cpp, ProjectionFromFov).
inline EyeFov fov_from_projection(const float* projection) noexcept {
  const float sx = projection[0];
  const float cx = projection[2];
  const float sy = projection[5];
  const float cy = projection[6];
  if (!(sx > 0.0f) || !(sy > 0.0f)) {
    return {};
  }
  return EyeFov{
      .tanLeft = (cx - 1.0f) / sx,
      .tanRight = (cx + 1.0f) / sx,
      .tanDown = (cy - 1.0f) / sy,
      .tanUp = (cy + 1.0f) / sy,
  };
}

// Where a gaze direction, as tangents of the eye's view (x right, y up), lands in the eye image: (u, v)
// in 0..1, v down; outside that range when the eyes look past the image's edge. False for a degenerate
// field of view or a non-finite gaze.
inline bool gaze_uv(const EyeFov& fov, float tanX, float tanY, float& u, float& v) noexcept {
  const float width = fov.tanRight - fov.tanLeft;
  const float height = fov.tanUp - fov.tanDown;
  if (!(width > 0.0f) || !(height > 0.0f) || !std::isfinite(tanX) || !std::isfinite(tanY)) {
    return false;
  }
  u = (tanX - fov.tanLeft) / width;
  v = (fov.tanUp - tanY) / height;
  return std::isfinite(u) && std::isfinite(v);
}

// Map texels across and down for an eye of `pixels` with `texel` pixels per map texel; the last one may
// overhang the eye.
inline constexpr uint32_t map_size(uint32_t pixels, uint32_t texel) noexcept {
  return texel > 0 ? (pixels + texel - 1) / texel : 0;
}

// The gaze point quantised to the map texel holding it. A map is rebuilt only when the gaze crosses
// into another texel, and every map is keyed by it. Up to half an image past each edge (the rings of
// a gaze just off the image still reach into it); farther is clamped there.
struct Centre {
  int32_t x = 0;
  int32_t y = 0;
  bool operator==(const Centre&) const = default;
};
inline Centre centre_texel(float u, float v, uint32_t eyeWidth, uint32_t eyeHeight, uint32_t texel) noexcept {
  const float px = std::clamp(u, -0.5f, 1.5f) * static_cast<float>(eyeWidth);
  const float py = std::clamp(v, -0.5f, 1.5f) * static_cast<float>(eyeHeight);
  const float t = static_cast<float>(std::max(texel, 1u));
  return {static_cast<int32_t>(std::floor(px / t)), static_cast<int32_t>(std::floor(py / t))};
}

// What a map is built from: the eye target's size, the texel size, the ring parameters and the centre.
// Two equal keys build the same map (the density cache's key, aurora.cpp densityKey).
// An offset map (offset == true, centre unused) is the one map of an eye target and ring setting when
// the device moves maps per render pass (VK_EXT_fragment_density_map_offset): twice the eye's size,
// its rings round its middle, moved under the gaze by offset_for (build_offset_map).
struct MapKey {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t texel = 0;
  Params params{};
  Centre centre{};
  bool offset = false;
  bool operator==(const MapKey&) const = default;
  // The same eye target and texel size, so a map of the one can be bound to the other's view.
  bool same_target(const MapKey& other) const noexcept {
    return width == other.width && height == other.height && texel == other.texel && offset == other.offset;
  }
};

struct Map {
  uint32_t width = 0;
  uint32_t height = 0;
  // Two bytes per texel, horizontal then vertical density, rows packed top to bottom.
  std::vector<uint8_t> rg8;
};

inline void build_offset_map(const MapKey& key, Map& map);

// The map for an eye of key.width by key.height pixels, key.texel pixels per map texel, with the rings
// of key.params around the centre of texel key.centre. The map covers the whole eye, its last row and
// column possibly overhanging it. An offset key builds the offset map instead.
inline void build(const MapKey& key, Map& map) {
  if (key.offset) {
    build_offset_map(key, map);
    return;
  }
  map.width = map_size(key.width, key.texel);
  map.height = map_size(key.height, key.texel);
  map.rg8.assign(static_cast<size_t>(map.width) * map.height * 2, kFullDensity);
  if (key.params.level == 0 || key.width == 0 || key.height == 0) {
    return;
  }
  const float t = static_cast<float>(key.texel);
  const float w = static_cast<float>(key.width);
  const float h = static_cast<float>(key.height);
  const float cu = (static_cast<float>(key.centre.x) + 0.5f) * t / w;
  const float cv = (static_cast<float>(key.centre.y) + 0.5f) * t / h;
  for (uint32_t y = 0; y < map.height; ++y) {
    // Texel centres, clamped to the eye for an overhanging last row or column.
    const float v = std::min((static_cast<float>(y) + 0.5f) * t, h) / h;
    const float dy = (v - cv) * 2.0f;
    for (uint32_t x = 0; x < map.width; ++x) {
      const float u = std::min((static_cast<float>(x) + 0.5f) * t, w) / w;
      const float dx = (u - cu) * 2.0f;
      const Density value = density_at(key.params, std::sqrt(dx * dx + dy * dy));
      uint8_t* texelBytes = &map.rg8[(static_cast<size_t>(y) * map.width + x) * 2];
      texelBytes[0] = value.x;
      texelBytes[1] = value.y;
    }
  }
}

// The offset map: twice the eye's map in each direction, rings round its middle point (offset_centre),
// whose distances are measured in the eye's own half width and height as in build. The framebuffer
// pixel p reads the map at p - offset; with offset_for's offset the middle point lands under the gaze,
// and every pixel of the eye reads inside the map for any gaze up to half an eye past an edge.
inline uint32_t offset_map_size(uint32_t pixels, uint32_t texel) noexcept { return 2 * map_size(pixels, texel); }
inline float offset_centre(uint32_t pixels, uint32_t texel) noexcept {
  return static_cast<float>(map_size(pixels, texel) * texel);
}

inline void build_offset_map(const MapKey& key, Map& map) {
  map.width = offset_map_size(key.width, key.texel);
  map.height = offset_map_size(key.height, key.texel);
  map.rg8.assign(static_cast<size_t>(map.width) * map.height * 2, kFullDensity);
  if (key.params.level == 0 || key.width == 0 || key.height == 0 || key.texel == 0) {
    return;
  }
  const float t = static_cast<float>(key.texel);
  const float halfW = 0.5f * static_cast<float>(key.width);
  const float halfH = 0.5f * static_cast<float>(key.height);
  const float cx = offset_centre(key.width, key.texel);
  const float cy = offset_centre(key.height, key.texel);
  for (uint32_t y = 0; y < map.height; ++y) {
    const float dy = ((static_cast<float>(y) + 0.5f) * t - cy) / halfH;
    for (uint32_t x = 0; x < map.width; ++x) {
      const float dx = ((static_cast<float>(x) + 0.5f) * t - cx) / halfW;
      const Density value = density_at(key.params, std::sqrt(dx * dx + dy * dy));
      uint8_t* texelBytes = &map.rg8[(static_cast<size_t>(y) * map.width + x) * 2];
      texelBytes[0] = value.x;
      texelBytes[1] = value.y;
    }
  }
}

// The shading rate attachment (VK_KHR_fragment_shading_rate, webgpu/vrs.hpp): one byte per rate texel,
// log2(fragment width) << 2 | log2(fragment height), so the menu's rates 1x1, 1x2, 2x2, 2x4 and 4x4 are
// 0, 1, 5, 6 and 10 (Azahar VR's RateByte). 6 shades 2x2 on the Frame's Turnip, which has no 2x4.
inline constexpr uint8_t rate_byte(uint32_t rate) noexcept {
  switch (rate) {
  case 0:
    return 0;
  case 1:
    return (0u << 2) | 1u;
  case 2:
    return (1u << 2) | 1u;
  case 3:
    return (1u << 2) | 2u;
  default:
    return (2u << 2) | 2u;
  }
}
// The fragment width and height a rate byte asks for.
inline constexpr uint32_t rate_width(uint8_t rate) noexcept { return 1u << ((rate >> 2) & 3u); }
inline constexpr uint32_t rate_height(uint8_t rate) noexcept { return 1u << (rate & 3u); }

// The rate at a normalised ellipse distance `d` from the gaze point (as density_at).
inline uint8_t rate_at(const Params& p, float d) noexcept {
  if (p.level == 0) {
    return 0;
  }
  const float inner = static_cast<float>(p.innerPct) * 0.01f;
  const float middle = std::max(inner, static_cast<float>(p.middlePct) * 0.01f);
  if (d <= inner) {
    return 0;
  }
  return rate_byte(d <= middle ? p.middleRate : p.outerRate);
}

struct Rates {
  uint32_t width = 0;
  uint32_t height = 0;
  // One byte per texel, rows packed top to bottom.
  std::vector<uint8_t> bytes;
};

// The rate image for an eye of key.width by key.height pixels, key.texel pixels per rate texel (the
// device's attachment texel: 8 on the Frame's Turnip), with the rings of key.params around the centre of
// texel key.centre (centre_texel at that texel size): the same rings as build, at the finer grain. The
// image covers the whole eye, its last row and column possibly overhanging it. key.offset is unused.
inline void build_rates(const MapKey& key, Rates& rates) {
  rates.width = map_size(key.width, key.texel);
  rates.height = map_size(key.height, key.texel);
  rates.bytes.assign(static_cast<size_t>(rates.width) * rates.height, 0);
  if (key.params.level == 0 || key.width == 0 || key.height == 0 || key.texel == 0) {
    return;
  }
  const float t = static_cast<float>(key.texel);
  const float w = static_cast<float>(key.width);
  const float h = static_cast<float>(key.height);
  const float cu = (static_cast<float>(key.centre.x) + 0.5f) * t / w;
  const float cv = (static_cast<float>(key.centre.y) + 0.5f) * t / h;
  for (uint32_t y = 0; y < rates.height; ++y) {
    const float v = std::min((static_cast<float>(y) + 0.5f) * t, h) / h;
    const float dy = (v - cv) * 2.0f;
    for (uint32_t x = 0; x < rates.width; ++x) {
      const float u = std::min((static_cast<float>(x) + 0.5f) * t, w) / w;
      const float dx = (u - cu) * 2.0f;
      rates.bytes[static_cast<size_t>(y) * rates.width + x] = rate_at(key.params, std::sqrt(dx * dx + dy * dy));
    }
  }
}

// The per-pass offset, in pixels, that puts the offset map's middle under the gaze (u, v): the gaze
// pixel minus the middle, to the nearest multiple of the device's granularity. The gaze is clamped to
// half an eye past each edge, as centre_texel does.
struct Offset {
  int32_t x = 0;
  int32_t y = 0;
  bool operator==(const Offset&) const = default;
};
inline int32_t round_to_multiple(float value, uint32_t step) noexcept {
  const float s = static_cast<float>(std::max(step, 1u));
  return static_cast<int32_t>(std::lround(value / s)) * static_cast<int32_t>(std::max(step, 1u));
}
inline Offset offset_for(float u, float v, uint32_t eyeWidth, uint32_t eyeHeight, uint32_t texel, uint32_t granularityX,
                         uint32_t granularityY) noexcept {
  const float px = std::clamp(u, -0.5f, 1.5f) * static_cast<float>(eyeWidth);
  const float py = std::clamp(v, -0.5f, 1.5f) * static_cast<float>(eyeHeight);
  return {round_to_multiple(px - offset_centre(eyeWidth, texel), granularityX),
          round_to_multiple(py - offset_centre(eyeHeight, texel), granularityY)};
}

} // namespace aurora::gfx::foveation
