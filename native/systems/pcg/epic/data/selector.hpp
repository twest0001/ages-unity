// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/PCG/Source/PCG/Public/Metadata/PCGAttributePropertySelector.h,
//   Public/Metadata/Accessors/* (property accessors and extractors)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Attribute selectors (DESIGN section 4.4) and the accessors they resolve to.
#ifndef AGES_PCG_EPIC_SELECTOR_HPP
#define AGES_PCG_EPIC_SELECTOR_HPP

#include "epic/data/attributes.hpp"
#include "epic/data/point_array.hpp"

namespace ages {
namespace pcg {

enum : int32_t { SEL_INVALID = 0, SEL_ATTRIBUTE, SEL_PROPERTY, SEL_LAST, SEL_SOURCE };

enum : int32_t {
    PROP_POSITION = 0, PROP_ROTATION, PROP_SCALE, PROP_TRANSFORM, PROP_DENSITY, PROP_BOUNDS_MIN, PROP_BOUNDS_MAX,
    PROP_EXTENTS, PROP_LOCAL_CENTER, PROP_COLOR, PROP_STEEPNESS, PROP_SEED, PROP_INDEX, PROP_LOCAL_SIZE,
    PROP_SCALED_LOCAL_SIZE, PROP_COUNT
};

enum : uint8_t {
    EX_X = 0, EX_Y, EX_Z, EX_W, EX_R, EX_G, EX_B, EX_A, EX_LENGTH, EX_SQUARED_LENGTH, EX_NORMALIZED, EX_SUM, EX_MIN,
    EX_MAX, EX_FORWARD, EX_RIGHT, EX_UP, EX_PITCH, EX_YAW, EX_ROLL, EX_POSITION, EX_ROTATION, EX_SCALE, EX_COUNT
};

constexpr uint32_t kMaxExtractors = 4;

struct Selector {
    int32_t domain;    // AGES_PCG_DOMAIN_*
    int32_t base;      // SEL_*
    int32_t property;  // PROP_* when base is SEL_PROPERTY
    uint32_t name_id;  // attribute name when base is SEL_ATTRIBUTE
    uint32_t extractor_count;
    uint8_t extractors[kMaxExtractors];

    bool valid() const { return base != SEL_INVALID; }
};

Selector selector_none();
Selector selector_property(int32_t property);
Selector selector_attribute(uint32_t name_id, int32_t domain = AGES_PCG_DOMAIN_ELEMENTS);
// False for text that doesn't follow the grammar.
// `name`/`name_length`, when given, receive the attribute name's span in `text`.
bool selector_parse(const char* text, Selector* out, const char** name = nullptr, uint32_t* name_length = nullptr);
// Resolves SEL_LAST (to `last`, else $Density) and SEL_SOURCE (to `source`).
// Extractors of `sel` are applied after those of the replacement.
Selector selector_resolve(const Selector& sel, const Selector& last, const Selector* source);

// The columns a selector can reach on one data item. Null pointers are absent.
struct AccessTarget {
    PointArray* points;
    AttrTable* elements;
    AttrTable* data;
    const Frame* frame;

    uint32_t element_count() const { return points ? points->size() : (elements ? elements->rows() : 0); }
};

// False if the selector doesn't exist on the target or the extractor doesn't apply.
bool selector_read(const AccessTarget& target, const Selector& sel, uint32_t row, Value* out);
// The value type a read returns, or 0.
int32_t selector_type(const AccessTarget& target, const Selector& sel);
// Writes through the selector; a new attribute takes the value's type. False if
// the target can't be written.
bool selector_write(const AccessTarget& target, const Selector& sel, uint32_t row, const Value& value);
// Prepares an output attribute (create or retype) before a loop of writes.
bool selector_prepare(const AccessTarget& target, const Selector& sel, int32_t type);

}  // namespace pcg
}  // namespace ages

#endif
