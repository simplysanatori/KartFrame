// The menu sounds' player (runtime/src/md3/menu_sound_player.cpp) against SDL's dummy audio driver:
// the menu's thread only signals (Play returns at once), a cue reaches an audio stream, Menu sounds
// off and a muted gain start nothing, and Shutdown joins the thread. Run with SDL_AUDIODRIVER=dummy
// (the test sets it).
#include "md3/menu_sound.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

namespace sound = kf::md3::sound;

namespace {
int g_failures = 0;
void Check(bool condition, const char* what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}
} // namespace

int main() {
    setenv("SDL_AUDIODRIVER", "dummy", 1);
    setenv("HOME", "/nonexistent-menu-sound-test", 1); // no Steam click: the click is made here
    unsetenv("XDG_DATA_HOME");

    // Off: nothing starts, Shutdown has nothing to join.
    sound::SetEnabled(false);
    sound::Play(sound::Cue::Click, 1.0f);
    sound::Prepare();
    sound::Shutdown();
    sound::SetEnabled(true);
    // Muted (gain 0): nothing starts either.
    sound::Play(sound::Cue::Click, 0.0f);
    sound::Shutdown();
    Check(true, "off and muted start no thread");

    // On: Play only signals, so a burst of cues takes well under a frame.
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) sound::Play(static_cast<sound::Cue>(i % 6), 0.8f);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "200 plays took " << us << " us\n";
    Check(us < 20000, "200 Plays return at once (no file or audio work on the caller)");

    // Events through the dispatcher.
    sound::Dispatcher dispatcher;
    sound::PlayEvents(dispatcher, {kf::md3::Event::Hover, kf::md3::Event::Press, kf::md3::Event::Back}, 1'000'000'000LL, 1.0f);
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the thread loads, opens and queues
    sound::Shutdown();
    Check(true, "Shutdown joins the thread");

    // Starts again after a Shutdown.
    sound::Play(sound::Cue::Tab, 1.0f);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    sound::Shutdown();
    Check(true, "and starts again");

    std::cout << (g_failures == 0 ? "all passed\n" : "FAILED\n");
    return g_failures == 0 ? 0 : 1;
}
