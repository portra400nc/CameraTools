// Studio lighting for characters: parsing EnhancementsCharacterLights, running alone under a master switch that is off,
// and its constants in the camera's view space.
#include "../core/character_light.h"
#include "../include/enhancements.h"

#include <cmath>
#include <cstddef>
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

    bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
}

int main()
{
    EnhancementsCharacterLights raw {};
    raw.size = sizeof raw;
    raw.enabled = 1;
    raw.shading = ENHANCEMENTS_CHARACTER_SHADING_SOFT;
    raw.game_light = 2;
    raw.rim = NAN;
    raw.head[0] = 1, raw.head[1] = 2, raw.head[2] = 3;
    raw.head_known = 1;
    raw.count = 9;
    for (EnhancementsShotLight &l : raw.lights)
        l = { { 0, 1, -2 }, 8, { 1, 1, 1 }, -2, { 0, 0, 1 }, -2, {} };
    const CharacterLightSettings parsed = parse_character_lights(&raw);
    check("a soft setup with the game light clamped to 1, the rim's NaN at its default 1.5, the head, and at most 4 lights",
        parsed.enabled && parsed.soft && parsed.game_light == 1 && parsed.rim == 1.5f && parsed.head && (*parsed.head)[2] == 3 && parsed.lights.size() == 4);
    check("without world set, no world light", !parsed.world);
    raw.world = 1;
    raw.world_sun[0] = 2, raw.world_sun[1] = 1.5f, raw.world_sun[2] = 1;
    raw.world_sky[0] = raw.world_sky[1] = raw.world_sky[2] = 0.5f;
    raw.world_game[0] = raw.world_game[1] = raw.world_game[2] = 3;
    const CharacterLightSettings lit = parse_character_lights(&raw);
    check("the world light parses each color as sent", lit.world && lit.world->sun[1] == 1.5f && lit.world->sky[2] == 0.5f && lit.world->game[0] == 3);
    raw.world_game[1] = 0;
    check("a game light of 0 in a channel leaves the world light out", !parse_character_lights(&raw).world);
    raw.world_game[1] = 3;
    raw.world_sun[2] = NAN;
    check("so does a value that is not finite", !parse_character_lights(&raw).world);
    raw.world_sun[2] = 1;
    raw.size = offsetof(EnhancementsCharacterLights, world);
    check("a caller from before version 46 sends none", !parse_character_lights(&raw).world && parse_character_lights(&raw).lights.size() == 4);
    raw.world = 0;
    raw.size = offsetof(EnhancementsCharacterLights, head);
    check("a caller that knows no head and no lights still turns it on", parse_character_lights(&raw).enabled && !parse_character_lights(&raw).head
        && parse_character_lights(&raw).lights.empty());
    raw.size = sizeof raw;
    raw.enabled = 0;
    check("off, or null, is off", !parse_character_lights(&raw).enabled && !parse_character_lights(nullptr).enabled);

    Settings applied;
    applied.ambient.enabled = true;
    const Settings alone = with_character_light(applied, parsed);
    check("under a master switch that is off it runs alone", alone.enabled && !alone.ambient.enabled && alone.character_light.enabled
        && with_character_light(applied, CharacterLightSettings {}).enabled == false);
    applied.enabled = true;
    check("under one that is on the other passes keep running", with_character_light(applied, parsed).ambient.enabled);
    check("it wants the combine step, where the G-buffer is copied, and the bloom step, where it draws", wanted_steps(alone).has(Step::combine)
        && wanted_steps(alone).has(Step::bloom));

    // A camera at (0, 0, 5) looking down -z: view space is the world moved back 5.
    Camera camera {};
    for (int i = 0; i < 4; i++)
        camera.world_to_view[i * 5] = 1;
    camera.world_to_view[14] = -5;
    const CharacterLightConstants c = character_light_constants(parsed, camera);
    check("the lights and the head move into view space, a point light's radiance is its color to the power 2.2",
        c.lights.info[0] == 4 && near(c.lights.rows[0][0][1], 1) && near(c.lights.rows[0][0][2], -7) && near(c.lights.rows[0][0][3], 8)
            && near(c.lights.rows[0][1][0], 1) && c.lights.rows[0][1][3] < -1 && near(c.lights.rows[0][2][2], 1) && near(c.head[2], -2) && c.head[3] == 1);
    check("the parameters: game light, rim, soft, no world light", c.params[0] == 1 && c.params[1] == 1.5f && c.params[2] == 1 && c.params[3] == 0);
    const CharacterLightConstants w = character_light_constants(lit, camera);
    check("with the world light, its colors and params.w 1", w.params[3] == 1 && w.world_sun[0] == 2 && w.world_sky[1] == 0.5f && w.world_game[2] == 3);

    const CharacterPool deck = character_pool({ 1280, 800 }), shot = character_pool({ 3840, 2160 }), odd = character_pool({ 1921, 1081 });
    check("the trace's samples pool into cells of 4 pixels at 720 lines, 12 at 2160, and five of those a side", deck.fine == Size { 320, 200 }
        && deck.coarse == Size { 64, 40 } && shot.fine == Size { 320, 180 } && shot.coarse == Size { 64, 36 });
    check("cells cover the last row and column", odd.fine == Size { 321, 181 } && odd.coarse == Size { 65, 37 });
    std::printf("%s: %d failed\n", __FILE__, failures);
    return failures == 0 ? 0 : 1;
}
