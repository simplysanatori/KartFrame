#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

// A fragment shading rate attachment for foveated eye rendering (VK_KHR_fragment_shading_rate), through
// the ABI of a Dawn built with Aurora's patches (include/aurora/dawn_fdm_abi.h, ABI 3). The way to
// foveate wherever the device has it: a rate per small texel (8 x 8 px on the Frame's Turnip), in tiled
// and direct rendering alike, where a fragment density map gets one density per GMEM tile (fdm.hpp).
// Against any other Dawn it is simply unavailable.
namespace aurora::webgpu::vrs {

// Before the device is requested: whether to ask Dawn for the attachment. When the device takes it the
// density maps stay off (Vulkan allows one of the two).
void request(bool wanted) noexcept;
// Once the device exists: reads what Dawn enabled, and logs it.
void device_created() noexcept;
bool available() noexcept;
// Framebuffer pixels per rate texel, in each direction.
uint32_t texel_size() noexcept;
// Render passes whose first color attachment is `view` take these rates (`width` by `height` texels, a
// byte each, gfx/foveation.hpp build_rates), written in the command stream ahead of the next submit.
bool set_rates(const wgpu::TextureView& view, uint32_t width, uint32_t height, const uint8_t* rates) noexcept;
// Unbinds `view` and frees its rate image.
void clear(const wgpu::TextureView& view) noexcept;
// Since the device was made: rate uploads, and render passes that got a rate attachment.
struct Stats {
  uint64_t uploads = 0;
  uint64_t passes = 0;
};
Stats stats() noexcept;

} // namespace aurora::webgpu::vrs
