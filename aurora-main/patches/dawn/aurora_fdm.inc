// Compiled inside VulkanBackend.cpp, using the pinned Dawn implementation (apply.py).
//
// Fragment density maps for Aurora's immersive eye render passes. Aurora uploads immutable RG8
// maps, binds each to the texture view its eye passes render through, and
// RecordBeginDynamicRenderPass chains the bound map into those passes. The maps are raw VkImages
// that Dawn's usage tracking never sees: they stay in FRAGMENT_DENSITY_MAP_OPTIMAL from their
// upload until the fenced deleter frees them.
//
// Each map gets a VkDeviceMemory of its own. Turnip reads a non-dynamic map on the CPU when the
// pass ends (tu_fragment_density_map_sample), through a pointer into the memory's mapping that it
// takes once, at vkBindImageMemory, and vkUnmapMemory really unmaps (tu_bo_unmap). A map that sat
// in one of Dawn's shared 8 MB heaps went stale the first time Dawn wrote a host-visible buffer in
// the same heap (Buffer::MapMemoryAndPerformOperation maps and unmaps the whole heap), and the next
// eye pass using it faulted inside vkCmdEndRendering (headset crash 2026-12-02 02:12).
//
// With VK_EXT_fragment_density_map_offset (AuroraDawnFdmRequestOffset), a binding also carries an
// offset in pixels, and the pass ends with vkCmdEndRendering2EXT and that offset, so one larger map
// follows the gaze without a new upload.
#define AURORA_DAWN_FDM_IMPLEMENTATION
#include "aurora_dawn_fdm_abi.h"
#include "aurora_fdm.h"
#include "src/dawn/native/DynamicUploader.h"
#include "src/dawn/native/ResourceMemoryAllocation.h"
#include "src/dawn/native/vulkan/BufferVk.h"
#include "src/dawn/native/vulkan/CommandRecordingContextVk.h"
#include "src/dawn/native/vulkan/FencedDeleter.h"
#include "src/dawn/native/vulkan/QueueVk.h"
#include "src/dawn/native/vulkan/ResourceHeapVk.h"
#include "src/dawn/native/vulkan/ResourceMemoryAllocatorVk.h"
#include "src/dawn/native/vulkan/VulkanError.h"
#include "absl/container/flat_hash_map.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
namespace dawn::native::vulkan {
namespace {
std::atomic<bool> auroraFdmRequested{false};
std::atomic<bool> auroraFdmOffsetRequested{false};
// AuroraDawnFdmTestMode: 0 off, 1 maps without the extension, 2 as 1 but sub-allocated (old way).
std::atomic<int> auroraFdmTestMode{0};
std::atomic<uint64_t> auroraFdmTestUnmaps{0};
// AuroraDawnFdmOffsetImages, per thread.
thread_local bool auroraFdmOffsetImages = false;
// The offset of the dynamic render pass being recorded on this thread, for RecordEndRenderPass.
struct AuroraFdmPassEnd {
    bool active = false;
    VkOffset2D offset{};
};
thread_local AuroraFdmPassEnd auroraFdmPassEnd;

struct AuroraFdmMap {
    VkImage image;
    VkImageView view;
    ResourceMemoryAllocation memory;
    VkDeviceMemory deviceMemory{};  // the allocation's, for the test counter
    uint32_t width = 0;
    uint32_t height = 0;
    ExecutionSerial readySerial = kMaxExecutionSerial;
};
struct AuroraFdmBinding {
    Ref<TextureViewBase> view;
    uint64_t map = 0;
    bool hasOffset = false;
    VkOffset2D offset{};
};
struct AuroraFdmState {
    uint64_t nextMap = 1;
    absl::flat_hash_map<uint64_t, AuroraFdmMap> maps;
    absl::flat_hash_map<TextureViewBase*, AuroraFdmBinding> bindings;
    PFN_vkCmdEndRendering2EXT endRendering2 = nullptr;
};
// Per device. Also taken while a render pass is recorded, under the device lock Queue::Submit holds.
std::mutex auroraFdmMutex;
absl::flat_hash_map<Device*, std::unique_ptr<AuroraFdmState>> auroraFdmStates;

Device* AuroraFdmDevice(void* handle) {
    return ToBackend(FromAPI(static_cast<WGPUDevice>(handle)));
}

bool AuroraFdmEnabled(const Device* device) {
    return device->GetDeviceInfo().HasExt(DeviceExt::FragmentDensityMap);
}
bool AuroraFdmOffsetEnabled(const Device* device) {
    return AuroraFdmEnabled(device) && device->GetDeviceInfo().HasExt(DeviceExt::FragmentDensityMapOffset);
}
// Maps can be made: on a device with the extension, or any device in test mode.
bool AuroraFdmCanCreate(const Device* device) {
    return AuroraFdmEnabled(device) || auroraFdmTestMode.load() != 0;
}

AuroraFdmState* AuroraFdmStateFor(Device* device, bool create) {
    auto it = auroraFdmStates.find(device);
    if (it != auroraFdmStates.end()) return it->second.get();
    if (!create) return nullptr;
    return auroraFdmStates.emplace(device, std::make_unique<AuroraFdmState>()).first->second.get();
}

bool AuroraFdmReady(Device* device, const AuroraFdmMap& map) {
    return device->GetQueue()->GetCompletedCommandSerial() >= map.readySerial;
}

void AuroraFdmRelease(Device* device, AuroraFdmMap& map) {
    if (map.view != VK_NULL_HANDLE) device->GetFencedDeleter()->DeleteWhenUnused(map.view);
    if (map.image != VK_NULL_HANDLE) device->GetFencedDeleter()->DeleteWhenUnused(map.image);
    device->GetResourceMemoryAllocator()->Deallocate(&map.memory);
    map.view = VkImageView{};
    map.image = VkImage{};
    map.deviceMemory = VkDeviceMemory{};
}

MaybeError AuroraFdmUpload(Device* device, uint32_t width, uint32_t height, const uint8_t* rg8, AuroraFdmMap& map) {
    // Test mode: an ordinary sampled image on a device without the extension, never attached.
    const int testMode = AuroraFdmEnabled(device) ? 0 : auroraFdmTestMode.load();
    const VkImageLayout mapLayout =
        testMode != 0 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R8G8_UNORM;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = (testMode != 0 ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT) |
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    // Turnip only applies offsets to passes whose map was made for them (tu_enable_fdm_offset).
    if (AuroraFdmOffsetEnabled(device)) imageInfo.flags |= VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_EXT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    DAWN_TRY(CheckVkSuccess(device->fn.CreateImage(device->GetVkDevice(), &imageInfo, nullptr, &*map.image),
                            "CreateImage (fragment density map)"));

    VkMemoryRequirements requirements;
    device->fn.GetImageMemoryRequirements(device->GetVkDevice(), map.image, &requirements);
    // An allocation of its own (see the top of this file); test mode 2 sub-allocates as before.
    const bool dedicated = testMode != 2;
    DAWN_TRY_ASSIGN(map.memory, device->GetResourceMemoryAllocator()->Allocate(
                                    requirements, MemoryKind::DeviceLocal, /*forceDisableSubAllocation=*/dedicated));
    map.deviceMemory = ToBackend(map.memory.GetResourceHeap())->GetMemory();
    DAWN_TRY(CheckVkSuccess(device->fn.BindImageMemory(device->GetVkDevice(), map.image, map.deviceMemory,
                                                       map.memory.GetOffset()),
                            "BindImageMemory (fragment density map)"));

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = map.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = VK_FORMAT_R8G8_UNORM;
    viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                           VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    DAWN_TRY(CheckVkSuccess(device->fn.CreateImageView(device->GetVkDevice(), &viewInfo, nullptr, &*map.view),
                            "CreateImageView (fragment density map)"));

    Queue* queue = ToBackend(device->GetQueue());
    const uint64_t size = uint64_t(width) * height * 2;
    DAWN_TRY(device->GetDynamicUploader()->WithUploadReservation(
        size, device->GetOptimalBufferToTextureCopyOffsetAlignment(),
        [&](UploadReservation reservation) -> MaybeError {
            std::memcpy(reservation.mappedPointer.get(), rg8, size);
            CommandRecordingContext* context = queue->GetPendingRecordingContext();

            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = 0;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = map.image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            device->fn.CmdPipelineBarrier(context->commandBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkBufferImageCopy region{};
            region.bufferOffset = reservation.offsetInBuffer;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {width, height, 1};
            device->fn.CmdCopyBufferToImage(context->commandBuffer, ToBackend(reservation.buffer.Get())->GetHandle(),
                                            map.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            // A map without VK_IMAGE_VIEW_CREATE_FRAGMENT_DENSITY_MAP_DYNAMIC_BIT_EXT is read by the
            // host when a render pass using it is recorded, so the upload is also made visible to
            // host reads. The map is only used once this submission has completed.
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = (testMode != 0 ? VK_ACCESS_SHADER_READ_BIT : VK_ACCESS_FRAGMENT_DENSITY_MAP_READ_BIT_EXT) |
                                    VK_ACCESS_HOST_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = mapLayout;
            device->fn.CmdPipelineBarrier(context->commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                          (testMode != 0 ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                                         : VK_PIPELINE_STAGE_FRAGMENT_DENSITY_PROCESS_BIT_EXT) |
                                              VK_PIPELINE_STAGE_HOST_BIT,
                                          0, 0, nullptr, 0, nullptr, 1, &barrier);
            return {};
        }));
    map.width = width;
    map.height = height;
    map.readySerial = queue->GetPendingCommandSerial();
    DAWN_TRY(queue->SubmitPendingCommands());
    return {};
}

AuroraFdmBinding* AuroraFdmBindLocked(Device* device, AuroraFdmState* state, TextureViewBase* view, uint64_t id) {
    auto map = state->maps.find(id);
    if (map == state->maps.end()) return nullptr;
    // VkRenderingInfo requires the map to reach the render area at the largest texel size.
    const Extent3D size = view->GetSingleSubresourceVirtualSize();
    const auto& properties = device->GetDeviceInfo().fragmentDensityMapProperties;
    const uint64_t maxTexelWidth = std::max<uint32_t>(properties.maxFragmentDensityTexelSize.width, 1);
    const uint64_t maxTexelHeight = std::max<uint32_t>(properties.maxFragmentDensityTexelSize.height, 1);
    if (map->second.width * maxTexelWidth < size.width || map->second.height * maxTexelHeight < size.height) {
        return nullptr;
    }
    auto& binding = state->bindings[view];
    if (binding.map != id) binding = AuroraFdmBinding{Ref<TextureViewBase>(view), id};
    return &binding;
}
}  // namespace

bool AuroraFdmWanted(const VulkanDeviceInfo& info, bool dynamicRendering) {
    return auroraFdmRequested.load() && dynamicRendering && info.HasExt(DeviceExt::FragmentDensityMap) &&
           info.fragmentDensityMapFeatures.fragmentDensityMap == VK_TRUE &&
           info.fragmentDensityMapFeatures.fragmentDensityMapNonSubsampledImages == VK_TRUE;
}

bool AuroraFdmOffsetWanted(const VulkanDeviceInfo& info) {
    return auroraFdmOffsetRequested.load() && info.HasExt(DeviceExt::FragmentDensityMapOffset) &&
           info.fragmentDensityMapOffsetFeatures.fragmentDensityMapOffset == VK_TRUE &&
           info.fragmentDensityMapOffsetProperties.fragmentDensityOffsetGranularity.width > 0 &&
           info.fragmentDensityMapOffsetProperties.fragmentDensityOffsetGranularity.height > 0;
}

::VkImageView AuroraFdmViewFor(Device* device, TextureViewBase* view) {
    auroraFdmPassEnd = {};
    if (view == nullptr || !AuroraFdmEnabled(device)) return VK_NULL_HANDLE;
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, false);
    if (state == nullptr) return VK_NULL_HANDLE;
    auto binding = state->bindings.find(view);
    if (binding == state->bindings.end()) return VK_NULL_HANDLE;
    auto map = state->maps.find(binding->second.map);
    if (map == state->maps.end() || !AuroraFdmReady(device, map->second)) return VK_NULL_HANDLE;
    if (binding->second.hasOffset && state->endRendering2 != nullptr) {
        auroraFdmPassEnd.active = true;
        auroraFdmPassEnd.offset = binding->second.offset;
    }
    return map->second.view;
}

bool AuroraFdmEndRendering(Device* device, VkCommandBuffer commands) {
    const AuroraFdmPassEnd pass = auroraFdmPassEnd;
    auroraFdmPassEnd = {};
    if (!pass.active) return false;
    PFN_vkCmdEndRendering2EXT endRendering2 = nullptr;
    {
        std::lock_guard lock(auroraFdmMutex);
        AuroraFdmState* state = AuroraFdmStateFor(device, false);
        if (state != nullptr) endRendering2 = state->endRendering2;
    }
    if (endRendering2 == nullptr) return false;
    VkRenderPassFragmentDensityMapOffsetEndInfoEXT offsets{};
    offsets.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_OFFSET_END_INFO_EXT;
    offsets.fragmentDensityOffsetCount = 1;
    offsets.pFragmentDensityOffsets = &pass.offset;
    VkRenderingEndInfoEXT end{};
    end.sType = VK_STRUCTURE_TYPE_RENDERING_END_INFO_EXT;
    end.pNext = &offsets;
    endRendering2(commands, &end);
    return true;
}

VkImageCreateFlags AuroraFdmImageCreateFlags(const DeviceBase* device, wgpu::TextureUsage usage) {
    if (!auroraFdmOffsetImages || !(usage & wgpu::TextureUsage::RenderAttachment)) return 0;
    return AuroraFdmOffsetEnabled(static_cast<const Device*>(device)) ? VK_IMAGE_CREATE_FRAGMENT_DENSITY_MAP_OFFSET_BIT_EXT
                                                                      : 0;
}

void AuroraFdmNoteUnmap(Device* device, VkDeviceMemory memory) {
    if (auroraFdmTestMode.load(std::memory_order_relaxed) == 0) return;
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, false);
    if (state == nullptr) return;
    for (const auto& [id, map] : state->maps) {
        if (map.deviceMemory == memory) {
            auroraFdmTestUnmaps.fetch_add(1);
            return;
        }
    }
}

void AuroraFdmDestroy(Device* device) {
    std::unique_ptr<AuroraFdmState> state;
    {
        std::lock_guard lock(auroraFdmMutex);
        auto it = auroraFdmStates.find(device);
        if (it == auroraFdmStates.end()) return;
        state = std::move(it->second);
        auroraFdmStates.erase(it);
    }
    state->bindings.clear();
    for (auto& [id, map] : state->maps) AuroraFdmRelease(device, map);
}

extern "C" DAWN_NATIVE_EXPORT uint32_t AuroraDawnFdmVersion(void) { return AURORA_DAWN_FDM_ABI; }

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmRequest(int enable) { auroraFdmRequested.store(enable != 0); }

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmRequestOffset(int enable) {
    auroraFdmOffsetRequested.store(enable != 0);
}

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnFdmQuery(void* handle, AuroraDawnFdmCaps* caps) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    const VulkanDeviceInfo& info = device->GetDeviceInfo();
    *caps = {};
    caps->enabled = AuroraFdmEnabled(device) ? 1 : 0;
    if (info.HasExt(DeviceExt::FragmentDensityMap)) {
        const auto& properties = info.fragmentDensityMapProperties;
        caps->minTexelWidth = properties.minFragmentDensityTexelSize.width;
        caps->minTexelHeight = properties.minFragmentDensityTexelSize.height;
        caps->maxTexelWidth = properties.maxFragmentDensityTexelSize.width;
        caps->maxTexelHeight = properties.maxFragmentDensityTexelSize.height;
    }
    if (AuroraFdmOffsetEnabled(device)) {
        std::lock_guard lock(auroraFdmMutex);
        AuroraFdmState* state = AuroraFdmStateFor(device, true);
        if (state->endRendering2 == nullptr) {
            state->endRendering2 = reinterpret_cast<PFN_vkCmdEndRendering2EXT>(
                device->fn.GetDeviceProcAddr(device->GetVkDevice(), "vkCmdEndRendering2EXT"));
        }
        if (state->endRendering2 != nullptr) {
            const auto& granularity = info.fragmentDensityMapOffsetProperties.fragmentDensityOffsetGranularity;
            caps->offsetEnabled = 1;
            caps->offsetGranularityWidth = granularity.width;
            caps->offsetGranularityHeight = granularity.height;
        }
    }
    return static_cast<int>(caps->enabled);
}

extern "C" DAWN_NATIVE_EXPORT uint64_t AuroraDawnFdmCreateMap(void* handle, uint32_t width, uint32_t height,
                                                               const uint8_t* rg8) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    if (!AuroraFdmCanCreate(device) || width == 0 || height == 0 || rg8 == nullptr) return 0;
    AuroraFdmMap map;
    if (device->ConsumedError(AuroraFdmUpload(device, width, height, rg8, map))) {
        AuroraFdmRelease(device, map);
        return 0;
    }
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, true);
    const uint64_t id = state->nextMap++;
    state->maps.emplace(id, std::move(map));
    return id;
}

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnFdmMapReady(void* handle, uint64_t id) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, false);
    if (state == nullptr) return 0;
    auto map = state->maps.find(id);
    return map != state->maps.end() && AuroraFdmReady(device, map->second) ? 1 : 0;
}

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmReleaseMap(void* handle, uint64_t id) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, false);
    if (state == nullptr) return;
    auto map = state->maps.find(id);
    if (map == state->maps.end()) return;
    absl::erase_if(state->bindings, [id](const auto& binding) { return binding.second.map == id; });
    AuroraFdmRelease(device, map->second);
    state->maps.erase(map);
}

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnFdmBind(void* handle, void* viewHandle, uint64_t id) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    TextureViewBase* view = FromAPI(static_cast<WGPUTextureView>(viewHandle));
    if (view == nullptr) return 0;
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, id != 0);
    if (state == nullptr) return 1;
    if (id == 0) {
        state->bindings.erase(view);
        return 1;
    }
    AuroraFdmBinding* binding = AuroraFdmBindLocked(device, state, view, id);
    if (binding == nullptr) return 0;
    binding->hasOffset = false;
    return 1;
}

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnFdmBindOffset(void* handle, void* viewHandle, uint64_t id, int32_t x,
                                                          int32_t y) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    TextureViewBase* view = FromAPI(static_cast<WGPUTextureView>(viewHandle));
    if (view == nullptr || id == 0 || !AuroraFdmOffsetEnabled(device)) return 0;
    const auto& granularity = device->GetDeviceInfo().fragmentDensityMapOffsetProperties.fragmentDensityOffsetGranularity;
    if (granularity.width == 0 || granularity.height == 0 || x % int32_t(granularity.width) != 0 ||
        y % int32_t(granularity.height) != 0) {
        return 0;
    }
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, true);
    if (state->endRendering2 == nullptr) return 0;
    AuroraFdmBinding* binding = AuroraFdmBindLocked(device, state, view, id);
    if (binding == nullptr) return 0;
    binding->hasOffset = true;
    binding->offset = VkOffset2D{x, y};
    return 1;
}

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmOffsetImages(int enable) { auroraFdmOffsetImages = enable != 0; }

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmTestMode(int mode) {
    auroraFdmTestMode.store(mode == 1 || mode == 2 ? mode : 0);
    auroraFdmTestUnmaps.store(0);
}

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnFdmTestStatsGet(void* handle, AuroraDawnFdmTestStats* stats) {
    Device* device = AuroraFdmDevice(handle);
    auto guard = device->GetGuard();
    *stats = {};
    stats->unmapsOfMapMemory = auroraFdmTestUnmaps.load();
    std::lock_guard lock(auroraFdmMutex);
    AuroraFdmState* state = AuroraFdmStateFor(device, false);
    if (state == nullptr) return;
    for (const auto& [id, map] : state->maps) {
        ++stats->liveMaps;
        if (map.memory.GetInfo().mMethod == AllocationMethod::kDirect) ++stats->dedicatedMaps;
    }
}
}  // namespace dawn::native::vulkan
