#include "Drip.h"
#include "BodyCollision.h"
#include "Wetness.h"
#include <cstdio>
#include <limits>
#include <cmath>

int main()
{
    using namespace ArousalDrips;
    Emission emission;
    if (emission.Tick(84.9f, 0.01f, 0.5f) || !emission.Tick(85.0f, 0.01f, 0.5f) ||
        emission.Tick(90.0f, 0.01f, 0.5f) || emission.Tick(76.0f, 4.5f, 0.5f) ||
        !emission.Tick(76.0f, 0.75f, 0.5f) ||
        emission.Tick(74.9f, 1.2f, 0.5f) || emission.Tick(80.0f, 1.2f, 0.5f) ||
        emission.Tick(std::numeric_limits<float>::infinity(), 1.2f, 0.5f)) {
        std::puts("Arousal gating or hysteresis is incorrect.");
        return 1;
    }
    if (!emission.Tick(100.0f, 0.01f, 0.5f) || emission.Tick(100.0f, 2.8f, 0.5f) ||
        !emission.Tick(100.0f, 0.25f, 0.5f)) {
        std::puts("Maximum arousal should emit approximately every three seconds.");
        return 1;
    }

    // 0.9.0: body collision. A missing body file is reported, not a crash.
    {
        std::vector<BodySphereDef> defs;
        std::vector<BodyProbe> probes;
        std::string report;
        if (FitBodyCollision("no such body.nif", defs, probes, report) || report.empty() || !defs.empty()) {
            std::puts("A missing body file should fail cleanly with a reason.");
            return 1;
        }
    }
    // A body fit: a leg-shaped cylinder (radius 6, along the bone's x) gives spheres of about that size,
    // and bone data read the other way round is turned back.
    {
        BodyMesh leg;
        leg.boneNames = {"LLeg_Thigh_skin", "LLeg_Calf_skin"};
        BodyBind thighBind{{0, 0, -1, 0, 1, 0, 1, 0, 0}, {0, 0, 0}, 1}; // Bone x points down (body -z).
        // The calf bone is turned 25 degrees about the leg axis (real skeletons are never all aligned);
        // its origin sits 30 units below the thigh's.
        const float c = std::cos(0.436f), s = std::sin(0.436f);
        BodyBind calfBind{{0, 0, -1, s, c, 0, c, -s, 0}, {}, 1};
        {
            const Point origin{0, 0, -30};
            const float* m = calfBind.r;
            calfBind.t = Point{m[0] * origin.x + m[1] * origin.y + m[2] * origin.z, m[3] * origin.x + m[4] * origin.y + m[5] * origin.z,
                m[6] * origin.x + m[7] * origin.y + m[8] * origin.z} * -1.0f;
        }
        leg.binds = {thighBind, calfBind};
        for (int ring = 0; ring < 60; ++ring) {
            for (int k = 0; k < 24; ++k) {
                const float a = k * 6.2831853f / 24;
                BodyVertex v{};
                v.p = {6.0f * std::cos(a), 6.0f * std::sin(a), -0.5f * ring};
                v.w[0] = 1;
                v.b[0] = ring < 60 ? 0 : 1;
                leg.vertices.push_back(v);
            }
        }
        std::vector<BodySphereDef> spheres;
        std::vector<BodyProbe> probes;
        std::string report;
        if (!FitBodyCollision(leg, spheres, probes, report) || spheres.empty()) {
            std::puts("The leg cylinder should give spheres.");
            return 1;
        }
        for (const auto& sphere : spheres) {
            if (std::abs(sphere.radius - 6.0f) > 0.3f || std::abs(sphere.local.y) > 0.3f || std::abs(sphere.local.z) > 0.3f) {
                std::puts("The spheres should sit on the cylinder's axis with its radius.");
                return 1;
            }
        }
        BodyMesh turned = leg;
        for (auto& bind : turned.binds) {
            std::swap(bind.r[1], bind.r[3]);
            std::swap(bind.r[2], bind.r[6]);
            std::swap(bind.r[5], bind.r[7]);
        }
        if (FixBindLayout(leg) || !FixBindLayout(turned)) {
            std::puts("FixBindLayout should keep good bone data and turn transposed bone data back.");
            return 1;
        }
    }
    // Clothing check: a patch of cloth over the outlet is near it; the same patch moved away is not.
    {
        BodyMesh cloth;
        cloth.boneNames = {"Pelvis_skin"};
        cloth.binds = {BodyBind{{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}, 1}};
        for (int i = -5; i <= 5; ++i) {
            for (int j = -5; j <= 5; ++j) {
                BodyVertex v{};
                v.p = {0.3f * i, 2.0f, 0.3f * j};
                v.w[0] = 1;
                cloth.vertices.push_back(v);
            }
        }
        const float near = NearestVertexInBone(cloth, 0, {0, 0.5f, 0});
        const float far = NearestVertexInBone(cloth, 0, {0, 12.0f, 0});
        if (std::abs(near - 1.5f) > 0.01f || far < 9.9f) {
            std::puts("NearestVertexInBone should measure the distance to the cloth.");
            return 1;
        }
    }
    // A strand falling onto a sphere ends up outside it and slides off.
    {
        Drip onSkin;
        onSkin.Start({0, 0, 60});
        const Sphere thigh{{0.6f, 0, 48}, 5.0f};
        for (int frame = 0; frame < 600 && onSkin.fade > 0; ++frame) {
            onSkin.Step({0, 0, 60}, 1.0f / 60.0f, std::span<const Sphere>(&thigh, 1));
            for (int i = 1; i < Drip::pointCount; ++i) {
                const Point p = onSkin.points[i];
                if (Length(p - Point{0, 0, 60}) >= onSkin.settings.clearance && i > onSkin.breakAt &&
                    Length(p - thigh.centre) < thigh.radius) {
                    std::puts("A strand point stayed inside the body sphere.");
                    return 1;
                }
            }
        }
    }

    // 0.5.3: the plugin is ticked from a timer, so steps come irregular, some almost zero.
    // The old step turned that into a huge speed and the strand shot upwards.
    {
        unsigned state = 12345;
        auto next = [&] { state = state * 1103515245u + 12345u; return (state >> 8) / 16777216.0f; };
        for (int run = 0; run < 50; ++run) {
            Drip jittery;
            jittery.Start({0, 0, 60}, {}, next());
            bool fell = false;
            for (int frame = 0; frame < 2000 && jittery.fade > 0; ++frame) {
                const float r = next();
                jittery.Step({0, 0, 60}, r < 0.15f ? 0.00002f : r < 0.9f ? 0.008f : 0.03f, {});
                for (const auto& point : jittery.points) {
                    if (!std::isfinite(point.z) || point.z > 60.25f) {
                        std::puts("Irregular steps must never throw the strand above the outlet.");
                        return 1;
                    }
                }
                fell = fell || (!jittery.pinned && jittery.points.back().z < 40.0f);
            }
            if (!fell) {
                std::puts("With irregular steps the drip should still break and fall.");
                return 1;
            }
        }
    }

    Drip drip;
    drip.Start({0, 0, 60});
    constexpr float dt = 1.0f / 60.0f;
    for (int i = 0; i < 30; ++i) {
        drip.Step({1, 0, 60}, dt, {});
    }
    if (!drip.pinned || drip.points.front().x != 1 || drip.points.front().z != 60 ||
        drip.points.back().z >= 60 || drip.Radius(15) <= drip.Radius(14) || drip.Radius(15) <= drip.Radius(8)) {
        std::puts("A growing drip should follow the outlet and carry a drop at its tip.");
        return 1;
    }
    const float earlyRadius = drip.radius;
    for (int i = 30; i < 120; ++i) {
        drip.Step({1, 0, 60}, dt, {});
    }
    if (!drip.pinned || drip.radius >= earlyRadius || drip.Length() <= 4.0f) {
        std::puts("A stretching drip should thin out to keep its volume.");
        return 1;
    }
    if (std::abs(drip.points.back().x - 1.0f) > 0.05f) {
        std::puts("The heavy drop should keep the strand hanging straight under the outlet.");
        return 1;
    }
    for (int i = 120; i < 600 && drip.pinned; ++i) {
        drip.Step({1, 0, 60}, dt, {});
    }
    if (drip.pinned || drip.breakAt < 1 || drip.breakAt > 2 || drip.Radius(drip.breakAt) > 0.001f) {
        std::puts("A long drip should break near the top.");
        return 1;
    }
    const float dropSize = drip.Radius(15);
    const auto releaseHeight = drip.points.back().z;
    for (int i = 0; i < 18; ++i) {
        drip.Step({1, 0, 60}, dt, {});
    }
    if (drip.Radius(0) > 0.001f || std::abs(drip.Radius(15) - dropSize) > 1e-4f) {
        std::puts("After the break the piece at the body should be gone and the drop keep its size.");
        return 1;
    }
    const float drop = releaseHeight - drip.points.back().z;
    if (drop < 20.0f || drip.fade != 1 || drip.Radius(15) < drip.settings.thickness * 0.5f) {
        std::printf("Expected the drop to fall fast under real gravity, got %.2f units in 0.3 s.\n", drop);
        return 1;
    }
    for (int i = 18; i < 60; ++i) {
        drip.Step({1, 0, 60}, dt, {});
    }
    if (drip.fade > 0 || !std::isfinite(drip.points.back().z)) {
        std::puts("A broken drip should fade near the floor with a finite position.");
        return 1;
    }
    Drip second;
    second.Start({0, 0, 60}, {}, 0.9f);
    if (second.breakChoice != 2) {
        std::puts("The break point should vary between drips.");
        return 1;
    }
    Drip carried;
    carried.Start({0, 0, 60});
    for (int i = 0; i < 30; ++i) {
        carried.Step({0, 0, 60}, dt, {});
    }
    carried.Step({30, 0, 60}, 0.05f, {}); // The body moves 40 cm during a frame hitch.
    if (!carried.pinned || std::abs(carried.points.back().x - 30.0f) > 0.5f) {
        std::puts("An attached drip should move with the body instead of being stretched and broken.");
        return 1;
    }
    DripSettings slow;
    slow.gravity = 135;
    Drip floating;
    floating.Start({0, 0, 60}, slow);
    if (floating.settings.gravity != 135) {
        std::puts("A drip should keep the settings it started with.");
        return 1;
    }
    WetnessSettings wet;
    if (Wetness::Target(60, wet) != 0 || Wetness::Target(80, wet) != 0.5f || Wetness::Target(100, wet) != 1 ||
        Wetness::Target(std::numeric_limits<float>::quiet_NaN(), wet) != 0) {
        std::puts("Wetness should grow from Start to Full.");
        return 1;
    }
    const auto sweat = SweatDefaults();
    if (Wetness::Target(30, sweat) != 0 || Wetness::Target(55, sweat) != 0.5f || Wetness::Target(80, sweat) != 1 ||
        !Matches(sweat, "ArousalDripsSweat") || Matches(sweat, "ArousalDripsWet") || Matches(wet, "ArousalDripsSweat")) {
        std::puts("Sweat should come earlier than the wetness and use its own shape.");
        return 1;
    }
    Wetness wetness;
    wetness.Step(80, 0.1f, wet);
    if (wetness.level != 0.5f) {
        std::puts("A loaded save should start at the current wetness.");
        return 1;
    }
    for (int i = 0; i < 40; ++i) {
        wetness.Step(100, 0.25f, wet); // 10 s at full arousal.
    }
    if (std::abs(wetness.level - 1.0f) > 1e-4f) {
        std::puts("Wetness should rise by half in ten seconds.");
        return 1;
    }
    for (int i = 0; i < 180; ++i) {
        wetness.Step(0, 0.25f, wet); // 45 s with no arousal.
    }
    if (std::abs(wetness.level - 0.5f) > 1e-3f) {
        std::puts("Wetness should dry by half in 45 seconds.");
        return 1;
    }
    wetness.Step(0, 100.0f, wet);
    if (std::abs(wetness.level - (0.5f - 0.25f / 90.0f)) > 1e-4f) {
        std::puts("A long pause should not dry everything at once.");
        return 1;
    }
    wet.forceLevel = 0.8f;
    if (Wetness::Target(0, wet) != 0.8f) {
        std::puts("ForceLevel should override the arousal.");
        return 1;
    }
    const auto names = SplitNames(" Wet , WetLeg,,");
    if (names.size() != 2 || names[0] != "Wet" || names[1] != "WetLeg" || !Matches(wet, "wetleg") || Matches(wet, "Wet2")) {
        std::puts("Shape names should be read from a comma list.");
        return 1;
    }
    return 0;
}
