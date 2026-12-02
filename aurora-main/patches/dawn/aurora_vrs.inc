// Compiled inside VulkanBackend.cpp, using the pinned Dawn implementation (apply.py).
//
// A fragment shading rate attachment (VK_KHR_fragment_shading_rate) for Aurora's immersive eye
// render passes: the other way to foveate, next to the fragment density maps of aurora_fdm.inc. A
// density map gives Turnip one density per GMEM tile (about 576 x 448 px for a 1728 eye on the Steam
// Frame), so where the eyes look was 2x2 more often than not; a rate attachment has a rate for every
// 8 x 8 px, in tiled and direct rendering alike.
//
// Aurora binds each eye's foveated texture view to a rate image of its own (R8_UINT, one texel per
// rate texel, log2(width) << 2 | log2(height)), and RecordBeginDynamicRenderPass chains that image into
// every pass rendering through the view. Every pipeline takes the attachment's rate (combiner KEEP,
// REPLACE over a 1x1 pipeline rate), so a pass without the attachment draws at full rate. A new set of
// rates is written in the command stream: copied from Dawn's upload ring into the image between two
// barriers, recorded in the queue's pending commands without a submit of its own, so it runs ahead of
// the next submit's passes and never waits on the CPU. The rate images are raw VkImages that Dawn's usage tracking never sees: they
// stay in FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL between uploads until the fenced deleter frees them.
#define AURORA_DAWN_FDM_IMPLEMENTATION
#include "aurora_dawn_fdm_abi.h"
#include "aurora_vrs.h"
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
std::atomic<bool> auroraVrsRequested{false};

struct AuroraVrsImage {
    VkImage image;
    VkImageView view;
    ResourceMemoryAllocation memory;
    uint32_t width = 0;   // texels
    uint32_t height = 0;
    bool written = false;  // in FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL (else UNDEFINED)
};
struct AuroraVrsBinding {
    Ref<TextureViewBase> view;
    AuroraVrsImage rates;
};
struct AuroraVrsState {
    absl::flat_hash_map<TextureViewBase*, std::unique_ptr<AuroraVrsBinding>> bindings;
    uint64_t uploads = 0;
    uint64_t passes = 0;
};
// Per device. Also taken while a render pass is recorded, under the device lock Queue::Submit holds.
std::mutex auroraVrsMutex;
absl::flat_hash_map<Device*, std::unique_ptr<AuroraVrsState>> auroraVrsStates;

Device* AuroraVrsDevice(void* handle) {
    return ToBackend(FromAPI(static_cast<WGPUDevice>(handle)));
}

bool AuroraVrsEnabled(const Device* device) {
    return device->GetDeviceInfo().HasExt(DeviceExt::FragmentShadingRate);
}

// The device's smallest rate texel (Turnip: 8 x 8 only; NVIDIA: 16 x 16).
VkExtent2D AuroraVrsTexelSize(const Device* device) {
    const auto& p = device->GetDeviceInfo().fragmentShadingRateProperties;
    return {std::max<uint32_t>(p.minFragmentShadingRateAttachmentTexelSize.width, 1),
            std::max<uint32_t>(p.minFragmentShadingRateAttachmentTexelSize.height, 1)};
}

AuroraVrsState* AuroraVrsStateFor(Device* device, bool create) {
    auto it = auroraVrsStates.find(device);
    if (it != auroraVrsStates.end()) return it->second.get();
    if (!create) return nullptr;
    return auroraVrsStates.emplace(device, std::make_unique<AuroraVrsState>()).first->second.get();
}

void AuroraVrsRelease(Device* device, AuroraVrsImage& rates) {
    if (rates.view != VK_NULL_HANDLE) device->GetFencedDeleter()->DeleteWhenUnused(rates.view);
    if (rates.image != VK_NULL_HANDLE) device->GetFencedDeleter()->DeleteWhenUnused(rates.image);
    device->GetResourceMemoryAllocator()->Deallocate(&rates.memory);
    rates = AuroraVrsImage{};
}

MaybeError AuroraVrsCreate(Device* device, uint32_t width, uint32_t height, AuroraVrsImage& rates) {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R8_UINT;
    imageInfo.extent = {width, height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    DAWN_TRY(CheckVkSuccess(device->fn.CreateImage(device->GetVkDevice(), &imageInfo, nullptr, &*rates.image),
                            "CreateImage (shading rate attachment)"));
    VkMemoryRequirements requirements;
    device->fn.GetImageMemoryRequirements(device->GetVkDevice(), rates.image, &requirements);
    // Only the GPU reads a rate image, so it may share Dawn's heaps (unlike a density map).
    DAWN_TRY_ASSIGN(rates.memory, device->GetResourceMemoryAllocator()->Allocate(
                                      requirements, MemoryKind::DeviceLocal, /*forceDisableSubAllocation=*/false));
    DAWN_TRY(CheckVkSuccess(device->fn.BindImageMemory(device->GetVkDevice(), rates.image,
                                                       ToBackend(rates.memory.GetResourceHeap())->GetMemory(),
                                                       rates.memory.GetOffset()),
                            "BindImageMemory (shading rate attachment)"));
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = rates.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = VK_FORMAT_R8_UINT;
    viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                           VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    DAWN_TRY(CheckVkSuccess(device->fn.CreateImageView(device->GetVkDevice(), &viewInfo, nullptr, &*rates.view),
                            "CreateImageView (shading rate attachment)"));
    rates.width = width;
    rates.height = height;
    rates.written = false;
    return {};
}

// The copy of a new set of rates into the image, recorded in the queue's pending commands: it runs in
// the next submit, ahead of that submit's passes, and after every pass recorded before it that read the
// image (the first barrier waits on their rate reads).
MaybeError AuroraVrsUpload(Device* device, AuroraVrsImage& rates, const uint8_t* data) {
    Queue* queue = ToBackend(device->GetQueue());
    const uint64_t rowBytes = rates.width;
    // Buffer-to-image rows need no alignment in Vulkan; Dawn's upload ring wants its own offset alignment.
    const uint64_t size = rowBytes * rates.height;
    DAWN_TRY(device->GetDynamicUploader()->WithUploadReservation(
        size, device->GetOptimalBufferToTextureCopyOffsetAlignment(), [&](UploadReservation reservation) -> MaybeError {
            std::memcpy(reservation.mappedPointer.get(), data, size);
            // Passive: no submit of its own; it goes with the next Queue::Submit (the eye passes').
            CommandRecordingContext* context = queue->GetPendingRecordingContext(Queue::SubmitMode::Passive);

            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = rates.written ? VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR : 0;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.oldLayout =
                rates.written ? VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = rates.image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            device->fn.CmdPipelineBarrier(context->commandBuffer,
                                          rates.written ? VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR
                                                        : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            VkBufferImageCopy region{};
            region.bufferOffset = reservation.offsetInBuffer;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {rates.width, rates.height, 1};
            device->fn.CmdCopyBufferToImage(context->commandBuffer, ToBackend(reservation.buffer.Get())->GetHandle(),
                                            rates.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
            device->fn.CmdPipelineBarrier(context->commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                          VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR, 0, 0, nullptr, 0,
                                          nullptr, 1, &barrier);
            return {};
        }));
    rates.written = true;
    return {};
}
}  // namespace

bool AuroraVrsWanted(const VulkanDeviceInfo& info, bool dynamicRendering) {
    const auto& p = info.fragmentShadingRateProperties;
    return auroraVrsRequested.load() && dynamicRendering && info.HasExt(DeviceExt::FragmentShadingRate) &&
           info.fragmentShadingRateFeatures.pipelineFragmentShadingRate == VK_TRUE &&
           info.fragmentShadingRateFeatures.attachmentFragmentShadingRate == VK_TRUE &&
           p.minFragmentShadingRateAttachmentTexelSize.width > 0 &&
           p.minFragmentShadingRateAttachmentTexelSize.height > 0;
}

::VkImageView AuroraVrsViewFor(Device* device, TextureViewBase* view, VkExtent2D* texelSize) {
    if (view == nullptr || !AuroraVrsEnabled(device)) return VK_NULL_HANDLE;
    std::lock_guard lock(auroraVrsMutex);
    AuroraVrsState* state = AuroraVrsStateFor(device, false);
    if (state == nullptr) return VK_NULL_HANDLE;
    auto binding = state->bindings.find(view);
    if (binding == state->bindings.end() || !binding->second->rates.written) return VK_NULL_HANDLE;
    ++state->passes;
    *texelSize = AuroraVrsTexelSize(device);
    return binding->second->rates.view;
}

void AuroraVrsDestroy(Device* device) {
    std::unique_ptr<AuroraVrsState> state;
    {
        std::lock_guard lock(auroraVrsMutex);
        auto it = auroraVrsStates.find(device);
        if (it == auroraVrsStates.end()) return;
        state = std::move(it->second);
        auroraVrsStates.erase(it);
    }
    for (auto& [view, binding] : state->bindings) AuroraVrsRelease(device, binding->rates);
    state->bindings.clear();
}

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnVrsRequest(int enable) { auroraVrsRequested.store(enable != 0); }

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnVrsQuery(void* handle, AuroraDawnVrsCaps* caps) {
    Device* device = AuroraVrsDevice(handle);
    auto guard = device->GetGuard();
    *caps = {};
    if (!AuroraVrsEnabled(device)) return 0;
    const auto& p = device->GetDeviceInfo().fragmentShadingRateProperties;
    const VkExtent2D texel = AuroraVrsTexelSize(device);
    caps->enabled = 1;
    caps->texelWidth = texel.width;
    caps->texelHeight = texel.height;
    caps->maxFragmentWidth = p.maxFragmentSize.width;
    caps->maxFragmentHeight = p.maxFragmentSize.height;
    return 1;
}

extern "C" DAWN_NATIVE_EXPORT int AuroraDawnVrsSetRates(void* handle, void* viewHandle, uint32_t width,
                                                        uint32_t height, const uint8_t* rates) {
    Device* device = AuroraVrsDevice(handle);
    auto guard = device->GetGuard();
    TextureViewBase* view = FromAPI(static_cast<WGPUTextureView>(viewHandle));
    if (view == nullptr || !AuroraVrsEnabled(device)) return 0;
    std::lock_guard lock(auroraVrsMutex);
    AuroraVrsState* state = AuroraVrsStateFor(device, rates != nullptr);
    if (rates == nullptr) {
        if (state == nullptr) return 1;
        auto it = state->bindings.find(view);
        if (it != state->bindings.end()) {
            AuroraVrsRelease(device, it->second->rates);
            state->bindings.erase(it);
        }
        return 1;
    }
    // The image must reach the render area at the rate texel size (VkRenderingInfo).
    const Extent3D size = view->GetSingleSubresourceVirtualSize();
    const VkExtent2D texel = AuroraVrsTexelSize(device);
    if (width == 0 || height == 0 || uint64_t(width) * texel.width < size.width ||
        uint64_t(height) * texel.height < size.height) {
        return 0;
    }
    auto& binding = state->bindings[view];
    if (binding == nullptr) {
        binding = std::make_unique<AuroraVrsBinding>();
        binding->view = Ref<TextureViewBase>(view);
    }
    if (binding->rates.width != width || binding->rates.height != height) {
        AuroraVrsRelease(device, binding->rates);
        if (device->ConsumedError(AuroraVrsCreate(device, width, height, binding->rates))) {
            AuroraVrsRelease(device, binding->rates);
            state->bindings.erase(view);
            return 0;
        }
    }
    if (device->ConsumedError(AuroraVrsUpload(device, binding->rates, rates))) return 0;
    ++state->uploads;
    return 1;
}

extern "C" DAWN_NATIVE_EXPORT void AuroraDawnVrsStatsGet(void* handle, AuroraDawnVrsStats* stats) {
    Device* device = AuroraVrsDevice(handle);
    auto guard = device->GetGuard();
    *stats = {};
    std::lock_guard lock(auroraVrsMutex);
    AuroraVrsState* state = AuroraVrsStateFor(device, false);
    if (state == nullptr) return;
    stats->uploads = state->uploads;
    stats->passes = state->passes;
    stats->images = static_cast<uint32_t>(state->bindings.size());
}
}  // namespace dawn::native::vulkan
