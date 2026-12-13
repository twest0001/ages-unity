// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/dna/DNA.h, Private/dna/stream/BinaryStreamReaderImpl.cpp, Public/terse/archives/binary/InputArchive.h (file layout only)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The binary .dna container, read-only: a bounds-checked big-endian cursor and
// the table of layers. Two layouts exist:
//   2.1      "DNA", u16 generation, u16 version, 8 absolute u32 section offsets
//            (descriptor, definition, behavior, controls, joints, blend shape
//            channels, animated maps, geometry), ..., "AND".
//   2.2-2.8  "DNA", u16 generation, u16 version, then an index: u32 count and
//            entries (u32 id, u32 layer version, u32 absolute offset, u32 size).
// Every container is a u32 count followed by its elements; strings are a u32
// length and that many bytes. Offsets are absolute. Nothing here allocates.
#ifndef AGES_FACERIG_EPIC_DNA_FORMAT_HPP
#define AGES_FACERIG_EPIC_DNA_FORMAT_HPP

#include <string.h>

#include "ages/epic/ages_facerig_epic.h"

namespace ages {
namespace facerig {
namespace dna {

constexpr uint32_t sid(char a, char b, char c, char d)
{
    return (uint32_t(uint8_t(a)) << 24) | (uint32_t(uint8_t(b)) << 16) | (uint32_t(uint8_t(c)) << 8) | uint32_t(uint8_t(d));
}

constexpr uint32_t kVersion21 = (2u << 16) | 1u;
constexpr uint32_t kVersionLatest = (2u << 16) | 8u;  // the newest the 5.9 reader knows

// Translation units, rotation units and rotation representations as stored.
constexpr uint16_t kUnitCm = 0;
constexpr uint16_t kUnitDegrees = 0;
constexpr uint16_t kRotationQuaternion = 1;

struct Cursor {
    const uint8_t* p = nullptr;
    uint64_t size = 0;
    uint64_t at = 0;
    bool ok = true;

    Cursor(const void* bytes, uint64_t n) : p(static_cast<const uint8_t*>(bytes)), size(n) {}

    bool seek(uint64_t to)
    {
        if (to > size) ok = false;
        else at = to;
        return ok;
    }
    bool has(uint64_t n)
    {
        if (!ok || n > size - at) ok = false;
        return ok;
    }
    void skip(uint64_t n)
    {
        if (has(n)) at += n;
    }
    uint8_t u8() { return has(1) ? p[at++] : 0; }
    uint16_t u16()
    {
        if (!has(2)) return 0;
        const uint16_t v = uint16_t((uint32_t(p[at]) << 8) | p[at + 1]);
        at += 2;
        return v;
    }
    uint32_t u32()
    {
        if (!has(4)) return 0;
        const uint32_t v = (uint32_t(p[at]) << 24) | (uint32_t(p[at + 1]) << 16) | (uint32_t(p[at + 2]) << 8) | p[at + 3];
        at += 4;
        return v;
    }
    float f32()
    {
        const uint32_t u = u32();
        float f;
        memcpy(&f, &u, 4);
        return f;
    }
    // A container's element count; elements of `bytes` each must fit in what is left.
    uint32_t count(uint64_t bytes)
    {
        const uint32_t n = u32();
        if (ok && uint64_t(n) * (bytes ? bytes : 1u) > size - at) ok = false;
        return ok ? n : 0u;
    }
    void skip_array(uint64_t bytes) { skip(uint64_t(count(bytes)) * bytes); }
    void skip_string() { skip_array(1); }
    void skip_strings()
    {
        const uint32_t n = count(4);
        for (uint32_t i = 0; i < n && ok; ++i) skip_string();
    }
    // LOD mapping: u16 per LOD, then a matrix of u16 rows.
    void skip_lod_mapping()
    {
        skip_array(2);
        const uint32_t rows = count(4);
        for (uint32_t r = 0; r < rows && ok; ++r) skip_array(2);
    }
};

struct Layout {
    uint32_t version = 0;  // generation << 16 | version
    // Absolute offsets; 0 = absent.
    uint64_t desc = 0, defn = 0, bhvr = 0, geom = 0;
    uint64_t controls = 0, joints = 0, blend = 0, maps = 0;  // 2.1 only
    uint64_t mlbh = 0, rbfb = 0, rbfe = 0, jbmd = 0, twsw = 0, dsce = 0;
    uint64_t geom_end = 0;  // indexed files: end of the geometry layer
};

// Reads the header and the section table or index. AGES_ERR_VERSION for another
// generation or a version this reader does not know.
inline ages_result locate(Cursor& c, Layout& out)
{
    out = Layout();
    c.seek(0);
    if (!c.has(7) || c.p[0] != 'D' || c.p[1] != 'N' || c.p[2] != 'A') return AGES_ERR_CORRUPT_DATA;
    c.skip(3);
    const uint32_t generation = c.u16();
    const uint32_t version = c.u16();
    out.version = (generation << 16) | version;
    if (generation != 2 || version < 1 || out.version > kVersionLatest) return AGES_ERR_VERSION;
    if (out.version == kVersion21) {
        uint64_t* const slots[8] = {&out.desc, &out.defn, &out.bhvr, &out.controls,
                                    &out.joints, &out.blend, &out.maps, &out.geom};
        for (uint64_t* s : slots) {
            *s = c.u32();
            if (c.ok && *s >= c.size) c.ok = false;
        }
        if (!c.ok || !out.desc || !out.defn || !out.bhvr || !out.controls || !out.joints || !out.blend || !out.maps)
            return AGES_ERR_CORRUPT_DATA;
        // The file ends with "AND": a cut file is not read.
        const uint8_t* end = c.p + c.size - 3;
        if (c.size < 42 || end[0] != 'A' || end[1] != 'N' || end[2] != 'D') return AGES_ERR_CORRUPT_DATA;
        return AGES_OK;
    }
    const uint32_t entries = c.count(16);
    for (uint32_t i = 0; i < entries && c.ok; ++i) {
        const uint32_t id = c.u32(), layer_version = c.u32(), offset = c.u32(), size = c.u32();
        if (!c.ok) break;
        if (uint64_t(offset) + size > c.size || offset < 7) return AGES_ERR_CORRUPT_DATA;
        // The 5.9 reader knows these layer versions; another version of a known id
        // is an unknown layer, which it skips too.
        const uint32_t v11 = (1u << 16) | 1u, v10 = 1u << 16;
        uint64_t* slot = nullptr;
        switch (id) {
        case sid('d', 'e', 's', 'c'): slot = layer_version == v11 ? &out.desc : nullptr; break;
        case sid('d', 'e', 'f', 'n'): slot = layer_version == v11 ? &out.defn : nullptr; break;
        case sid('b', 'h', 'v', 'r'): slot = layer_version == v11 ? &out.bhvr : nullptr; break;
        case sid('g', 'e', 'o', 'm'):
            slot = layer_version == v11 ? &out.geom : nullptr;
            if (slot) out.geom_end = uint64_t(offset) + size;
            break;
        case sid('m', 'l', 'b', 'h'): slot = layer_version == v10 ? &out.mlbh : nullptr; break;
        case sid('r', 'b', 'f', 'b'): slot = layer_version == v10 ? &out.rbfb : nullptr; break;
        case sid('r', 'b', 'f', 'e'): slot = layer_version == v10 ? &out.rbfe : nullptr; break;
        case sid('j', 'b', 'm', 'd'): slot = layer_version == v10 ? &out.jbmd : nullptr; break;
        case sid('t', 'w', 's', 'w'): slot = layer_version == v10 ? &out.twsw : nullptr; break;
        case sid('d', 's', 'c', 'e'): slot = layer_version == v10 ? &out.dsce : nullptr; break;
        default: break;
        }
        if (slot) *slot = offset;
    }
    if (!c.ok || !out.desc || !out.defn || !out.bhvr) return AGES_ERR_CORRUPT_DATA;
    return AGES_OK;
}

// The descriptor's fields a reader of behaviour or geometry needs.
struct Descriptor {
    uint16_t translation_unit = 0, rotation_unit = 0;
    uint16_t axis[3] = {0, 0, 0};
    uint16_t lod_count = 0;
    int32_t sequence = AGES_FACERIG_EPIC_SEQ_XYZ;
    int32_t sign[3] = {1, 1, 1};
    uint8_t winding_cw = 0;  // 1 = clockwise faces (2.8 and later)
    uint64_t name_at = 0;    // offset of the name's characters
    uint32_t name_length = 0;
};

inline bool read_descriptor(Cursor& c, const Layout& l, Descriptor& d)
{
    d = Descriptor();
    c.seek(l.desc);
    const uint32_t name_length = c.count(1);
    d.name_at = c.at;
    d.name_length = name_length;
    c.skip(name_length);
    c.skip(6);  // archetype, gender, age
    const uint32_t metadata = c.count(8);
    for (uint32_t i = 0; i < metadata && c.ok; ++i) {
        c.skip_string();
        c.skip_string();
    }
    d.translation_unit = c.u16();
    d.rotation_unit = c.u16();
    for (int a = 0; a < 3; ++a) d.axis[a] = c.u16();
    d.lod_count = c.u16();
    if (!c.ok || d.translation_unit > 1 || d.rotation_unit > 1) return false;
    for (int a = 0; a < 3; ++a)
        if (d.axis[a] > AGES_FACERIG_DIR_BACK) return false;
    if (l.dsce) {
        c.seek(l.dsce);
        const uint32_t sequence = c.u32();
        for (int a = 0; a < 3; ++a) {
            const int32_t s = int32_t(c.u32());
            if (s != 1 && s != -1) return false;
            d.sign[a] = s;
        }
        if (l.version >= kVersionLatest) d.winding_cw = c.u8() == 1 ? 1 : 0;
        if (!c.ok || sequence > uint32_t(AGES_FACERIG_EPIC_SEQ_ZYX)) return false;
        d.sequence = int32_t(sequence);
    }
    return c.ok && d.lod_count >= 1;
}

}  // namespace dna
}  // namespace facerig
}  // namespace ages

#endif
