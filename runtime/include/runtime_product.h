#pragma once

#include <string>
#include <string_view>

namespace RuntimeProduct {

enum class Kind {
    BaseGame,
    RetroRewind,
    // Any other Pulsar pack (Mario Kart Wii Deluxe, ...), built from a profile or pack descriptor.
    PulsarPack,
};

struct Descriptor {
    Kind kind;
    std::string_view displayName;
    // The profile id ("retro-rewind", "deluxe-x"); "base" for the unmodded game.
    std::string_view id = "base";
    // Retro WFC online (Retro Rewind always; another pack when it was built with a payload).
    bool retroWfc = false;
};

// Each public executable links exactly one small provider definition. Keeping
// this selection out of target-wide preprocessor definitions lets the native
// runtime be compiled once and shared by every product. The base provider
// (src/product/base_product.cpp) is data-driven: a translated pack registers
// what it is (RecompMod::RegisterProduct), so the same object serves every pack.
const Descriptor& Active() noexcept;

inline bool IsRetroRewind() noexcept {
    return Active().kind == Kind::RetroRewind;
}

inline bool IsModded() noexcept {
    return Active().kind != Kind::BaseGame;
}

inline bool UsesRetroWfc() noexcept {
    const Descriptor& active = Active();
    return active.kind == Kind::RetroRewind || active.retroWfc;
}

// A file-name-safe name: "base", "retro_rewind", "deluxe_x".
inline std::string FileTag() {
    const Descriptor& active = Active();
    if (active.kind == Kind::BaseGame) {
        return "base";
    }
    if (active.kind == Kind::RetroRewind) {
        return "retro_rewind";
    }
    std::string tag;
    for (const char c : active.id) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        tag.push_back(keep ? c : '_');
    }
    return tag.empty() ? std::string("mod") : tag;
}

} // namespace RuntimeProduct
