// The menu sounds' player (md3/menu_sound.h). One thread: it reads and shapes the click's file once,
// opens an SDL audio stream of its own (a second logical device next to the game's, which SDL mixes)
// while cues come, and closes it after kIdle without one. The menu's thread only takes a mutex to
// leave a cue; nothing here touches the game's AudioBackend stream or its thread.
#include "md3/menu_sound.h"

#include "runtime_log.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

namespace kf::md3::sound {
namespace {

constexpr float kClickGain = 0.5f; // -6 dB: the file peaks at -16 dBFS, so about -22 here
constexpr int kClickMaxMs = 150;   // its sound is over in about 40 ms; the rest is a quiet tail
constexpr int kClickFadeMs = 40;
constexpr int kSynthRate = 48000;
constexpr auto kIdle = std::chrono::seconds(10);
constexpr std::size_t kCueCount = static_cast<std::size_t>(Cue::Count);

struct Player {
    std::mutex mutex;
    std::condition_variable cv;
    std::thread thread;
    bool started = false;
    bool quit = false;
    bool has_cue = false;
    Cue pending_cue = Cue::Click;
    float pending_gain = 1.0f;
    bool prepare = false;
};

// Never destroyed: a thread still running at exit must not meet a destroyed std::thread.
Player& P() {
    static Player* p = new Player;
    return *p;
}

std::optional<Clip> LoadSteamClick() {
    const char* home = std::getenv("HOME");
    const char* xdg = std::getenv("XDG_DATA_HOME");
    for (const std::string& path : ClickPaths(home ? home : "", xdg ? xdg : "")) {
        std::ifstream f(path, std::ios::binary);
        if (!f) continue;
        const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
        auto clip = DecodeWav(bytes, kClickGain, kClickMaxMs, kClickFadeMs);
        if (clip) {
            RT_LOG(RT_TAG_AUDIO) << "menu sounds: Steam's click, "
                                 << clip->samples.size() / 2 * 1000 / static_cast<std::size_t>(clip->rate) << " ms at "
                                 << clip->rate << " Hz" << std::endl;
            return clip;
        }
        RT_LOG(RT_TAG_AUDIO) << "menu sounds: " << path << " is no 16-bit PCM WAVE file" << std::endl;
    }
    return std::nullopt;
}

// Every cue at one rate: the click's, if it is Steam's.
std::array<Clip, kCueCount> BuildCues(int& rate) {
    std::array<Clip, kCueCount> cues{};
    rate = kSynthRate;
    if (auto steam = LoadSteamClick(); steam && steam->rate >= 8000) {
        rate = steam->rate;
        cues[static_cast<std::size_t>(Cue::Click)] = std::move(*steam);
    } else {
        RT_LOG(RT_TAG_AUDIO) << "menu sounds: no Steam click, the click is made here" << std::endl;
        cues[static_cast<std::size_t>(Cue::Click)] = SynthesizeCue(Cue::Click, rate);
    }
    for (std::size_t i = 1; i < kCueCount; ++i) cues[i] = SynthesizeCue(static_cast<Cue>(i), rate);
    return cues;
}

void Run() {
    Player& p = P();
    bool loaded = false;
    int rate = kSynthRate;
    std::array<Clip, kCueCount> cues{};
    std::vector<int16_t> scratch;
    bool audio_init = false;
    bool audio_failed = false;
    SDL_AudioStream* stream = nullptr;
    auto last = std::chrono::steady_clock::now();
    std::unique_lock lock{p.mutex};
    while (!p.quit) {
        const auto ready = [&p] { return p.quit || p.has_cue || p.prepare; };
        if (stream) {
            p.cv.wait_until(lock, last + kIdle, ready);
        } else {
            p.cv.wait(lock, ready);
        }
        if (p.quit) break;
        const bool play = std::exchange(p.has_cue, false);
        const Cue cue = p.pending_cue;
        const float gain = p.pending_gain;
        const bool wanted = play || std::exchange(p.prepare, false);
        lock.unlock();
        if (wanted) last = std::chrono::steady_clock::now();
        if (wanted && !loaded) {
            loaded = true;
            cues = BuildCues(rate);
        }
        const std::size_t idx = static_cast<std::size_t>(cue) < kCueCount ? static_cast<std::size_t>(cue) : 0u;
        if (wanted && !audio_failed && !stream) {
            if (!audio_init) {
                audio_init = SDL_InitSubSystem(SDL_INIT_AUDIO);
                if (!audio_init) {
                    RT_LOG(RT_TAG_AUDIO) << "menu sounds: no SDL audio: " << SDL_GetError() << std::endl;
                    audio_failed = true;
                }
            }
            if (audio_init) {
                SDL_AudioSpec spec{};
                spec.format = SDL_AUDIO_S16;
                spec.channels = 2;
                spec.freq = rate;
                stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
                if (!stream || !SDL_ResumeAudioStreamDevice(stream)) {
                    RT_LOG(RT_TAG_AUDIO) << "menu sounds: no audio stream: " << SDL_GetError() << std::endl;
                    if (stream) SDL_DestroyAudioStream(stream);
                    stream = nullptr;
                    audio_failed = true;
                }
            }
        }
        if (play && stream && gain > 0.0f && !cues[idx].samples.empty()) {
            ApplyGain(cues[idx], gain, scratch);
            SDL_ClearAudioStream(stream); // a cue still playing is cut, never queued behind
            SDL_PutAudioStreamData(stream, scratch.data(), static_cast<int>(scratch.size() * sizeof(int16_t)));
            RT_LOG(RT_TAG_AUDIO) << "menu sounds: cue " << idx << " at gain " << gain << std::endl;
        }
        if (!wanted && stream && std::chrono::steady_clock::now() - last >= kIdle) {
            SDL_DestroyAudioStream(stream);
            stream = nullptr;
        }
        lock.lock();
    }
    if (stream) SDL_DestroyAudioStream(stream);
    if (audio_init) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void Signal(bool play, Cue cue, float gain) {
    Player& p = P();
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        if (!p.started) {
            p.started = true;
            p.quit = false;
            p.thread = std::thread(Run);
        }
        if (play) {
            p.has_cue = true;
            p.pending_cue = cue;
            p.pending_gain = gain;
        } else {
            p.prepare = true;
        }
    }
    p.cv.notify_one();
}

} // namespace

void Prepare() {
    if (Enabled()) Signal(false, Cue::Click, 1.0f);
}

void Play(Cue cue, float gain) {
    if (Enabled() && gain > 0.0f) Signal(true, cue, gain);
}

void PlayEvents(Dispatcher& dispatcher, const std::vector<Event>& events, int64_t now_ns, float gain) {
    if (!Enabled()) return;
    for (const Event event : events) {
        if (const auto cue = dispatcher.Next(event, now_ns)) Play(*cue, gain);
    }
}

void Shutdown() {
    Player& p = P();
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        if (!p.started) return;
        p.quit = true;
    }
    p.cv.notify_one();
    if (p.thread.joinable()) p.thread.join();
    std::lock_guard<std::mutex> lock(p.mutex);
    p.started = false;
}

} // namespace kf::md3::sound
