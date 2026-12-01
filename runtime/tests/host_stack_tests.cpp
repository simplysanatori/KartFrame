// The crash record's host stack (runtime/include/host_stack_linux.h) on a real SIGSEGV and SIGABRT: a
// forked child crashes, its handler writes the record as runtime/src/main.cpp's handlers do, and the
// parent checks it. The SIGSEGV stack must start at the faulting function (no handler frames), the
// SIGABRT stack must hold the function that called abort(), and this executable's image line must carry
// its GNU build id (linked with -Wl,--build-id=sha1, as the game is).
//   mkw_host_stack_tests [DIR]   with DIR, the SIGSEGV record is also left as DIR/crash_sigsegv.txt
//                                (frame/test-wrapper-crash-report.sh sends it through the wrapper).
#include "host_stack_linux.h"

#include <signal.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>

namespace {
std::atomic<uintptr_t> g_faultPc{0};
std::string g_recordPath;
int g_failures = 0;

void Check(bool condition, const std::string& what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}

void WriteRecord(const char* reason) {
    std::ofstream file(g_recordPath, std::ios::trunc);
    file << "[runtime] fatal: " << reason << '\n' << mkw::crash::FormatHostStack(1, g_faultPc.load());
}

void OnSegv(int, siginfo_t*, void* context) {
    const auto* uc = static_cast<const ucontext_t*>(context);
#if defined(__aarch64__)
    g_faultPc.store(static_cast<uintptr_t>(uc->uc_mcontext.pc));
#elif defined(__x86_64__)
    g_faultPc.store(static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]));
#else
    (void)uc;
#endif
    WriteRecord("sigsegv");
    // SA_RESETHAND: returning runs the faulting store again, now with the default action.
}

void OnAbort(int) { WriteRecord("sigabrt"); }

[[gnu::noinline]] void CrashHere() {
    volatile uintptr_t address = 8;
    *reinterpret_cast<volatile int*>(address) = 1;
}

[[gnu::noinline]] void AbortHere() {
    std::abort();
    asm volatile("");
}

std::string ReadFile(const std::string& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// Runs crash() in a child; the record it wrote, and the signal that ended it.
std::string RunChild(int sig, void (*crash)(), int& endedBy) {
    endedBy = 0;
    std::remove(g_recordPath.c_str());
    const pid_t pid = fork();
    if (pid == 0) {
        mkw::crash::WarmUpHostStack();
        struct sigaction action {};
        sigemptyset(&action.sa_mask);
        if (sig == SIGSEGV) {
            action.sa_sigaction = OnSegv;
            action.sa_flags = SA_SIGINFO | SA_RESETHAND;
        } else {
            action.sa_handler = OnAbort;
            action.sa_flags = SA_RESETHAND;
        }
        sigaction(sig, &action, nullptr);
        crash();
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFSIGNALED(status)) endedBy = WTERMSIG(status);
    return ReadFile(g_recordPath);
}

struct Frame {
    uintptr_t pc = 0;
    std::string image;
};

std::vector<Frame> Frames(const std::string& record) {
    std::vector<Frame> frames;
    const std::regex line(R"(^\s*#\d+ pc 0x([0-9a-f]+)(?: (\S+)\+0x[0-9a-f]+)?$)");
    std::istringstream in(record);
    for (std::string text; std::getline(in, text);) {
        std::smatch m;
        if (std::regex_match(text, m, line)) frames.push_back({std::stoull(m[1].str(), nullptr, 16), m[2].str()});
    }
    return frames;
}

bool In(uintptr_t pc, void (*function)()) {
    const auto start = reinterpret_cast<uintptr_t>(function);
    return pc >= start && pc < start + 96;
}

void CheckImages(const std::string& record, const std::string& exeName, const char* what) {
    const std::regex image("^  image 0x[0-9a-f]+ 0x[0-9a-f]+ ([0-9a-f]{40}) (.*/)?" + exeName + "$",
                           std::regex::multiline);
    Check(std::regex_search(record, image), std::string(what) + ": this executable's image line has its GNU build id");
}
} // namespace

int main(int argc, char** argv) {
    std::error_code ec;
    const std::string exe = std::filesystem::read_symlink("/proc/self/exe", ec).string();
    const std::string exeName = exe.substr(exe.find_last_of('/') + 1);
    std::string dir;
    if (argc > 1) {
        dir = argv[1];
    } else {
        std::string pattern = (std::filesystem::temp_directory_path() / "kf-host-stack-XXXXXX").string();
        dir = mkdtemp(pattern.data()) != nullptr ? pattern : ".";
    }
    g_recordPath = dir + "/crash_sigsegv.txt";

    int endedBy = 0;
    const std::string segv = RunChild(SIGSEGV, CrashHere, endedBy);
    Check(endedBy == SIGSEGV, "SIGSEGV: the child ended by SIGSEGV");
    Check(segv.find("[runtime] host stack trace (most recent call first):") != std::string::npos,
          "SIGSEGV: the record has the host stack");
    const auto segvFrames = Frames(segv);
    Check(!segvFrames.empty() && In(segvFrames.front().pc, CrashHere),
          "SIGSEGV: the stack starts at the faulting function, without the handler's frames");
    Check(!segvFrames.empty() && segvFrames.front().image == exeName, "SIGSEGV: frame #00 names this executable");
    CheckImages(segv, exeName, "SIGSEGV");

    g_faultPc.store(0);
    g_recordPath = dir + "/kf-host-stack-sigabrt.txt";
    const std::string abrt = RunChild(SIGABRT, AbortHere, endedBy);
    Check(endedBy == SIGABRT, "SIGABRT: the child ended by SIGABRT");
    bool caller = false;
    for (const Frame& frame : Frames(abrt)) caller = caller || In(frame.pc, AbortHere);
    Check(caller, "SIGABRT: the stack holds the function that called abort()");
    CheckImages(abrt, exeName, "SIGABRT");
    std::remove(g_recordPath.c_str());
    if (argc <= 1) {
        std::remove((dir + "/crash_sigsegv.txt").c_str());
        rmdir(dir.c_str());
    }

    if (g_failures != 0) {
        std::cout << "--- SIGSEGV record\n" << segv << "--- SIGABRT record\n" << abrt;
    }
    std::cout << g_failures << " failure(s)\n";
    return g_failures == 0 ? 0 : 1;
}
