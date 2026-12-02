// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
// Versioned C ABI for the foveation the patched Dawn puts on Aurora's immersive eye render passes:
// fragment density maps (VK_EXT_fragment_density_map through dynamic rendering, see
// patches/dawn/aurora_fdm.inc) or, since ABI 3, a fragment shading rate attachment
// (VK_KHR_fragment_shading_rate, patches/dawn/aurora_vrs.inc). A device gets one of the two, never
// both. The Quest build links that Dawn statically and AuroraDawnProvider.cmake defines
// AURORA_DAWN_FDM_ABI when the package carries it. Devices and texture views are WGPUDevice and
// WGPUTextureView handles.
#define AURORA_DAWN_FDM_ABI 3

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

// Fragment shading rate attachment (ABI 3).
typedef struct {
  // VK_KHR_fragment_shading_rate is enabled with pipeline and attachment rates (and the density maps
  // are then off).
  uint32_t enabled;
  // The framebuffer pixels one rate texel covers (the device's smallest: 8 x 8 on Turnip).
  uint32_t texelWidth;
  uint32_t texelHeight;
  // The largest fragment the device shades as one (4 x 4 on Turnip).
  uint32_t maxFragmentWidth;
  uint32_t maxFragmentHeight;
} AuroraDawnVrsCaps;
// Asks the next Vulkan device Dawn creates for a fragment shading rate attachment, ahead of the density
// maps: when the device can take it on a dynamic rendering pass the maps stay off. Call it before
// requesting the device.
AURORA_DAWN_FDM_API void AuroraDawnVrsRequest(int enable);
// Returns caps->enabled.
AURORA_DAWN_FDM_API int AuroraDawnVrsQuery(void* device, AuroraDawnVrsCaps* caps);
// Every render pass whose first color attachment is `view` gets these rates: `width` by `height` texels
// (reaching the whole view at the texel size), one byte each in packed rows, log2(fragment width) << 2 |
// log2(fragment height) (0 = 1x1, 5 = 2x2, 10 = 4x4). The view's rate image is made on first use (and
// again when its size changes); the bytes reach it in the command stream, ahead of the passes of the
// queue's next submit, with no submit and no CPU wait of their own. rates NULL unbinds and frees the
// image. The binding keeps the view alive until it is unbound. Returns 0 on failure (no device support,
// too small).
AURORA_DAWN_FDM_API int AuroraDawnVrsSetRates(void* device, void* view, uint32_t width, uint32_t height,
                                              const uint8_t* rates);
typedef struct {
  // Rate uploads recorded, render passes that got a rate attachment, views bound now.
  uint64_t uploads;
  uint64_t passes;
  uint32_t images;
} AuroraDawnVrsStats;
AURORA_DAWN_FDM_API void AuroraDawnVrsStatsGet(void* device, AuroraDawnVrsStats* stats);
#ifdef __cplusplus
}
#endif
