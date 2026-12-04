// The shading rate attachment (aurora-main/patches/dawn/aurora_vrs.inc) on whatever Vulkan GPU this
// machine has: Dawn asked for it the way the game asks, every pipeline built with its rate state, a rate
// image bound to a texture view, and passes through that view drawn at the rates in it.
//
// A full-screen triangle writes a hash of each pixel's position, so a pixel shaded on its own differs
// from its neighbours and a coarse fragment paints its whole block one colour. The checks:
// - bands of 1x1, 1x2, 2x2, 2x4 and 4x4 come out with exactly those blocks (aligned blocks of the band's
//   size are one colour, and the band is not coarser than asked);
// - a pass through the texture's plain view (no attachment) is full rate everywhere;
// - the rings gfx/foveation.hpp builds for a gaze come out full rate around the gaze, 4x4 far from it;
// - two rate sets written one after the other, with a pass after each and no CPU wait between, each
//   reach their own pass (the rates go in the command stream);
// - Dawn counted the uploads and the passes that took the attachment;
// - a texture whose mip levels have a colour each, one texel per 1.25 px: without the level
//   compensation of the GX shaders (gx/vrs_lod.hpp) a coarse band samples a blurrier level (printed only:
//   that is the driver's business), with it every band samples level 0, as at full rate.
// SKIP (77) when the GPU has no attachment rates (lavapipe); the desktop's NVIDIA and the Frame's Turnip
// both have them. Built for arm64 too, as the first job on the Frame (TU_DEBUG=gmem and sysmem).
#include <aurora/dawn_fdm_abi.h>
#include <gfx/foveation.hpp>
#include <gx/vrs_lod.hpp>
#include <webgpu/webgpu_cpp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
int g_failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failures;
}

wgpu::Instance g_instance;
wgpu::Device g_device;

bool make_device() {
    wgpu::InstanceDescriptor instanceDescriptor{};
    const auto timed = wgpu::InstanceFeatureName::TimedWaitAny;
    instanceDescriptor.requiredFeatureCount = 1;
    instanceDescriptor.requiredFeatures = &timed;
    g_instance = wgpu::CreateInstance(&instanceDescriptor);
    wgpu::RequestAdapterOptions options{};
    options.backendType = wgpu::BackendType::Vulkan;
    options.powerPreference = wgpu::PowerPreference::HighPerformance;
    wgpu::Adapter adapter;
    g_instance.WaitAny(g_instance.RequestAdapter(&options, wgpu::CallbackMode::WaitAnyOnly,
                                                 [&](wgpu::RequestAdapterStatus status, wgpu::Adapter a, wgpu::StringView) {
                                                     if (status == wgpu::RequestAdapterStatus::Success) adapter = std::move(a);
                                                 }),
                       UINT64_MAX);
    if (!adapter) return false;
    wgpu::AdapterInfo info;
    adapter.GetInfo(&info);
    std::printf("adapter: %.*s, driver %.*s\n", int(info.device.length), info.device.data, int(info.description.length),
                info.description.data);
    // As the game: ask for the attachment and the density maps; Dawn enables one of the two.
    AuroraDawnVrsRequest(1);
    AuroraDawnFdmRequest(1);
    wgpu::DeviceDescriptor descriptor{};
    descriptor.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message) {
        std::printf("FAIL: WebGPU error: %.*s\n", int(message.length), message.data);
        ++g_failures;
    });
    g_instance.WaitAny(adapter.RequestDevice(&descriptor, wgpu::CallbackMode::WaitAnyOnly,
                                             [&](wgpu::RequestDeviceStatus status, wgpu::Device d, wgpu::StringView) {
                                                 if (status == wgpu::RequestDeviceStatus::Success) g_device = std::move(d);
                                             }),
                       UINT64_MAX);
    AuroraDawnVrsRequest(0);
    AuroraDawnFdmRequest(0);
    return bool(g_device);
}

constexpr char kShader[] = R"(
@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
  let p = array(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));
  return vec4f(p[i], 0.0, 1.0);
}
fn hash(v : u32) -> u32 {
  var h = v * 747796405u + 2891336453u;
  h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
  return (h >> 22u) ^ h;
}
@fragment fn fs(@builtin(position) p : vec4f) -> @location(0) vec4f {
  let q = vec2u(floor(p.xy));
  let h = hash(q.x * 65599u + hash(q.y));
  return vec4f(f32(h & 255u), f32((h >> 8u) & 255u), f32((h >> 16u) & 255u), 255.0) / 255.0;
}
)";

struct Target {
    uint32_t width = 0, height = 0;
    uint32_t stride = 0; // bytes per row in the readback buffer: WebGPU wants a multiple of 256
    wgpu::Texture texture;
    wgpu::TextureView plain;
    wgpu::TextureView foveated;
    wgpu::RenderPipeline pipeline;
};

Target make_target(uint32_t width, uint32_t height) {
    Target t;
    t.width = width;
    t.height = height;
    t.stride = (width * 4 + 255) / 256 * 256;
    wgpu::TextureDescriptor descriptor{};
    descriptor.size = {width, height, 1};
    descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
    descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    t.texture = g_device.CreateTexture(&descriptor);
    t.plain = t.texture.CreateView();
    wgpu::TextureViewDescriptor view{};
    view.usage = wgpu::TextureUsage::RenderAttachment;
    t.foveated = t.texture.CreateView(&view);

    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kShader;
    wgpu::ShaderModuleDescriptor moduleDescriptor{};
    moduleDescriptor.nextInChain = &wgsl;
    const wgpu::ShaderModule module = g_device.CreateShaderModule(&moduleDescriptor);
    wgpu::ColorTargetState target{};
    target.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragment{};
    fragment.module = module;
    fragment.entryPoint = "fs";
    fragment.targetCount = 1;
    fragment.targets = &target;
    wgpu::RenderPipelineDescriptor pipeline{};
    pipeline.vertex.module = module;
    pipeline.vertex.entryPoint = "vs";
    pipeline.fragment = &fragment;
    t.pipeline = g_device.CreateRenderPipeline(&pipeline);
    return t;
}

// Draws through `view` and copies the image out; returns the buffer (mapped later).
wgpu::Buffer draw(const Target& t, const wgpu::TextureView& view, const wgpu::RenderPipeline& pipeline = {},
                  const wgpu::BindGroup& group = {}) {
    const wgpu::CommandEncoder encoder = g_device.CreateCommandEncoder();
    wgpu::RenderPassColorAttachment color{};
    color.view = view;
    color.loadOp = wgpu::LoadOp::Clear;
    color.storeOp = wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor pass{};
    pass.colorAttachmentCount = 1;
    pass.colorAttachments = &color;
    const wgpu::RenderPassEncoder encoderPass = encoder.BeginRenderPass(&pass);
    encoderPass.SetPipeline(pipeline ? pipeline : t.pipeline);
    if (group) encoderPass.SetBindGroup(0, group);
    encoderPass.Draw(3);
    encoderPass.End();
    wgpu::BufferDescriptor bufferDescriptor{};
    bufferDescriptor.size = uint64_t(t.stride) * t.height;
    bufferDescriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    const wgpu::Buffer buffer = g_device.CreateBuffer(&bufferDescriptor);
    wgpu::TexelCopyTextureInfo source{};
    source.texture = t.texture;
    wgpu::TexelCopyBufferInfo destination{};
    destination.buffer = buffer;
    destination.layout.bytesPerRow = t.stride;
    destination.layout.rowsPerImage = t.height;
    const wgpu::Extent3D size{t.width, t.height, 1};
    encoder.CopyTextureToBuffer(&source, &destination, &size);
    const wgpu::CommandBuffer commands = encoder.Finish();
    g_device.GetQueue().Submit(1, &commands);
    return buffer;
}

std::vector<uint32_t> read(const Target& t, const wgpu::Buffer& buffer) {
    std::vector<uint32_t> pixels(size_t(t.width) * t.height);
    bool done = false;
    g_instance.WaitAny(buffer.MapAsync(wgpu::MapMode::Read, 0, size_t(t.stride) * t.height, wgpu::CallbackMode::WaitAnyOnly,
                                       [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
                                           done = status == wgpu::MapAsyncStatus::Success;
                                       }),
                       UINT64_MAX);
    if (done) {
        const auto* bytes = static_cast<const uint8_t*>(buffer.GetConstMappedRange());
        for (uint32_t y = 0; y < t.height; ++y)
            std::memcpy(pixels.data() + size_t(y) * t.width, bytes + size_t(y) * t.stride, size_t(t.width) * 4);
    }
    return pixels;
}

// Share of the aligned bw x bh blocks inside [x0, x1) x [y0, y1) that are one colour.
double flat(const Target& t, const std::vector<uint32_t>& px, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
            uint32_t bw, uint32_t bh) {
    uint32_t blocks = 0, same = 0;
    for (uint32_t y = y0; y + bh <= y1; y += bh) {
        for (uint32_t x = x0; x + bw <= x1; x += bw) {
            const uint32_t ref = px[size_t(y) * t.width + x];
            bool one = true;
            for (uint32_t j = 0; j < bh && one; ++j)
                for (uint32_t i = 0; i < bw && one; ++i) one = px[size_t(y + j) * t.width + x + i] == ref;
            same += one;
            ++blocks;
        }
    }
    return blocks > 0 ? double(same) / blocks : 0.0;
}

// The fragment size a region was drawn at: the largest of 1x1 .. 4x4 whose aligned blocks are all one
// colour while the next coarser one in each direction is not (a hash rarely repeats).
void expect_rate(const Target& t, const std::vector<uint32_t>& px, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                 uint32_t fw, uint32_t fh, const char* what) {
    const double exact = flat(t, px, x0, y0, x1, y1, fw, fh);
    const double wider = flat(t, px, x0, y0, x1, y1, fw * 2, fh);
    const double taller = flat(t, px, x0, y0, x1, y1, fw, fh * 2);
    char line[256];
    std::snprintf(line, sizeof line, "%s: %ux%u blocks flat %.3f, %ux%u %.3f, %ux%u %.3f", what, fw, fh, exact, fw * 2,
                  fh, wider, fw, fh * 2, taller);
    check(exact > 0.999 && wider < 0.05 && taller < 0.05, line);
}

// The mip test: a 256 x 256 texture, level n one colour (kMipColours), sampled at 1.25 texels per pixel
// (level 0 at full rate: log2(1.25) rounds down), nearest level. With `compensate` the sample takes the GX
// shaders' bias (kVrsLodWgsl).
constexpr uint32_t kMipColours[] = {0xff0000ffu, 0xff00ff00u, 0xffff0000u, 0xffffffffu, 0xff00ffffu};
constexpr uint32_t kMipSize = 256;
constexpr uint32_t kMipLevels = 5;

std::string mip_shader(bool compensate) {
    std::string s = R"(
@group(0) @binding(0) var tex : texture_2d<f32>;
@group(0) @binding(1) var samp : sampler;
struct VertexOutput { @builtin(position) pos : vec4f };
@vertex fn vs(@builtin(vertex_index) i : u32) -> VertexOutput {
  let p = array(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));
  var out : VertexOutput;
  out.pos = vec4f(p[i], 0.0, 1.0);
  return out;
}
@fragment fn fs(in : VertexOutput) -> @location(0) vec4f {
  )";
    s += compensate ? aurora::gx::kVrsLodWgsl : "let vrs_lod = 0.0;";
    s += R"(
  return textureSampleBias(tex, samp, in.pos.xy * (1.25 / 256.0), vrs_lod);
}
)";
    return s;
}

struct MipTest {
    wgpu::RenderPipeline pipeline[2]; // without, with the compensation
    wgpu::BindGroup group[2];
};

MipTest make_mip_test() {
    MipTest m;
    wgpu::TextureDescriptor descriptor{};
    descriptor.size = {kMipSize, kMipSize, 1};
    descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
    descriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
    descriptor.mipLevelCount = kMipLevels;
    const wgpu::Texture texture = g_device.CreateTexture(&descriptor);
    for (uint32_t level = 0; level < kMipLevels; ++level) {
        const uint32_t side = kMipSize >> level;
        const std::vector<uint32_t> texels(size_t(side) * side, kMipColours[level]);
        wgpu::TexelCopyTextureInfo destination{};
        destination.texture = texture;
        destination.mipLevel = level;
        wgpu::TexelCopyBufferLayout layout{};
        layout.bytesPerRow = side * 4;
        layout.rowsPerImage = side;
        const wgpu::Extent3D size{side, side, 1};
        g_device.GetQueue().WriteTexture(&destination, texels.data(), texels.size() * 4, &layout, &size);
    }
    wgpu::SamplerDescriptor samplerDescriptor{};
    samplerDescriptor.addressModeU = wgpu::AddressMode::Repeat;
    samplerDescriptor.addressModeV = wgpu::AddressMode::Repeat;
    samplerDescriptor.magFilter = wgpu::FilterMode::Nearest;
    samplerDescriptor.minFilter = wgpu::FilterMode::Nearest;
    samplerDescriptor.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
    const wgpu::Sampler sampler = g_device.CreateSampler(&samplerDescriptor);
    const wgpu::TextureView view = texture.CreateView();
    for (int compensate = 0; compensate < 2; ++compensate) {
        const std::string code = mip_shader(compensate != 0);
        wgpu::ShaderSourceWGSL wgsl{};
        wgsl.code = code.c_str();
        wgpu::ShaderModuleDescriptor moduleDescriptor{};
        moduleDescriptor.nextInChain = &wgsl;
        const wgpu::ShaderModule module = g_device.CreateShaderModule(&moduleDescriptor);
        wgpu::ColorTargetState target{};
        target.format = wgpu::TextureFormat::RGBA8Unorm;
        wgpu::FragmentState fragment{};
        fragment.module = module;
        fragment.entryPoint = "fs";
        fragment.targetCount = 1;
        fragment.targets = &target;
        wgpu::RenderPipelineDescriptor pipeline{};
        pipeline.vertex.module = module;
        pipeline.vertex.entryPoint = "vs";
        pipeline.fragment = &fragment;
        m.pipeline[compensate] = g_device.CreateRenderPipeline(&pipeline);
        wgpu::BindGroupEntry entries[2]{};
        entries[0].binding = 0;
        entries[0].textureView = view;
        entries[1].binding = 1;
        entries[1].sampler = sampler;
        wgpu::BindGroupDescriptor group{};
        group.layout = m.pipeline[compensate].GetBindGroupLayout(0);
        group.entryCount = 2;
        group.entries = entries;
        m.group[compensate] = g_device.CreateBindGroup(&group);
    }
    return m;
}

// Share of the pixels inside [x0, x1) x [y0, y1) of one colour.
double share(const Target& t, const std::vector<uint32_t>& px, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
             uint32_t colour) {
    uint32_t all = 0, same = 0;
    for (uint32_t y = y0; y < y1; ++y)
        for (uint32_t x = x0; x < x1; ++x) {
            same += px[size_t(y) * t.width + x] == colour;
            ++all;
        }
    return all > 0 ? double(same) / all : 0.0;
}

// The mip level most of a region sampled (-1: none of kMipColours).
int level_of(const Target& t, const std::vector<uint32_t>& px, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
    for (uint32_t level = 0; level < kMipLevels; ++level)
        if (share(t, px, x0, y0, x1, y1, kMipColours[level]) > 0.5) return int(level);
    return -1;
}

void write_rates(const Target& t, uint32_t texel, const std::vector<uint8_t>& rates, const char* what) {
    const uint32_t w = (t.width + texel - 1) / texel, h = (t.height + texel - 1) / texel;
    check(AuroraDawnVrsSetRates(g_device.Get(), t.foveated.Get(), w, h, rates.data()) == 1, what);
}
} // namespace

// The device and instance go before exit: a global wgpu::Device released from exit() would call into a
// Vulkan driver that is already unloaded.
int run();
int main() {
    const int result = run();
    g_device = nullptr;
    g_instance = nullptr;
    return result;
}

int run() {
    check(AuroraDawnFdmVersion() == AURORA_DAWN_FDM_ABI, "the Dawn package's ABI matches the header");
    if (!make_device()) {
        std::printf("SKIP: no Vulkan device\n");
        return 77;
    }
    AuroraDawnVrsCaps caps{};
    AuroraDawnFdmCaps fdm{};
    const bool vrs = AuroraDawnVrsQuery(g_device.Get(), &caps) != 0;
    AuroraDawnFdmQuery(g_device.Get(), &fdm);
    std::printf("shading rate attachment: %s, texel %ux%u, fragments up to %ux%u; density maps %s\n",
                vrs ? "on" : "off", caps.texelWidth, caps.texelHeight, caps.maxFragmentWidth, caps.maxFragmentHeight,
                fdm.enabled ? "on" : "off");
    if (!vrs) {
        std::printf("SKIP: this GPU has no attachment shading rates on dynamic rendering\n");
        return 77;
    }
    check(fdm.enabled == 0, "the density maps stay off on a device with the attachment");
    const uint32_t T = caps.texelWidth;
    check(T > 0 && T == caps.texelHeight, "the rate texel is square");
    check(caps.maxFragmentWidth >= 4 && caps.maxFragmentHeight >= 4, "fragments reach 4x4");

    namespace fov = aurora::gfx::foveation;
    // Five bands, four rate texels wide each: 1x1, 1x2, 2x2, 2x4, 4x4.
    const uint32_t band = 4 * T;
    const Target t = make_target(5 * band, 8 * T);
    const uint32_t w = t.width / T, h = t.height / T;
    std::vector<uint8_t> bands(size_t(w) * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) bands[size_t(y) * w + x] = fov::rate_byte(x / 4);
    write_rates(t, T, bands, "the bands' rates are set");

    const std::vector<uint32_t> bound = read(t, draw(t, t.foveated));
    const std::vector<uint32_t> plain = read(t, draw(t, t.plain));
    static const char* kBands[] = {"band 1x1", "band 1x2", "band 2x2", "band 2x4", "band 4x4"};
    for (uint32_t b = 0; b < 5; ++b) {
        const uint8_t r = fov::rate_byte(b);
        // A size the device does not have is clamped to a smaller one it has (Vulkan's rule); the Frame's
        // Turnip has no 2x4 and shades that band 2x2.
        const bool clamped24 = b == 3 && flat(t, bound, b * band, 0, (b + 1) * band, t.height, 2, 4) < 0.999 &&
                               flat(t, bound, b * band, 0, (b + 1) * band, t.height, 2, 2) > 0.999;
        if (clamped24) {
            expect_rate(t, bound, b * band, 0, (b + 1) * band, t.height, 2, 2, "band 2x4, clamped to 2x2 (no 2x4 here)");
        } else {
            expect_rate(t, bound, b * band, 0, (b + 1) * band, t.height, fov::rate_width(r), fov::rate_height(r), kBands[b]);
        }
        // What the band shades as: the largest fragment whose aligned blocks are all one colour (a size the
        // device does not have is clamped to one it has).
        static const uint32_t kSizes[][2] = {{4, 4}, {4, 2}, {2, 4}, {2, 2}, {2, 1}, {1, 2}, {1, 1}};
        for (const auto& size : kSizes) {
            if (flat(t, bound, b * band, 0, (b + 1) * band, t.height, size[0], size[1]) == 1.0) {
                std::printf("  %s shades as %ux%u\n", kBands[b], size[0], size[1]);
                break;
            }
        }
    }
    expect_rate(t, plain, 0, 0, t.width, t.height, 1, 1, "the plain view (no attachment) is full rate");

    // The game's rings: High, the gaze at a third of the way across and down a square eye.
    const Target eye = make_target(48 * T, 48 * T);
    const fov::MapKey key{.width = eye.width,
                          .height = eye.height,
                          .texel = T,
                          .params = fov::preset(3),
                          .centre = fov::centre_texel(0.33f, 0.33f, eye.width, eye.height, T)};
    fov::Rates rings;
    fov::build_rates(key, rings);
    write_rates(eye, T, rings.bytes, "High's rings are set");
    const std::vector<uint32_t> ringsImage = read(eye, draw(eye, eye.foveated));
    const uint32_t gx = (key.centre.x) * T, gy = (key.centre.y) * T;
    expect_rate(eye, ringsImage, gx - T, gy - T, gx + 2 * T, gy + 2 * T, 1, 1, "full rate around the gaze");
    expect_rate(eye, ringsImage, eye.width - 4 * T, eye.height - 4 * T, eye.width, eye.height, 4, 4,
                "4x4 in the far corner");

    // Two rate sets, a pass after each, no CPU wait between: each pass gets its own set.
    std::vector<uint8_t> all4(bands.size(), fov::rate_byte(4)), all1(bands.size(), fov::rate_byte(0));
    write_rates(t, T, all4, "4x4 everywhere is set");
    const wgpu::Buffer first = draw(t, t.foveated);
    write_rates(t, T, all1, "1x1 everywhere is set");
    const wgpu::Buffer second = draw(t, t.foveated);
    expect_rate(t, read(t, first), 0, 0, t.width, t.height, 4, 4, "the first pass has the first set");
    expect_rate(t, read(t, second), 0, 0, t.width, t.height, 1, 1, "the second pass has the second set");

    // Mip levels: the bands again, a texture sampled at 1.25 texels per pixel (level 0 at full rate).
    write_rates(t, T, bands, "the bands' rates are set again");
    const MipTest mips = make_mip_test();
    const std::vector<uint32_t> blurred = read(t, draw(t, t.foveated, mips.pipeline[0], mips.group[0]));
    const std::vector<uint32_t> compensated = read(t, draw(t, t.foveated, mips.pipeline[1], mips.group[1]));
    const std::vector<uint32_t> fullRate = read(t, draw(t, t.plain, mips.pipeline[1], mips.group[1]));
    for (uint32_t b = 0; b < 5; ++b) {
        const uint32_t x0 = b * band, x1 = (b + 1) * band;
        std::printf("  %s without the compensation samples level %d\n", kBands[b], level_of(t, blurred, x0, 0, x1, t.height));
        char line[128];
        std::snprintf(line, sizeof line, "%s with the compensation samples level 0 (%.3f of it)", kBands[b],
                      share(t, compensated, x0, 0, x1, t.height, kMipColours[0]));
        check(share(t, compensated, x0, 0, x1, t.height, kMipColours[0]) > 0.999, line);
    }
    check(share(t, fullRate, 0, 0, t.width, t.height, kMipColours[0]) > 0.999,
          "the plain view (no attachment) with the compensation samples level 0");

    AuroraDawnVrsStats stats{};
    AuroraDawnVrsStatsGet(g_device.Get(), &stats);
    std::printf("Dawn: %llu uploads, %llu passes with the attachment, %u views bound\n",
                (unsigned long long)stats.uploads, (unsigned long long)stats.passes, stats.images);
    check(stats.uploads == 5 && stats.passes == 6 && stats.images == 2, "Dawn counted 5 uploads, 6 passes, 2 views");
    check(AuroraDawnVrsSetRates(g_device.Get(), t.foveated.Get(), 0, 0, nullptr) == 1, "a view unbinds");
    AuroraDawnVrsStatsGet(g_device.Get(), &stats);
    check(stats.images == 1, "and its image goes");
    check(AuroraDawnVrsSetRates(g_device.Get(), t.foveated.Get(), 1, 1, all1.data()) == 0,
          "rates that do not reach the whole view are refused");

    if (g_failures == 0) std::printf("PASS\n");
    return g_failures == 0 ? 0 : 1;
}
