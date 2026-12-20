#pragma once

// Drip simulation adapted from fo4-ocbpc CBPSSE-RD/Strands.cpp
// (ReidenXerx, GPL-3.0; based on LilRicefield's OStrands).
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace ArousalDrips
{
    struct Point
    {
        float x = 0, y = 0, z = 0;
        Point operator+(Point p) const { return {x + p.x, y + p.y, z + p.z}; }
        Point operator-(Point p) const { return {x - p.x, y - p.y, z - p.z}; }
        Point operator*(float s) const { return {x * s, y * s, z * s}; }
    };

    inline float Length(Point p) { return std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z); }

    struct Sphere
    {
        Point centre;
        float radius;
    };

    // 0.5.2-test: shaped like the drips of OStrands (LilRicefield): the strand keeps its volume,
    // so it starts plump and thins as it stretches, the heavy drop at the tip keeps it straight,
    // and it breaks near the top so the rest falls with the drop leading.
    // Every value can be changed in ArousalDrips.ini, section [Drips].
    struct DripSettings
    {
        float thickness = 0.12f;     // Radius while short.
        float volumeLength = 4.0f;   // Past this length the strand thins to keep its volume.
        float minRadius = 0.03f;     // It breaks if it gets thinner than this.
        float bead = 2.4f;           // Drop at the tip, relative to the strand.
        float dropWeight = 2.5f;     // The tip pulls this many times harder, keeping the strand straight.
        float breakLength = 11.0f;   // Length in game units when it breaks.
        float maxHang = 6.0f;        // Seconds before it breaks even if short.
        float stretchSeconds = 1.4f; // How fast it stretches while attached; smaller is faster.
        float stretchSpeed = 1.5f;   // Steady stretch in units per second, so it leaves the body without lingering.
        float snapSeconds = 0.15f;   // After it breaks, the piece left at the body is gone in this time.
        float hangGravity = 350.0f;  // Pull while attached, slowed by the fluid.
        float hangDamping = 0.9f;    // Speed kept every 1/120 s while attached.
        float gravity = 690.0f;      // After it breaks: 9.8 m/s2 in game units.
        float fallDamping = 0.997f;  // Speed kept every 1/120 s after it breaks.
        float friction = 0.3f;       // Share of the speed lost on touching the body.
        float carry = 1.0f;          // While attached the strand moves with the body (1) instead of being left behind (0).
        float clearance = 3.0f;      // Near the outlet the strand ignores the thighs, so it does not hook sideways.
        float fadeAfter = 0.35f;     // Seconds of fall before it fades, near the floor.
        float fadeSeconds = 0.3f;
    };

    struct Drip
    {
        static constexpr int pointCount = 16;
        static constexpr float seed = 0.04f;
        DripSettings settings;
        std::array<Point, pointCount> points{}, previous{};
        std::array<float, pointCount - 1> rest{};
        float volume = 0, radius = 0;
        float age = 0, fade = 1;
        float pending = 0;     // Time not yet simulated (fixed steps, 0.5.3).
        float timeFalling = 0;
        int breakAt = -1;      // Segment that broke, or -1 while whole.
        int breakChoice = 1;   // Segment that will break: 1 or 2, near the top.
        bool pinned = true;    // Whole and hanging from the body.
        Point lastOutlet{};

        void Start(Point outlet, const DripSettings& chosen = {}, float random = 0.5f)
        {
            *this = Drip{};
            settings = chosen;
            breakChoice = random < 0.5f ? 1 : 2;
            for (int i = 0; i < pointCount; ++i) {
                points[i] = previous[i] = outlet + Point{0, 0, -seed * i};
            }
            rest.fill(seed);
            volume = 3.14159265f * settings.thickness * settings.thickness * std::max(settings.volumeLength, 0.1f);
            radius = settings.thickness;
            lastOutlet = outlet;
        }

        // How long the strand has grown, without the stretch of a sudden pull.
        float RestLength() const
        {
            float total = 0;
            for (int k = 0; k < pointCount - 1; ++k) {
                if (k != breakAt) {
                    total += rest[k];
                }
            }
            return total;
        }

        float Length() const
        {
            float total = 0;
            for (int k = 0; k < pointCount - 1; ++k) {
                if (k != breakAt) {
                    total += ArousalDrips::Length(points[k + 1] - points[k]);
                }
            }
            return total;
        }

        void Substep(Point outlet, float h, std::span<const Sphere> skin)
        {
            constexpr int iterations = 6;
            constexpr int last = pointCount - 1;
            const bool broken = breakAt >= 0;
            const float damping = std::pow(broken ? settings.fallDamping : settings.hangDamping, h * 120.0f);
            const float pull = broken ? settings.gravity : settings.hangGravity;
            if (!broken) {
                const float growth = std::exp(h / std::max(0.05f, settings.stretchSeconds));
                const float steady = h * settings.stretchSpeed / (pointCount - 1);
                for (float& length : rest) {
                    length = length * growth + steady;
                }
            }
            const float maxMove = maxSpeed * h;
            for (int i = 1; i < pointCount; ++i) {
                const float weight = i == last ? settings.dropWeight : i == last - 1 ? 0.5f * (1 + settings.dropWeight) : 1.0f;
                Point movement = (points[i] - previous[i]) * damping;
                const float speed = ArousalDrips::Length(movement);
                if (speed > maxMove) {
                    movement = movement * (maxMove / speed);
                }
                previous[i] = points[i];
                points[i] = points[i] + movement + Point{0, 0, -pull * weight * h * h};
            }
            points[0] = outlet;
            for (int iteration = 0; iteration < iterations; ++iteration) {
                for (int k = 0; k < last; ++k) {
                    if (k == breakAt) {
                        continue;
                    }
                    const Point gap = points[k + 1] - points[k];
                    const float length = ArousalDrips::Length(gap);
                    if (length < 1e-5f) {
                        continue;
                    }
                    const Point correction = gap * ((length - rest[k]) / length);
                    if (k == 0) {
                        points[1] = points[1] - correction;
                    } else {
                        points[k] = points[k] + correction * 0.5f;
                        points[k + 1] = points[k + 1] - correction * 0.5f;
                    }
                }
            }
            for (int i = 1; i < pointCount; ++i) {
                if (i <= breakAt || (breakAt < 0 && ArousalDrips::Length(points[i] - outlet) < settings.clearance)) {
                    continue;
                }
                const Point before = points[i];
                bool contacted = false;
                for (const auto& sphere : skin) {
                    const Point radial = points[i] - sphere.centre;
                    const float distance = ArousalDrips::Length(radial);
                    const float limit = sphere.radius + radius + 0.15f;
                    if (distance < limit) {
                        const Point normal = distance > 1e-4f ? radial * (1.0f / distance) : Point{0, 0, 1};
                        points[i] = sphere.centre + normal * limit;
                        contacted = true;
                    }
                }
                if (contacted) {
                    previous[i] = previous[i] + (points[i] - before);
                    previous[i] = previous[i] + (points[i] - previous[i]) * settings.friction;
                }
            }
        }

        // 0.5.3: fixed steps. The old step kept the speed by scaling it with this step over the last one;
        // the plugin is ticked from a timer, so a near-zero step followed by a normal one turned the
        // constraint corrections into a huge speed, and the strand shot upwards.
        static constexpr float fixedStep = 1.0f / 240.0f;
        static constexpr int maxSteps = 24;
        static constexpr float maxSpeed = 600.0f;   // Game units per second, about 8.5 m/s.

        void Step(Point outlet, float dt, std::span<const Sphere> skin)
        {
            // The body moving or a frame hitch must not stretch the strand and break it early.
            const Point moved = outlet - lastOutlet;
            if (breakAt < 0 && ArousalDrips::Length(moved) < 64.0f) {
                const Point shift = moved * settings.carry;
                for (int i = 0; i < pointCount; ++i) {
                    points[i] = points[i] + shift;
                    previous[i] = previous[i] + shift;
                }
            }
            lastOutlet = outlet;
            pending += std::clamp(dt, 0.0f, 0.1f);
            int steps = 0;
            while (pending >= fixedStep && steps < maxSteps) {
                Substep(outlet, fixedStep, skin);
                pending -= fixedStep;
                ++steps;
            }
            if (steps == maxSteps) {
                pending = 0;
            }
            const float total = RestLength();
            radius = std::min(std::sqrt(volume / (3.14159265f * std::max(total, 0.01f))), settings.thickness * 1.25f);
            age += dt;
            if (breakAt < 0) {
                if (radius < settings.minRadius || total > settings.breakLength || age > settings.maxHang) {
                    breakAt = breakChoice;
                    pinned = false;
                }
            } else {
                timeFalling += dt;
                fade = 1.0f - std::max(0.0f, timeFalling - settings.fadeAfter) / std::max(0.01f, settings.fadeSeconds);
            }
        }

        float Radius(int index) const
        {
            constexpr int last = pointCount - 1;
            const float t = static_cast<float>(index) / last;
            float r = radius * (1.0f + 0.2f * std::max(0.0f, 1.0f - 4.0f * t));
            float grow = std::min(age / 0.12f, 1.0f);
            // The drop keeps one size while the strand thins, so it never seems to shrink back in.
            if (index == last) {
                r = std::max(radius * 1.3f, settings.thickness * settings.bead * 0.7f);
                grow = std::min(age / 0.4f, 1.0f);
            } else if (index == last - 1) {
                r = std::max(radius * 1.2f, settings.thickness * settings.bead * 0.4f);
                grow = std::min(age / 0.4f, 1.0f);
            } else if (index > 0) {
                // Close to breaking, the thin strand starts to form beads.
                const float minimum = std::max(settings.minRadius, 1e-4f);
                const float beading = std::clamp(1.0f - (radius - minimum) / (0.8f * minimum), 0.0f, 1.0f);
                r *= 1.0f + 0.5f * beading * ((index % 2) ? 1.0f : -0.6f);
            }
            if (breakAt >= 0 && (index == breakAt || index == breakAt + 1)) {
                r = 0;
            } else if (breakAt >= 0 && index < breakAt) {
                r *= std::max(0.0f, 1.0f - timeFalling / std::max(0.01f, settings.snapSeconds));
            }
            return std::max(0.0005f, r * std::max(fade, 0.0f) * grow);
        }
    };

    struct Emission
    {
        bool active = false;
        float remaining = 0;

        float startArousal = 85.0f, stopArousal = 75.0f;
        float slowInterval = 5.0f, fastInterval = 3.0f; // At startArousal and at 100.

        bool Tick(float arousal, float dt, float random)
        {
            active = std::isfinite(arousal) && arousal >= (active ? stopArousal : startArousal);
            if (!active) {
                remaining = 0;
                return false;
            }
            remaining -= dt;
            if (remaining > 0) {
                return false;
            }
            const float intensity = std::clamp((arousal - startArousal) / std::max(1.0f, 100.0f - startArousal), 0.0f, 1.0f);
            remaining = std::lerp(slowInterval, fastInterval, intensity) * (0.85f + 0.30f * random);
            return true;
        }
    };
}
