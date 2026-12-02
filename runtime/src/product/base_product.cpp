#include "runtime_product.h"

#include "recomp_mod_loader.h"

namespace RuntimeProduct {

// The base game, unless the translated code linked into this executable registered a pack: then
// that pack, with the name and capabilities its profile gave it. Retro Rewind built this way
// (frame/setup.sh --profile retro-rewind) behaves as upstream's Retro Rewind product.
const Descriptor& Active() noexcept {
    static constexpr Descriptor base{Kind::BaseGame, "KartFrame", "base", false};
    const RecompMod::ProductRegistration* product = RecompMod::RegisteredProduct();
    if (!product) {
        return base;
    }
    static const Descriptor pack{
        (product->flags & RecompMod::kProductRetroRewind) != 0 ? Kind::RetroRewind : Kind::PulsarPack,
        product->displayName,
        product->id,
        (product->flags & RecompMod::kProductRetroWfc) != 0,
    };
    return pack;
}

} // namespace RuntimeProduct
