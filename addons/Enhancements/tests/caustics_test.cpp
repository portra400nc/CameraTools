// The caustics' tiles (core/caustics.h): which tiles a need map lists, where each lies, and when a traced shot's caustics
// must be drawn again.
#include "../core/caustics.h"

#include <cmath>
#include <cstdio>

using namespace enhancements;

namespace
{
    int failures = 0;

    void check(const char *name, bool ok)
    {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
        failures += ok ? 0 : 1;
    }

    bool near(double a, double b, double tolerance = 1e-4) { return std::fabs(a - b) <= tolerance; }

    CausticView view_at(double x, double y, double z)
    {
        CausticView v;
        v.eye[0] = x;
        v.eye[1] = y;
        v.eye[2] = z;
        v.forward[2] = 1;
        v.toward_light[1] = 1;
        v.waves = 1;
        v.size = 1;
        v.wind = 0.5f;
        v.width = 3840;
        v.height = 2160;
        return v;
    }
}

int main()
{
    {
        std::vector<uint8_t> need(size_t(kCausticWindow) * kCausticWindow * kCausticLevels * kCausticSets, 0);
        need[(size_t(3) * kCausticWindow + 40) * kCausticWindow + 7] = 255;
        need[(size_t(0) * kCausticWindow + 32) * kCausticWindow + 33] = 255;
        need[(size_t(0) * kCausticWindow + 31) * kCausticWindow + 32] = 255;
        need[((size_t(1) * kCausticLevels + 2) * kCausticWindow + 5) * kCausticWindow + 6] = 255;
        const std::vector<CausticTile> tiles = caustic_tiles(need);
        check("a need map's four marked tiles come back set by set, finest level first, row by row",
            tiles.size() == 4 && tiles[0] == CausticTile { 0, 32, 31 } && tiles[1] == CausticTile { 0, 33, 32 } && tiles[2] == CausticTile { 3, 7, 40 }
                && tiles[3] == CausticTile { 2, 6, 5, 1 });
        check("a need map of another size lists no tiles", caustic_tiles(std::vector<uint8_t>(100, 1)).empty());
    }
    {
        // Level 0: a step of 1 cm and 896 owned points, 8.96 m; the window's middle tile starts at the anchor.
        const std::array<float, 4> middle = caustic_area({ 0, 32, 32 }, { 100, -50 });
        check("the window's middle tile at level 0 owns the square from the anchor, its grid 64 points before it",
            near(middle[0], 100 - 64 * 0.01) && near(middle[1], -50 - 64 * 0.01) && near(middle[2], 0.01) && near(middle[3], 1024));
        // Level 2: a step of 4 cm and 35.84 m owned; column 30 lies two tiles before the anchor, row 35 three after.
        const std::array<float, 4> far = caustic_area({ 2, 30, 35 }, { 0, 0 });
        check("a level-2 tile lies whole owned squares from the anchor, with four times level 0's step",
            near(far[0], -2 * 35.84 - 64 * 0.04, 1e-3) && near(far[1], 3 * 35.84 - 64 * 0.04, 1e-3) && near(far[2], 0.04));
        // Neighbors' owned squares meet: one's first owned point plus its side is the next's.
        const std::array<float, 4> next = caustic_area({ 1, 33, 32 }, { 0, 0 }), here = caustic_area({ 1, 32, 32 }, { 0, 0 });
        check("neighboring tiles' owned squares meet edge to edge", near(next[0] - here[0], 896 * 0.02, 1e-3) && near(next[1], here[1]));
    }
    {
        const CausticView drawn = view_at(10, 2, -3);
        check("caustics hold for the same view", caustics_hold(drawn, drawn));
        CausticView moved = view_at(10.02, 2, -3);
        check("caustics drawn for a camera 2 cm away do not hold", !caustics_hold(drawn, moved));
        moved.lens_sampled = true;
        check("a lens sample 2 cm off its camera keeps them", caustics_hold(drawn, moved));
        CausticView far = view_at(10.4, 2, -3);
        far.lens_sampled = true;
        check("a lens sample 40 cm away does not", !caustics_hold(drawn, far));
        CausticView turned = view_at(10, 2, -3);
        turned.forward[0] = std::sin(0.2f * 0.01745329f);
        turned.forward[2] = std::cos(0.2f * 0.01745329f);
        check("a camera turned by 0.2 degrees loses them", !caustics_hold(drawn, turned));
        CausticView sun = view_at(10, 2, -3);
        sun.toward_light[0] = std::sin(0.5f * 0.01745329f);
        sun.toward_light[1] = std::cos(0.5f * 0.01745329f);
        check("a sun moved by half a degree loses them", !caustics_hold(drawn, sun));
        CausticView waves = view_at(10, 2, -3);
        waves.waves = 1.5f;
        check("another Wave height loses them", !caustics_hold(drawn, waves));
        CausticView size = view_at(10, 2, -3);
        size.width = 1920;
        check("another frame size loses them", !caustics_hold(drawn, size));
    }
    return failures == 0 ? 0 : 1;
}
