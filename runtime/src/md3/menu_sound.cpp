// The menu sounds without any audio: the event to cue mapping, the cues, the WAVE reader and the
// gain (md3/menu_sound.h). Ported from Azahar VR's ui_sound_wav.cpp; unit tested.
#include "md3/menu_sound.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace kf::md3::sound {
namespace {

uint32_t Le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}

uint16_t Le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | p[1] << 8);
}

std::atomic<bool> g_enabled{true};

} // namespace

void SetEnabled(bool on) {
    g_enabled.store(on, std::memory_order_relaxed);
}

bool Enabled() {
    return g_enabled.load(std::memory_order_relaxed);
}

Cue CueFor(Event event) {
    switch (event) {
    case Event::Hover: return Cue::Hover;
    case Event::Tab: return Cue::Tab;
    case Event::Back: return Cue::Back;
    case Event::Press: break;
    }
    return Cue::Click;
}

std::optional<Cue> Dispatcher::Next(Event event, int64_t now_ns) {
    if (event == Event::Hover) {
        if (last_hover_ns != INT64_MIN && now_ns - last_hover_ns < kHoverGapNs) return std::nullopt;
        last_hover_ns = now_ns;
    }
    return CueFor(event);
}

std::optional<Clip> DecodeWav(const std::vector<uint8_t>& bytes, float gain, int max_ms, int fade_ms) {
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        return std::nullopt;
    }
    int channels = 0, rate = 0, bits = 0, format = 0;
    const uint8_t* data = nullptr;
    std::size_t data_size = 0;
    std::size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const uint8_t* chunk = bytes.data() + at;
        const std::size_t size = Le32(chunk + 4);
        const std::size_t body = at + 8;
        const std::size_t have = std::min(size, bytes.size() - body);
        if (std::memcmp(chunk, "fmt ", 4) == 0 && have >= 16) {
            format = Le16(chunk + 8);
            channels = Le16(chunk + 10);
            rate = static_cast<int>(Le32(chunk + 12));
            bits = Le16(chunk + 22);
            if (format == 0xFFFE && have >= 40) { // WAVE_FORMAT_EXTENSIBLE: the sub-format
                format = Le16(chunk + 32);
            }
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            data = bytes.data() + body;
            data_size = have;
        }
        at = body + size + (size & 1);
    }
    if (format != 1 || bits != 16 || (channels != 1 && channels != 2) || rate < 8000 || rate > 192000 || !data) {
        return std::nullopt;
    }
    const std::size_t frames_in = data_size / (2 * static_cast<std::size_t>(channels));
    const std::size_t max_frames =
        std::max<std::size_t>(1, static_cast<std::size_t>(rate) * static_cast<std::size_t>(std::max(1, max_ms)) / 1000);
    const std::size_t frames = std::min(frames_in, max_frames);
    if (frames == 0) return std::nullopt;
    const std::size_t fade = std::min<std::size_t>(
        frames, static_cast<std::size_t>(rate) * static_cast<std::size_t>(std::max(0, fade_ms)) / 1000);
    Clip clip;
    clip.rate = rate;
    clip.samples.resize(frames * 2);
    for (std::size_t f = 0; f < frames; f++) {
        float g = gain;
        if (fade > 0 && f >= frames - fade) {
            g *= static_cast<float>(frames - f) / static_cast<float>(fade + 1);
        }
        for (int c = 0; c < 2; c++) {
            const int from = channels == 2 ? c : 0;
            const auto s = static_cast<int16_t>(Le16(data + (f * static_cast<std::size_t>(channels) + from) * 2));
            const float v = std::round(static_cast<float>(s) * g);
            clip.samples[f * 2 + static_cast<std::size_t>(c)] = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
        }
    }
    return clip;
}

std::vector<std::string> ClickPaths(const std::string& home, const std::string& xdg_data_home) {
    constexpr const char* kFile = "/Steam/steamui/sounds/deck_ui_navigation.wav";
    std::vector<std::string> paths;
    if (!xdg_data_home.empty() && xdg_data_home[0] == '/') paths.push_back(xdg_data_home + kFile);
    if (!home.empty()) {
        const std::string local = home + "/.local/share" + kFile;
        if (std::find(paths.begin(), paths.end(), local) == paths.end()) paths.push_back(local);
        paths.push_back(home + "/.steam/steam/steamui/sounds/deck_ui_navigation.wav");
    }
    return paths;
}

void ApplyGain(const Clip& clip, float gain, std::vector<int16_t>& out) {
    const float g = std::clamp(gain, 0.0f, 1.0f);
    out.resize(clip.samples.size());
    for (std::size_t i = 0; i < clip.samples.size(); ++i) {
        const float v = std::round(static_cast<float>(clip.samples[i]) * g);
        out[i] = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
    }
}

Clip SynthesizeCue(Cue cue, int rate) {
    rate = std::clamp(rate, 8000, 192000);
    float f0 = 580.0f;
    float f1 = 440.0f;
    int dur_ms = 28;
    float amp = 0.095f;
    switch (cue) {
    case Cue::Hover: f0 = 920.0f; f1 = 860.0f; dur_ms = 14; amp = 0.042f; break;
    case Cue::ToggleOn: f0 = 520.0f; f1 = 780.0f; dur_ms = 34; amp = 0.088f; break;
    case Cue::ToggleOff: f0 = 660.0f; f1 = 430.0f; dur_ms = 34; amp = 0.085f; break;
    case Cue::Tab: f0 = 460.0f; f1 = 640.0f; dur_ms = 32; amp = 0.085f; break;
    case Cue::Back: f0 = 480.0f; f1 = 340.0f; dur_ms = 30; amp = 0.082f; break;
    case Cue::Click:
    default: break;
    }

    const std::size_t frames =
        std::max<std::size_t>(1, static_cast<std::size_t>(rate) * static_cast<std::size_t>(dur_ms) / 1000u);
    Clip clip;
    clip.rate = rate;
    clip.samples.resize(frames * 2);
    constexpr float kTwoPi = 6.2831853071795864769f;
    float phase = 0.0f;
    const float inv_rate = 1.0f / static_cast<float>(rate);
    const std::size_t attack = std::max<std::size_t>(1, frames / 10u);
    for (std::size_t i = 0; i < frames; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(frames);
        const float freq = f0 + (f1 - f0) * u;
        phase += kTwoPi * freq * inv_rate;
        float env = std::exp(-5.2f * u);
        if (i < attack) {
            const float a = static_cast<float>(i) / static_cast<float>(attack);
            env *= 0.5f - 0.5f * std::cos(3.14159265f * a);
        }
        // A soft fade over the last 15%, so that it never ends in a pop.
        if (u > 0.85f) env *= (1.0f - u) / 0.15f;
        const float tone = std::sin(phase) + 0.18f * std::sin(phase * 2.0f);
        const float v = std::round(tone * env * amp * 32767.0f);
        const auto s = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
        clip.samples[i * 2] = s;
        clip.samples[i * 2 + 1] = s;
    }
    return clip;
}

} // namespace kf::md3::sound
