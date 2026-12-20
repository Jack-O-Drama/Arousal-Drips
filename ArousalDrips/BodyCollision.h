#pragma once
// Body collision built from the player's own BodySlide body (0.9.0).
// Reads the built body .nif once, takes the vertices of each thigh and calf and fits a chain of
// spheres along the main bone of each part. The spheres are kept in that bone's own space, so in
// game they follow the skeleton and the animation; their size is the size of the body the player
// built in BodySlide. No game headers here, so DripTest can check it on a real .nif.
#include "Drip.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace ArousalDrips
{
    struct BodySphereDef
    {
        std::string bone; // Skeleton bone the sphere follows.
        Point local;      // Centre in that bone's space.
        float radius = 0;
    };

    struct BodyVertex
    {
        Point p;
        float w[4];
        std::uint8_t b[4];
    };

    struct BodyBind
    {
        float r[9]; // Rows: body space -> bone space.
        Point t;
        float s = 1;
    };

    // A skinned body as the collision needs it: from the .nif on disk, or from the live mesh in game
    // (which carries the LooksMenu morphs).
    struct BodyMesh
    {
        std::vector<BodyVertex> vertices;
        std::vector<std::string> boneNames;
        std::vector<BodyBind> binds;
    };

    // Where another bone sits in an anchor bone's space, in the body's bind pose. In game this tells
    // which way round the anchor's rotation has to be read (see Plugin.cpp).
    struct BodyProbe
    {
        std::string anchor, bone;
        Point local;
    };

    struct BodyFit
    {
        float step = 2.5f;        // Length of body covered by one sphere along the bone (game units).
        float percentile = 55.0f; // Radius of each slice: this percentile of the vertex distances.
        int minPoints = 25;       // Slices with fewer vertices are skipped.
    };

    namespace NifRead
    {
        struct Reader
        {
            const std::vector<std::uint8_t>& data;
            std::size_t at = 0;
            bool ok = true;

            template <class T>
            T Get()
            {
                T value{};
                if (at + sizeof(T) > data.size()) {
                    ok = false;
                    return value;
                }
                std::memcpy(&value, data.data() + at, sizeof(T));
                at += sizeof(T);
                return value;
            }
            void Skip(std::size_t bytes)
            {
                if (at + bytes > data.size()) {
                    ok = false;
                    at = data.size();
                } else {
                    at += bytes;
                }
            }
            std::string Text(std::size_t length)
            {
                if (at + length > data.size()) {
                    ok = false;
                    return {};
                }
                std::string text(reinterpret_cast<const char*>(data.data() + at), length);
                at += length;
                return text;
            }
        };

        inline float Half(std::uint16_t h)
        {
            const std::uint32_t sign = (h >> 15) & 1, exponent = (h >> 10) & 0x1F, mantissa = h & 0x3FF;
            float value;
            if (exponent == 0) {
                value = std::ldexp(static_cast<float>(mantissa), -24);
            } else if (exponent == 31) {
                value = mantissa ? NAN : INFINITY;
            } else {
                value = std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25);
            }
            return sign ? -value : value;
        }

        inline std::int32_t I32(const std::uint8_t* p) { std::int32_t v; std::memcpy(&v, p, 4); return v; }
        inline std::uint32_t U32(const std::uint8_t* p) { std::uint32_t v; std::memcpy(&v, p, 4); return v; }
        inline float F32(const std::uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
        inline std::uint16_t U16(const std::uint8_t* p) { std::uint16_t v; std::memcpy(&v, p, 2); return v; }
    }

    // Decodes a Fallout 4 vertex block (same layout on disk and in memory). False if it is not skinned.
    inline bool DecodeVertices(const std::uint8_t* block, std::size_t count, std::uint64_t desc, std::vector<BodyVertex>& out)
    {
        using namespace NifRead;
        const std::size_t vertexSize = (desc & 0xF) * 4;
        const std::uint32_t flags = static_cast<std::uint32_t>((desc >> 44) & 0xFFF);
        const bool full = flags & (1u << 10), skinned = flags & (1u << 6);
        const std::size_t skinAt = ((desc >> 28) & 0xF) * 4;
        if (!block || !skinned || vertexSize == 0 || skinAt + 12 > vertexSize) {
            return false;
        }
        out.resize(count);
        for (std::size_t v = 0; v < count; ++v) {
            const std::uint8_t* q = block + v * vertexSize;
            if (full) {
                out[v].p = {F32(q), F32(q + 4), F32(q + 8)};
            } else {
                out[v].p = {Half(U16(q)), Half(U16(q + 2)), Half(U16(q + 4))};
            }
            for (int k = 0; k < 4; ++k) {
                out[v].w[k] = Half(U16(q + skinAt + 2 * k));
                out[v].b[k] = q[skinAt + 8 + k];
            }
        }
        return true;
    }

    // Reads the skinned body (the shape with the most vertices) from a .nif file.
    inline bool ReadBodyNif(const std::string& path, BodyMesh& mesh, std::string& report)
    {
        using namespace NifRead;
        mesh = {};
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            report = "cannot open " + path;
            return false;
        }
        const std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        Reader r{data};
        // Header (Fallout 4: 20.2.0.7, Bethesda version 130).
        const auto line = std::find(data.begin(), data.end(), '\n');
        if (line == data.end()) {
            report = "not a .nif";
            return false;
        }
        r.at = static_cast<std::size_t>(line - data.begin()) + 1;
        r.Get<std::uint32_t>();
        r.Get<std::uint8_t>();
        r.Get<std::uint32_t>();
        const auto blockCount = r.Get<std::uint32_t>();
        const auto bsVersion = r.Get<std::uint32_t>();
        if (bsVersion < 130) {
            report = "not a Fallout 4 .nif";
            return false;
        }
        for (int k = 0; k < 4; ++k) {
            r.Skip(r.Get<std::uint8_t>());
        }
        const auto typeCount = r.Get<std::uint16_t>();
        std::vector<std::string> types(typeCount);
        for (auto& type : types) {
            type = r.Text(r.Get<std::uint32_t>());
        }
        std::vector<std::uint16_t> blockType(blockCount);
        for (auto& t : blockType) {
            t = r.Get<std::uint16_t>();
        }
        std::vector<std::uint32_t> blockSize(blockCount);
        for (auto& s : blockSize) {
            s = r.Get<std::uint32_t>();
        }
        const auto stringCount = r.Get<std::uint32_t>();
        r.Get<std::uint32_t>();
        std::vector<std::string> strings(stringCount);
        for (auto& s : strings) {
            s = r.Text(r.Get<std::uint32_t>());
        }
        r.Skip(4 * static_cast<std::size_t>(r.Get<std::uint32_t>()));
        if (!r.ok) {
            report = "broken header";
            return false;
        }
        std::vector<std::size_t> blockAt(blockCount);
        for (std::uint32_t i = 0; i < blockCount; ++i) {
            blockAt[i] = r.at;
            r.Skip(blockSize[i]);
        }
        if (!r.ok) {
            report = "blocks run past the end of the file";
            return false;
        }
        auto typeOf = [&](std::int32_t block) -> std::string {
            return block >= 0 && static_cast<std::uint32_t>(block) < blockCount ? types[blockType[block]] : std::string{};
        };
        auto nameOf = [&](std::int32_t block) -> std::string {
            if (block < 0 || static_cast<std::uint32_t>(block) >= blockCount || blockSize[block] < 4) {
                return {};
            }
            const std::int32_t index = I32(&data[blockAt[block]]);
            return index >= 0 && static_cast<std::uint32_t>(index) < strings.size() ? strings[index] : std::string{};
        };

        // The skinned shape with the most vertices is the body.
        std::vector<BodyVertex> vertices;
        std::int32_t skinBlock = -1;
        for (std::uint32_t i = 0; i < blockCount; ++i) {
            const auto& type = types[blockType[i]];
            if (type != "BSTriShape" && type != "BSSubIndexTriShape" && type != "BSDynamicTriShape") {
                continue;
            }
            const std::uint8_t* b = &data[blockAt[i]];
            std::size_t o = 4;
            o += 4 + 4 * static_cast<std::size_t>(U32(b + o));
            o += 8 + 52 + 4 + 16;
            const std::int32_t skin = I32(b + o);
            o += 12;
            std::uint64_t desc;
            std::memcpy(&desc, b + o, 8);
            o += 8;
            const std::uint16_t vertexCount = U16(b + o + 4);
            o += 10;
            const std::size_t vertexSize = (desc & 0xF) * 4;
            if (skin < 0 || vertexCount <= vertices.size() || o + vertexSize * vertexCount > blockSize[i]) {
                continue;
            }
            std::vector<BodyVertex> found;
            if (DecodeVertices(b + o, vertexCount, desc, found)) {
                vertices = std::move(found);
                skinBlock = skin;
            }
        }
        if (vertices.empty()) {
            report = "no skinned body shape in " + path;
            return false;
        }
        if (typeOf(skinBlock) != "BSSkin::Instance") {
            report = "the body shape has no BSSkin::Instance";
            return false;
        }
        const std::uint8_t* inst = &data[blockAt[skinBlock]];
        const std::int32_t boneDataBlock = I32(inst + 4);
        const std::uint32_t boneCount = U32(inst + 8);
        if (typeOf(boneDataBlock) != "BSSkin::BoneData" || 12 + 4ull * boneCount > blockSize[skinBlock]) {
            report = "the body shape has no bone data";
            return false;
        }
        std::vector<std::string> boneNames(boneCount);
        for (std::uint32_t k = 0; k < boneCount; ++k) {
            boneNames[k] = nameOf(I32(inst + 12 + 4 * k));
        }
        const std::uint8_t* bd = &data[blockAt[boneDataBlock]];
        if (U32(bd) != boneCount || 4 + 68ull * boneCount > blockSize[boneDataBlock]) {
            report = "bone data does not match the bones";
            return false;
        }
        struct Bind { float r[9]; Point t; float s; };
        std::vector<Bind> binds(boneCount);
        for (std::uint32_t k = 0; k < boneCount; ++k) {
            const std::uint8_t* q = bd + 4 + 68 * k;
            for (int j = 0; j < 9; ++j) {
                binds[k].r[j] = F32(q + 16 + 4 * j);
            }
            binds[k].t = {F32(q + 52), F32(q + 56), F32(q + 60)};
            binds[k].s = F32(q + 64);
        }
        mesh.vertices = std::move(vertices);
        mesh.boneNames = std::move(boneNames);
        mesh.binds.resize(boneCount);
        for (std::uint32_t k = 0; k < boneCount; ++k) {
            std::memcpy(mesh.binds[k].r, binds[k].r, sizeof(binds[k].r));
            mesh.binds[k].t = binds[k].t;
            mesh.binds[k].s = binds[k].s;
        }
        report = std::to_string(mesh.vertices.size()) + " vertices";
        return true;
    }

    // Fills `spheres` from a body; `report` says what was found or why nothing was.
    inline bool FitBodyCollision(const BodyMesh& mesh, std::vector<BodySphereDef>& spheres,
        std::vector<BodyProbe>& probes, std::string& report, const BodyFit& fit = {})
    {
        spheres.clear();
        probes.clear();
        const auto& vertices = mesh.vertices;
        const auto& boneNames = mesh.boneNames;
        const auto& binds = mesh.binds;
        const auto boneCount = static_cast<std::uint32_t>(boneNames.size());
        if (vertices.empty() || binds.size() != boneNames.size()) {
            report = "empty body";
            return false;
        }
        // Body space -> bone space, as the skin data stores it.
        auto toBone = [&](std::uint32_t k, Point p) {
            const auto& m = binds[k].r;
            const Point rotated{m[0] * p.x + m[1] * p.y + m[2] * p.z, m[3] * p.x + m[4] * p.y + m[5] * p.z,
                m[6] * p.x + m[7] * p.y + m[8] * p.z};
            return rotated * binds[k].s + binds[k].t;
        };

        // Bone origin in body space: the inverse of its skin data applied to (0, 0, 0).
        auto boneOrigin = [&](std::uint32_t k) {
            const auto& m = binds[k].r;
            const Point t = binds[k].t * (-1.0f / binds[k].s);
            return Point{m[0] * t.x + m[3] * t.y + m[6] * t.z, m[1] * t.x + m[4] * t.y + m[7] * t.z,
                m[2] * t.x + m[5] * t.y + m[8] * t.z};
        };
        auto indexOf = [&](const char* name) -> int {
            const auto at = std::find(boneNames.begin(), boneNames.end(), name);
            return at == boneNames.end() ? -1 : static_cast<int>(at - boneNames.begin());
        };
        constexpr const char* probePairs[][2]{{"LLeg_Thigh_skin", "LLeg_Calf_skin"}, {"RLeg_Thigh_skin", "RLeg_Calf_skin"},
            {"LLeg_Calf_skin", "LLeg_Foot"}, {"RLeg_Calf_skin", "RLeg_Foot"}};
        for (const auto& pair : probePairs) {
            const int a = indexOf(pair[0]), b = indexOf(pair[1]);
            if (a >= 0 && b >= 0) {
                probes.push_back({pair[0], pair[1], toBone(static_cast<std::uint32_t>(a), boneOrigin(static_cast<std::uint32_t>(b)))});
            }
        }

        struct Part { const char* prefix; const char* anchor; };
        constexpr Part parts[]{{"LLeg_Thigh", "LLeg_Thigh_skin"}, {"RLeg_Thigh", "RLeg_Thigh_skin"},
            {"LLeg_Calf", "LLeg_Calf_skin"}, {"RLeg_Calf", "RLeg_Calf_skin"}};
        int partsFound = 0;
        for (const auto& part : parts) {
            const auto anchorAt = std::find(boneNames.begin(), boneNames.end(), part.anchor);
            if (anchorAt == boneNames.end()) {
                continue;
            }
            const auto anchor = static_cast<std::uint32_t>(anchorAt - boneNames.begin());
            std::vector<Point> local;
            for (const auto& v : vertices) {
                int best = 0;
                for (int k = 1; k < 4; ++k) {
                    if (v.w[k] > v.w[best]) {
                        best = k;
                    }
                }
                if (v.b[best] < boneCount && boneNames[v.b[best]].rfind(part.prefix, 0) == 0) {
                    local.push_back(toBone(anchor, v.p));
                }
            }
            if (static_cast<int>(local.size()) < fit.minPoints) {
                continue;
            }
            ++partsFound;
            float low = local[0].x, high = local[0].x;
            for (const auto& p : local) {
                low = std::min(low, p.x);
                high = std::max(high, p.x);
            }
            const int slices = std::max(1, static_cast<int>(std::ceil((high - low) / fit.step)));
            for (int s = 0; s < slices; ++s) {
                const float from = low + s * fit.step, to = from + fit.step;
                Point centre{};
                int count = 0;
                for (const auto& p : local) {
                    if (p.x >= from && p.x < to) {
                        centre = centre + p;
                        ++count;
                    }
                }
                if (count < fit.minPoints) {
                    continue;
                }
                centre = centre * (1.0f / count);
                centre.x = from + 0.5f * fit.step;
                std::vector<float> distance;
                distance.reserve(count);
                for (const auto& p : local) {
                    if (p.x >= from && p.x < to) {
                        distance.push_back(std::hypot(p.y - centre.y, p.z - centre.z));
                    }
                }
                const std::size_t nth = std::min(distance.size() - 1,
                    static_cast<std::size_t>(fit.percentile / 100.0f * (distance.size() - 1) + 0.5f));
                std::nth_element(distance.begin(), distance.begin() + nth, distance.end());
                spheres.push_back({part.anchor, centre, distance[nth]});
            }
        }
        if (spheres.empty()) {
            report = "no thigh or calf vertices";
            return false;
        }
        report = std::to_string(spheres.size()) + " spheres on " + std::to_string(partsFound) + " leg parts from " +
            std::to_string(vertices.size()) + " vertices";
        return true;
    }

    inline bool FitBodyCollision(const std::string& path, std::vector<BodySphereDef>& spheres,
        std::vector<BodyProbe>& probes, std::string& report, const BodyFit& fit = {})
    {
        BodyMesh mesh;
        if (!ReadBodyNif(path, mesh, report)) {
            spheres.clear();
            probes.clear();
            return false;
        }
        return FitBodyCollision(mesh, spheres, probes, report, fit);
    }

    // Bone data read from memory may come with its rotation the other way round. In every Fallout 4
    // skeleton the next bone of a limb lies along the bone's own x axis; whichever reading puts the
    // calf (and the foot) on that axis is the right one. Returns true when it had to turn them.
    inline bool FixBindLayout(BodyMesh& mesh)
    {
        auto offAxis = [&](const BodyMesh& m) {
            std::vector<BodySphereDef> unusedSpheres;
            std::vector<BodyProbe> probes;
            std::string unused;
            BodyFit probeOnly;
            probeOnly.minPoints = 1 << 30; // No spheres: only the probes are wanted.
            FitBodyCollision(m, unusedSpheres, probes, unused, probeOnly);
            float error = 0;
            for (const auto& probe : probes) {
                error += std::hypot(probe.local.y, probe.local.z) / std::max(std::abs(probe.local.x), 0.01f);
            }
            return probes.empty() ? 1e9f : error / probes.size();
        };
        BodyMesh turned = mesh;
        for (auto& bind : turned.binds) {
            std::swap(bind.r[1], bind.r[3]);
            std::swap(bind.r[2], bind.r[6]);
            std::swap(bind.r[5], bind.r[7]);
        }
        if (offAxis(turned) < offAxis(mesh)) {
            mesh = std::move(turned);
            return true;
        }
        return false;
    }

    // Distance from `target` (in the space of bone `bone`) to the nearest vertex of a skinned mesh, all
    // in the skeleton's reference pose. Used to tell whether a worn garment covers the drip outlet.
    inline float NearestVertexInBone(const BodyMesh& mesh, std::uint32_t bone, Point target)
    {
        if (bone >= mesh.binds.size()) {
            return 1e30f;
        }
        const auto& b = mesh.binds[bone];
        float best = 1e30f;
        for (const auto& v : mesh.vertices) {
            const Point p{b.r[0] * v.p.x + b.r[1] * v.p.y + b.r[2] * v.p.z, b.r[3] * v.p.x + b.r[4] * v.p.y + b.r[5] * v.p.z,
                b.r[6] * v.p.x + b.r[7] * v.p.y + b.r[8] * v.p.z};
            best = std::min(best, Length(p * b.s + b.t - target));
        }
        return best;
    }
}
