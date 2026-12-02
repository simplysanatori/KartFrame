// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
// Versioned C ABI for the fragment density maps the patched Dawn attaches to Aurora's immersive
// eye render passes (VK_EXT_fragment_density_map through dynamic rendering, see
// patches/dawn/aurora_fdm.inc). The Quest build links that Dawn statically and
// AuroraDawnProvider.cmake defines AURORA_DAWN_FDM_ABI when the package carries it. Devices and
// texture views are WGPUDevice and WGPUTextureView handles.
#define AURORA_DAWN_FDM_ABI 2

#if defined(AURORA_DAWN_FDM_IMPLEMENTATION)
#define AURORA_DAWN_FDM_API DAWN_NATIVE_EXPORT
#else
#define AURORA_DAWN_FDM_API
#endif

#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  // VK_EXT_fragment_density_map is enabled on the device, for non-subsampled attachments.
  uint32_t enabled;
  // The framebuffer area one density map texel may cover.
  uint32_t minTexelWidth;
  uint32_t minTexelHeight;
  uint32_t maxTexelWidth;
  uint32_t maxTexelHeight;
  // VK_EXT_fragment_density_map_offset is enabled too (asked for with AuroraDawnFdmRequestOffset):
  // a bound map can be moved per render pass by a multiple of the granularity, in pixels.
  uint32_t offsetEnabled;
  uint32_t offsetGranularityWidth;
  uint32_t offsetGranularityHeight;
} AuroraDawnFdmCaps;

AURORA_DAWN_FDM_API uint32_t AuroraDawnFdmVersion(void);
// Asks the next Vulkan device Dawn creates for fragment density maps. They are only enabled when
// that device renders through dynamic rendering and supports non-subsampled attachments. Call it
// before requesting the device.
AURORA_DAWN_FDM_API void AuroraDawnFdmRequest(int enable);
// Also asks for VK_EXT_fragment_density_map_offset, enabled only together with the maps. Call it
// before requesting the device.
AURORA_DAWN_FDM_API void AuroraDawnFdmRequestOffset(int enable);
// Returns caps->enabled.
AURORA_DAWN_FDM_API int AuroraDawnFdmQuery(void* device, AuroraDawnFdmCaps* caps);
// Uploads an immutable RG8 density map, `width` by `height` texels in packed rows, and returns its
// id, or 0 on failure. A map becomes usable once its upload has completed on the GPU: the driver
// reads a non-dynamic map on the CPU when a render pass using it is recorded (Turnip keeps a CPU
// pointer into the map's memory from bind time on, so every map has a memory allocation of its own
// that nothing else maps or unmaps). With offsets enabled the map can be moved (AuroraDawnFdmBindOffset).
AURORA_DAWN_FDM_API uint64_t AuroraDawnFdmCreateMap(void* device, uint32_t width, uint32_t height,
                                                    const uint8_t* rg8);
AURORA_DAWN_FDM_API int AuroraDawnFdmMapReady(void* device, uint64_t map);
// Frees the map once the GPU is done with it, and unbinds it from any view.
AURORA_DAWN_FDM_API void AuroraDawnFdmReleaseMap(void* device, uint64_t map);
// Every render pass whose first color attachment is `view` gets `map` as its fragment density map
// while the map is ready; 0 unbinds. The binding keeps the view alive until it is unbound. Returns 0
// when the map is unknown or too small to cover the view.
AURORA_DAWN_FDM_API int AuroraDawnFdmBind(void* device, void* view, uint64_t map);
// Bind, and move the map by (x, y) pixels in every render pass recorded from now on through `view`
// (the framebuffer pixel p reads the map at p - offset). Multiples of the offset granularity only;
// 0 when offsets are not enabled.
AURORA_DAWN_FDM_API int AuroraDawnFdmBindOffset(void* device, void* view, uint64_t map, int32_t x, int32_t y);
// Textures created on this thread while on get VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_EXT
// when they are render attachments (every attachment of a pass with an offset needs it). No effect
// without offsets.
AURORA_DAWN_FDM_API void AuroraDawnFdmOffsetImages(int enable);

// Tests only. mode 1: maps are made without the extension (any Vulkan device; never attached to a
// pass) so the allocation rules can be checked; mode 2: as 1, but each map is sub-allocated from
// Dawn's shared heaps as before ABI 2 (the negative control). 0 ends it.
AURORA_DAWN_FDM_API void AuroraDawnFdmTestMode(int mode);
typedef struct {
  // Times Dawn unmapped (vkUnmapMemory) a VkDeviceMemory that backs a live map while in test mode:
  // on Turnip each of them leaves the driver's CPU pointer to that map dangling.
  uint64_t unmapsOfMapMemory;
  // Live maps, and how many of them sit in an allocation of their own.
  uint32_t liveMaps;
  uint32_t dedicatedMaps;
} AuroraDawnFdmTestStats;
AURORA_DAWN_FDM_API void AuroraDawnFdmTestStatsGet(void* device, AuroraDawnFdmTestStats* stats);
#ifdef __cplusplus
}
#endif
