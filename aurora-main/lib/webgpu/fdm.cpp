#include "fdm.hpp"

#include "../internal.hpp"
#include "gpu.hpp"
#include "vrs.hpp"
#include "../android_debug.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <string>

// AURORA_DAWN_FDM carries the ABI version of the Dawn package's patches (AuroraDawnProvider.cmake): the
// Quest's (android/Build-QuestDawn.ps1) and the Steam Frame's and desktop Linux's (frame/build-dawn.sh).
#if defined(AURORA_DAWN_FDM) && AURORA_DAWN_FDM > 0
#include <aurora/dawn_fdm_abi.h>
static_assert(AURORA_DAWN_FDM == AURORA_DAWN_FDM_ABI,
              "The Dawn package's fragment density map ABI does not match include/aurora/dawn_fdm_abi.h");
#define AURORA_FDM_SUPPORTED 1
#endif

namespace aurora::webgpu::fdm {
namespace {
Module Log("aurora::webgpu::fdm");

bool g_requested = false;
bool g_available = false;
uint32_t g_texelSize = 0;
bool g_offsets = false;
uint32_t g_offsetGranularityX = 0;
uint32_t g_offsetGranularityY = 0;

// KARTFRAME_FDM_OFFSET=0|1 (debug.wiicompiled.fdm_offset on Android): whether to move one map per eye
// with VK_EXT_fragment_density_map_offset instead of uploading a map for each gaze texel. On by
// default on Linux (the Steam Frame's Turnip has it), off on Android until a Quest has run it.
bool offset_wanted() noexcept {
#if defined(__ANDROID__)
  return android_debug::property_int("debug.wiicompiled.fdm_offset", 0) == 1;
#else
  const char* env = std::getenv("KARTFRAME_FDM_OFFSET");
  return env == nullptr || env[0] != '0';
#endif
}

// Meta's own maps use 32: rings smooth enough, in a map of a few hundred texels.
constexpr uint32_t kPreferredTexelSize = 32;
} // namespace

void request(bool wanted) noexcept {
  g_requested = wanted;
#ifdef AURORA_FDM_SUPPORTED
  AuroraDawnFdmRequest(wanted ? 1 : 0);
  AuroraDawnFdmRequestOffset(wanted && offset_wanted() ? 1 : 0);
#endif
}

void device_created() noexcept {
  g_available = false;
  g_texelSize = 0;
  g_offsets = false;
  g_offsetGranularityX = g_offsetGranularityY = 0;
#ifdef AURORA_FDM_SUPPORTED
  AuroraDawnFdmCaps caps{};
  if (AuroraDawnFdmQuery(g_device.Get(), &caps) != 0) {
    // Density texels cover a power-of-two area within the device's range in each direction.
    const uint32_t smallest = std::max({caps.minTexelWidth, caps.minTexelHeight, 1u});
    const uint32_t largest = std::max(std::min(caps.maxTexelWidth, caps.maxTexelHeight), smallest);
    g_texelSize = std::bit_ceil(std::clamp(kPreferredTexelSize, smallest, largest));
    g_available = true;
    g_offsets = caps.offsetEnabled != 0 && caps.offsetGranularityWidth > 0 && caps.offsetGranularityHeight > 0;
    if (g_offsets) {
      g_offsetGranularityX = caps.offsetGranularityWidth;
      g_offsetGranularityY = caps.offsetGranularityHeight;
    }
    Log.info("Fragment density maps: enabled, {}x{} to {}x{} pixels per texel, using {}; {}", caps.minTexelWidth,
             caps.minTexelHeight, caps.maxTexelWidth, caps.maxTexelHeight, g_texelSize,
             g_offsets ? fmt::format("offsets on (one map per eye, moved in steps of {}x{} pixels)",
                                     g_offsetGranularityX, g_offsetGranularityY)
             : g_requested && offset_wanted() ? std::string("offsets unavailable (a map per gaze texel)")
                                              : std::string("offsets off (a map per gaze texel)"));
  } else if (g_requested && vrs::available()) {
    Log.info("Fragment density maps: off, the device foveates with its shading rate attachment");
  } else if (g_requested) {
    Log.warn("Fragment density maps: unavailable; the device lacks VK_EXT_fragment_density_map for "
             "non-subsampled images, or Dawn does not render through dynamic rendering");
  }
#else
  if (g_requested) {
    Log.warn("Fragment density maps: unavailable; this build links a Dawn without Aurora's patches "
             "(frame/build-dawn.sh, android/Build-QuestDawn.ps1)");
  }
#endif
}

bool available() noexcept { return g_available; }

bool offsets_available() noexcept { return g_available && g_offsets; }
uint32_t offset_granularity_x() noexcept { return g_offsetGranularityX; }
uint32_t offset_granularity_y() noexcept { return g_offsetGranularityY; }

uint32_t texel_size() noexcept { return g_texelSize; }

uint64_t create_map(uint32_t width, uint32_t height, const uint8_t* rg8) noexcept {
#ifdef AURORA_FDM_SUPPORTED
  if (g_available) {
    return AuroraDawnFdmCreateMap(g_device.Get(), width, height, rg8);
  }
#endif
  (void)width;
  (void)height;
  (void)rg8;
  return 0;
}

bool map_ready(uint64_t map) noexcept {
#ifdef AURORA_FDM_SUPPORTED
  if (g_available && map != 0) {
    return AuroraDawnFdmMapReady(g_device.Get(), map) != 0;
  }
#endif
  (void)map;
  return false;
}

void release_map(uint64_t map) noexcept {
#ifdef AURORA_FDM_SUPPORTED
  if (g_available && map != 0) {
    AuroraDawnFdmReleaseMap(g_device.Get(), map);
  }
#endif
  (void)map;
}

bool bind(const wgpu::TextureView& view, uint64_t map) noexcept {
#ifdef AURORA_FDM_SUPPORTED
  if (g_available && view) {
    return AuroraDawnFdmBind(g_device.Get(), view.Get(), map) != 0;
  }
#endif
  (void)view;
  (void)map;
  return false;
}

bool bind_offset(const wgpu::TextureView& view, uint64_t map, int32_t x, int32_t y) noexcept {
#ifdef AURORA_FDM_SUPPORTED
  if (g_available && g_offsets && view && map != 0) {
    return AuroraDawnFdmBindOffset(g_device.Get(), view.Get(), map, x, y) != 0;
  }
#endif
  (void)view;
  (void)map;
  (void)x;
  (void)y;
  return false;
}

OffsetImages::OffsetImages(bool enable) noexcept : enabled_(enable && offsets_available()) {
#ifdef AURORA_FDM_SUPPORTED
  if (enabled_) AuroraDawnFdmOffsetImages(1);
#endif
}

OffsetImages::~OffsetImages() {
#ifdef AURORA_FDM_SUPPORTED
  if (enabled_) AuroraDawnFdmOffsetImages(0);
#endif
}

} // namespace aurora::webgpu::fdm
