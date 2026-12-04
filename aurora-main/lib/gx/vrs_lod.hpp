#pragma once

// Foveation through a shading rate attachment (webgpu/vrs.hpp) shades a 2x2 or 4x4 block of pixels as one
// coarse fragment. A texture's mip level comes from the derivatives of its coordinates, and those are then
// taken between coarse fragments, 2 or 4 pixels apart: a texture samples one or two levels blurrier than at
// full rate. For most textures that is what a coarse fragment should show (the average of its pixels). Not
// for Mario Kart's water: its textures have arbitrary mips (levels drawn by hand, not downsamples) and it
// moves its caustics with indirect stages, whose offsets a blurrier level flattens, so the water changed
// colour and pattern at every ring's edge. The fragment's position has the same derivatives (1 at full
// rate, the fragment's width and height when coarse), whatever the driver does, so its log2 taken from a
// sample's level bias gives the level a full-rate fragment would have used. shader.cpp applies it to the
// samples of draws with indirect stages and to textures with arbitrary mips only: elsewhere the sharper
// level would only alias in the coarse rings.
//
// The first statement of a fragment function that samples (derivatives need uniform control flow); the
// samples add `vrs_lod` to their bias. One expression for the GX shaders (shader.cpp) and the GPU test
// (runtime/tests/vrs_attachment_tests.cpp).
namespace aurora::gx {
inline constexpr char kVrsLodWgsl[] =
    "let vrs_lod = -log2(max(max(abs(dpdx(in.pos.x)), abs(dpdy(in.pos.y))), 1.0));";
} // namespace aurora::gx
