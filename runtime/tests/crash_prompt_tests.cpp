// The crash question (runtime/src/vr/crash_prompt.inl) against a report folder laid out as
// frame/tools/crash-report.py prepare writes it: it is pending only with whats-sent.txt and no answer,
// offers Send Report only with `sendable`, draws in a headless ImGui frame, and Send Report / Don't Send
// write the answer the launch wrapper acts on (frame/kartframe.sh crash_answer).
#include <imgui.h>

#include "runtime_config.h"
#include "runtime_log.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

thread_local ImGuiContext* AuroraImGuiContext = nullptr;

#include "../src/vr/crash_prompt.inl"

namespace {
int g_failures = 0;

void Check(bool condition, const char* what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}

void Write(const std::filesystem::path& path, const std::string& text) { std::ofstream(path) << text; }

std::string Read(const std::filesystem::path& path) {
    std::ifstream file(path);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

// A fresh report folder; `sendable` when the release has a DSN.
std::filesystem::path Report(const std::filesystem::path& root, const char* name, bool sendable) {
    const auto dir = root / name;
    std::filesystem::create_directories(dir);
    Write(dir / "whats-sent.txt", "Reason: SIGSEGV at address 0x8\n");
    Write(dir / "summary.txt", "The game crashed (SIGSEGV).");
    if (sendable) Write(dir / "sendable", "");
    return dir;
}

void Load(const std::filesystem::path& dir) {
    setenv("KARTFRAME_CRASH_DIR", dir.c_str(), 1);
    g_crashPrompt = {};
}

void DrawOnce() {
    ImGui::GetIO().DisplaySize = {1024, 768};
    ImGui::NewFrame();
    ImGui::Begin("crash");
    DrawCrashPrompt();
    ImGui::End();
    ImGui::Render();
}
} // namespace

int main() {
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    char pattern[] = "/tmp/kf-crash-prompt-XXXXXX";
    const std::filesystem::path root = mkdtemp(pattern);

    unsetenv("KARTFRAME_CRASH_DIR");
    g_crashPrompt = {};
    Check(!CrashPromptPending(), "no KARTFRAME_CRASH_DIR: no question");

    const auto send = Report(root, "send", true);
    Load(send);
    Check(CrashPromptPending(), "a prepared report: the question is pending");
    Check(g_crashPrompt.sendable, "with sendable: Send Report is offered");
    Check(g_crashPrompt.summary == "The game crashed (SIGSEGV).", "the summary line is read");
    Check(g_crashPrompt.details.find("SIGSEGV") != std::string::npos, "See What's Sent has whats-sent.txt");
    g_crashPrompt.showDetails = true;
    DrawOnce();
    Check(CrashPromptPending(), "drawing alone answers nothing");
    CrashPromptAnswer("send");
    Check(Read(send / "answer") == "send\n", "Send Report writes answer = send");
    Check(!std::filesystem::exists(send / "answer.tmp"), "the answer is renamed into place");
    Check(!CrashPromptPending(), "answered: the question is gone");
    Load(send);
    Check(!CrashPromptPending(), "an answered report is not asked again");

    const auto dont = Report(root, "dont", false);
    Load(dont);
    Check(CrashPromptPending() && !g_crashPrompt.sendable, "without sendable: no Send Report");
    DrawOnce();
    CrashPromptAnswer("dont");
    Check(Read(dont / "answer") == "dont\n", "Don't Send writes answer = dont");

    const auto missing = root / "gone";
    std::filesystem::create_directories(missing);
    Load(missing);
    Check(!CrashPromptPending(), "a folder without whats-sent.txt asks nothing");

    std::filesystem::remove_all(root);
    ImGui::DestroyContext();
    std::cout << g_failures << " failure(s)\n";
    return g_failures == 0 ? 0 : 1;
}
