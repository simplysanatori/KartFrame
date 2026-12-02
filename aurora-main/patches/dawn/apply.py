"""Apply Aurora's native Dawn patches to the pinned Dawn source tree.

- The versioned native Vulkan ABI (aurora_vulkan_interop.inc): the OpenXR runtime creates Dawn's
  Vulkan instance and device, used by the Windows Vulkan OpenXR binding.
- Fragment density maps (aurora_fdm.inc): VK_EXT_fragment_density_map on Aurora's immersive eye
  render passes, and VK_EXT_fragment_density_map_offset to move a bound map per pass (Quest and
  Steam Frame builds).
- A fragment shading rate attachment (aurora_vrs.inc): VK_KHR_fragment_shading_rate on the same
  passes, preferred over the density maps where the device has it (one or the other per device).

Every edit is anchored on Dawn source text, asserts that the anchor exists, and is skipped when it
is already applied, so the script can run again on a patched tree.
"""
from pathlib import Path
import shutil, sys
root = Path(sys.argv[1]).resolve()
here = Path(__file__).resolve().parent
vulkan = root / "src/dawn/native/vulkan"
include = here.parent.parent / "include/aurora"


def read(path):
    with open(path, encoding="utf-8", newline="") as f:
        return f.read()


def write(path, text):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(text)


def insert(path, anchor, text, after=True):
    """Insert `text` after (or before) the one occurrence of `anchor` unless it is already there."""
    s = read(path)
    if text in s:
        return
    assert s.count(anchor) == 1, f"{path.name}: expected one occurrence of {anchor!r}"
    s = s.replace(anchor, anchor + text if after else text + anchor, 1)
    write(path, s)


for name in ("aurora_vulkan_hooks.h", "aurora_vulkan_interop.inc", "aurora_fdm.h", "aurora_fdm.inc",
             "aurora_vrs.h", "aurora_vrs.inc"):
    shutil.copyfile(here / name, vulkan / name)
shutil.copyfile(include / "dawn_vulkan_abi.h", vulkan / "aurora_dawn_vulkan_abi.h")
shutil.copyfile(include / "dawn_fdm_abi.h", vulkan / "aurora_dawn_fdm_abi.h")

p = vulkan / "VulkanBackend.cpp"
s = p.read_text()
if '#include "aurora_vulkan_interop.inc"' not in s:
    s += '\n#include "aurora_vulkan_interop.inc"\n'
p.write_text(s)
p = root / "src/dawn/common/DynamicLib.cpp"
s = p.read_text()
# LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR requires an absolute filename. Vulkan's
# system loader is also tried by bare name; preserve the restricted default
# search directories for that case instead of failing with ERROR_INVALID_PARAMETER.
old = 'LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;'
new = '''((filename.size() > 2 && filename[1] == ':') || filename.starts_with("\\\\\\\\")
             ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR : 0) | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;'''
if old in s:
    s = s.replace(old, new, 1)
p.write_text(s)
p = vulkan / "VulkanFunctions.cpp"
s = p.read_text()
if '#include "aurora_vulkan_hooks.h"' not in s:
    marker = 'namespace dawn::native::vulkan {'
    assert marker in s
    s = s.replace(marker, '#include "aurora_vulkan_hooks.h"\n\n' + marker, 1)
    for old, new in [
        ('GET_GLOBAL_PROC(CreateInstance);', 'CreateInstance = AuroraCreateInstance(GetInstanceProcAddr);'),
        ('GET_INSTANCE_PROC(CreateDevice);', 'CreateDevice = AuroraCreateDevice(GetInstanceProcAddr, instance);'),
        ('GET_INSTANCE_PROC(EnumeratePhysicalDevices);', 'EnumeratePhysicalDevices = AuroraEnumeratePhysicalDevices(GetInstanceProcAddr, instance);')]:
        assert old in s, old
        s = s.replace(old, old + '\n    ' + new, 1)
p.write_text(s)

# Fragment density maps.
p = vulkan / "VulkanBackend.cpp"
s = read(p)
if '#include "aurora_fdm.inc"' not in s:
    s += '#include "aurora_fdm.inc"\n'
if '#include "aurora_vrs.inc"' not in s:
    s += '#include "aurora_vrs.inc"\n'
write(p, s)

insert(vulkan / "VulkanExtensions.h", "    RasterizationOrderAttachmentAccess,\n",
       "    FragmentDensityMap,\n    FragmentDensityMapOffset,\n    FragmentShadingRate,\n")
insert(vulkan / "VulkanExtensions.cpp",
       '    {DeviceExt::RasterizationOrderAttachmentAccess, "VK_EXT_rasterization_order_attachment_access"},\n',
       '    {DeviceExt::FragmentDensityMap, "VK_EXT_fragment_density_map"},\n'
       '    {DeviceExt::FragmentDensityMapOffset, "VK_EXT_fragment_density_map_offset"},\n'
       '    {DeviceExt::FragmentShadingRate, "VK_KHR_fragment_shading_rate"},\n')
insert(vulkan / "VulkanExtensions.cpp", "            case DeviceExt::EnumCount:\n",
       "            // Aurora only attaches maps to dynamic rendering passes (aurora_fdm.inc).\n"
       "            case DeviceExt::FragmentDensityMap:\n"
       "                hasDependencies = HasDep(DeviceExt::DynamicRendering);\n"
       "                break;\n"
       "            case DeviceExt::FragmentDensityMapOffset:\n"
       "                hasDependencies = HasDep(DeviceExt::FragmentDensityMap);\n"
       "                break;\n"
       "            case DeviceExt::FragmentShadingRate:\n"
       "                hasDependencies = HasDep(DeviceExt::CreateRenderPass2);\n"
       "                break;\n\n",
       after=False)

insert(vulkan / "VulkanInfo.h", "    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extendedDynamicStateFeatures;\n",
       "    VkPhysicalDeviceFragmentDensityMapFeaturesEXT fragmentDensityMapFeatures;\n"
       "    VkPhysicalDeviceFragmentDensityMapOffsetFeaturesEXT fragmentDensityMapOffsetFeatures;\n"
       "    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fragmentShadingRateFeatures;\n")
insert(vulkan / "VulkanInfo.h", "    VkPhysicalDeviceDrmPropertiesEXT drmProperties;\n",
       "    VkPhysicalDeviceFragmentDensityMapPropertiesEXT fragmentDensityMapProperties;\n"
       "    VkPhysicalDeviceFragmentDensityMapOffsetPropertiesEXT fragmentDensityMapOffsetProperties;\n"
       "    VkPhysicalDeviceFragmentShadingRatePropertiesKHR fragmentShadingRateProperties;\n")
insert(vulkan / "VulkanInfo.cpp",
       "    // Use vkGetPhysicalDevice{Features,Properties}2 if required to gather information about\n",
       "    if (info.extensions[DeviceExt::FragmentDensityMap]) {\n"
       "        featuresChain.Add(&info.fragmentDensityMapFeatures,\n"
       "                          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT);\n"
       "        propertiesChain.Add(&info.fragmentDensityMapProperties,\n"
       "                            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_PROPERTIES_EXT);\n"
       "    }\n"
       "    if (info.extensions[DeviceExt::FragmentDensityMapOffset]) {\n"
       "        featuresChain.Add(&info.fragmentDensityMapOffsetFeatures,\n"
       "                          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_FEATURES_EXT);\n"
       "        propertiesChain.Add(&info.fragmentDensityMapOffsetProperties,\n"
       "                            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_OFFSET_PROPERTIES_EXT);\n"
       "    }\n"
       "    if (info.extensions[DeviceExt::FragmentShadingRate]) {\n"
       "        featuresChain.Add(&info.fragmentShadingRateFeatures,\n"
       "                          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR);\n"
       "        propertiesChain.Add(&info.fragmentShadingRateProperties,\n"
       "                            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR);\n"
       "    }\n\n",
       after=False)

insert(vulkan / "DeviceVk.cpp", '#include "src/dawn/native/vulkan/DeviceVk.h"\n',
       '#include "aurora_fdm.h"\n#include "aurora_vrs.h"\n')
insert(vulkan / "DeviceVk.cpp", "    usedKnobs.extensions = mDeviceInfo.extensions;\n",
       "    // Aurora: a shading rate attachment or else fragment density maps for its immersive eye\n"
       "    // passes, only on request (aurora_vrs.inc, aurora_fdm.inc). Vulkan forbids both on a device.\n"
       "    const bool auroraDynamicRendering = IsToggleEnabled(Toggle::VulkanUseDynamicRendering) &&\n"
       "                                        !HasFeature(Feature::DawnLoadResolveTexture);\n"
       "    if (!AuroraVrsWanted(mDeviceInfo, auroraDynamicRendering)) {\n"
       "        usedKnobs.extensions.set(DeviceExt::FragmentShadingRate, false);\n"
       "    }\n"
       "    if (usedKnobs.extensions[DeviceExt::FragmentShadingRate] ||\n"
       "        !AuroraFdmWanted(mDeviceInfo, auroraDynamicRendering)) {\n"
       "        usedKnobs.extensions.set(DeviceExt::FragmentDensityMap, false);\n"
       "    }\n"
       "    if (!usedKnobs.extensions[DeviceExt::FragmentDensityMap] || !AuroraFdmOffsetWanted(mDeviceInfo)) {\n"
       "        usedKnobs.extensions.set(DeviceExt::FragmentDensityMapOffset, false);\n"
       "    }\n")
insert(vulkan / "DeviceVk.cpp",
       "        usedKnobs.extendedDynamicStateFeatures = mDeviceInfo.extendedDynamicStateFeatures;\n"
       "        featuresChain.Add(&usedKnobs.extendedDynamicStateFeatures);\n"
       "    }\n",
       "\n"
       "    if (usedKnobs.HasExt(DeviceExt::FragmentDensityMap)) {\n"
       "        usedKnobs.fragmentDensityMapFeatures = mDeviceInfo.fragmentDensityMapFeatures;\n"
       "        // Aurora's maps are immutable, read when a render pass is recorded.\n"
       "        usedKnobs.fragmentDensityMapFeatures.fragmentDensityMapDynamic = VK_FALSE;\n"
       "        featuresChain.Add(&usedKnobs.fragmentDensityMapFeatures);\n"
       "    }\n"
       "    if (usedKnobs.HasExt(DeviceExt::FragmentDensityMapOffset)) {\n"
       "        usedKnobs.fragmentDensityMapOffsetFeatures = mDeviceInfo.fragmentDensityMapOffsetFeatures;\n"
       "        featuresChain.Add(&usedKnobs.fragmentDensityMapOffsetFeatures);\n"
       "    }\n"
       "    if (usedKnobs.HasExt(DeviceExt::FragmentShadingRate)) {\n"
       "        // Aurora's rates come from the attachment over a 1x1 pipeline rate; none per primitive.\n"
       "        usedKnobs.fragmentShadingRateFeatures = mDeviceInfo.fragmentShadingRateFeatures;\n"
       "        usedKnobs.fragmentShadingRateFeatures.pipelineFragmentShadingRate = VK_TRUE;\n"
       "        usedKnobs.fragmentShadingRateFeatures.attachmentFragmentShadingRate = VK_TRUE;\n"
       "        usedKnobs.fragmentShadingRateFeatures.primitiveFragmentShadingRate = VK_FALSE;\n"
       "        featuresChain.Add(&usedKnobs.fragmentShadingRateFeatures);\n"
       "    }\n")
insert(vulkan / "DeviceVk.cpp", "    mStaticSamplerCache.clear();\n",
       "\n    AuroraFdmDestroy(this);\n    AuroraVrsDestroy(this);\n")

insert(vulkan / "RenderPipelineVk.cpp", "        createInfo.renderPass = nullRenderPass;\n",
       "\n"
       "        // Aurora: any pipeline may draw in an eye pass with a fragment density map\n"
       "        // (aurora_fdm.inc).\n"
       "        if (device->GetDeviceInfo().HasExt(DeviceExt::FragmentDensityMap)) {\n"
       "            createInfo.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_BIT_EXT;\n"
       "        }\n"
       "        // Or a shading rate attachment (aurora_vrs.inc): the attachment's rate replaces the\n"
       "        // pipeline's 1x1, so a pass without one draws at full rate.\n"
       "        if (device->GetDeviceInfo().HasExt(DeviceExt::FragmentShadingRate)) {\n"
       "            createInfo.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;\n"
       "            createInfoChain.Add(&auroraShadingRate,\n"
       "                                VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR);\n"
       "            auroraShadingRate.fragmentSize = {1, 1};\n"
       "            auroraShadingRate.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;\n"
       "            auroraShadingRate.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;\n"
       "        }\n")
insert(vulkan / "RenderPipelineVk.cpp", "    RenderPassCache::RenderPassInfo renderPassInfo;\n",
       "    VkPipelineFragmentShadingRateStateCreateInfoKHR auroraShadingRate{};  // Aurora (aurora_vrs.inc)\n",
       after=False)

insert(vulkan / "CommandBufferVk.cpp", '#include "src/dawn/native/vulkan/CommandBufferVk.h"\n',
       '#include "aurora_fdm.h"\n#include "aurora_vrs.h"\n')
insert(vulkan / "CommandBufferVk.cpp", "    // TODO(crbug.com/463893794): Handle ExpandResolveTexture.\n",
       "    // Aurora: the shading rate attachment bound to the first color attachment's view\n"
       "    // (aurora_vrs.inc).\n"
       "    VkRenderingFragmentShadingRateAttachmentInfoKHR shadingRate;\n"
       "    VkExtent2D shadingRateTexel{};\n"
       "    const ::VkImageView shadingRateView = AuroraVrsViewFor(\n"
       "        device, attachmentMask[ColorAttachmentIndex(uint8_t(0))]\n"
       "                    ? renderPass->colorAttachments[ColorAttachmentIndex(uint8_t(0))].view.Get()\n"
       "                    : nullptr, &shadingRateTexel);\n"
       "    if (shadingRateView != VK_NULL_HANDLE) {\n"
       "        shadingRate.sType = VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR;\n"
       "        shadingRate.pNext = renderInfo.pNext;\n"
       "        shadingRate.imageView = shadingRateView;\n"
       "        shadingRate.imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;\n"
       "        shadingRate.shadingRateAttachmentTexelSize = shadingRateTexel;\n"
       "        renderInfo.pNext = &shadingRate;\n"
       "    }\n\n"
       "    // Aurora: the fragment density map bound to the first color attachment's view\n"
       "    // (aurora_fdm.inc).\n"
       "    VkRenderingFragmentDensityMapAttachmentInfoEXT fragmentDensityMap;\n"
       "    const ::VkImageView densityMap = AuroraFdmViewFor(\n"
       "        device, attachmentMask[ColorAttachmentIndex(uint8_t(0))]\n"
       "                    ? renderPass->colorAttachments[ColorAttachmentIndex(uint8_t(0))].view.Get()\n"
       "                    : nullptr);\n"
       "    if (densityMap != VK_NULL_HANDLE) {\n"
       "        fragmentDensityMap.sType = VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_INFO_EXT;\n"
       "        fragmentDensityMap.pNext = renderInfo.pNext;\n"
       "        fragmentDensityMap.imageView = densityMap;\n"
       "        fragmentDensityMap.imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;\n"
       "        renderInfo.pNext = &fragmentDensityMap;\n"
       "    }\n\n",
       after=False)
# Aurora: a pass whose map has an offset ends with vkCmdEndRendering2EXT (aurora_fdm.inc).
s = read(vulkan / "CommandBufferVk.cpp")
old = "        device->fn.CmdEndRenderingKHR(commands);\n"
new = ("        if (!AuroraFdmEndRendering(device, commands)) {\n"
       "            device->fn.CmdEndRenderingKHR(commands);\n"
       "        }\n")
if new not in s:
    assert s.count(old) == 1, "CommandBufferVk.cpp: expected one CmdEndRenderingKHR"
    write(vulkan / "CommandBufferVk.cpp", s.replace(old, new, 1))

# Aurora: its eye attachments get the offset flag while it asks for it (aurora_fdm.inc).
insert(vulkan / "TextureVk.cpp", '#include "src/dawn/native/vulkan/TextureVk.h"\n', '#include "aurora_fdm.h"\n')
insert(vulkan / "TextureVk.cpp",
       "        vkCreateFlags |= VK_IMAGE_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT;\n    }\n",
       "    vkCreateFlags |= AuroraFdmImageCreateFlags(device, usage);\n")

# Aurora's allocation test (AuroraDawnFdmTestMode) counts unmaps of a map's memory.
insert(vulkan / "BufferVk.cpp", '#include "src/dawn/native/vulkan/BufferVk.h"\n', '#include "aurora_fdm.h"\n')
insert(vulkan / "BufferVk.cpp", "        device->fn.UnmapMemory(device->GetVkDevice(), deviceMemory);\n",
       "        AuroraFdmNoteUnmap(device, deviceMemory);\n", after=False)
