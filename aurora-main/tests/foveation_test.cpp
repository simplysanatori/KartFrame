#include "gfx/foveation.hpp"
#include "gfx/foveation_cache.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace aurora::gfx::foveation {
namespace {

constexpr float kDegrees = 3.14159265358979f / 180.0f;
// A Steam Frame eye at render scale 1.0 and Meta's / Aurora's 32 pixels per map texel.
constexpr uint32_t kWidth = 1728;
constexpr uint32_t kHeight = 1888;
constexpr uint32_t kTexel = 32;

// Roughly a left eye: the wider side is the outer (left) one.
EyeFov left_eye() {
  return EyeFov{.tanLeft = std::tan(-54.0f * kDegrees),
                .tanRight = std::tan(43.0f * kDegrees),
                .tanDown = std::tan(-50.0f * kDegrees),
                .tanUp = std::tan(47.0f * kDegrees)};
}

MapKey key_at(const Params& params, float u, float v, uint32_t width = kWidth, uint32_t height = kHeight) {
  return MapKey{.width = width,
                .height = height,
                .texel = kTexel,
                .params = params,
                .centre = centre_texel(u, v, width, height, kTexel)};
}

Map build_map(const MapKey& key) {
  Map map;
  build(key, map);
  return map;
}

Density at(const Map& map, uint32_t x, uint32_t y) {
  const size_t i = (static_cast<size_t>(y) * map.width + x) * 2;
  return {map.rg8[i], map.rg8[i + 1]};
}

TEST(Foveation, PresetsAreAzaharVrs) {
  EXPECT_EQ(preset(0), (Params{0, 40, 70, 2, 4}));
  EXPECT_EQ(preset(1), (Params{1, 55, 85, 1, 2}));
  EXPECT_EQ(preset(2), (Params{2, 40, 70, 2, 4}));
  EXPECT_EQ(preset(3), (Params{3, 20, 45, 2, 4}));
  // The ring controls' ranges.
  EXPECT_EQ(clamped({9, 5, 200, 9, 9}), (Params{3, kMinInnerPct, kMaxMiddlePct, kMaxRateIndex, kMaxRateIndex}));
  EXPECT_EQ(clamped({1, 99, 10, 1, 2}), (Params{1, kMaxInnerPct, kMinMiddlePct, 1, 2}));
}

TEST(Foveation, PacksIntoOneWord) {
  for (uint32_t level = 0; level < kLevelCount; ++level) {
    EXPECT_EQ(unpack(pack(preset(level))), preset(level));
  }
  const Params odd{2, 80, 100, 0, 3};
  EXPECT_EQ(unpack(pack(odd)), odd);
  EXPECT_EQ(unpack(pack({7, 1, 1, 7, 7})), clamped({7, 1, 1, 7, 7}));
}

TEST(Foveation, RatesKeepTheirShapePerAxis) {
  EXPECT_EQ(rate_density(0), (Density{kFullDensity, kFullDensity}));
  EXPECT_EQ(rate_density(1), (Density{kFullDensity, kHalfDensity}));     // 1x2: full across, half down
  EXPECT_EQ(rate_density(2), (Density{kHalfDensity, kHalfDensity}));     // 2x2
  EXPECT_EQ(rate_density(3), (Density{kHalfDensity, kQuarterDensity}));  // 2x4
  EXPECT_EQ(rate_density(4), (Density{kQuarterDensity, kQuarterDensity})); // 4x4
  // A half must stay below 1/2 so the fragment size cannot round down to a single pixel.
  EXPECT_LE(kHalfDensity / 255.0f, 0.5f);
  EXPECT_LE(kQuarterDensity / 255.0f, 0.25f);
  EXPECT_GT(kHalfDensity / 255.0f, 0.25f);
}

TEST(Foveation, MapCoversTheWholeEye) {
  const Map frame = build_map(key_at(preset(2), 0.5f, 0.5f));
  EXPECT_EQ(frame.width, 54u);
  EXPECT_EQ(frame.height, 59u);
  EXPECT_EQ(frame.rg8.size(), 54u * 59u * 2u);
  // render_scale 0.75: the last column and row overhang the eye.
  const Map scaled = build_map(key_at(preset(2), 0.5f, 0.5f, 1296, 1416));
  EXPECT_EQ(scaled.width, 41u);
  EXPECT_EQ(scaled.height, 45u);
}

TEST(Foveation, OffShadesEverythingFully) {
  const Map map = build_map(key_at(preset(0), 0.2f, 0.7f));
  EXPECT_TRUE(std::all_of(map.rg8.begin(), map.rg8.end(), [](uint8_t value) { return value == kFullDensity; }));
}

TEST(Foveation, RingsSitAroundTheGazeTexel) {
  for (const auto [u, v] : {std::pair{0.5f, 0.5f}, std::pair{0.2f, 0.3f}, std::pair{0.85f, 0.9f}}) {
    const MapKey key = key_at(preset(3), u, v);
    const Map map = build_map(key);
    // The gaze texel and its neighbours are full; the far corner of the image is 4x4.
    EXPECT_EQ(at(map, key.centre.x, key.centre.y), (Density{}));
    const uint32_t farX = u < 0.5f ? map.width - 1 : 0;
    const uint32_t farY = v < 0.5f ? map.height - 1 : 0;
    EXPECT_EQ(at(map, farX, farY), rate_density(4));
    // The full-rate texels' centroid is the gaze texel.
    double sx = 0.0;
    double sy = 0.0;
    uint32_t count = 0;
    for (uint32_t y = 0; y < map.height; ++y) {
      for (uint32_t x = 0; x < map.width; ++x) {
        if (at(map, x, y) == Density{}) {
          sx += x;
          sy += y;
          ++count;
        }
      }
    }
    ASSERT_GT(count, 0u);
    EXPECT_NEAR(sx / count, key.centre.x, 1.0);
    EXPECT_NEAR(sy / count, key.centre.y, 1.0);
  }
}

TEST(Foveation, RadiiAreHalfTheImagesSides) {
  // Medium: full within 40 % of half the image's width across, 1/4 to 70 %, 1/16 beyond.
  const MapKey key = key_at(preset(2), 0.5f, 0.5f);
  const Map map = build_map(key);
  const auto across = [&](float fraction) {
    const float px = (0.5f + fraction * 0.5f) * kWidth;
    return at(map, static_cast<uint32_t>(px / kTexel), key.centre.y);
  };
  EXPECT_EQ(across(0.30f), (Density{}));
  EXPECT_EQ(across(0.55f), rate_density(2));
  EXPECT_EQ(across(0.90f), rate_density(4));
}

TEST(Foveation, DensityNeverRisesAwayFromTheGaze) {
  for (uint32_t level = 1; level < kLevelCount; ++level) {
    const MapKey key = key_at(preset(level), 0.35f, 0.6f);
    const Map map = build_map(key);
    std::vector<std::pair<float, int>> texels;
    for (uint32_t y = 0; y < map.height; ++y) {
      for (uint32_t x = 0; x < map.width; ++x) {
        const float dx = (static_cast<float>(x) - key.centre.x) * kTexel * 2.0f / kWidth;
        const float dy = (static_cast<float>(y) - key.centre.y) * kTexel * 2.0f / kHeight;
        const Density d = at(map, x, y);
        texels.emplace_back(std::sqrt(dx * dx + dy * dy), d.x * d.y);
      }
    }
    std::sort(texels.begin(), texels.end());
    for (size_t i = 1; i < texels.size(); ++i) {
      EXPECT_LE(texels[i].second, texels[i - 1].second) << "level " << level;
    }
  }
}

TEST(Foveation, GazeLandsInTheEyeImage) {
  const EyeFov fov = left_eye();
  float u = 0.f;
  float v = 0.f;
  // Straight ahead lands off the image centre, towards the nose (the wider side is outside).
  ASSERT_TRUE(gaze_uv(fov, 0.f, 0.f, u, v));
  EXPECT_NEAR(u, -fov.tanLeft / (fov.tanRight - fov.tanLeft), 1e-6f);
  EXPECT_GT(u, 0.5f);
  EXPECT_NEAR(v, fov.tanUp / (fov.tanUp - fov.tanDown), 1e-6f);
  // Looking up moves the point up the image (v is down), looking left moves it left.
  float u2 = 0.f;
  float v2 = 0.f;
  ASSERT_TRUE(gaze_uv(fov, -0.3f, 0.3f, u2, v2));
  EXPECT_LT(u2, u);
  EXPECT_LT(v2, v);
  // The corners of the field of view are the image's corners.
  ASSERT_TRUE(gaze_uv(fov, fov.tanLeft, fov.tanUp, u2, v2));
  EXPECT_NEAR(u2, 0.f, 1e-6f);
  EXPECT_NEAR(v2, 0.f, 1e-6f);
  EXPECT_FALSE(gaze_uv(fov, NAN, 0.f, u2, v2));
  EXPECT_FALSE(gaze_uv(EyeFov{.tanLeft = 1.f, .tanRight = 1.f}, 0.f, 0.f, u2, v2));
}

TEST(Foveation, CentreIsTheWholeTexel) {
  // Moves inside one texel are no change; crossing into the next one is.
  const Centre a = centre_texel(0.5f, 0.5f, kWidth, kHeight, kTexel);
  EXPECT_EQ(a, (Centre{27, 29}));
  EXPECT_EQ(centre_texel(0.5f + 10.f / kWidth, 0.5f, kWidth, kHeight, kTexel), a);
  EXPECT_EQ(centre_texel(0.5f + 33.f / kWidth, 0.5f, kWidth, kHeight, kTexel), (Centre{28, 29}));
  // Past the edges: kept up to half an image out.
  EXPECT_EQ(centre_texel(-3.f, 9.f, kWidth, kHeight, kTexel), (Centre{-27, 88}));
}

TEST(Foveation, ReadsTheFieldOfViewBackFromTheEyeProjection) {
  const EyeFov fov = left_eye();
  std::array<float, 16> projection{};
  // openxr_integration.cpp's ProjectionFromFov.
  projection[0] = 2.0f / (fov.tanRight - fov.tanLeft);
  projection[2] = (fov.tanRight + fov.tanLeft) / (fov.tanRight - fov.tanLeft);
  projection[5] = 2.0f / (fov.tanUp - fov.tanDown);
  projection[6] = (fov.tanUp + fov.tanDown) / (fov.tanUp - fov.tanDown);
  const EyeFov read = fov_from_projection(projection.data());
  EXPECT_NEAR(read.tanLeft, fov.tanLeft, 1e-5f);
  EXPECT_NEAR(read.tanRight, fov.tanRight, 1e-5f);
  EXPECT_NEAR(read.tanDown, fov.tanDown, 1e-5f);
  EXPECT_NEAR(read.tanUp, fov.tanUp, 1e-5f);
  const std::array<float, 16> empty{};
  const EyeFov fallback = fov_from_projection(empty.data());
  EXPECT_EQ(fallback.tanLeft, -1.0f);
  EXPECT_EQ(fallback.tanUp, 1.0f);
}

// The Frame's left eye as SteamVR reported it in the 2026-12-02 crash session (degrees left, right, up,
// down: -59.08 50.39 49.47 -60.00): far more room below than above, so straight ahead is well above
// the image's middle row.
EyeFov frame_left_eye() {
  return EyeFov{.tanLeft = std::tan(-59.08f * kDegrees),
                .tanRight = std::tan(50.39f * kDegrees),
                .tanDown = std::tan(-60.00f * kDegrees),
                .tanUp = std::tan(49.47f * kDegrees)};
}

// Looking up moves the rings up the image (row 0 is the top, as the eye's projection rasterises it:
// tanUp lands on NDC +1, which WebGPU puts on framebuffer row 0), looking down moves them down.
TEST(Foveation, LookingUpPutsTheRingsHigherOnTheFramesEye) {
  const EyeFov fov = frame_left_eye();
  const uint32_t eye = 1728;
  float u = 0.f, v = 0.f;
  ASSERT_TRUE(gaze_uv(fov, 0.f, 0.f, u, v));
  const int ahead = centre_texel(u, v, eye, eye, kTexel).y;
  EXPECT_EQ(ahead, 21); // tanUp / (tanUp - tanDown) = 0.403 of 54 rows
  ASSERT_TRUE(gaze_uv(fov, 0.f, std::tan(20.f * kDegrees), u, v));
  const int up = centre_texel(u, v, eye, eye, kTexel).y;
  ASSERT_TRUE(gaze_uv(fov, 0.f, std::tan(-20.f * kDegrees), u, v));
  const int down = centre_texel(u, v, eye, eye, kTexel).y;
  EXPECT_LT(up, ahead);
  EXPECT_GT(down, ahead);
  EXPECT_EQ(up, 14);
  EXPECT_EQ(down, 28);
  // The headset log's pairing: rows 23 to 27 of 54 are gazes 4 to 16 degrees below straight ahead
  // (vertical tangents -0.07 to -0.30), which is what the logged tangents (-0.04 to -0.53) said.
  ASSERT_TRUE(gaze_uv(fov, 0.f, -0.07f, u, v));
  EXPECT_EQ(centre_texel(u, v, eye, eye, kTexel).y, 23);
  ASSERT_TRUE(gaze_uv(fov, 0.f, -0.30f, u, v));
  EXPECT_EQ(centre_texel(u, v, eye, eye, kTexel).y, 27);
  // And right is right.
  ASSERT_TRUE(gaze_uv(fov, std::tan(20.f * kDegrees), 0.f, u, v));
  const int right = centre_texel(u, v, eye, eye, kTexel).x;
  ASSERT_TRUE(gaze_uv(fov, 0.f, 0.f, u, v));
  EXPECT_GT(right, centre_texel(u, v, eye, eye, kTexel).x);
}

// Turnip's reading of a map (tu_fragment_density_map_sample, tu_calc_frag_area): one sample per bin at
// the bin's centre minus the offset, texels of 2^clamp(log2ceil(framebuffer / map), 5, 10) pixels,
// clamped to the map's edge.
Density turnip_sample(const Map& map, uint32_t fbWidth, uint32_t fbHeight, int32_t x, int32_t y, Offset offset) {
  const auto shift = [](uint32_t fb, uint32_t texels) {
    const uint32_t ratio = std::max(fb / std::max(texels, 1u), 1u);
    uint32_t log = 0;
    while ((1u << log) < ratio) ++log;
    return std::clamp(log, 5u, 10u);
  };
  const int32_t i = std::clamp((x - offset.x) >> shift(fbWidth, map.width), 0, int32_t(map.width) - 1);
  const int32_t j = std::clamp((y - offset.y) >> shift(fbHeight, map.height), 0, int32_t(map.height) - 1);
  return at(map, uint32_t(i), uint32_t(j));
}

TEST(FoveationOffset, MapIsTwiceTheEyeWithItsRingsInTheMiddle) {
  const MapKey key{.width = kWidth, .height = kHeight, .texel = kTexel, .params = preset(3), .offset = true};
  const Map map = build_map(key);
  EXPECT_EQ(map.width, 2 * map_size(kWidth, kTexel));
  EXPECT_EQ(map.height, 2 * map_size(kHeight, kTexel));
  // Full rate round the middle, the outer rate at the edges.
  EXPECT_EQ(at(map, map.width / 2, map.height / 2), Density{});
  EXPECT_EQ(at(map, map.width / 2 - 1, map.height / 2 - 1), Density{});
  EXPECT_EQ(at(map, 0, 0), rate_density(4));
  EXPECT_EQ(at(map, map.width - 1, map.height - 1), rate_density(4));
  // Turnip still reads it at 32 pixels a texel, not at the 16 that would fit the eye.
  EXPECT_EQ(kWidth / map.width, 16u);
}

// For gazes all over the eye and past its edges, the pixel under the gaze is shaded fully and a pixel
// beyond the middle ring coarsely, as the per-gaze maps do, and offsets are multiples of 8.
TEST(FoveationOffset, MovedMapPutsFullRateUnderTheGaze) {
  const Params params = preset(3);
  const MapKey key{.width = kWidth, .height = kHeight, .texel = kTexel, .params = params, .offset = true};
  const Map map = build_map(key);
  for (const float u : {-0.4f, 0.0f, 0.13f, 0.5f, 0.77f, 1.0f, 1.4f}) {
    for (const float v : {-0.4f, 0.0f, 0.31f, 0.5f, 0.9f, 1.0f, 1.4f}) {
      const Offset offset = offset_for(u, v, kWidth, kHeight, kTexel, 8, 8);
      EXPECT_EQ(offset.x % 8, 0);
      EXPECT_EQ(offset.y % 8, 0);
      const int32_t gx = static_cast<int32_t>(std::lround(u * kWidth));
      const int32_t gy = static_cast<int32_t>(std::lround(v * kHeight));
      // Under the gaze (when it is on the eye): full rate.
      if (gx >= 0 && gx < int32_t(kWidth) && gy >= 0 && gy < int32_t(kHeight)) {
        EXPECT_EQ(turnip_sample(map, kWidth, kHeight, gx, gy, offset), Density{}) << u << "," << v;
      }
      // Every pixel of the eye: the density the per-gaze map gives it, give or take one texel at a
      // ring's edge (the moved map's rings are not snapped to the eye's texel grid).
      const Map reference = build_map(key_at(params, u, v));
      int differ = 0;
      for (uint32_t y = 16; y < kHeight; y += 32) {
        for (uint32_t x = 16; x < kWidth; x += 32) {
          const Density moved = turnip_sample(map, kWidth, kHeight, int32_t(x), int32_t(y), offset);
          if (!(moved == at(reference, x / kTexel, y / kTexel))) ++differ;
        }
      }
      // Ring boundaries only: a few percent of the eye's texels.
      EXPECT_LT(differ, int(map_size(kWidth, kTexel) * map_size(kHeight, kTexel) / 12)) << u << "," << v;
    }
  }
}

TEST(FoveationOffset, OffsetFollowsTheGazePixelBySmallSteps) {
  // A gaze moving 3 pixels at a time moves the map by 8-pixel steps, never by a 32-pixel texel.
  Offset previous = offset_for(0.5f, 0.5f, kWidth, kHeight, kTexel, 8, 8);
  for (int step = 1; step < 100; ++step) {
    const float u = 0.5f + 3.f * step / kWidth;
    const Offset now = offset_for(u, 0.5f, kWidth, kHeight, kTexel, 8, 8);
    EXPECT_LE(std::abs(now.x - previous.x), 8);
    EXPECT_EQ(now.y, previous.y);
    previous = now;
  }
  // Straight down the middle of a 1728 eye: the gaze pixel 864 minus the map's middle 1728.
  EXPECT_EQ(offset_for(0.5f, 0.5f, 1728, 1728, kTexel, 8, 8), (Offset{-864, -864}));
}

TEST(FoveationOffset, OneMapPerTargetAndRings) {
  const MapKey a{.width = kWidth, .height = kHeight, .texel = kTexel, .params = preset(3), .offset = true};
  MapKey b = a;
  b.params = preset(2);
  EXPECT_FALSE(a == b);
  EXPECT_TRUE(a.same_target(b));
  // A per-gaze map of the same eye is another target: never bound in its place.
  EXPECT_FALSE(a.same_target(key_at(preset(3), 0.5f, 0.5f)));
}

// A device stand-in: maps become ready `latency` polls after they were made.
struct FakeMaps {
  int latency = 1;
  uint64_t next = 1;
  std::vector<std::pair<uint64_t, int>> live; // map, polls left
  std::vector<uint64_t> released;
  std::vector<MapKey> built;
  bool fail = false;

  uint64_t create(const MapKey& key) {
    if (fail) return 0;
    built.push_back(key);
    live.emplace_back(next, latency);
    return next++;
  }
  bool ready(uint64_t map) {
    for (auto& [id, left] : live) {
      if (id == map) {
        if (left > 0) --left;
        return left == 0;
      }
    }
    return false;
  }
  void release(uint64_t map) {
    released.push_back(map);
    std::erase_if(live, [map](const auto& entry) { return entry.first == map; });
  }
  bool alive(uint64_t map) const {
    return std::any_of(live.begin(), live.end(), [map](const auto& entry) { return entry.first == map; });
  }
};

using Clock = MapCache::Clock;

TEST(FoveationCache, NewTexelWaitsForItsMapThenReusesIt) {
  FakeMaps maps;
  MapCache cache;
  auto t = Clock::time_point{} + std::chrono::seconds(1);
  const MapKey a = key_at(preset(2), 0.5f, 0.5f);
  const MapKey b = key_at(preset(2), 0.2f, 0.5f);
  // The first map: nothing to show until it is ready (full rate).
  EXPECT_EQ(cache.select(a, t, maps), 0u);
  t += std::chrono::milliseconds(11);
  const uint64_t mapA = cache.select(a, t, maps);
  EXPECT_NE(mapA, 0u);
  // A new texel: the old map stays bound until the new one is ready.
  EXPECT_EQ(cache.select(b, t, maps), mapA);
  t += std::chrono::milliseconds(11);
  const uint64_t mapB = cache.select(b, t, maps);
  EXPECT_NE(mapB, mapA);
  // Back to the first texel: no new map, rebound at once.
  EXPECT_EQ(cache.select(a, t, maps), mapA);
  EXPECT_EQ(cache.select(b, t, maps), mapB);
  EXPECT_EQ(maps.built.size(), 2u);
  const auto& s = cache.stats();
  EXPECT_EQ(s.created, 2u);
  EXPECT_EQ(s.reused, 2u);
  EXPECT_EQ(s.readyCount, 2u);
  EXPECT_NEAR(s.readyMaxMs, 11.0, 0.01);
}

TEST(FoveationCache, OneUploadInFlight) {
  FakeMaps maps;
  maps.latency = 10;
  MapCache cache;
  const auto t = Clock::time_point{};
  // A saccade across five texels while the first map uploads: only the first is made.
  for (float u : {0.1f, 0.3f, 0.5f, 0.7f, 0.9f}) {
    cache.select(key_at(preset(2), u, 0.5f), t, maps);
  }
  EXPECT_EQ(maps.built.size(), 1u);
  EXPECT_TRUE(cache.uploading());
}

TEST(FoveationCache, BoundedAndNeverEvictsTheBoundMap) {
  FakeMaps maps;
  maps.latency = 0;
  MapCache cache(8);
  auto t = Clock::time_point{};
  const MapKey home = key_at(preset(2), 0.5f, 0.5f);
  cache.select(home, t, maps);
  const uint64_t bound = cache.select(home, t, maps);
  ASSERT_NE(bound, 0u);
  // Look across 40 other texels, each for one frame: their maps are made and evicted, never the bound one.
  std::set<uint64_t> seen;
  for (int i = 0; i < 40; ++i) {
    const MapKey other = key_at(preset(2), 0.02f + 0.024f * i, 0.1f);
    seen.insert(cache.select(other, t, maps));
    EXPECT_LE(cache.size(), 8u);
    EXPECT_TRUE(maps.alive(cache.current()));
  }
  EXPECT_EQ(cache.stats().evicted + cache.size(), cache.stats().created);
  // Everything released is no longer alive, and the cache holds only live maps.
  for (uint64_t map : maps.released) EXPECT_FALSE(maps.alive(map));
  EXPECT_EQ(maps.live.size(), cache.size());
  cache.clear(maps);
  EXPECT_TRUE(maps.live.empty());
  EXPECT_EQ(cache.current(), 0u);
}

TEST(FoveationCache, AnotherTargetSizeIsNotBound) {
  FakeMaps maps;
  maps.latency = 1;
  MapCache cache;
  const auto t = Clock::time_point{};
  const MapKey small = key_at(preset(2), 0.5f, 0.5f, 1296, 1416);
  cache.select(small, t, maps);
  ASSERT_NE(cache.select(small, t, maps), 0u);
  // A bigger eye target: the small map cannot cover it, so full rate until its own map is ready.
  EXPECT_EQ(cache.select(key_at(preset(2), 0.5f, 0.5f), t, maps), 0u);
}

TEST(FoveationCache, ParameterChangeIsANewMap) {
  FakeMaps maps;
  maps.latency = 0;
  MapCache cache;
  const auto t = Clock::time_point{};
  const auto pick = [&](const MapKey& key) {
    cache.select(key, t, maps);
    return cache.select(key, t, maps);
  };
  const uint64_t medium = pick(key_at(preset(2), 0.5f, 0.5f));
  const uint64_t high = pick(key_at(preset(3), 0.5f, 0.5f));
  EXPECT_NE(medium, 0u);
  EXPECT_NE(medium, high);
  EXPECT_EQ(maps.built.back().params, preset(3));
}

TEST(FoveationCache, FailedUploadsDrawAtFullRate) {
  FakeMaps maps;
  maps.fail = true;
  MapCache cache;
  EXPECT_EQ(cache.select(key_at(preset(2), 0.5f, 0.5f), Clock::time_point{}, maps), 0u);
  EXPECT_EQ(cache.stats().failed, 1u);
  EXPECT_EQ(cache.size(), 0u);
}

// The shading rate attachment (VK_KHR_fragment_shading_rate): a rate per 8 x 8 px on the Frame's Turnip
// (its only attachment texel), the eye at 2160 (eye_resolution_scale 1.00) and 1728 (0.80).
constexpr uint32_t kRateTexel = 8;

Rates build_rate_image(const Params& params, const EyeFov& fov, float tanX, float tanY, uint32_t eye) {
  float u = 0.f, v = 0.f;
  EXPECT_TRUE(gaze_uv(fov, tanX, tanY, u, v));
  const MapKey key{.width = eye,
                   .height = eye,
                   .texel = kRateTexel,
                   .params = params,
                   .centre = centre_texel(u, v, eye, eye, kRateTexel)};
  Rates rates;
  build_rates(key, rates);
  return rates;
}

uint8_t rate(const Rates& rates, uint32_t x, uint32_t y) { return rates.bytes[size_t(y) * rates.width + x]; }

// Where the full-rate texels sit: their mean column and row, and how many.
struct FullRate {
  double x = 0, y = 0;
  size_t count = 0;
};
FullRate full_rate(const Rates& rates) {
  FullRate out;
  for (uint32_t y = 0; y < rates.height; ++y) {
    for (uint32_t x = 0; x < rates.width; ++x) {
      if (rate(rates, x, y) == 0) {
        out.x += x;
        out.y += y;
        ++out.count;
      }
    }
  }
  if (out.count > 0) {
    out.x /= double(out.count);
    out.y /= double(out.count);
  }
  return out;
}

TEST(FoveationRates, BytesAreLog2WidthAndHeight) {
  EXPECT_EQ(rate_byte(0), 0);  // 1x1
  EXPECT_EQ(rate_byte(1), 1);  // 1x2
  EXPECT_EQ(rate_byte(2), 5);  // 2x2
  EXPECT_EQ(rate_byte(3), 6);  // 2x4
  EXPECT_EQ(rate_byte(4), 10); // 4x4
  for (uint32_t r = 0; r <= kMaxRateIndex; ++r) {
    // The same fragment as the density map's texel asks for, axis by axis.
    const Density d = rate_density(r);
    EXPECT_EQ(rate_width(rate_byte(r)), d.x == kFullDensity ? 1u : d.x == kHalfDensity ? 2u : 4u) << r;
    EXPECT_EQ(rate_height(rate_byte(r)), d.y == kFullDensity ? 1u : d.y == kHalfDensity ? 2u : 4u) << r;
  }
}

TEST(FoveationRates, ImageCoversTheEyeAtTheRateTexel) {
  Rates rates = build_rate_image(preset(3), frame_left_eye(), 0.f, 0.f, 2160);
  EXPECT_EQ(rates.width, 270u);
  EXPECT_EQ(rates.height, 270u);
  EXPECT_EQ(rates.bytes.size(), 270u * 270u);
  rates = build_rate_image(preset(3), frame_left_eye(), 0.f, 0.f, 1728);
  EXPECT_EQ(rates.width, 216u);
  // An eye that is not a multiple of the texel gets an overhanging last column and row.
  const MapKey odd{.width = 1730, .height = 1890, .texel = kRateTexel, .params = preset(2), .centre = {100, 100}};
  build_rates(odd, rates);
  EXPECT_EQ(rates.width, 217u);
  EXPECT_EQ(rates.height, 237u);
}

TEST(FoveationRates, OffIsFullRateEverywhere) {
  const Rates rates = build_rate_image(preset(0), frame_left_eye(), 0.3f, -0.2f, 2160);
  EXPECT_TRUE(std::all_of(rates.bytes.begin(), rates.bytes.end(), [](uint8_t r) { return r == 0; }));
}

// The point of the attachment: whatever the gaze, its own 8 px texel and the inner ring around it are at
// full rate (a density map gave Turnip one density per 576 x 448 px tile, so the gaze was usually 2x2).
TEST(FoveationRates, GazeIsAlwaysAtFullRate) {
  const EyeFov fov = frame_left_eye();
  for (uint32_t eye : {2160u, 1728u}) {
    for (uint32_t level = 1; level <= 3; ++level) {
      const Params p = preset(level);
      for (float tx = -0.9f; tx <= 0.9f; tx += 0.15f) {
        for (float ty = -0.9f; ty <= 0.9f; ty += 0.15f) {
          float u = 0.f, v = 0.f;
          ASSERT_TRUE(gaze_uv(fov, tx, ty, u, v));
          if (u < 0.f || u >= 1.f || v < 0.f || v >= 1.f) continue;
          const Rates rates = build_rate_image(p, fov, tx, ty, eye);
          const uint32_t gx = uint32_t(u * eye) / kRateTexel, gy = uint32_t(v * eye) / kRateTexel;
          ASSERT_EQ(rate(rates, gx, gy), 0) << eye << " level " << level << " gaze " << tx << "," << ty;
          // The inner ring's radius, less a texel, around it is full rate too.
          const uint32_t reach = (p.innerPct * eye / 200u) / kRateTexel - 1u;
          if (gx + reach < rates.width) EXPECT_EQ(rate(rates, gx + reach, gy), 0);
          if (gx >= reach) EXPECT_EQ(rate(rates, gx - reach, gy), 0);
          if (gy + reach < rates.height) EXPECT_EQ(rate(rates, gx, gy + reach), 0);
          if (gy >= reach) EXPECT_EQ(rate(rates, gx, gy - reach), 0);
        }
      }
    }
  }
}

// High at 2160: full rate out to 20 % of half the eye (216 px), 2x2 out to 45 % (486 px), 4x4 beyond,
// measured across from the gaze texel to within a texel.
TEST(FoveationRates, RingsSitAtThePresetsRadii) {
  const uint32_t eye = 2160;
  const MapKey key{.width = eye, .height = eye, .texel = kRateTexel, .params = preset(3), .centre = {100, 135}};
  Rates rates;
  build_rates(key, rates);
  const float centre = (100 + 0.5f) * kRateTexel;
  uint32_t firstHalf = 0, firstQuarter = 0;
  for (uint32_t x = 100; x < rates.width; ++x) {
    const uint8_t r = rate(rates, x, 135);
    if (r == rate_byte(2) && firstHalf == 0) firstHalf = x;
    if (r == rate_byte(4) && firstQuarter == 0) firstQuarter = x;
  }
  EXPECT_NEAR((firstHalf + 0.5f) * kRateTexel - centre, 0.20f * eye / 2, kRateTexel);
  EXPECT_NEAR((firstQuarter + 0.5f) * kRateTexel - centre, 0.45f * eye / 2, kRateTexel);
  // Low: 1x2 between the rings and 2x2 beyond.
  build_rates(MapKey{.width = eye, .height = eye, .texel = kRateTexel, .params = preset(1), .centre = {135, 135}},
              rates);
  EXPECT_EQ(rate(rates, 135, 135), 0);
  EXPECT_EQ(rate(rates, 135 + 0.70f * eye / 2 / kRateTexel, 135), rate_byte(1));
  EXPECT_EQ(rate(rates, 0, 0), rate_byte(2));
}

TEST(FoveationRates, NeverFinerAwayFromTheGaze) {
  const uint32_t eye = 1728;
  for (uint32_t level = 1; level <= 3; ++level) {
    const MapKey key{.width = eye, .height = eye, .texel = kRateTexel, .params = preset(level), .centre = {60, 90}};
    Rates rates;
    build_rates(key, rates);
    const auto area = [](uint8_t r) { return rate_width(r) * rate_height(r); };
    for (uint32_t x = 61; x < rates.width; ++x) {
      EXPECT_GE(area(rate(rates, x, 90)), area(rate(rates, x - 1, 90))) << level << " " << x;
    }
    for (uint32_t y = 91; y < rates.height; ++y) {
      EXPECT_GE(area(rate(rates, 60, y)), area(rate(rates, 60, y - 1))) << level << " " << y;
    }
  }
}

// Orientation on the Frame's real, asymmetric left eye: straight ahead is well above the middle row, a
// gaze down moves the full-rate area down the image (higher rows), a gaze up moves it up, right is right.
TEST(FoveationRates, FullRateFollowsTheGazeOnTheFramesEye) {
  const EyeFov fov = frame_left_eye();
  for (uint32_t eye : {2160u, 1728u}) {
    const FullRate ahead = full_rate(build_rate_image(preset(3), fov, 0.f, 0.f, eye));
    const FullRate down = full_rate(build_rate_image(preset(3), fov, 0.f, std::tan(-20.f * kDegrees), eye));
    const FullRate up = full_rate(build_rate_image(preset(3), fov, 0.f, std::tan(20.f * kDegrees), eye));
    const FullRate right = full_rate(build_rate_image(preset(3), fov, std::tan(20.f * kDegrees), 0.f, eye));
    const double rows = eye / kRateTexel;
    ASSERT_GT(ahead.count, 0u);
    // tanUp / (tanUp - tanDown) = 0.403 of the rows.
    EXPECT_NEAR(ahead.y / rows, 0.403, 1.5 / rows);
    EXPECT_GT(down.y, ahead.y + 0.1 * rows);
    EXPECT_LT(up.y, ahead.y - 0.1 * rows);
    EXPECT_GT(right.x, ahead.x + 0.1 * rows);
    EXPECT_NEAR(down.x, ahead.x, 1.0);
  }
}

} // namespace
} // namespace aurora::gfx::foveation
