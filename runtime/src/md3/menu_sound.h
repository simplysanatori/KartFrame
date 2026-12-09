// KartFrame's menu sounds, ported from Azahar VR (src/frame_xr/ui_sound.*, Boto VR's copy in
// VideoCommon/VR/FrameUI/ui_sound.*) so the apps sound the same: a soft tick when the ray comes onto
// a control, a click when one is pressed, and one tone each for a tab and for going back. The click
// is Steam's own UI sound (steamui/sounds/deck_ui_navigation.wav, about 40 ms), read at run time from
// the Steam install on the machine; nothing of Valve's is bundled. Without it the click is made here
// like the others. They play through an SDL audio stream of their own, on a thread of their own: the
// menu only signals it (no file reading, decoding, allocation or audio calls on the menu's thread),
// and the game's audio thread is never touched.
//
// Copyright 2026 AzaharFrame contributors (the cues and the WAVE reader, ported from Azahar VR) and KartFrame
// contributors. Licensed under GPLv3 or any later version.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "md3/settings_menu.h"

namespace kf::md3::sound {

enum class Cue : uint8_t {
    Click = 0,
    Hover = 1,
    ToggleOn = 2,
    ToggleOff = 3,
    Tab = 4,
    Back = 5,
    Count = 6,
};

/// The cue of a menu event (what the menu reports in SettingsMenu::TakeEvents).
Cue CueFor(Event event);

/// Which events sound and how often: the ticks of a fast sweep of the ray over the rows are thinned
/// to one in 65 ms (Azahar VR's), everything else always sounds.
class Dispatcher {
public:
    static constexpr int64_t kHoverGapNs = 65'000'000;
    /// The cue to play for `event` at `now_ns`, or nothing.
    std::optional<Cue> Next(Event event, int64_t now_ns);

private:
    int64_t last_hover_ns = INT64_MIN;
};

/// A sound, ready to play: interleaved stereo signed 16-bit samples at `rate`.
struct Clip {
    int rate = 0;
    std::vector<int16_t> samples;
};

/// A soft, short stereo cue at `rate` Hz (pure, unit tested).
Clip SynthesizeCue(Cue cue, int rate = 48000);

/// A RIFF/WAVE file of 16-bit PCM (mono or stereo) as a Clip: cut to `max_ms` with a linear fade over
/// its last `fade_ms`, every sample times `gain`. Nothing for any other file.
std::optional<Clip> DecodeWav(const std::vector<uint8_t>& bytes, float gain, int max_ms, int fade_ms);

/// Where the click may be, in order: Steam's data folder under XDG_DATA_HOME (or ~/.local/share), then
/// ~/.steam/steam.
std::vector<std::string> ClickPaths(const std::string& home, const std::string& xdg_data_home);

/// `clip` times `gain` (0 to 1) into `out` (resized to fit): what the player queues. Mute and the
/// master volume come in as the gain.
void ApplyGain(const Clip& clip, float gain, std::vector<int16_t>& out);

// ---- The player (menu_sound_player.cpp) ----

/// Menu sounds on or off (config audio.menu_sounds). Any thread.
void SetEnabled(bool on);
bool Enabled();
/// Loads the sounds and opens the audio device ahead of the first Play. Any thread; returns at once.
void Prepare();
/// Plays a cue at `gain` (the master volume, 0 while muted) when Menu sounds is on, cutting any cue
/// still playing. Any thread; never blocks.
void Play(Cue cue, float gain);
/// Plays the cue of each event of the menu through `dispatcher`.
void PlayEvents(Dispatcher& dispatcher, const std::vector<Event>& events, int64_t now_ns, float gain);
/// Stops the thread and closes the device (at shutdown).
void Shutdown();

} // namespace kf::md3::sound
