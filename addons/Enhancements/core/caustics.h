// The caustics' tiles (shaders/caustics.hlsli): the numbers the shaders share, which tiles a frame's need map lists,
// where each lies, and when a traced shot must draw its caustics again. Pure C++17 like plan.h. The GPU side is in
// gpu.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace enhancements
{
    // As caustics.hlsli's: a tile's grid points a side, the points of its margin, the levels and the tiles a side of a
    // level's window.
    constexpr uint32_t kCausticPoints = 1024, kCausticMargin = 64, kCausticLevels = 8, kCausticWindow = 64;
    // As caustics.hlsli's kCausticDepths: the sets of four depths a tile's map is drawn at, each set a drawing of its own.
    constexpr uint32_t kCausticSets = 2;
    // Level 0's meters between grid points: twenty to a twenty-centimeter ripple, the shortest, and map texels half that,
    // a little wider than the sun's disc spreads a focus under a meter of water.
    constexpr float kCausticCell = 0.01f;

    struct CausticTile
    {
        uint32_t level = 0, column = 0, row = 0;    // its level, and its place in the level's window
        uint32_t set = 0;                           // the depths it is drawn at (kCausticSets)
        bool operator==(const CausticTile &o) const { return level == o.level && column == o.column && row == o.row && set == o.set; }
    };

    // The tiles a need map lists (caustic_need_vs.hlsl): kCausticWindow bytes a row, kCausticWindow rows a level, the
    // levels in order, then the same for each further depth set, non-zero where a tile is needed. Set by set, finest level
    // first, row by row. Empty when need has not that size.
    std::vector<CausticTile> caustic_tiles(const std::vector<uint8_t> &need);

    // A tile's water_caustic_area: its first grid point's world x and z, its meters between grid points and its points a
    // side, for the window anchored at world (x, z) anchor.
    std::array<float, 4> caustic_area(const CausticTile &tile, const std::array<float, 2> &anchor);

    // What a traced shot's caustics were drawn for: the camera, the light and the water's settings, and the frame's size.
    struct CausticView
    {
        double eye[3] = {};
        float forward[3] = {};
        float toward_light[3] = {};
        float waves = 0, size = 0, wind = 0;
        uint32_t width = 0, height = 0;
        bool lens_sampled = false;  // the camera is one of a lens-sampled shot's, moved off its own place by the sample
    };

    // Whether the caustics drawn for view drawn still hold for now. They hold by pixel, so a camera that moved or turned
    // loses them: by a centimeter or 0.05 degrees, or with a lens sample, by 25 cm or 5 degrees, which a lens's aperture
    // and its turn toward the focus stay within; a sample's pixels at the focus still show the same bed points. A light
    // that turned by 0.1 degrees loses them too. The water's own time is not part of it: a shot of a running world keeps the waves of its first frame.
    bool caustics_hold(const CausticView &drawn, const CausticView &now);
}
