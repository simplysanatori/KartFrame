// The Vulkan sink's choice per image of a set (aurora-main/lib/webgpu/stereo_sink_route.hpp): the settings
// panel's layer image is written in every set, also with packed eyes in a race.
#include "webgpu/stereo_sink_route.hpp"
#include <cstdio>
#include <cstdlib>

using aurora::stereo_sink::image_route;
using aurora::stereo_sink::Route;

static void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "stereo_sink_route_tests: %s\n", what);
        std::exit(1);
    }
}

int main() {
    // KARTFRAME_STEREO_PACKED in an immersive race: both eyes into one image through the sRGB draw.
    expect(image_route(0, 2, false, true, 0, true) == Route::PackedPair, "eye 0 draws the packed pair");
    expect(image_route(1, 2, false, true, 1728, true) == Route::InPair, "eye 1 is drawn with eye 0");
    // The panel's image (index count) is not in the pair: copied (same format) or drawn.
    expect(image_route(2, 2, false, true, -1, false) == Route::Copy, "the panel is copied beside a packed pair");
    expect(image_route(2, 2, false, true, -1, true) == Route::Blit, "the panel is drawn beside a packed pair");
    // Without a pair (the menus, one swapchain per eye) nothing changes.
    expect(image_route(2, 2, false, false, -1, false) == Route::Copy, "the panel is copied in the menus");
    expect(image_route(0, 2, false, false, 0, true) == Route::PackedHalf, "one eye into its half");
    expect(image_route(1, 2, false, false, -1, true) == Route::Blit, "an eye drawn into its own image");
    expect(image_route(1, 2, false, false, -1, false) == Route::Copy, "an eye copied into its own image");
    expect(image_route(0, 2, true, true, 0, true) == Route::None, "an eye rendered straight into its image");
    std::puts("stereo_sink_route_tests: ok");
    return 0;
}
