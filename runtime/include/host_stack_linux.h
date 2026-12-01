#pragma once
// KartFrame crash reports (frame/tools/crash-report.py), desktop Linux only: the host stack written into
// the game's crash files. Each frame as its address and image offset, then every image a frame is in with
// its load address, size and GNU build id, which is what Sentry needs to name the functions from the
// uploaded symbols. With a fault pc (a fatal signal) the stack starts there, else after the kernel's
// signal return trampoline when it is in the vDSO (arm64), so the handler's own frames are left out.
// A header so that runtime/tests/host_stack_tests.cpp runs this exact code on a real SIGSEGV/SIGABRT.
// Not async-signal-safe (allocation, streams): the game's handlers bound it with alarm(10).
#if defined(__linux__) && !defined(__ANDROID__)
#include <elf.h>
#include <execinfo.h>
#include <link.h>
#include <sys/auxv.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace mkw::crash {

// The first backtrace() loads libgcc_s's unwinder; call this at start, never inside a signal handler.
inline void WarmUpHostStack() {
    void* warmUp[2];
    (void)backtrace(warmUp, 2);
}

// framesToSkip: frames above the caller to leave out (0 starts at the caller), when no fault pc or
// vDSO trampoline is found on the stack.
[[gnu::noinline]] inline std::string FormatHostStack(unsigned framesToSkip, uintptr_t faultPc) {
    struct HostImage {
        uintptr_t start = 0;
        uintptr_t end = 0;
        std::string path;
        std::string buildId;
    };
    std::vector<HostImage> images;
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* data) -> int {
        HostImage image;
        uintptr_t low = UINTPTR_MAX;
        uintptr_t high = 0;
        for (int i = 0; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr)& header = info->dlpi_phdr[i];
            if (header.p_type == PT_LOAD) {
                low = std::min<uintptr_t>(low, header.p_vaddr);
                high = std::max<uintptr_t>(high, header.p_vaddr + header.p_memsz);
            } else if (header.p_type == PT_NOTE && image.buildId.empty()) {
                const char* note = reinterpret_cast<const char*>(info->dlpi_addr + header.p_vaddr);
                const char* const notesEnd = note + header.p_memsz;
                while (note + sizeof(ElfW(Nhdr)) <= notesEnd) {
                    const auto* nhdr = reinterpret_cast<const ElfW(Nhdr)*>(note);
                    const char* name = note + sizeof(ElfW(Nhdr));
                    const unsigned char* desc =
                        reinterpret_cast<const unsigned char*>(name + ((nhdr->n_namesz + 3u) & ~3u));
                    if (nhdr->n_type == NT_GNU_BUILD_ID && nhdr->n_namesz == 4 && std::memcmp(name, "GNU", 4) == 0) {
                        static constexpr char kHex[] = "0123456789abcdef";
                        for (uint32_t b = 0; b < nhdr->n_descsz; ++b) {
                            image.buildId += kHex[desc[b] >> 4];
                            image.buildId += kHex[desc[b] & 15];
                        }
                        break;
                    }
                    note = reinterpret_cast<const char*>(desc) + ((nhdr->n_descsz + 3u) & ~3u);
                }
            }
        }
        if (high == 0) {
            return 0;
        }
        image.start = info->dlpi_addr + low;
        image.end = info->dlpi_addr + high;
        image.path = info->dlpi_name != nullptr ? info->dlpi_name : "";
        static_cast<std::vector<HostImage>*>(data)->push_back(std::move(image));
        return 0;
    }, &images);
    if (!images.empty() && images.front().path.empty()) {
        std::error_code ec;
        images.front().path = std::filesystem::read_symlink("/proc/self/exe", ec).string();
    }
    const uintptr_t vdso = static_cast<uintptr_t>(getauxval(AT_SYSINFO_EHDR));
    const auto imageOf = [&](uintptr_t address) -> const HostImage* {
        for (const HostImage& image : images) {
            if (address >= image.start && address < image.end) return &image;
        }
        return nullptr;
    };

    void* frames[64]{};
    const int captured = backtrace(frames, static_cast<int>(std::size(frames)));
    std::ostringstream out;
    if (captured <= 0) {
        out << "[runtime] host stack trace unavailable (backtrace returned nothing)\n";
        return out.str();
    }
    int first = std::min<int>(static_cast<int>(framesToSkip) + 1, captured);
    for (int i = 0; i < captured; ++i) {
        const uintptr_t address = reinterpret_cast<uintptr_t>(frames[i]);
        const HostImage* image = imageOf(address);
        if ((faultPc != 0 && address == faultPc) || (image != nullptr && vdso != 0 && image->start == vdso)) {
            first = (faultPc != 0 && address == faultPc) ? i : std::min(i + 1, captured - 1);
            break;
        }
    }
    std::vector<const HostImage*> used;
    out << "[runtime] host stack trace (most recent call first):\n";
    for (int i = first; i < captured; ++i) {
        const uintptr_t address = reinterpret_cast<uintptr_t>(frames[i]);
        const HostImage* image = imageOf(address);
        out << "  #" << std::setw(2) << std::setfill('0') << (i - first) << std::setfill(' ') << " pc 0x" << std::hex
            << address;
        if (image != nullptr) {
            const std::string& path = image->path;
            out << ' ' << path.substr(path.find_last_of('/') + 1) << "+0x" << (address - image->start);
            if (std::find(used.begin(), used.end(), image) == used.end()) used.push_back(image);
        }
        out << std::dec << '\n';
    }
    out << "[runtime] host images:\n";
    for (const HostImage* image : used) {
        out << "  image 0x" << std::hex << image->start << " 0x" << (image->end - image->start) << std::dec << ' '
            << (image->buildId.empty() ? "-" : image->buildId) << ' ' << image->path << '\n';
    }
    return out.str();
}

} // namespace mkw::crash
#endif
