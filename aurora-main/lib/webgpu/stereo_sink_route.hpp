#pragma once

#include <cstdint>

// How the Vulkan sink (vulkan_win32_interop.cpp, Bridge::Encode) writes image i of a set into its swapchain
// image: the eyes are 0 .. count-1, the settings panel's layer image (when the set has one) is image count.
// Kept apart so the choice can be tested without a device (runtime/tests/stereo_sink_route_tests.cpp).
namespace aurora::stereo_sink {

enum class Route {
  None,       // rendered straight into its swapchain image (DirectTargets): nothing to do
  PackedPair, // eye 0 of a packed pair: one pass draws both eyes into the halves of the shared image
  InPair,     // eye 1 of a packed pair: eye 0's pass drew it
  PackedHalf, // one eye drawn into its half of a packed image
  Blit,       // a full-screen draw (another format, or KARTFRAME_SINK=blit)
  Copy,       // a texture copy
};

// `packedPair`: both eyes share one packed image and both go through the draw (KARTFRAME_STEREO_PACKED in an
// immersive race). It only covers the eyes: the panel's image (i == count) has a swapchain of its own. When the
// pair's branch took it too, the panel was never written in a race: empty if first opened there, else stuck on
// the menus' last picture.
inline Route image_route(uint32_t i, uint32_t count, bool sameTexture, bool packedPair, int32_t region,
                         bool blits) noexcept {
  if (sameTexture) return Route::None;
  if (packedPair && i < count) return i == 0 ? Route::PackedPair : Route::InPair;
  if (region >= 0 && blits) return Route::PackedHalf;
  return blits ? Route::Blit : Route::Copy;
}

} // namespace aurora::stereo_sink
