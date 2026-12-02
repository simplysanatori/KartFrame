#include "vrs.hpp"

#include "../internal.hpp"
#include "gpu.hpp"

// AURORA_DAWN_FDM carries the ABI version of the Dawn package's patches (AuroraDawnProvider.cmake); the
// shading rate attachment came with ABI 3 (fdm.cpp checks that it matches the header).
#if defined(AURORA_DAWN_FDM) && AURORA_DAWN_FDM >= 3
#include <aurora/dawn_fdm_abi.h>
#define AURORA_VRS_SUPPORTED 1
#endif

namespace aurora::webgpu::vrs {
namespace {
Module Log("aurora::webgpu::vrs");

bool g_requested = false;
bool g_available = false;
uint32_t g_texelSize = 0;
} // namespace

void request(bool wanted) noexcept {
  g_requested = wanted;
#ifdef AURORA_VRS_SUPPORTED
  AuroraDawnVrsRequest(wanted ? 1 : 0);
#endif
}

void device_created() noexcept {
  g_available = false;
  g_texelSize = 0;
#ifdef AURORA_VRS_SUPPORTED
  AuroraDawnVrsCaps caps{};
  if (AuroraDawnVrsQuery(g_device.Get(), &caps) != 0 && caps.texelWidth > 0 && caps.texelWidth == caps.texelHeight) {
    g_available = true;
    g_texelSize = caps.texelWidth;
    Log.info("Shading rate attachment: enabled, {}x{} pixels per rate texel, fragments up to {}x{}; the fragment "
             "density maps stay off",
             caps.texelWidth, caps.texelHeight, caps.maxFragmentWidth, caps.maxFragmentHeight);
  } else if (g_requested) {
    Log.info("Shading rate attachment: unavailable (the device lacks VK_KHR_fragment_shading_rate with attachment "
             "rates on dynamic rendering{})",
             caps.enabled != 0 ? ", or its rate texel is not square" : "");
  }
#else
  if (g_requested) {
    Log.info("Shading rate attachment: unavailable; this build links a Dawn without Aurora's ABI 3 patches");
  }
#endif
}

bool available() noexcept { return g_available; }

uint32_t texel_size() noexcept { return g_texelSize; }

bool set_rates(const wgpu::TextureView& view, uint32_t width, uint32_t height, const uint8_t* rates) noexcept {
#ifdef AURORA_VRS_SUPPORTED
  if (g_available && view && rates != nullptr) {
    return AuroraDawnVrsSetRates(g_device.Get(), view.Get(), width, height, rates) != 0;
  }
#endif
  (void)view;
  (void)width;
  (void)height;
  (void)rates;
  return false;
}

void clear(const wgpu::TextureView& view) noexcept {
#ifdef AURORA_VRS_SUPPORTED
  if (g_available && view) {
    AuroraDawnVrsSetRates(g_device.Get(), view.Get(), 0, 0, nullptr);
  }
#endif
  (void)view;
}

Stats stats() noexcept {
  Stats out;
#ifdef AURORA_VRS_SUPPORTED
  if (g_available) {
    AuroraDawnVrsStats s{};
    AuroraDawnVrsStatsGet(g_device.Get(), &s);
    out.uploads = s.uploads;
    out.passes = s.passes;
  }
#endif
  return out;
}

} // namespace aurora::webgpu::vrs
