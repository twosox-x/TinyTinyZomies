// Giants (G1): DEBUG placeholder draw (scaled ammo-crate boxes: legs, torso, head, arms) for nav review captures until
// D's drawGiants (Giants.h) is merged. Off by default (`giant debugdraw on`): D draws the real models.
#include "game/GameWorld.h"
#include "game/GiantSystem.h"
#include "lab/MilitaryRenderer.h"

#include <cmath>

namespace ttz::game {

bool g_giantDebugDraw = false;

void drawGiantsDebug(MilitaryRenderer& mil, GameWorld& w, float) {
    if (!g_giantDebugDraw) return;
    static int crate = -2;
    if (crate == -2) crate = mil.findProp("crate_ammo");
    if (crate < 0) return;
    const MilProp& P = mil.library().props[(size_t)crate];
    const int model = P.parts.empty() ? P.model : P.parts[0].first;
    for (const GiantEntity& g : w.giants().giants()) {
        const float h = g.height(), r = g.footprintRadius();
        const float ph = g.walkPhase * 6.2831853f;
        const bool moving = g.clip == GiantClip::Walk;
        const float dead = g.state == GiantEntity::State::Dead || g.state == GiantEntity::State::Dying ? 1.f : 0.f;
        const float bob = moving ? 0.03f * h * std::fabs(std::sin(ph)) : 0.f;
        const float c = std::cos(g.yaw), s = std::sin(g.yaw);
        // box: local centre-bottom (x right, y, z forward), xz scale (crate is 1.1 x 0.65 m), y scale (0.65 m)
        auto box = [&](float lx, float ly, float lz, float sx, float sy) {
            if (dead > 0.f) { ly *= 0.25f; sy *= 0.4f; }
            MilitaryRenderer::Inst gi{};
            gi.pos[0] = g.pos.x + lx * c + lz * s; gi.pos[1] = g.pos.y + ly; gi.pos[2] = g.pos.z - lx * s + lz * c; gi.pos[3] = 2.f;
            gi.quat[0] = 0; gi.quat[1] = std::sin(0.5f * g.yaw + 0.785398f); gi.quat[2] = 0; gi.quat[3] = std::cos(0.5f * g.yaw + 0.785398f);
            gi.paint[0] = sx; gi.paint[1] = sy; gi.paint[2] = 0.f; gi.paint[3] = -1e4f;
            mil.addInstance(model, gi);
        };
        const float leg = 0.42f * h, swing = moving ? 0.25f * r * std::sin(ph) : 0.f;
        box(-0.45f * r, 0.f, swing, 0.55f * r / 0.65f * 0.65f / 1.1f * 1.6f, leg / 0.65f);
        box(0.45f * r, 0.f, -swing, 0.55f * r / 0.65f * 0.65f / 1.1f * 1.6f, leg / 0.65f);
        box(0.f, leg + bob, 0.f, 1.9f * r / 1.1f, 0.38f * h / 0.65f);                               // torso
        box(0.f, 0.80f * h + bob, 0.25f * r, 0.75f * r / 1.1f, 0.18f * h / 0.65f);                  // head
        box(-1.05f * r, 0.40f * h + bob, -swing, 0.55f * r / 1.1f, 0.40f * h / 0.65f);               // arms
        box(1.05f * r, 0.40f * h + bob, swing, 0.55f * r / 1.1f, 0.40f * h / 0.65f);
    }
}

} // namespace ttz::game
