#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

// Fragment density maps for foveated eye rendering, through the ABI of a Dawn built with Aurora's
// patches (include/aurora/dawn_fdm_abi.h: frame/build-dawn.sh, android/Build-QuestDawn.ps1). Against
// any other Dawn the maps are simply unavailable.
namespace aurora::webgpu::fdm {

// Before the device is requested: whether to ask Dawn for VK_EXT_fragment_density_map.
void request(bool wanted) noexcept;
// Once the device exists: reads what Dawn enabled, and logs it.
void device_created() noexcept;
bool available() noexcept;
// Framebuffer pixels per density map texel, in each direction.
uint32_t texel_size() noexcept;
// VK_EXT_fragment_density_map_offset is on: a bound map moves per render pass (bind_offset), in
// multiples of the granularity. Asked for with the maps unless KARTFRAME_FDM_OFFSET=0
// (debug.wiicompiled.fdm_offset on Android, off by default there).
bool offsets_available() noexcept;
uint32_t offset_granularity_x() noexcept;
uint32_t offset_granularity_y() noexcept;

// An immutable RG8 map of `width` by `height` texels, or 0. Usable once map_ready.
uint64_t create_map(uint32_t width, uint32_t height, const uint8_t* rg8) noexcept;
bool map_ready(uint64_t map) noexcept;
void release_map(uint64_t map) noexcept;
// Render passes whose first color attachment is `view` get `map` while it is ready; 0 unbinds.
bool bind(const wgpu::TextureView& view, uint64_t map) noexcept;
// Binds `map` and moves it by (x, y) pixels (multiples of the granularity) in the passes recorded from
// now on: framebuffer pixel p reads the map at p - offset.
bool bind_offset(const wgpu::TextureView& view, uint64_t map, int32_t x, int32_t y) noexcept;

// While one lives, render attachments made on this thread can take a moved map (every attachment of
// such a pass needs the flag; Turnip also sizes the depth buffer's LRZ for it).
class OffsetImages {
public:
  explicit OffsetImages(bool enable) noexcept;
  ~OffsetImages();
  OffsetImages(const OffsetImages&) = delete;
  OffsetImages& operator=(const OffsetImages&) = delete;

private:
  bool enabled_ = false;
};

} // namespace aurora::webgpu::fdm
