#pragma once

// Wetness test (0.2.0-test): how wet the body looks follows the arousal,
// rising in RiseSeconds and drying more slowly in DrySeconds.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#ifndef _WIN32
#include <strings.h>
#define _stricmp strcasecmp
#endif

namespace ArousalDrips
{
    struct WetnessSettings
    {
        bool enabled = true;
        std::vector<std::string> shapes{"ArousalDripsWet", "ArousalDripsWetInner", "Wet", "WetLeg"};
        float start = 60.0f;      // Arousal where the wetness begins to show.
        float full = 100.0f;      // Arousal where it is complete.
        float riseSeconds = 20.0f; // From dry to fully wet.
        float drySeconds = 90.0f;  // From fully wet to dry.
        float forceLevel = -1.0f;  // 0 to 1 overrides the arousal, for testing.
        int mode = 1;              // 0 shader alpha, 1 material alpha (works in game), 2 both.
        bool hideAtZero = true;
        float maxLevel = 1.0f;     // Cap on how strong the wet item gets.
        bool logShapes = false;
    };

    // The sweat layer (0.5.0): a sheen on the groin that comes earlier than the wetness.
    inline WetnessSettings SweatDefaults()
    {
        WetnessSettings sweat;
        sweat.shapes = {"ArousalDripsSweat"};
        sweat.start = 30.0f;
        sweat.full = 80.0f;
        sweat.riseSeconds = 30.0f;
        sweat.drySeconds = 120.0f;
        return sweat;
    }

    inline std::vector<std::string> SplitNames(const char* text)
    {
        std::vector<std::string> names;
        std::string current;
        for (const char* c = text;; ++c) {
            if (*c == ',' || *c == '\0') {
                const auto first = current.find_first_not_of(" \t");
                const auto last = current.find_last_not_of(" \t");
                if (first != std::string::npos) {
                    names.push_back(current.substr(first, last - first + 1));
                }
                current.clear();
                if (*c == '\0') {
                    break;
                }
            } else {
                current += *c;
            }
        }
        return names;
    }

    inline bool Matches(const WetnessSettings& settings, const char* name)
    {
        if (!name) {
            return false;
        }
        return std::ranges::any_of(settings.shapes, [name](const std::string& wanted) {
            return _stricmp(wanted.c_str(), name) == 0;
        });
    }

    struct Wetness
    {
        float level = 0;
        bool settled = false;

        static float Target(float arousal, const WetnessSettings& settings)
        {
            if (settings.forceLevel >= 0) {
                return std::clamp(settings.forceLevel, 0.0f, 1.0f);
            }
            if (!std::isfinite(arousal)) {
                return 0;
            }
            const float span = std::max(1.0f, settings.full - settings.start);
            return std::clamp((arousal - settings.start) / span, 0.0f, 1.0f);
        }

        // A loaded save starts at the current target instead of drying or rising from zero.
        void Step(float arousal, float dt, const WetnessSettings& settings)
        {
            const float target = Target(arousal, settings);
            if (!settled) {
                level = target;
                settled = true;
                return;
            }
            dt = std::clamp(dt, 0.0f, 0.25f);
            if (target > level) {
                level = std::min(target, level + dt / std::max(0.1f, settings.riseSeconds));
            } else {
                level = std::max(target, level - dt / std::max(0.1f, settings.drySeconds));
            }
        }
    };
}
