#include "caustics.h"

#include <cmath>

namespace enhancements
{
    std::vector<CausticTile> caustic_tiles(const std::vector<uint8_t> &need)
    {
        std::vector<CausticTile> tiles;
        if (need.size() != size_t(kCausticWindow) * kCausticWindow * kCausticLevels * kCausticSets)
            return tiles;
        for (uint32_t set = 0; set < kCausticSets; set++)
            for (uint32_t level = 0; level < kCausticLevels; level++)
                for (uint32_t row = 0; row < kCausticWindow; row++)
                    for (uint32_t column = 0; column < kCausticWindow; column++)
                        if (need[((size_t(set) * kCausticLevels + level) * kCausticWindow + row) * kCausticWindow + column] != 0)
                            tiles.push_back({ level, column, row, set });
        return tiles;
    }

    std::array<float, 4> caustic_area(const CausticTile &tile, const std::array<float, 2> &anchor)
    {
        const float cell = kCausticCell * static_cast<float>(1u << tile.level);
        const float owned = static_cast<float>(kCausticPoints - 2 * kCausticMargin) * cell;
        const float half = static_cast<float>(kCausticWindow / 2);
        return { anchor[0] + (static_cast<float>(tile.column) - half) * owned - static_cast<float>(kCausticMargin) * cell,
            anchor[1] + (static_cast<float>(tile.row) - half) * owned - static_cast<float>(kCausticMargin) * cell, cell,
            static_cast<float>(kCausticPoints) };
    }

    bool caustics_hold(const CausticView &drawn, const CausticView &now)
    {
        const bool lens = drawn.lens_sampled || now.lens_sampled;
        const double moved = std::sqrt((drawn.eye[0] - now.eye[0]) * (drawn.eye[0] - now.eye[0]) + (drawn.eye[1] - now.eye[1]) * (drawn.eye[1] - now.eye[1])
            + (drawn.eye[2] - now.eye[2]) * (drawn.eye[2] - now.eye[2]));
        const double turned = double(drawn.forward[0]) * now.forward[0] + double(drawn.forward[1]) * now.forward[1] + double(drawn.forward[2]) * now.forward[2];
        const double lit = double(drawn.toward_light[0]) * now.toward_light[0] + double(drawn.toward_light[1]) * now.toward_light[1]
            + double(drawn.toward_light[2]) * now.toward_light[2];
        const double degree = 0.017453292519943295;
        return moved <= (lens ? 0.25 : 0.01) && turned >= std::cos((lens ? 5.0 : 0.05) * degree) && lit >= std::cos(0.1 * degree)
            && drawn.waves == now.waves && drawn.size == now.size && drawn.wind == now.wind && drawn.width == now.width && drawn.height == now.height;
    }
}
