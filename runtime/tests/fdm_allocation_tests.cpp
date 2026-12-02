// The density maps' memory (aurora-main/patches/dawn/aurora_fdm.inc), on whatever Vulkan device this
// machine has, through the patched Dawn's test mode.
//
// Turnip reads a fragment density map on the CPU when the eye pass ends, through a pointer into the
// map memory's mapping that it took at vkBindImageMemory, and vkUnmapMemory really unmaps. When the
// maps were sub-allocated from Dawn's shared heaps, writing any host-visible buffer in the same heap
// (Buffer::MapMemoryAndPerformOperation maps and unmaps the whole heap) left that pointer dangling,
// and the next eye pass faulted in vkCmdEndRendering: the headset crash of 2026-12-02 02:12.
//
// Here the old way (test mode 2) is the negative control: maps and buffers share heaps and the counter
// sees the unmaps, which proves the check can see the hazard on this device. The fix (mode 1, what the
// game does) must give every map an allocation of its own and see none. This proves the allocation
// rule, not Turnip itself; on a device where maps and buffers never share memory (a discrete GPU) the
// control finds nothing and the test says so and passes as skipped.
#include <aurora/dawn_fdm_abi.h>
#include <webgpu/webgpu_cpp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
int g_failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

wgpu::Device make_device(wgpu::Instance& instance, bool fallback) {
    wgpu::RequestAdapterOptions options{};
    options.backendType = wgpu::BackendType::Vulkan;
    options.forceFallbackAdapter = fallback;
    wgpu::Adapter adapter;
    instance.WaitAny(instance.RequestAdapter(&options, wgpu::CallbackMode::WaitAnyOnly,
                                             [&](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView) {
                                                 if (status == wgpu::RequestAdapterStatus::Success) adapter = std::move(a);
                                             }),
                     UINT64_MAX);
    if (!adapter) return {};
    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    std::printf("adapter: %.*s (%s)\n", int(info.device.length), info.device.data, fallback ? "fallback" : "default");
    wgpu::DeviceDescriptor descriptor{};
    wgpu::Device device;
    instance.WaitAny(adapter.RequestDevice(&descriptor, wgpu::CallbackMode::WaitAnyOnly,
                                           [&](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView) {
                                               if (status == wgpu::RequestDeviceStatus::Success) device = std::move(d);
                                           }),
                     UINT64_MAX);
    return device;
}

// The game's traffic in miniature: maps of a 1728 x 1888 eye made one after another, between them
// small buffers created and written from the CPU (uniforms, vertex data) while nothing uses them.
AuroraDawnFdmTestStats run(wgpu::Instance& instance, wgpu::Device& device, int mode) {
    AuroraDawnFdmTestMode(mode);
    const uint32_t w = 54, h = 59;
    std::vector<uint8_t> rg8(size_t(w) * h * 2, 255);
    std::vector<uint64_t> maps;
    std::vector<wgpu::Buffer> buffers;
    std::vector<uint8_t> data(4096, 7);
    for (int i = 0; i < 24; ++i) {
        const uint64_t map = AuroraDawnFdmCreateMap(device.Get(), w, h, rg8.data());
        check(map != 0, "a map is made in test mode");
        if (map != 0) maps.push_back(map);
        for (int b = 0; b < 4; ++b) {
            wgpu::BufferDescriptor descriptor{};
            descriptor.size = data.size();
            descriptor.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
            buffers.push_back(device.CreateBuffer(&descriptor));
            device.GetQueue().WriteBuffer(buffers.back(), 0, data.data(), data.size());
        }
        device.GetQueue().Submit(0, nullptr);
        device.Tick();
    }
    AuroraDawnFdmTestStats stats{};
    AuroraDawnFdmTestStatsGet(device.Get(), &stats);
    for (const uint64_t map : maps) AuroraDawnFdmReleaseMap(device.Get(), map);
    AuroraDawnFdmTestMode(0);
    bool done = false;
    instance.WaitAny(device.GetQueue().OnSubmittedWorkDone(wgpu::CallbackMode::WaitAnyOnly,
                                                           [&](wgpu::QueueWorkDoneStatus, wgpu::StringView) { done = true; }),
                     UINT64_MAX);
    device.Tick();
    std::printf("mode %d: %u maps, %u in an allocation of their own, %llu unmaps of a map's memory\n", mode,
                stats.liveMaps, stats.dedicatedMaps, static_cast<unsigned long long>(stats.unmapsOfMapMemory));
    return stats;
}
}  // namespace

int main() {
    check(AuroraDawnFdmVersion() == AURORA_DAWN_FDM_ABI, "the Dawn package's FDM ABI matches the header");
    wgpu::InstanceDescriptor instanceDescriptor{};
    const auto timed = wgpu::InstanceFeatureName::TimedWaitAny;
    instanceDescriptor.requiredFeatureCount = 1;
    instanceDescriptor.requiredFeatures = &timed;
    wgpu::Instance instance = wgpu::CreateInstance(&instanceDescriptor);
    // A CPU adapter (lavapipe, SwiftShader) has host-visible memory everywhere, as the Frame's Adreno.
    wgpu::Device device = make_device(instance, true);
    if (!device) device = make_device(instance, false);
    if (!device) {
        std::printf("SKIP: no Vulkan device\n");
        return 77;
    }
    const AuroraDawnFdmTestStats before = run(instance, device, 2);
    const AuroraDawnFdmTestStats after = run(instance, device, 1);
    check(after.liveMaps == 24 && after.dedicatedMaps == after.liveMaps, "every map has an allocation of its own");
    check(after.unmapsOfMapMemory == 0, "nothing unmaps a map's memory");
    check(before.dedicatedMaps == 0, "the control sub-allocates its maps");
    if (g_failures == 0 && before.unmapsOfMapMemory == 0) {
        std::printf("SKIP: maps and buffers never share memory on this device, so the control cannot see the hazard\n");
        return 77;
    }
    if (g_failures == 0) std::printf("PASS\n");
    return g_failures == 0 ? 0 : 1;
}
