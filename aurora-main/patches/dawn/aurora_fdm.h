// Included only by the pinned Dawn source build (apply.py): fragment density maps for Aurora's
// immersive eye render passes. Implemented in aurora_fdm.inc.
#pragma once
#include "dawn/webgpu_cpp.h"
#include "src/dawn/common/vulkan_platform.h"

namespace dawn::native {
class DeviceBase;
class TextureViewBase;
}

namespace dawn::native::vulkan {
class Device;
struct VulkanDeviceInfo;

// Device::CreateDevice keeps VK_EXT_fragment_density_map only when Aurora asked for it and the
// device can attach a map to a dynamic rendering pass over ordinary (non-subsampled) images.
bool AuroraFdmWanted(const VulkanDeviceInfo& info, bool dynamicRendering);
// And VK_EXT_fragment_density_map_offset, only when Aurora asked for that too.
bool AuroraFdmOffsetWanted(const VulkanDeviceInfo& info);
// The density map for a render pass whose first color attachment is `view`, or a null handle.
// Called for every dynamic render pass (with nullptr when there is no first color attachment): it
// also notes the map's offset for AuroraFdmEndRendering.
::VkImageView AuroraFdmViewFor(Device* device, TextureViewBase* view);
// Ends the dynamic render pass with vkCmdEndRendering2EXT and the bound map's offset; false when
// the pass has none (end it as usual).
bool AuroraFdmEndRendering(Device* device, VkCommandBuffer commands);
// VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_EXT for the render attachments Aurora asked for.
VkImageCreateFlags AuroraFdmImageCreateFlags(const DeviceBase* device, wgpu::TextureUsage usage);
// Buffer::MapMemoryAndPerformOperation, before vkUnmapMemory: counted in test mode when the memory
// backs a live map.
void AuroraFdmNoteUnmap(Device* device, VkDeviceMemory memory);
// Device::DestroyImpl: releases every map while the fenced deleter still runs.
void AuroraFdmDestroy(Device* device);
}  // namespace dawn::native::vulkan
