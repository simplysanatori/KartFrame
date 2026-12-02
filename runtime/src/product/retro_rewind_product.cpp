#include "runtime_product.h"

namespace RuntimeProduct {

const Descriptor& Active() noexcept {
    static constexpr Descriptor descriptor{
        Kind::RetroRewind,
        "Retro Rewind",
        "retro-rewind",
        true,
    };
    return descriptor;
}

} // namespace RuntimeProduct
