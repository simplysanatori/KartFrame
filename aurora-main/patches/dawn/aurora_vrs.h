// Included only by the pinned Dawn source build (apply.py): a fragment shading rate attachment
// (VK_KHR_fragment_shading_rate) for Aurora's immersive eye render passes. Implemented in
// aurora_vrs.inc.
#pragma once
#include "src/dawn/common/vulkan_platform.h"

namespace dawn::native {
class TextureViewBase;
}

namespace dawn::native::vulkan {
class Device;
struct VulkanDeviceInfo;

// Device::CreateDevice keeps VK_KHR_fragment_shading_rate only when Aurora asked for it and the device
// can take both the pipeline's rate and a rate attachment on a dynamic rendering pass. It then leaves
// the fragment density maps off: Vulkan forbids both on one device.
bool AuroraVrsWanted(const VulkanDeviceInfo& info, bool dynamicRendering);
// The rate attachment for a dynamic render pass whose first color attachment is `view`, or a null
// handle; `texelSize` gets the pixels one rate texel covers.
::VkImageView AuroraVrsViewFor(Device* device, TextureViewBase* view, VkExtent2D* texelSize);
// Device::DestroyImpl: releases every rate image while the fenced deleter still runs.
void AuroraVrsDestroy(Device* device);
}  // namespace dawn::native::vulkan
