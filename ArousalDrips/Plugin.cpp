#include "f4se/PluginAPI.h"
#include "f4se/GameData.h"
#include "f4se/GameMenus.h"
#include "f4se/GameObjects.h"
#include "f4se/GameReferences.h"
#include "f4se/GameThreads.h"
#include "f4se/NiNodes.h"
#include "f4se/NiProperties.h"
#include "f4se/NiMaterials.h"
#include "f4se/NiRTTI.h"
#include "f4se/BSGeometry.h"
#include "f4se/PapyrusNativeFunctions.h"
#include "f4se/PapyrusVM.h"
#include "Drip.h"
#include "Wetness.h"
#include "BodyCollision.h"
#include <ShlObj.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    using namespace ArousalDrips;
    using Clock = std::chrono::steady_clock;

    const F4SETaskInterface* tasks = nullptr;
    PTP_TIMER timer = nullptr;
    std::atomic_bool queued = false;
    // State read by other mods through Papyrus (ArousalDrips.GetDripState, 0.9.1):
    // 0 not dripping, 1 dripping, 2 would drip but something worn covers the outlet.
    std::atomic_int dripState = 0;
    bool running = false;
    DWORD tickInterval = 0;
    std::FILE* logFile = nullptr;
    bool loggedThreshold = false;
    bool loggedMissingSkeleton = false;
    bool loggedSpawn = false;
    bool debugDrips = true; // [Drips] DebugLog: writes every drip that starts, breaks or is removed, and why.
    int hitches = 0;

    // Fallout 4 1.10.163, matching F4SE 0.6.23 and Address Library ID 1225688.
    const RelocPtr<PlayerCharacter*> playerCharacter(0x05AA4388);
    const RelocPtr<UI*> interfaceManager(0x058D0898);
    const RelocPtr<DataHandler*> dataHandler(0x058CF080);
    struct ModelArgs
    {
        std::int32_t lodFade = 0;
        std::uint32_t loadLevel = 0;
        std::uint8_t flags = 0x29; // Prepare, process, load textures.
        std::uint8_t padding[3]{};
    };
    static_assert(sizeof(ModelArgs) == 12);
    using Demand = std::uint32_t (*)(const char*, NiPointer<NiNode>*, const ModelArgs&);
    RelocAddr<Demand> demandModel(0x01C8E0C0);

    struct Strand
    {
        NiPointer<NiNode> model;
        std::array<NiAVObject*, Drip::pointCount> bones{};
        NiAVObject* shape = nullptr;
        Drip drip;
        bool active = false;
        bool unavailable = false;
        // Star glint on the drop (0.5.4): crossed quads with an additive effect shader.
        NiPointer<NiNode> sparkleModel;
        NiAVObject* sparkle = nullptr;
        float flash = -1;      // Seconds into the current glint, or -1 between glints.
        float flashWait = 0;   // Seconds until the next glint.
        float flashSpin = 0;   // Turn of the star, new for each glint.
        float flashAt = 0;     // Where along the strand the glint starts (point index, 0.5.4).
        float flashScale = 1;  // Size of this glint against SparkleSize.
        Point offset{};        // Shift from the outlet, for the thin companion thread.
        bool companion = false;
    };

    std::array<Strand, 16> strands;
    Emission emission;
    TESGlobal* arousal = nullptr;
    const NiNode* previousRoot = nullptr;
    const TESObjectCELL* previousCell = nullptr;
    Point previousOutlet;
    Clock::time_point lastTick;
    std::uint32_t randomState = 0xAB8C12EF;

    WetnessSettings wetSettings;
    WetnessSettings sweatSettings = SweatDefaults();
    DripSettings dripSettings;
    float outletOut = 0.65f;            // How far outside the entrance the drips start.
    int outletBase = 2;                 // 0 the Anatomy entrance, 1 the AnatVulva bone, 2 the canal (0.5.5).
    float canalOut = 2.5f;              // From the first canal ring towards the opening (0.5.5).
    const NiNode* canalRoot = nullptr;  // Canal bones found for this player model.
    std::array<NiAVObject*, 16> canalBones{};
    int loggedCanalBones = -1;
    float outletSide = 0, outletForward = 0, outletUp = 0; // Extra shift in the player's own directions.
    float outletLogIn = 0;
    int farOutlets = 0;
    float thighSize = 0.0f;             // Size of the thigh spheres the drips bump into (0.1.5: 1).
    // Body collision from the player's BodySlide body (0.9.0).
    bool collisionOn = true;
    float collisionScale = 1.0f;        // Multiplies the fitted radii: below 1 the strand gets closer to the skin.
    std::string collisionBody;          // Empty: the usual player and generic female body paths.
    bool collisionTried = false;
    std::vector<BodySphereDef> bodySphereDefs;
    std::vector<BodyProbe> bodyProbes;
    const NiNode* collisionRoot = nullptr;
    std::vector<NiAVObject*> collisionBones; // One per sphere, found again for each player model.
    bool collisionTransposed = true;    // Which way round the bone rotation is read; checked in game.
    std::vector<Sphere> skinSpheres;
    // Live body (0.9.0): the mesh in memory carries the LooksMenu morphs.
    bool collisionLive = true;
    Clock::time_point nextLiveCheck{};
    std::uint64_t liveSignature = 0;
    bool fromLiveBody = false;
    int loggedLiveFailure = 0;
    bool liveBindsTransposed = true;    // How bone data reads in memory (found on the body, used for garments).
    bool bindLayoutKnown = false;       // The body has been read at least once, so the above was checked.
    BSGeometry* liveBodyShape = nullptr;
    UInt16 liveBodyVertices = 0;
    // Clothing check (0.9.0): no new drips while something worn covers the outlet.
    bool coverCheck = true;
    float coverRadius = 3.0f;           // Garment vertices this close to the outlet (game units) cover it.
    std::string coverIgnore = "Anatomy,Genital,Vagina,Vulva,Pussy,Labia,Pube,Pubic,Hair,ArousalDrips,Strand,Sparkle,Overlay,Tattoo,Layer [";
    Clock::time_point nextCoverCheck{};
    bool covered = false;
    std::string coveredBy;
    std::string coverSeen; // Last list of shapes the clothing check looked at (debug log).
    // After a load or a new player model the game attaches clothing a moment later than the body:
    // no drips until the clothing check has seen the model settled.
    Clock::time_point coverSettledAt{};
    struct GarmentCache
    {
        const std::uint8_t* block = nullptr;
        std::uint64_t sample = 0; // Fingerprint of some vertices: LooksMenu morphs move them in place.
        BodyMesh mesh;
        bool transposed = false; // The bone data layout this garment was read with.
        int misses = 0; // Reads that gave nothing usable; retried, since a garment just loaded
                        // (for example right after a save loads) is not bound to the skeleton yet.
    };
    std::unordered_map<const BSGeometry*, GarmentCache> garments;
    float strandGloss = 1.0f, strandShine = 4.0f; // Smoothness and specular strength of the drip material.
    float strandGlossApplied = -1, strandShineApplied = -1;
    bool loggedStrandMaterial = false;
    bool sparkleOn = true;
    float sparkleSize = 1.2f;   // Width of the star at its brightest, in game units.
    float sparkleEvery = 0.7f;  // Average seconds between glints.
    float sparkleFlash = 0.22f; // How long one glint lasts.
    float companionChance = 0.8f;    // Chance that a drip brings a thin thread along.
    float companionThickness = 0.35f; // Its thickness against the main drip.
    float companionOffset = 0.3f;    // How far from the main drip it starts.
    Wetness wetness, sweat;
    struct WetShape
    {
        NiPointer<BSGeometry> shape;
        float shaderAlpha = 1; // As the item came, put back when we let go of it.
        int layer = 0;         // 0 wetness, 1 sweat.
    };
    std::vector<WetShape> wetShapes;
    std::unordered_map<BSShaderMaterial*, float> wetMaterialAlpha; // Original alpha of each material we touched.
    std::unordered_map<BSShaderMaterial*, float> wetMaterialSpecular; // Original specular scale, faded with the level (0.5.2).
    const NiNode* wetRoot = nullptr;
    float wetSearchIn = 0, wetSettingsIn = 0;
    int wetLoggedStep = -1, sweatLoggedStep = -1;
    bool wetLoggedNone = false, wetLoggedAll = false;

    void OpenLog()
    {
        wchar_t documents[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents))) {
            const std::wstring path = std::wstring(documents) + L"\\My Games\\Fallout4\\F4SE\\ArousalDrips.log";
            _wfopen_s(&logFile, path.c_str(), L"w");
        }
    }

    template <class... Args>
    void Log(const char* message, Args... args)
    {
        if (logFile) {
            std::fprintf(logFile, message, args...);
            std::fputc('\n', logFile);
            std::fflush(logFile);
        }
    }

    float Random01()
    {
        randomState = randomState * 1664525u + 1013904223u;
        return static_cast<float>((randomState >> 8) & 0xffff) / 65535.0f;
    }

    // ArousalDrips.ini is read again every two seconds, so it can be tuned with the game open.
    void ReadSettings()
    {
        constexpr const char* file = ".\\Data\\F4SE\\Plugins\\ArousalDrips.ini";
        auto readLayer = [&](const char* section, const WetnessSettings& defaults, const char* defaultShapes,
                             WetnessSettings& current) {
            auto number = [&](const char* key, float fallback) {
                char text[64];
                GetPrivateProfileStringA(section, key, "", text, sizeof(text), file);
                char* end = nullptr;
                const float value = std::strtof(text, &end);
                return end != text && std::isfinite(value) ? value : fallback;
            };
            WetnessSettings next = defaults;
            next.enabled = number("Enabled", 1) != 0;
            char shapes[512];
            GetPrivateProfileStringA(section, "Shapes", defaultShapes, shapes, sizeof(shapes), file);
            next.shapes = SplitNames(shapes);
            next.start = number("Start", next.start);
            next.full = number("Full", next.full);
            next.riseSeconds = number("RiseSeconds", next.riseSeconds);
            next.drySeconds = number("DrySeconds", next.drySeconds);
            next.forceLevel = number("ForceLevel", next.forceLevel);
            next.mode = std::clamp(static_cast<int>(number("Mode", 1)), 0, 2);
            next.hideAtZero = number("HideAtZero", 1) != 0;
            next.maxLevel = std::clamp(number("MaxLevel", next.maxLevel), 0.0f, 1.0f);
            next.logShapes = number("LogShapes", 0) != 0;
            if (next.mode != current.mode || next.forceLevel != current.forceLevel ||
                next.enabled != current.enabled || next.shapes != current.shapes) {
                Log("%s settings: enabled %d, mode %d, force %.2f, start %.0f, full %.0f, rise %.0f s, dry %.0f s, %zu shape names.",
                    section, next.enabled, next.mode, next.forceLevel, next.start, next.full, next.riseSeconds, next.drySeconds,
                    next.shapes.size());
                wetSearchIn = 0;
            }
            current = std::move(next);
        };
        readLayer("Wetness", WetnessSettings{}, "ArousalDripsWet,ArousalDripsWetInner,Wet,WetLeg", wetSettings);
        readLayer("Sweat", SweatDefaults(), "ArousalDripsSweat", sweatSettings);

        constexpr const char* drips = "Drips";
        auto drip = [&](const char* key, float fallback) {
            char text[64];
            GetPrivateProfileStringA(drips, key, "", text, sizeof(text), file);
            char* end = nullptr;
            const float value = std::strtof(text, &end);
            return end != text && std::isfinite(value) ? value : fallback;
        };
        DripSettings d;
        d.thickness = drip("Thickness", d.thickness);
        d.volumeLength = drip("VolumeLength", d.volumeLength);
        d.minRadius = drip("MinRadius", d.minRadius);
        d.bead = drip("Bead", d.bead);
        d.dropWeight = drip("DropWeight", d.dropWeight);
        d.breakLength = drip("BreakLength", d.breakLength);
        d.maxHang = drip("MaxHangSeconds", d.maxHang);
        d.stretchSeconds = drip("StretchSeconds", d.stretchSeconds);
        d.stretchSpeed = std::max(0.0f, drip("StretchSpeed", d.stretchSpeed));
        d.snapSeconds = drip("SnapSeconds", d.snapSeconds);
        d.hangGravity = drip("HangGravity", d.hangGravity);
        d.hangDamping = std::clamp(drip("HangDamping", d.hangDamping), 0.0f, 1.0f);
        d.gravity = drip("Gravity", d.gravity);
        d.fallDamping = std::clamp(drip("FallDamping", d.fallDamping), 0.0f, 1.0f);
        d.friction = std::clamp(drip("Friction", d.friction), 0.0f, 1.0f);
        d.clearance = std::clamp(drip("Clearance", d.clearance), 0.0f, 20.0f);
        d.carry = std::clamp(drip("Carry", d.carry), 0.0f, 1.0f);
        outletOut = std::clamp(drip("OutletOut", outletOut), -5.0f, 5.0f);
        outletBase = std::clamp(static_cast<int>(drip("OutletBase", 2)), 0, 2);
        canalOut = std::clamp(drip("CanalOut", canalOut), -2.0f, 8.0f);
        outletSide = std::clamp(drip("OutletSide", 0), -10.0f, 10.0f);
        outletForward = std::clamp(drip("OutletForward", 0), -10.0f, 10.0f);
        outletUp = std::clamp(drip("OutletUp", 0), -10.0f, 10.0f);
        debugDrips = drip("DebugLog", 1) != 0;
        d.fadeAfter = drip("FadeAfter", d.fadeAfter);
        d.fadeSeconds = drip("FadeSeconds", d.fadeSeconds);
        dripSettings = d;
        thighSize = std::clamp(drip("ThighSize", 0.0f), 0.0f, 2.0f);
        collisionOn = drip("Collision", 1) != 0;
        collisionScale = std::clamp(drip("CollisionScale", 1.0f), 0.1f, 3.0f);
        collisionLive = drip("CollisionLive", 1) != 0;
        coverCheck = drip("CoverCheck", 1) != 0;
        coverRadius = std::clamp(drip("CoverRadius", 3.0f), 0.0f, 20.0f);
        {
            char ignore[512]{};
            if (GetPrivateProfileStringA(drips, "CoverIgnore", "\x01", ignore, sizeof(ignore), file) &&
                std::strcmp(ignore, "\x01") != 0) {
                coverIgnore = ignore;
            }
        }
        {
            char body[260]{};
            GetPrivateProfileStringA(drips, "CollisionBody", "", body, sizeof(body), file);
            if (collisionBody != body) {
                collisionBody = body;
                collisionTried = false;
            }
        }
        strandGloss = std::clamp(drip("Gloss", strandGloss), 0.0f, 1.0f);
        strandShine = std::clamp(drip("Shine", strandShine), 0.0f, 50.0f);
        sparkleOn = drip("Sparkle", 1) != 0;
        sparkleSize = std::clamp(drip("SparkleSize", 1.2f), 0.0f, 10.0f);
        sparkleEvery = std::clamp(drip("SparkleEvery", 0.7f), 0.05f, 10.0f);
        sparkleFlash = std::clamp(drip("SparkleFlash", 0.22f), 0.03f, 2.0f);
        companionChance = std::clamp(drip("Companion", 0.8f), 0.0f, 1.0f);
        companionThickness = std::clamp(drip("CompanionThickness", 0.35f), 0.05f, 1.0f);
        companionOffset = std::clamp(drip("CompanionOffset", 0.3f), 0.0f, 3.0f);
        emission.startArousal = drip("StartArousal", 85);
        emission.stopArousal = std::min(drip("StopArousal", 75), emission.startArousal);
        emission.slowInterval = std::max(0.2f, drip("SlowInterval", 5.0f));
        emission.fastInterval = std::max(0.2f, drip("FastInterval", 3.0f));
    }

    NiAVObject* Find(NiNode& root, const char* path)
    {
        BSFixedString name(path);
        auto* result = root.GetObjectByName(&name);
        name.Release();
        return result;
    }

    // Skeleton bones only (0.5.2): the wet item carries its own copies of the body bones
    // (AnatVulva, Pelvis_skin...). Searching the whole player model could find one of those
    // copies, which sit far from the body, and the drips then started above her head.
    NiAVObject* FindBone(NiNode& root, const char* path)
    {
        if (auto* com = Find(root, "COM")) {
            if (auto* skeleton = com->GetAsNiNode()) {
                if (auto* bone = Find(*skeleton, path)) {
                    return bone;
                }
            }
        }
        return Find(root, path);
    }

    Point Convert(const NiPoint3& p) { return {p.x, p.y, p.z}; }
    NiPoint3 Convert(Point p) { return {p.x, p.y, p.z}; }

    NiPoint3 Cross(const NiPoint3& a, const NiPoint3& b)
    {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }

    NiPoint3 Unit(const NiPoint3& v)
    {
        const float length = Length(Convert(v));
        return length > 1e-6f ? v * (1.0f / length) : NiPoint3(0, 0, -1);
    }

    TESGlobal* FindArousal()
    {
        constexpr UInt32 arousalId = 0x01E80D;
        if (auto* data = *dataHandler) {
            auto& mods = data->modList.loadedMods;
            for (UInt32 i = 0; i < mods.count; ++i) {
                const auto* mod = mods[i];
                if (mod && _stricmp(mod->name, "FPAttributes.esp") == 0) {
                    auto* form = LookupFormByID(mod->GetFormID(arousalId));
                    return form && form->formType == TESGlobal::kTypeID ? static_cast<TESGlobal*>(form) : nullptr;
                }
            }
        }
        return nullptr;
    }

    // 0.5.5: Anatomy's canal bones follow her own body and its morphs. The first two rings give
    // where the canal starts and which way it opens; the drips start a little inside it.
    bool CanalOpening(NiNode& root, NiPoint3& start)
    {
        if (canalRoot != &root) {
            canalRoot = &root;
            for (int ring = 0; ring < 2; ++ring) {
                for (int k = 0; k < 8; ++k) {
                    char name[32];
                    std::snprintf(name, sizeof(name), "AnatCanal_%d_%d", ring + 1, k);
                    canalBones[ring * 8 + k] = FindBone(root, name);
                }
            }
            int found = 0;
            for (auto* bone : canalBones) {
                found += bone != nullptr;
            }
            if (found != loggedCanalBones) {
                loggedCanalBones = found;
                if (found == 16) {
                    Log("Canal bones found: drips start in the canal.");
                } else {
                    Log("Only %d of 16 canal bones: drips start at the old outlet until they show up.", found);
                }
            }
            if (found < 16) {
                canalRoot = nullptr; // Look again next time: the body may not be loaded yet.
            }
        }
        NiPoint3 first{}, second{};
        int countFirst = 0, countSecond = 0;
        for (int k = 0; k < 16; ++k) {
            if (const auto* bone = canalBones[k]) {
                if (k < 8) {
                    first = first + bone->m_worldTransform.pos;
                    ++countFirst;
                } else {
                    second = second + bone->m_worldTransform.pos;
                    ++countSecond;
                }
            }
        }
        if (countFirst < 4 || countSecond < 4) {
            return false;
        }
        first = first * (1.0f / countFirst);
        second = second * (1.0f / countSecond);
        const NiPoint3 gap = first - second;
        const float length = std::sqrt(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z);
        if (!(length > 0.1f && length < 20.0f)) {
            return false;
        }
        start = first + gap * (canalOut / length);
        return true;
    }

    Point Outlet(NiNode& root, const NiAVObject& pelvis)
    {
        const auto& frame = pelvis.m_worldTransform;
        // Anatomy 1.2.9 locates the entrance in Pelvis_skin. Its target follows
        // the displacement of AnatVulva from the stock bind position.
        const NiPoint3 entrance(-3.64729f, 0.66796f, 0.00002f); // [Aim] vagina
        const NiPoint3 outward(-0.87790f, -0.47885f, 0.0f); // Opposite of [Aim] vaginaIn.
        // 0.5.1: the log of 0.4.0 put the start 2.7 behind AnatVulva and 0.85 below it, about one
        // unit behind the opening of the Anatomy mesh, between the labia. Measured on the Anatomy
        // BodySlide body, the opening is about 1.8 behind and 1 below AnatVulva.
        const NiPoint3 openingFix(-0.35f, 0.96f, 0.0f);
        const NiPoint3 outlet = entrance + outward * outletOut + openingFix;
        const NiPoint3 vulvaRest(-3.567290f, 3.117961f, 0.000013f); // [Bones] AnatVulva
        const auto toWorld = frame.rot.Transpose();
        const auto* vulva = FindBone(root, "AnatVulva");
        NiPoint3 world = vulva ? vulva->m_worldTransform.pos + toWorld * ((outlet - vulvaRest) * frame.scale)
                               : frame.pos + toWorld * (outlet * frame.scale);
        if (outletBase == 1 && vulva) {
            world = vulva->m_worldTransform.pos;
        }
        NiPoint3 canal;
        if (outletBase == 2 && CanalOpening(root, canal)) {
            world = canal;
        }
        const auto& body = root.m_worldTransform;
        world = world + body.rot.Transpose() * NiPoint3(outletSide, outletForward, outletUp);
        return Convert(world);
    }

    // Where the drips start, in the player's own directions: side (+ right), forward (+ front), up (+ up).
    void LogOutlet(NiNode& root, const NiAVObject& pelvis, Point outlet, float dt)
    {
        if (!debugDrips || (outletLogIn -= dt) > 0) {
            return;
        }
        outletLogIn = 3;
        const auto& body = root.m_worldTransform;
        auto local = [&](NiPoint3 p) { return body.rot * (p - body.pos); };
        const auto o = local(Convert(outlet));
        const auto pv = local(pelvis.m_worldTransform.pos);
        Log("Outlet at side %.1f, forward %.1f, up %.1f; Pelvis_skin at %.1f, %.1f, %.1f.", o.x, o.y, o.z, pv.x, pv.y, pv.z);
        if (const auto* vulva = FindBone(root, "AnatVulva")) {
            const auto v = local(vulva->m_worldTransform.pos);
            Log("AnatVulva at side %.1f, forward %.1f, up %.1f (outlet minus vulva: %.1f, %.1f, %.1f).",
                v.x, v.y, v.z, o.x - v.x, o.y - v.y, o.z - v.z);
        } else {
            Log("No AnatVulva bone: the outlet comes from Pelvis_skin.");
        }
    }

    // Reads the body once: the player's BodySlide body, or the one named in the ini.
    void LoadBodyCollision()
    {
        collisionTried = true;
        collisionRoot = nullptr;
        fromLiveBody = false;
        liveSignature = 0;
        bodySphereDefs.clear();
        std::vector<std::string> paths;
        if (!collisionBody.empty()) {
            paths.push_back("Data\\" + collisionBody);
        } else {
            paths.push_back("Data\\Meshes\\Actors\\Character\\PlayerCharacterAssets\\FemaleBody.nif");
            paths.push_back("Data\\Meshes\\Actors\\Character\\CharacterAssets\\FemaleBody.nif");
        }
        for (const auto& candidate : paths) {
            std::string report;
            if (FitBodyCollision(candidate, bodySphereDefs, bodyProbes, report)) {
                float low = bodySphereDefs[0].radius, high = low;
                for (const auto& sphere : bodySphereDefs) {
                    low = std::min(low, sphere.radius);
                    high = std::max(high, sphere.radius);
                }
                Log("Body collision: %s (radius %.1f to %.1f) from %s.", report.c_str(), low, high, candidate.c_str());
                return;
            }
            Log("Body collision: %s.", report.c_str());
        }
        Log("Body collision off: no body to read.");
    }

    // Skin (the body itself, or the bare parts an outfit carries) uses the skin tint shader.
    bool IsSkinShape(BSGeometry& geometry)
    {
        auto* property = ni_cast(geometry.shaderProperty.m_pObject, BSShaderProperty);
        auto* material = property ? property->shaderMaterial : nullptr;
        return material && material->GetType() == BSLightingShaderMaterialBase::kType_SkinTint;
    }

    // Effect shaders (decals, glows, LooksMenu overlays drawn that way) are never cloth.
    bool IsEffectShape(BSGeometry& geometry)
    {
        auto* property = ni_cast(geometry.shaderProperty.m_pObject, BSShaderProperty);
        auto* material = property ? property->shaderMaterial : nullptr;
        return material && material->GetFeature() == 1;
    }

    // Vertex counts of every visible skin shape: a garment with the same count is a copy of that
    // skin (LooksMenu overlay, tattoo, body paint), not cloth.
    void CollectSkinCounts(NiAVObject& object, std::vector<UInt16>& counts)
    {
        if (object.flags & 1) {
            return;
        }
        if (auto* node = object.GetAsNiNode()) {
            for (UInt16 i = 0; i < node->m_children.m_emptyRunStart; ++i) {
                if (auto* child = node->m_children.m_data[i]) {
                    CollectSkinCounts(*child, counts);
                }
            }
            return;
        }
        auto* geometry = object.GetAsBSGeometry();
        auto* tri = object.GetAsBSTriShape();
        if (geometry && tri && geometry->skinInstance.m_pObject && IsSkinShape(*geometry)) {
            counts.push_back(tri->numVertices);
        }
    }

    // The skin shape in the player model with the most vertices that hangs from the thighs: the body.
    BSGeometry* FindBodyShape(NiAVObject& object, BSGeometry* best, UInt16& bestCount)
    {
        if (object.flags & 1) { // Culled (hidden), for example the body under an outfit that brings its own.
            return best;
        }
        if (auto* geometry = object.GetAsBSGeometry()) {
            auto* tri = object.GetAsBSTriShape();
            auto* skin = geometry->skinInstance.m_pObject;
            const auto* data = geometry->geometryData;
            if (tri && skin && data && data->vertexData && data->vertexData->vertexBlock &&
                (geometry->vertexDesc & BSGeometry::kFlag_Skinned) && tri->numVertices > bestCount && IsSkinShape(*geometry)) {
                bool thigh = false;
                for (UInt32 k = 0; k < skin->bones.count && !thigh; ++k) {
                    const auto* bone = skin->bones.entries[k];
                    const char* name = bone ? bone->m_name.c_str() : nullptr;
                    thigh = name && std::strcmp(name, "LLeg_Thigh_skin") == 0;
                }
                if (thigh) {
                    best = geometry;
                    bestCount = tri->numVertices;
                }
            }
            return best;
        }
        if (auto* node = object.GetAsNiNode()) {
            for (UInt16 i = 0; i < node->m_children.m_emptyRunStart; ++i) {
                if (auto* child = node->m_children.m_data[i]) {
                    best = FindBodyShape(*child, best, bestCount);
                }
            }
        }
        return best;
    }

    // Reads the body as the game holds it now, morphs included. `signature` changes whenever the
    // shape or its vertices change.
    bool ReadLiveBody(NiNode& root, BodyMesh& mesh, std::uint64_t& signature, std::string& why, bool& unchanged)
    {
        UInt16 count = 0;
        auto* body = FindBodyShape(root, nullptr, count);
        if (!body) {
            why = "no skinned body with thigh bones in the player model";
            return false;
        }
        liveBodyShape = body;
        liveBodyVertices = count;
        auto* skin = body->skinInstance.m_pObject;
        auto* boneData = skin->boneData;
        if (!boneData || boneData->transforms.count != skin->bones.count) {
            why = "the body has no bone data";
            return false;
        }
        const std::uint8_t* block = body->geometryData->vertexData->vertexBlock;
        const std::size_t vertexSize = (body->vertexDesc & 0xF) * 4;
        // Cheap fingerprint: the shape, its buffer and a sample of vertex positions.
        std::uint64_t hash = reinterpret_cast<std::uintptr_t>(body) * 0x9E3779B97F4A7C15ull ^ reinterpret_cast<std::uintptr_t>(block);
        for (std::size_t v = 0; v < count; v += 97) {
            std::uint64_t word;
            std::memcpy(&word, block + v * vertexSize, 8);
            hash = (hash ^ word) * 0x100000001B3ull;
        }
        signature = hash;
        unchanged = fromLiveBody && signature == liveSignature;
        if (unchanged) {
            return true;
        }
        mesh = {};
        if (!DecodeVertices(block, count, body->vertexDesc, mesh.vertices)) {
            why = "the body vertices are not skinned";
            return false;
        }
        mesh.boneNames.resize(skin->bones.count);
        mesh.binds.resize(skin->bones.count);
        for (UInt32 k = 0; k < skin->bones.count; ++k) {
            const auto* bone = skin->bones.entries[k];
            mesh.boneNames[k] = bone && bone->m_name.c_str() ? bone->m_name.c_str() : "";
            const auto& t = boneData->transforms.entries[k].transform;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    mesh.binds[k].r[i * 3 + j] = t.rot.data[i][j];
                }
            }
            mesh.binds[k].t = Convert(t.pos);
            mesh.binds[k].s = t.scale;
        }
        const bool turned = FixBindLayout(mesh);
        if (std::find(mesh.boneNames.begin(), mesh.boneNames.end(), "LLeg_Calf_skin") != mesh.boneNames.end()) {
            liveBindsTransposed = turned; // Without a calf there is nothing to tell the layout by.
            bindLayoutKnown = true;
        }
        if (turned) {
            static bool told = false;
            if (!told) {
                Log("Body collision: bone data in memory reads transposed.");
                told = true;
            }
        }
        return true;
    }

    // A skinned mesh's vertices and bone data, as in game (garments for the clothing check).
    bool ReadSkinnedMesh(BSGeometry& geometry, UInt16 count, BodyMesh& mesh)
    {
        auto* skin = geometry.skinInstance.m_pObject;
        const auto* data = geometry.geometryData;
        if (!skin || !skin->boneData || skin->boneData->transforms.count != skin->bones.count || !data ||
            !data->vertexData || !data->vertexData->vertexBlock) {
            return false;
        }
        mesh = {};
        if (!DecodeVertices(data->vertexData->vertexBlock, count, geometry.vertexDesc, mesh.vertices)) {
            return false;
        }
        mesh.boneNames.resize(skin->bones.count);
        mesh.binds.resize(skin->bones.count);
        for (UInt32 k = 0; k < skin->bones.count; ++k) {
            const auto* bone = skin->bones.entries[k];
            if (!bone || !bone->m_name.c_str() || !*bone->m_name.c_str()) {
                mesh = {};
                return false; // Not bound to the skeleton yet.
            }
            mesh.boneNames[k] = bone->m_name.c_str();
            const auto& t = skin->boneData->transforms.entries[k].transform;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    mesh.binds[k].r[liveBindsTransposed ? j * 3 + i : i * 3 + j] = t.rot.data[i][j];
                }
            }
            mesh.binds[k].t = Convert(t.pos);
            mesh.binds[k].s = t.scale;
        }
        return true;
    }

    bool IgnoredGarment(const char* name)
    {
        if (!name) {
            return false;
        }
        std::string lower(name);
        for (auto& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        std::size_t start = 0;
        while (start <= coverIgnore.size()) {
            const std::size_t end = std::min(coverIgnore.find(',', start), coverIgnore.size());
            std::string word = coverIgnore.substr(start, end - start);
            word.erase(0, word.find_first_not_of(" \t"));
            word.erase(word.find_last_not_of(" \t") + 1);
            for (auto& c : word) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (!word.empty() && lower.find(word) != std::string::npos) {
                return true;
            }
            start = end + 1;
        }
        return false;
    }

    // World point -> a bone's own space, read the same way round as the body collision found.
    NiPoint3 ToBoneSpace(const NiTransform& w, const NiPoint3& world)
    {
        const NiPoint3 d = world - w.pos;
        const NiPoint3 local = collisionTransposed ? w.rot * d : w.rot.Transpose() * d;
        return local * (1.0f / (w.scale != 0 ? w.scale : 1.0f));
    }

    // Looks at every skinned garment worn (not the body, not skin overlays or pubic hair) and finds
    // the one closest to the outlet, in the skeleton's reference pose.
    void FindCovering(NiAVObject& object, const NiPoint3& outlet, const std::vector<UInt16>& skinCounts,
        float& nearest, std::string& name, std::string* seen = nullptr)
    {
        if (object.flags & 1) { // Culled (hidden): it cannot cover anything.
            return;
        }
        if (auto* node = object.GetAsNiNode()) {
            for (UInt16 i = 0; i < node->m_children.m_emptyRunStart; ++i) {
                if (auto* child = node->m_children.m_data[i]) {
                    FindCovering(*child, outlet, skinCounts, nearest, name, seen);
                }
            }
            return;
        }
        auto* geometry = object.GetAsBSGeometry();
        auto* tri = object.GetAsBSTriShape();
        if (!geometry || !tri || !geometry->skinInstance.m_pObject || !(geometry->vertexDesc & BSGeometry::kFlag_Skinned)) {
            return;
        }
        const char* shapeName = object.m_name.c_str() ? object.m_name.c_str() : "(unnamed)";
        const auto skip = [&](const char* why) {
            if (seen) {
                *seen += std::string(seen->empty() ? "" : ", ") + shapeName + " (" + why + ")";
            }
        };
        if (geometry == liveBodyShape) {
            return skip("body");
        }
        if (IsSkinShape(*geometry)) {
            return skip("skin"); // Skin is not clothing: outfits carry bare body parts of their own.
        }
        if (IsEffectShape(*geometry)) {
            return skip("effect shader");
        }
        if (IgnoredGarment(shapeName)) {
            if (std::strcmp(shapeName, "StrandShape") == 0) {
                return; // Our own drips come and go: keep them out of the log.
            }
            return skip("CoverIgnore");
        }
        if (std::find(skinCounts.begin(), skinCounts.end(), tri->numVertices) != skinCounts.end()) {
            return skip("copy of skin"); // LooksMenu overlay or tattoo.
        }
        const auto* data = geometry->geometryData;
        const std::uint8_t* block = data && data->vertexData ? data->vertexData->vertexBlock : nullptr;
        if (!block) {
            return skip("no vertex data yet");
        }
        auto& cache = garments[geometry];
        const std::size_t vertexSize = (geometry->vertexDesc & 0xF) * 4;
        std::uint64_t sample = 0xCBF29CE484222325ull;
        for (std::size_t v = 0; vertexSize >= 8 && v < tri->numVertices; v += std::max<std::size_t>(1, tri->numVertices / 24)) {
            std::uint64_t word;
            std::memcpy(&word, block + v * vertexSize, 8);
            sample = (sample ^ word) * 0x100000001B3ull;
        }
        if (cache.block != block || cache.sample != sample || cache.transposed != liveBindsTransposed) {
            cache.block = block;
            cache.transposed = liveBindsTransposed;
            cache.sample = sample;
            if (!ReadSkinnedMesh(*geometry, tri->numVertices, cache.mesh)) {
                cache.mesh = {};
            }
        }
        // A garment that reads empty or without pelvis or thigh bones is read again on the next
        // checks for a while: right after loading it may not be ready yet.
        const auto miss = [&](const char* why) {
            if (++cache.misses < 30) {
                cache.block = nullptr;
            }
            return skip(why);
        };
        if (cache.mesh.vertices.empty()) {
            return miss("unreadable");
        }
        // Measure in the first of these bones the garment hangs from.
        constexpr const char* anchors[]{"Pelvis_skin", "Pelvis_Rear_skin", "Pelvis", "LLeg_Thigh_skin", "RLeg_Thigh_skin"};
        auto* skin = geometry->skinInstance.m_pObject;
        for (const char* anchor : anchors) {
            for (UInt32 k = 0; k < cache.mesh.boneNames.size() && k < skin->bones.count; ++k) {
                if (cache.mesh.boneNames[k] != anchor || !skin->bones.entries[k]) {
                    continue;
                }
                const NiPoint3 target = ToBoneSpace(skin->bones.entries[k]->m_worldTransform, outlet);
                const float distance = NearestVertexInBone(cache.mesh, k, Convert(target));
                if (distance < nearest) {
                    nearest = distance;
                    name = shapeName;
                }
                if (seen) {
                    char text[32];
                    std::snprintf(text, sizeof text, "%.0f units", distance);
                    return skip(text);
                }
                return;
            }
        }
        miss("no pelvis or thigh bone");
    }

    void Retire(Strand& strand, const char* why);

    // Once a second: is anything worn over the outlet?
    void CheckCover(NiNode& root, Point outlet)
    {
        if (!coverCheck) {
            covered = false;
            return;
        }
        const auto now = Clock::now();
        if (now < nextCoverCheck) {
            return;
        }
        nextCoverCheck = now + std::chrono::seconds(1);
        if (!liveBodyShape) {
            UInt16 count = 0;
            liveBodyShape = FindBodyShape(root, nullptr, count);
            liveBodyVertices = count;
        }
        if (!bindLayoutKnown) {
            // Garments are measured with the bone data layout found on the body: find it first, also
            // when CollisionLive is off.
            BodyMesh body;
            std::uint64_t signature = 0;
            std::string why;
            bool unchanged = false;
            ReadLiveBody(root, body, signature, why, unchanged);
        }
        std::vector<UInt16> skinCounts;
        CollectSkinCounts(root, skinCounts);
        float nearest = 1e30f;
        std::string name, seen;
        FindCovering(root, Convert(outlet), skinCounts, nearest, name, debugDrips ? &seen : nullptr);
        if (debugDrips && seen != coverSeen) {
            Log("Clothing check looked at: %s.", seen.empty() ? "nothing worn" : seen.c_str());
            coverSeen = seen;
        }
        const bool now_covered = nearest < coverRadius;
        if (now_covered != covered || (now_covered && name != coveredBy)) {
            if (now_covered) {
                Log("Outlet covered by %s (%.1f units away): no new drips.", name.c_str(), nearest);
            } else {
                const std::string gone = coveredBy.empty() ? std::string{} : " (" + coveredBy + " gone)";
                Log("Outlet uncovered%s: drips back.", gone.c_str());
            }
        }
        if (now_covered && !covered) {
            for (auto& strand : strands) { // Nothing hangs out of clothes that were just put on.
                if (strand.active) {
                    Retire(strand, "covered");
                }
            }
        }
        covered = now_covered;
        coveredBy = now_covered ? name : std::string{};
        if (garments.size() > 64) {
            garments.clear(); // Old garments that are no longer worn.
        }
    }

    // Every two seconds: if the body in game changed (new body, LooksMenu morphs), fit it again.
    void RefreshLiveCollision(NiNode& root)
    {
        BodyMesh mesh;
        std::uint64_t signature = 0;
        std::string why;
        bool unchanged = false;
        if (!ReadLiveBody(root, mesh, signature, why, unchanged)) {
            if (loggedLiveFailure++ < 3) {
                Log("Body collision: live body not readable (%s); using the body file.", why.c_str());
            }
            return;
        }
        if (unchanged) {
            return;
        }
        std::vector<BodySphereDef> spheres;
        std::vector<BodyProbe> probes;
        std::string report;
        if (!FitBodyCollision(mesh, spheres, probes, report)) {
            if (loggedLiveFailure++ < 3) {
                Log("Body collision: live body: %s; using the body file.", report.c_str());
            }
            return;
        }
        liveSignature = signature;
        fromLiveBody = true;
        bodySphereDefs = std::move(spheres);
        bodyProbes = std::move(probes);
        collisionRoot = nullptr; // Bind the new spheres to the bones again.
        float low = bodySphereDefs[0].radius, high = low;
        for (const auto& sphere : bodySphereDefs) {
            low = std::min(low, sphere.radius);
            high = std::max(high, sphere.radius);
        }
        Log("Body collision from the body in game (LooksMenu morphs included): %s (radius %.1f to %.1f).",
            report.c_str(), low, high);
    }

    // Finds the bones for the fitted spheres and checks how their rotation reads: the bone the probe
    // names must land where the skeleton really has it.
    void BindBodyCollision(NiNode& root)
    {
        collisionRoot = &root;
        collisionBones.assign(bodySphereDefs.size(), nullptr);
        std::unordered_map<std::string, NiAVObject*> found;
        auto bone = [&](const std::string& name) {
            auto at = found.find(name);
            if (at == found.end()) {
                at = found.emplace(name, FindBone(root, name.c_str())).first;
            }
            return at->second;
        };
        for (std::size_t i = 0; i < bodySphereDefs.size(); ++i) {
            collisionBones[i] = bone(bodySphereDefs[i].bone);
        }
        float plain = 0, transposed = 0;
        int probes = 0;
        for (const auto& probe : bodyProbes) {
            const auto* anchor = bone(probe.anchor);
            const auto* other = bone(probe.bone);
            if (!anchor || !other) {
                continue;
            }
            const auto& w = anchor->m_worldTransform;
            const NiPoint3 local = Convert(probe.local) * w.scale;
            plain += Length(Convert(w.pos + w.rot * local) - Convert(other->m_worldTransform.pos));
            transposed += Length(Convert(w.pos + w.rot.Transpose() * local) - Convert(other->m_worldTransform.pos));
            ++probes;
        }
        if (probes) {
            collisionTransposed = transposed <= plain;
            Log("Body collision bound: %zu spheres; probe error %.2f (transposed) / %.2f (plain), using %s.",
                bodySphereDefs.size(), transposed / probes, plain / probes, collisionTransposed ? "transposed" : "plain");
        }
    }

    std::span<const Sphere> BodySpheres(NiNode& root, std::array<Sphere, 8>& skin)
    {
        if (collisionOn) {
            if (!collisionTried) {
                LoadBodyCollision();
            }
            if (collisionLive) {
                const auto now = Clock::now();
                if (now >= nextLiveCheck) {
                    nextLiveCheck = now + std::chrono::seconds(2);
                    RefreshLiveCollision(root);
                }
            }
            if (!bodySphereDefs.empty()) {
                if (collisionRoot != &root) {
                    BindBodyCollision(root);
                }
                skinSpheres.clear();
                for (std::size_t i = 0; i < bodySphereDefs.size(); ++i) {
                    const auto* bone = collisionBones[i];
                    if (!bone) {
                        continue;
                    }
                    const auto& w = bone->m_worldTransform;
                    const NiPoint3 local = Convert(bodySphereDefs[i].local) * w.scale;
                    const NiPoint3 centre = w.pos + (collisionTransposed ? w.rot.Transpose() * local : w.rot * local);
                    skinSpheres.push_back({Convert(centre), bodySphereDefs[i].radius * w.scale * collisionScale});
                }
                return {skinSpheres.data(), skinSpheres.size()};
            }
        }
        constexpr const char* pairs[][2]{
            {"LLeg_Thigh_skin", "LLeg_Calf_skin"},
            {"RLeg_Thigh_skin", "RLeg_Calf_skin"}
        };
        std::size_t count = 0;
        for (const auto& names : pairs) {
            const auto* thigh = FindBone(root, names[0]);
            const auto* calf = FindBone(root, names[1]);
            if (!thigh || !calf) {
                continue;
            }
            const Point start = Convert(thigh->m_worldTransform.pos);
            const Point axis = Convert(calf->m_worldTransform.pos) - start;
            for (int i = 0; i < 4; ++i) {
                const float fraction = (i + 0.5f) / 4.0f;
                const float radius = std::lerp(8.0f, 4.8f, fraction) * thighSize * thigh->m_worldTransform.scale;
                skin[count++] = {start + axis * fraction, radius};
            }
        }
        return {skin.data(), count};
    }

    BSShaderProperty* ShaderOf(BSGeometry& shape)
    {
        return ni_cast(shape.shaderProperty.m_pObject, BSShaderProperty);
    }

    float* MaterialAlpha(BSShaderProperty& property)
    {
        auto* material = property.shaderMaterial;
        if (!material) {
            return nullptr;
        }
        switch (material->GetFeature()) {
        case 2: return &static_cast<BSLightingShaderMaterialBase*>(material)->fMaterialAlpha;
        case 1: return &static_cast<BSEffectShaderMaterial*>(material)->kBaseColor.a;
        default: return nullptr;
        }
    }

    float* MaterialSpecular(BSShaderProperty& property)
    {
        auto* material = property.shaderMaterial;
        return material && material->GetFeature() == 2 ? &static_cast<BSLightingShaderMaterialBase*>(material)->fSpecularColorScale
                                                      : nullptr;
    }

    void RestoreMaterials()
    {
        for (auto& [shape, shaderAlpha, layer_] : wetShapes) {
            (void)layer_;
            if (auto* property = shape ? ShaderOf(*shape) : nullptr) {
                if (auto* alpha = MaterialAlpha(*property)) {
                    if (auto found = wetMaterialAlpha.find(property->shaderMaterial); found != wetMaterialAlpha.end()) {
                        *alpha = found->second;
                    }
                }
                if (auto* specular = MaterialSpecular(*property)) {
                    if (auto found = wetMaterialSpecular.find(property->shaderMaterial); found != wetMaterialSpecular.end()) {
                        *specular = found->second;
                    }
                }
                property->fAlpha = shaderAlpha;
            }
            if (shape) {
                shape->SetAppCulled(false);
            }
        }
        wetMaterialAlpha.clear();
        wetMaterialSpecular.clear();
    }

    void ForgetWetShapes()
    {
        RestoreMaterials();
        wetShapes.clear();
        wetRoot = nullptr;
        wetSearchIn = 0;
    }

    void Describe(BSGeometry& shape)
    {
        auto* property = ShaderOf(shape);
        const char* shader = property && property->GetRTTI() ? property->GetRTTI()->name : "none";
        auto* effect = shape.effectState.m_pObject;
        const char* effectName = effect && effect->GetRTTI() ? effect->GetRTTI()->name : "none";
        int blend = -1, test = -1;
        if (effect && effectName && std::strcmp(effectName, "NiAlphaProperty") == 0) {
            const auto flags = static_cast<const NiAlphaProperty*>(effect)->alphaFlags;
            blend = flags & 1;
            test = (flags >> 9) & 1;
        }
        const float* material = property ? MaterialAlpha(*property) : nullptr;
        Log("Wet shape \"%s\": shader %s, shader alpha %.2f, material feature %u, material alpha %.2f, %s (blend %d, test %d).",
            shape.m_name.c_str(), shader, property ? property->fAlpha : -1.0f,
            property && property->shaderMaterial ? property->shaderMaterial->GetFeature() : 0u,
            material ? *material : -1.0f, effectName, blend, test);
    }

    void FindWetShapes(NiNode& root)
    {
        std::vector<NiPointer<BSGeometry>> found;
        const bool listAll = wetSettings.logShapes && !wetLoggedAll;
        if (listAll) {
            Log("Geometry under the player model:");
        }
        root.Visit([&](NiAVObject* object) {
            auto* shape = object ? object->GetAsBSGeometry() : nullptr;
            if (shape) {
                if (listAll) {
                    Log("  %s", shape->m_name.c_str() ? shape->m_name.c_str() : "(unnamed)");
                }
                if ((wetSettings.enabled && Matches(wetSettings, shape->m_name.c_str())) ||
                    (sweatSettings.enabled && Matches(sweatSettings, shape->m_name.c_str()))) {
                    found.emplace_back(shape);
                }
            }
            return false;
        });
        wetLoggedAll = wetLoggedAll || listAll;
        const bool changed = found.size() != wetShapes.size() ||
            !std::equal(found.begin(), found.end(), wetShapes.begin(),
                [](const auto& a, const WetShape& b) { return a.m_pObject == b.shape.m_pObject; });
        if (!changed) {
            return;
        }
        RestoreMaterials();
        wetShapes.clear();
        wetRoot = &root;
        for (auto& shape : found) {
            Describe(*shape);
            auto* property = ShaderOf(*shape);
            if (property) {
                if (auto* alpha = MaterialAlpha(*property)) {
                    wetMaterialAlpha.try_emplace(property->shaderMaterial, *alpha);
                }
                if (auto* specular = MaterialSpecular(*property)) {
                    wetMaterialSpecular.try_emplace(property->shaderMaterial, *specular);
                }
            }
            const int layer = sweatSettings.enabled && Matches(sweatSettings, shape->m_name.c_str()) ? 1 : 0;
            wetShapes.push_back({shape, property ? property->fAlpha : 1.0f, layer});
        }
        if (wetShapes.empty() && !wetLoggedNone) {
            Log("No wet or sweat shape is worn. Equip \"Arousal Drips - Wet\" (ArousalDrips.esp) or another item whose shapes are named in ArousalDrips.ini.");
            wetLoggedNone = true;
        } else if (!wetShapes.empty()) {
            wetLoggedNone = false;
        }
    }

    void UpdateWetness(NiNode* root, float dt)
    {
        if ((wetSettingsIn -= dt) <= 0) {
            ReadSettings();
            wetSettingsIn = 2;
        }
        if ((!wetSettings.enabled && !sweatSettings.enabled) || !root) {
            if (!wetShapes.empty() || wetRoot) {
                ForgetWetShapes();
            }
            return;
        }
        if (root != wetRoot) {
            ForgetWetShapes();
            wetRoot = root;
        }
        if ((wetSearchIn -= dt) <= 0) {
            FindWetShapes(*root);
            wetSearchIn = 1;
        }
        wetness.Step(arousal->value, dt, wetSettings);
        sweat.Step(arousal->value, dt, sweatSettings);
        const int step = static_cast<int>(wetness.level * 10 + 0.5f);
        const int sweatStep = static_cast<int>(sweat.level * 10 + 0.5f);
        if (step != wetLoggedStep || sweatStep != sweatLoggedStep) {
            Log("Wetness %.0f%%, sweat %.0f%% (arousal %.1f, %zu shapes).", wetness.level * 100, sweat.level * 100,
                arousal->value, wetShapes.size());
            wetLoggedStep = step;
            sweatLoggedStep = sweatStep;
        }
        for (auto& [shape, shaderAlpha, layer] : wetShapes) {
            auto* property = ShaderOf(*shape);
            if (!property) {
                continue;
            }
            const auto& settings = layer == 1 ? sweatSettings : wetSettings;
            const float level = layer == 1 ? sweat.level : wetness.level;
            const bool shader = settings.mode != 1, material = settings.mode != 0;
            const float shown = level * settings.maxLevel;
            property->fAlpha = shader ? shaderAlpha * shown : shaderAlpha;
            if (auto* alpha = MaterialAlpha(*property)) {
                const auto original = wetMaterialAlpha.find(property->shaderMaterial);
                const float base = original != wetMaterialAlpha.end() ? original->second : 1.0f;
                *alpha = material ? base * shown : base;
            }
            shape->SetAppCulled(settings.hideAtZero && level < 0.005f);
        }
    }

    void Retire(Strand& strand, const char* why = "faded")
    {
        if (debugDrips && strand.active) {
            Log("Drip %td removed (%s) at age %.2f s, length %.1f, %s.", &strand - strands.data(), why,
                strand.drip.age, strand.drip.Length(), strand.drip.pinned ? "still attached" : "broken");
        }
        if (strand.model && strand.model->m_parent) {
            strand.model->SetAppCulled(true);
            strand.model->m_parent->RemoveChild(strand.model);
        }
        strand.active = false;
    }

    void Reset(const char* why = "reset")
    {
        for (auto& strand : strands) {
            if (strand.active) {
                Retire(strand, why);
            }
        }
        emission.active = false;
        emission.remaining = 0;
        previousRoot = nullptr;
        previousCell = nullptr;
        canalRoot = nullptr;
        collisionRoot = nullptr;
        liveBodyShape = nullptr;
        garments.clear();
        nextCoverCheck = {};
        coverSettledAt = Clock::now() + std::chrono::seconds(3);
        lastTick = {};
    }

    void SetInterval(DWORD interval)
    {
        if (tickInterval != interval) {
            tickInterval = interval;
            ULARGE_INTEGER delay;
            delay.QuadPart = static_cast<ULONGLONG>(-10000LL);
            FILETIME due{delay.LowPart, delay.HighPart};
            SetThreadpoolTimer(timer, interval ? &due : nullptr, interval, 0);
        }
    }

    bool Load(Strand& strand, unsigned index)
    {
        char path[64];
        std::snprintf(path, sizeof(path), "SFXDrip\\Strand\\Strand%02u.nif", index);
        NiPointer<NiNode> model;
        const auto error = demandModel(path, &model, ModelArgs{});
        if (error != 0 || !model) {
            Log("Could not load %s (code %u).", path, error);
            return false;
        }
        for (int i = 0; i < Drip::pointCount; ++i) {
            char name[16];
            std::snprintf(name, sizeof(name), "Strand%02d", i);
            strand.bones[i] = Find(*model, name);
            if (!strand.bones[i]) {
                Log("%s is missing %s.", path, name);
                return false;
            }
        }
        strand.shape = Find(*model, "StrandShape");
        if (!strand.shape) {
            Log("%s is missing StrandShape.", path);
            return false;
        }
        strand.model = model;
        std::snprintf(path, sizeof(path), "SFXDrip\\Sparkle\\Sparkle%02u.nif", index);
        NiPointer<NiNode> sparkle;
        if (demandModel(path, &sparkle, ModelArgs{}) == 0 && sparkle) {
            strand.sparkleModel = sparkle;
            strand.sparkle = Find(*sparkle, "SparkleShape");
        }
        if (!strand.sparkle && index == 0) {
            Log("No star glint: could not load %s.", path);
        }
        return true;
    }

    void Pose(Strand& strand)
    {
        const auto& root = strand.model->m_parent->m_worldTransform;
        strand.model->m_worldTransform = root;
        const auto inverse = root.rot.Transpose();
        Point low = strand.drip.points.front(), high = low;
        NiAVObject::NiUpdateData update;
        strand.shape->UpdateWorldData(&update);
        for (int i = 0; i < Drip::pointCount; ++i) {
            const int last = Drip::pointCount - 1;
            const Point p = strand.drip.points[i];
            const Point direction = i < last ? strand.drip.points[i + 1] - p : p - strand.drip.points[i - 1];
            const NiPoint3 x = Unit(Convert(direction));
            const NiPoint3 y = Unit(Cross(std::abs(x.z) < 0.9f ? NiPoint3(0, 0, 1) : NiPoint3(0, 1, 0), x));
            const NiPoint3 z = Cross(x, y);
            NiTransform world{};
            const float rows[3][4]{{x.x, x.y, x.z, 0}, {y.x, y.y, y.z, 0}, {z.x, z.y, z.z, 0}};
            std::memcpy(world.rot.data, rows, sizeof(rows));
            world.pos = Convert(p);
            world.scale = strand.drip.Radius(i);
            auto& bone = *strand.bones[i];
            bone.m_localTransform.rot = world.rot * inverse;
            bone.m_localTransform.pos = (root.rot * (world.pos - root.pos)) * (1.0f / root.scale);
            bone.m_localTransform.scale = world.scale / root.scale;
            bone.UpdateWorldData(&update);
            bone.m_worldTransform = world;
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        NiBound bound;
        bound.m_kCenter = Convert((low + high) * 0.5f);
        bound.m_fRadius = Length(high - low) * 0.5f + 1.0f + sparkleSize;
        for (NiAVObject* object : {static_cast<NiAVObject*>(strand.model.m_pObject), strand.shape}) {
            object->flags |= NiAVObject::kFlagFixedBound | NiAVObject::kFlagIgnoreFade;
            object->m_worldBound = bound;
        }
        if (auto* star = strand.sparkle) {
            const float size = strand.flash >= 0 && sparkleOn && !strand.companion
                ? sparkleSize * std::sin(3.14159265f * std::clamp(strand.flash / sparkleFlash, 0.0f, 1.0f)) * std::max(strand.drip.fade, 0.0f)
                : 0.0f;
            star->SetAppCulled(size < 0.01f);
            const float c = std::cos(strand.flashSpin), s = std::sin(strand.flashSpin);
            NiTransform world{};
            const float rows[3][4]{{c, s, 0, 0}, {-s, c, 0, 0}, {0, 0, 1, 0}};
            std::memcpy(world.rot.data, rows, sizeof(rows));
            // The glint is light catching the strand: it shows somewhere along it and slides down a little.
            const float along = std::clamp(strand.flashAt + 1.5f * std::clamp(strand.flash / sparkleFlash, 0.0f, 1.0f),
                0.0f, Drip::pointCount - 1.001f);
            const int k = static_cast<int>(along);
            const float t = along - k;
            world.pos = Convert(strand.drip.points[k] + (strand.drip.points[k + 1] - strand.drip.points[k]) * t);
            world.scale = std::max(size * strand.flashScale, 0.001f);
            star->m_localTransform.rot = world.rot * inverse;
            star->m_localTransform.pos = (root.rot * (world.pos - root.pos)) * (1.0f / root.scale);
            star->m_localTransform.scale = world.scale / root.scale;
            star->m_worldTransform = world;
            NiBound starBound;
            starBound.m_kCenter = world.pos;
            starBound.m_fRadius = world.scale;
            star->flags |= NiAVObject::kFlagFixedBound | NiAVObject::kFlagIgnoreFade;
            star->m_worldBound = starBound;
        }
    }

    // Glints come and go at random while the drop exists, like light catching it.
    void Twinkle(Strand& strand, float dt)
    {
        if (strand.flash >= 0) {
            strand.flash += dt;
            if (strand.flash > sparkleFlash) {
                strand.flash = -1;
                strand.flashWait = sparkleEvery * (0.5f + Random01());
            }
        } else if ((strand.flashWait -= dt) <= 0) {
            strand.flash = 0;
            strand.flashSpin = Random01() * 6.2831853f;
            strand.flashScale = 0.6f + 0.7f * Random01();
            // Anywhere on the part still in view: the whole strand while it hangs, the falling piece after it breaks.
            const int first = strand.drip.breakAt >= 0 ? strand.drip.breakAt + 1 : 1;
            strand.flashAt = first + Random01() * (Drip::pointCount - 1 - first);
        }
    }

    // The drip material is shared by all strands: its gloss is set again only when the ini changes.
    void StyleStrand(Strand& strand)
    {
        auto* shape = strand.shape ? strand.shape->GetAsBSGeometry() : nullptr;
        auto* property = shape ? ni_cast(shape->shaderProperty.m_pObject, BSShaderProperty) : nullptr;
        auto* material = property ? property->shaderMaterial : nullptr;
        if (!material || material->GetFeature() != 2) {
            return;
        }
        auto* lighting = static_cast<BSLightingShaderMaterialBase*>(material);
        if (!loggedStrandMaterial) {
            Log("Drip material: smoothness %.2f, specular scale %.2f, alpha %.2f.",
                lighting->fSmoothness, lighting->fSpecularColorScale, lighting->fMaterialAlpha);
            loggedStrandMaterial = true;
        }
        if (strandGloss != strandGlossApplied || strandShine != strandShineApplied) {
            lighting->fSmoothness = strandGloss;
            lighting->fSpecularColorScale = strandShine;
            strandGlossApplied = strandGloss;
            strandShineApplied = strandShine;
            Log("Drip material set to smoothness %.2f, specular scale %.2f.", strandGloss, strandShine);
        }
    }

    void Spawn(NiNode& root, Point outlet, const DripSettings& settings, Point offset = {}, bool companion = false)
    {
        for (unsigned i = 0; i < strands.size(); ++i) {
            auto& strand = strands[i];
            if (strand.active || strand.unavailable) {
                continue;
            }
            if (!strand.model && !Load(strand, i)) {
                strand.unavailable = true;
                continue;
            }

            auto& transform = strand.model->m_localTransform;
            transform.rot = {};
            transform.rot.data[0][0] = transform.rot.data[1][1] = transform.rot.data[2][2] = 1;
            transform.pos = {0, 0, 0};
            transform.scale = 1;
            root.AttachChild(strand.model, true);
            // Anatomy reattaches the loaded shape once the root is in live actor 3D.
            NiPointer<NiAVObject> shape(strand.shape);
            strand.model->RemoveChild(shape);
            strand.model->AttachChild(shape, true);
            if (strand.sparkle) {
                NiPointer<NiAVObject> star(strand.sparkle);
                if (star->m_parent) {
                    star->m_parent->RemoveChild(star);
                }
                strand.model->AttachChild(star, true);
                star->SetAppCulled(true);
            }
            strand.flash = -1;
            strand.flashWait = 0.2f + 0.4f * Random01();
            strand.offset = offset;
            strand.companion = companion;
            strand.drip.Start(outlet + offset, settings, Random01());
            if (debugDrips) {
                Log("Drip %u started at arousal %.1f%s.", i, arousal->value, companion ? " (thin companion)" : "");
            }
            StyleStrand(strand);
            strand.active = true;
            Pose(strand);
            strand.model->SetAppCulled(false);
            if (!loggedSpawn) {
                Log("First drip attached to player 3D at arousal %.1f.", arousal->value);
                loggedSpawn = true;
            }
            return;
        }
    }

    void Update()
    {
        if (!running || !arousal) {
            dripState.store(0);
            return;
        }
        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - lastTick).count();
        lastTick = now;
        if (const auto* ui = *interfaceManager; ui && ui->numPauseGame) {
            if (std::ranges::any_of(strands, &Strand::active)) {
                Reset("menu open");
            }
            SetInterval(200);
            return;
        }
        {
            auto* player = *playerCharacter;
            UpdateWetness(player ? player->GetObjectRootNode() : nullptr, std::min(dt, 0.25f));
        }
        const bool hasStrands = std::ranges::any_of(strands, &Strand::active);
        if (!hasStrands && !(arousal->value >= (emission.active ? emission.stopArousal : emission.startArousal))) {
            emission.active = false;
            emission.remaining = 0;
            dripState.store(0);
            SetInterval(200);
            return;
        }
        if (!loggedThreshold) {
            Log("Emission threshold reached (arousal %.1f).", arousal->value);
            loggedThreshold = true;
        }
        auto* actor = *playerCharacter;
        auto* root = actor ? actor->GetObjectRootNode() : nullptr;
        auto* base = actor ? actor->baseForm : nullptr;
        auto* pelvis = root ? FindBone(*root, "Pelvis_skin") : nullptr;
        if (!pelvis || !base || base->formType != TESNPC::kTypeID ||
            CALL_MEMBER_FN(static_cast<TESNPC*>(base), GetSex)() != 1 || root->m_worldTransform.scale < 0.001f) {
            if (!loggedMissingSkeleton) {
                Log("Waiting for a female player model with a valid Pelvis_skin node.");
                loggedMissingSkeleton = true;
            }
            Reset("no female player model");
            dripState.store(0);
            SetInterval(200);
            return;
        }
        const Point outlet = Outlet(*root, *pelvis);
        const Point pelvisAt = Convert(pelvis->m_worldTransform.pos);
        if (Length(outlet - pelvisAt) > 25 * std::max(0.1f, root->m_worldTransform.scale)) {
            if (++farOutlets <= 10) {
                Log("Outlet %.1f units from Pelvis_skin, too far: no drips this frame.", Length(outlet - pelvisAt));
            }
            Reset("outlet far from the pelvis");
            SetInterval(200);
            return;
        }
        if (!std::isfinite(Length(outlet))) {
            Reset("outlet not finite");
            SetInterval(200);
            return;
        }
        SetInterval(8);
        if (root != previousRoot || actor->parentCell != previousCell || Length(outlet - previousOutlet) > 64) {
            Reset(root != previousRoot ? "player model changed" : actor->parentCell != previousCell ? "cell changed" : "outlet jumped");
            previousRoot = root;
            previousCell = actor->parentCell;
            lastTick = now;
            previousOutlet = outlet;
            return;
        }
        previousOutlet = outlet;
        LogOutlet(*root, *pelvis, outlet, std::min(dt, 0.25f));
        if (dt <= 0) {
            return;
        }

        const float step = std::min(dt, 0.05f);
        if (dt > 0.05f && debugDrips && hasStrands && ++hitches <= 50) {
            Log("Frame hitch: %.0f ms between updates.", dt * 1000);
        }
        CheckCover(*root, outlet);
        const bool due = emission.Tick(arousal->value, step, Random01());
        const bool settled = !coverCheck || now >= coverSettledAt;
        dripState.store(emission.active ? (covered ? 2 : 1) : 0);
        if (due && !covered && settled) {
            Spawn(*root, outlet, dripSettings);
            if (Random01() < companionChance) {
                // A much thinner thread from next to it, on its own timing (0.5.4).
                DripSettings thin = dripSettings;
                thin.thickness *= companionThickness;
                thin.minRadius *= companionThickness;
                thin.breakLength *= 0.7f + 0.6f * Random01();
                thin.stretchSeconds *= 0.85f + 0.3f * Random01();
                const float angle = Random01() * 6.2831853f;
                Spawn(*root, outlet, thin, Point{std::cos(angle), std::sin(angle), 0} * companionOffset, true);
            }
        }
        std::array<Sphere, 8> skin;
        const auto spheres = BodySpheres(*root, skin);
        for (auto& strand : strands) {
            if (!strand.active) {
                continue;
            }
            if (strand.model->m_parent != root) {
                Retire(strand, "detached from the player model");
                continue;
            }
            const bool wasPinned = strand.drip.pinned;
            strand.drip.Step(outlet + strand.offset, step, spheres);
            if (debugDrips && wasPinned && !strand.drip.pinned) {
                Log("Drip %td broke at length %.1f (grown %.1f) after %.2f s (radius %.3f).", &strand - strands.data(),
                    strand.drip.Length(), strand.drip.RestLength(), strand.drip.age, strand.drip.radius);
            }
            if (!std::isfinite(strand.drip.points.back().z) || !std::isfinite(strand.drip.radius)) {
                Retire(strand, "simulation not finite");
            } else if (strand.drip.fade <= 0) {
                Retire(strand);
            } else {
                Twinkle(strand, step);
                Pose(strand);
            }
        }
    }

    class TickTask final : public ITaskDelegate
    {
    public:
        void Run() override
        {
            Update();
            queued.store(false);
        }
    };

    void CALLBACK QueueTick(PTP_CALLBACK_INSTANCE, void*, PTP_TIMER)
    {
        if (!queued.exchange(true)) {
            tasks->AddTask(new TickTask);
        }
    }

    void OnMessage(F4SEMessagingInterface::Message* message)
    {
        using Messaging = F4SEMessagingInterface;
        if (message->type == Messaging::kMessage_PreLoadGame ||
            (message->type == Messaging::kMessage_GameDataReady && !message->data)) {
            running = false;
            dripState.store(0);
            SetInterval(0);
            Reset();
            ForgetWetShapes();
            wetness = {};
            sweat = {};
            sweatLoggedStep = -1;
            strandGlossApplied = strandShineApplied = -1;
            wetLoggedStep = -1;
            arousal = nullptr;
        }
        if (message->type == Messaging::kMessage_NewGame ||
            (message->type == Messaging::kMessage_PostLoadGame && message->data)) {
            Reset();
            arousal = FindArousal();
            running = arousal != nullptr;
            loggedThreshold = loggedMissingSkeleton = loggedSpawn = false;
            if (arousal) {
                Log("Sex Attributes global found. Initial arousal %.1f.", arousal->value);
            } else {
                Log("Sex Attributes global FPA_Value_Arousal was not found.");
            }
            SetInterval(running ? 200 : 0);
        }
    }
}

namespace
{
    SInt32 GetDripState(StaticFunctionTag*)
    {
        return dripState.load();
    }

    bool RegisterPapyrus(VirtualMachine* vm)
    {
        vm->RegisterFunction(new NativeFunction0<StaticFunctionTag, SInt32>("GetDripState", "ArousalDrips", GetDripState, vm));
        vm->SetFunctionFlags("ArousalDrips", "GetDripState", IFunction::kFunctionFlag_NoWait);
        return true;
    }
}

extern "C" __declspec(dllexport) bool F4SEPlugin_Query(const F4SEInterface* api, PluginInfo* info)
{
    if (!api || !info) {
        return false;
    }
    *info = {PluginInfo::kInfoVersion, "ArousalDrips", 20};
    return !api->isEditor && api->runtimeVersion == RUNTIME_VERSION;
}

extern "C" __declspec(dllexport) bool F4SEPlugin_Load(const F4SEInterface* api)
{
    tasks = static_cast<F4SETaskInterface*>(api->QueryInterface(kInterface_Task));
    auto* messaging = static_cast<F4SEMessagingInterface*>(api->QueryInterface(kInterface_Messaging));
    auto* papyrus = static_cast<F4SEPapyrusInterface*>(api->QueryInterface(kInterface_Papyrus));
    if (!tasks || !tasks->AddTask || !messaging) {
        return false;
    }
    OpenLog();
    Log("Arousal Drips 0.9.1 beta");
    if (!papyrus || !papyrus->Register(RegisterPapyrus)) {
        Log("Papyrus interface unavailable: ArousalDrips.GetDripState will not work.");
    }
    timer = CreateThreadpoolTimer(QueueTick, nullptr, nullptr);
    return timer && messaging->RegisterListener(api->GetPluginHandle(), "F4SE", OnMessage);
}
