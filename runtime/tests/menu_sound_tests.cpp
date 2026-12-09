// The settings menu's sounds (runtime/src/md3/menu_sound.h): which pointer events the menu reports,
// the event to cue mapping, the thinning of the ray's ticks, the cues and the WAVE reader, the gain
// that follows Mute and Master, and the audio.menu_sounds setting.
#include "md3/md3_fonts.h"
#include "md3/menu_sound.h"
#include "md3/settings_menu.h"
#include "runtime_config.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace sound = kf::md3::sound;
using kf::md3::Event;
using kf::md3::Pointer;
using kf::md3::Row;
using kf::md3::SettingsMenu;
using kf::md3::Tab;

namespace {
int g_failures = 0;
void Check(bool condition, const char* what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}

struct State {
    bool sw = false, quiet = false;
    float slider = 50.0f;
    int seg = 0, menu = 0, button = 0, close = 0;
    bool developer = true;
};

Row Make(Row::Kind kind, const char* label) {
    Row r;
    r.kind = kind;
    r.label = label;
    return r;
}

std::vector<Tab> Build(State& s) {
    Tab a{"Race", kf::md3::Icon::kSportsMotorsports, "Race", {}};
    Row r = Make(Row::Kind::Switch, "Switch");
    r.get_bool = [&] { return s.sw; };
    r.set_bool = [&](bool v) { s.sw = v; };
    a.rows.push_back(r);
    r = Make(Row::Kind::Switch, "Quiet switch");
    r.press_sound = Row::PressSound::Silent;
    r.get_bool = [&] { return s.quiet; };
    r.set_bool = [&](bool v) { s.quiet = v; };
    a.rows.push_back(r);
    r = Make(Row::Kind::Slider, "Slider");
    r.min = 0.0f;
    r.max = 100.0f;
    r.step = 1.0f;
    r.get_float = [&] { return s.slider; };
    r.set_float = [&](float v) { s.slider = v; };
    r.format = [](float v) { return std::to_string(static_cast<int>(std::lround(v))); };
    a.rows.push_back(r);
    r = Make(Row::Kind::Segmented, "Segments");
    r.options = {"One", "Two", "Three"};
    r.get_index = [&] { return s.seg; };
    r.set_index = [&](int v) { s.seg = v; };
    a.rows.push_back(r);
    r = Make(Row::Kind::Button, "Button");
    r.action = [&] { ++s.button; };
    a.rows.push_back(r);
    r = Make(Row::Kind::Text, "Only text.");
    a.rows.push_back(r);
    r = Make(Row::Kind::Section, "Developer");
    r.expanded = &s.developer;
    a.rows.push_back(r);
    Tab b{"Audio", kf::md3::Icon::kVolumeUp, "Audio", {}};
    return {a, b};
}

std::vector<Row> Header(State& s) {
    Row close = Make(Row::Kind::Button, "Close");
    close.icon = kf::md3::Icon::kClose;
    close.press_sound = Row::PressSound::Back;
    close.action = [&] { ++s.close; };
    Row recenter = Make(Row::Kind::Button, "Recenter");
    recenter.action = [] {};
    return {close, recenter};
}

const SettingsMenu::Item* Find(const std::vector<SettingsMenu::Item>& items, SettingsMenu::Item::Part part,
                               int index, int segment = -1) {
    for (const auto& it : items) {
        if (it.part == part && it.index == index && it.segment == segment) return &it;
    }
    return nullptr;
}

// Events of `frames`: pointer frames (press then release when `click`).
std::vector<Event> Touch(SettingsMenu& m, State& s, const kf::md3::Rect& r, bool click) {
    const float px = m.Px();
    Pointer p{true, r.Cx() * px, r.Cy() * px, false, 0.0f};
    m.Update(Build(s), Header(s), p); // the ray arrives
    if (click) {
        p.down = true;
        m.Update(Build(s), Header(s), p);
        p.down = false;
        m.Update(Build(s), Header(s), p);
    }
    return m.TakeEvents();
}

void Away(SettingsMenu& m, State& s) {
    m.Update(Build(s), Header(s), Pointer{});
    m.TakeEvents();
}

bool Is(const std::vector<Event>& got, std::initializer_list<Event> want) {
    return got == std::vector<Event>(want);
}

void WavePut32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void WavePut16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}
// A WAVE file of `frames` frames, every sample `value`, with a chunk before "fmt " to skip.
std::vector<uint8_t> Wav(int channels, int rate, int frames, int16_t value, int bits = 16) {
    std::vector<uint8_t> b{'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E'};
    b.insert(b.end(), {'L', 'I', 'S', 'T'});
    WavePut32(b, 3);
    b.insert(b.end(), {1, 2, 3, 0}); // odd size: padded
    b.insert(b.end(), {'f', 'm', 't', ' '});
    WavePut32(b, 16);
    WavePut16(b, 1);
    WavePut16(b, static_cast<uint16_t>(channels));
    WavePut32(b, static_cast<uint32_t>(rate));
    WavePut32(b, static_cast<uint32_t>(rate * channels * bits / 8));
    WavePut16(b, static_cast<uint16_t>(channels * bits / 8));
    WavePut16(b, static_cast<uint16_t>(bits));
    b.insert(b.end(), {'d', 'a', 't', 'a'});
    WavePut32(b, static_cast<uint32_t>(frames * channels * 2));
    for (int i = 0; i < frames * channels; i++) WavePut16(b, static_cast<uint16_t>(value));
    return b;
}

RuntimeUserConfig Parse(const std::string& text) {
    std::istringstream input(text);
    return RuntimeConfigFile::ParseConfig(input);
}
} // namespace

int main() {
    SettingsMenu menu(1440, 1080, 1.8f);
    State s;
    Pointer none;
    menu.Update(Build(s), Header(s), none);
    Check(menu.TakeEvents().empty(), "an idle menu reports nothing");
    menu.Update(Build(s), Header(s), none);
    Check(menu.TakeEvents().empty(), "a menu with no pointer on it stays silent, so a closed menu is silent");

    // Events of the menu.
    auto items = menu.Layout(Build(s), Header(s));
    const auto* sw = Find(items, SettingsMenu::Item::Part::Row, 0);
    const auto* quiet = Find(items, SettingsMenu::Item::Part::Row, 1);
    const auto* slider = Find(items, SettingsMenu::Item::Part::Row, 2);
    const auto* seg = Find(items, SettingsMenu::Item::Part::Row, 3, 1);
    const auto* button = Find(items, SettingsMenu::Item::Part::Row, 4);
    const auto* section = Find(items, SettingsMenu::Item::Part::Row, 6);
    const auto* rail = Find(items, SettingsMenu::Item::Part::Rail, 1);
    const auto* close = Find(items, SettingsMenu::Item::Part::Header, 0);
    const auto* recenter = Find(items, SettingsMenu::Item::Part::Header, 1);
    Check(sw && quiet && slider && seg && button && section && rail && close && recenter,
          "every kind of control is a target");
    if (!(sw && quiet && slider && seg && button && section && rail && close && recenter)) return 1;

    Check(Is(Touch(menu, s, sw->rect, false), {Event::Hover}), "the ray onto a switch: a tick");
    {
        const float px = menu.Px();
        Pointer p{true, sw->rect.Cx() * px, sw->rect.Cy() * px, false, 0.0f};
        menu.Update(Build(s), Header(s), p);
        Check(menu.TakeEvents().empty(), "staying on the same control: no more ticks");
    }
    Away(menu, s);
    Check(Is(Touch(menu, s, sw->rect, true), {Event::Hover, Event::Press}) && s.sw,
          "a click on a switch: tick, then press, and it switched");
    Away(menu, s);
    Check(Is(Touch(menu, s, quiet->rect, true), {Event::Hover}) && s.quiet,
          "a silent row (Menu sounds plays its own) gives the tick but no press");
    Away(menu, s);
    Check(Is(Touch(menu, s, seg->rect, true), {Event::Hover, Event::Press}) && s.seg == 1,
          "a segmented button: press");
    Away(menu, s);
    Check(Is(Touch(menu, s, button->rect, true), {Event::Hover, Event::Press}) && s.button == 1,
          "a button: press");
    Away(menu, s);
    Check(Is(Touch(menu, s, section->rect, true), {Event::Hover, Event::Tab}) && !s.developer,
          "a section: tab sound");
    Away(menu, s);
    Check(Is(Touch(menu, s, rail->rect, true), {Event::Hover, Event::Tab}) && menu.ActiveTab() == 1,
          "a tab of the rail: tab sound");
    menu.SetActiveTab(0);
    Away(menu, s);
    Check(Is(Touch(menu, s, close->rect, true), {Event::Hover, Event::Back}) && s.close == 1,
          "Close: the back sound");
    Away(menu, s);
    Check(Is(Touch(menu, s, recenter->rect, true), {Event::Hover, Event::Press}), "Recenter: a press");
    Away(menu, s);

    // A slider: the grab presses once, dragging is silent (no step sounds), the release is silent.
    {
        const float px = menu.Px();
        Pointer p{true, (slider->rect.x0 + 4.0f) * px, slider->rect.Cy() * px, false, 0.0f};
        menu.Update(Build(s), Header(s), p);
        Check(Is(menu.TakeEvents(), {Event::Hover}), "the ray onto a slider: a tick");
        p.down = true;
        menu.Update(Build(s), Header(s), p);
        Check(Is(menu.TakeEvents(), {Event::Press}), "grabbing a slider: one press");
        p.x = (slider->rect.x0 + (slider->rect.W() - 132.0f) * 0.75f) * px;
        menu.Update(Build(s), Header(s), p);
        p.x = (slider->rect.x0 + (slider->rect.W() - 132.0f) * 0.25f) * px;
        menu.Update(Build(s), Header(s), p);
        Check(menu.TakeEvents().empty(), "dragging it: no sound for each step");
        p.down = false;
        menu.Update(Build(s), Header(s), p);
        Check(menu.TakeEvents().empty(), "letting go of it: silent");
    }

    // An unread page cannot grow without end.
    {
        SettingsMenu dialog(1440, 1080, 1.8f);
        const float px = dialog.Px();
        for (int i = 0; i < 400; ++i) {
            const auto& it = (i % 2) ? *sw : *button;
            Pointer p{true, it.rect.Cx() * px, it.rect.Cy() * px, false, 0.0f};
            dialog.Update(Build(s), Header(s), p);
        }
        Check(dialog.TakeEvents().size() <= 64, "events kept for the caller are capped");
    }

    // Event to cue.
    Check(sound::CueFor(Event::Hover) == sound::Cue::Hover, "hover plays the tick");
    Check(sound::CueFor(Event::Press) == sound::Cue::Click, "a press plays the click");
    Check(sound::CueFor(Event::Tab) == sound::Cue::Tab, "a tab plays the tab tone");
    Check(sound::CueFor(Event::Back) == sound::Cue::Back, "back plays the back tone");

    // The ticks of a fast sweep are thinned to one in 65 ms; presses never.
    {
        sound::Dispatcher d;
        constexpr int64_t ms = 1'000'000;
        Check(d.Next(Event::Hover, 1000 * ms) == sound::Cue::Hover, "the first tick sounds");
        Check(!d.Next(Event::Hover, 1030 * ms), "a tick 30 ms after is dropped");
        Check(d.Next(Event::Press, 1031 * ms) == sound::Cue::Click, "a press is never thinned");
        Check(!d.Next(Event::Hover, 1064 * ms), "a tick 64 ms after the last is dropped");
        Check(d.Next(Event::Hover, 1065 * ms) == sound::Cue::Hover, "a tick 65 ms after sounds");
        Check(d.Next(Event::Tab, 1066 * ms) == sound::Cue::Tab, "tab sounds at once");
    }

    // The cues.
    for (int c = 0; c < static_cast<int>(sound::Cue::Count); ++c) {
        const sound::Clip clip = sound::SynthesizeCue(static_cast<sound::Cue>(c), 48000);
        int peak = 0;
        for (const int16_t v : clip.samples) peak = std::max(peak, std::abs(static_cast<int>(v)));
        const std::size_t frames = clip.samples.size() / 2;
        Check(clip.rate == 48000 && frames >= 600 && frames <= 2000 && peak > 500 && peak < 9000 &&
                  clip.samples[0] == clip.samples[1] && std::abs(clip.samples[clip.samples.size() - 2]) < 100,
              "a cue is short, soft, stereo and ends without a pop");
    }
    Check(sound::SynthesizeCue(sound::Cue::Hover, 1).rate == 8000, "a silly rate is clamped");

    // The WAVE reader.
    {
        const auto clip = sound::DecodeWav(Wav(2, 44100, 44100, 10000), 0.5f, 150, 40);
        Check(clip && clip->rate == 44100 && clip->samples.size() == 44100u * 150 / 1000 * 2 && clip->samples[0] == 5000,
              "a WAVE is cut to 150 ms and quieter by the gain");
        const std::size_t frames = clip ? clip->samples.size() / 2 : 0;
        Check(clip && clip->samples[(frames - 1) * 2] < 50, "and fades to nothing at its end");
        const auto mono = sound::DecodeWav(Wav(1, 48000, 480, -8000), 1.0f, 150, 0);
        Check(mono && mono->samples.size() == 960 && mono->samples[0] == -8000 && mono->samples[1] == -8000,
              "mono becomes stereo and a short file stays short");
        Check(!sound::DecodeWav(Wav(2, 48000, 100, 1, 8), 1.0f, 150, 0), "8-bit is refused");
        Check(!sound::DecodeWav({'n', 'o', 'p', 'e'}, 1.0f, 150, 0), "a file that is no WAVE is refused");
        Check(!sound::DecodeWav(Wav(2, 4000, 100, 1), 1.0f, 150, 0), "a silly rate is refused");
    }

    // Where the click is read from (a made-up home).
    {
        const auto paths = sound::ClickPaths("/home/x", "/data");
        Check(paths.size() == 3 && paths[0] == "/data/Steam/steamui/sounds/deck_ui_navigation.wav" &&
                  paths[1] == "/home/x/.local/share/Steam/steamui/sounds/deck_ui_navigation.wav" &&
                  paths[2] == "/home/x/.steam/steam/steamui/sounds/deck_ui_navigation.wav",
              "the click is looked for under XDG_DATA_HOME, ~/.local/share, then ~/.steam/steam");
        Check(sound::ClickPaths("/home/x", "").size() == 2 && sound::ClickPaths("", "").empty(),
              "no XDG_DATA_HOME and no HOME: fewer places");
    }

    // The mixer: what is queued is the cue times the gain (Master, 0 while muted).
    {
        const sound::Clip clip = sound::SynthesizeCue(sound::Cue::Click, 48000);
        std::vector<int16_t> out;
        sound::ApplyGain(clip, 1.0f, out);
        Check(out == clip.samples, "full gain leaves the cue as it is");
        sound::ApplyGain(clip, 0.5f, out);
        bool half = out.size() == clip.samples.size();
        for (std::size_t i = 0; half && i < out.size(); ++i) {
            half = std::abs(out[i] - std::lround(clip.samples[i] * 0.5f)) <= 1;
        }
        Check(half, "half the master volume halves it");
        sound::ApplyGain(clip, 0.0f, out);
        bool silent = true;
        for (const int16_t v : out) silent = silent && v == 0;
        Check(silent, "muted: silence");
        sound::ApplyGain(clip, 7.0f, out);
        Check(out == clip.samples, "a gain over 1 is held at 1");
    }

    // The switch (the player itself needs SDL audio: tried in the mock run).
    Check(sound::Enabled(), "Menu sounds start on");
    sound::SetEnabled(false);
    Check(!sound::Enabled(), "Menu sounds off");
    sound::SetEnabled(true);
    Check(sound::Enabled(), "Menu sounds on");

    // The setting: audio.menu_sounds, on unless the config says off.
    Check(!Parse("[audio]\n").audioMenuSounds.has_value(), "no key: not set, so the default");
    Check(Parse("[audio]\nmenu_sounds = false\n").audioMenuSounds == false, "menu_sounds = false is read");
    Check(Parse("[audio]\nmenu_sounds = true\n").audioMenuSounds == true, "menu_sounds = true is read");
    Check(RuntimeConfigFile::AudioMenuSounds(true) == true, "the default is on");
    Check(!Parse("[audio]\nui_volume = 0.5\n").audioMenuSounds.has_value(), "the game's UI volume is a different key");

    std::cout << (g_failures == 0 ? "all passed\n" : "FAILED\n");
    return g_failures == 0 ? 0 : 1;
}
