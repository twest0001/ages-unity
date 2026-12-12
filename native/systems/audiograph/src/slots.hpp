// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Slot layouts (ag_op.hpp "slot value types"): sizes, alignment and initial values.
// The runtime and tests/op_harness.hpp share this, so an op sees the same memory in
// both.
#ifndef AGES_AG_SLOTS_HPP
#define AGES_AG_SLOTS_HPP

#include <stdint.h>
#include <string.h>

#include "ag/trigger.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {

inline bool type_is_array(int32_t type) { return (type & AGES_AG_TYPE_ARRAY) != 0; }
inline int32_t type_element(int32_t type) { return type & ~AGES_AG_TYPE_ARRAY; }

// Bytes of one array element; 0 if `element` cannot be in an array.
inline uint32_t array_element_size(int32_t element)
{
    switch (element) {
    case AGES_AG_TYPE_FLOAT:
    case AGES_AG_TYPE_INT32:
    case AGES_AG_TYPE_BOOL:
    case AGES_AG_TYPE_ENUM: return 4;
    case AGES_AG_TYPE_TIME:
    case AGES_AG_TYPE_BUFFER: return 8;
    default: return 0;
    }
}

// True for every type a slot may have.
inline bool type_valid(int32_t type)
{
    if (type_is_array(type)) return array_element_size(type_element(type)) != 0;
    return type >= AGES_AG_TYPE_AUDIO && type <= AGES_AG_TYPE_STRING;
}

inline uint64_t slot_size(int32_t type, uint32_t capacity, int32_t block_frames)
{
    if (type_is_array(type))
        return sizeof(ArrayHeader) + (uint64_t)capacity * array_element_size(type_element(type));
    switch (type) {
    case AGES_AG_TYPE_AUDIO: return (uint64_t)block_frames * sizeof(float);
    case AGES_AG_TYPE_TRIGGER: return sizeof(Trigger);
    case AGES_AG_TYPE_TIME:
    case AGES_AG_TYPE_BUFFER:
    case AGES_AG_TYPE_STRING: return 8;
    default: return 4;
    }
}

constexpr uint32_t kSlotAlign = 16; // every slot starts on this boundary

// Write a slot's initial value over zeroed memory. `bits` is the scalar value (for
// STRING: the string table offset, with `string_length` the length); arrays copy
// `count` elements from `elements`.
inline void slot_init(void* slot, int32_t type, uint32_t capacity, int32_t block_frames, uint64_t bits,
                      const void* elements = nullptr, uint32_t count = 0, uint32_t string_length = 0)
{
    if (type_is_array(type)) {
        ArrayHeader* h = static_cast<ArrayHeader*>(slot);
        h->capacity = capacity;
        h->count = count < capacity ? count : capacity;
        if (h->count)
            memcpy(h->data<uint8_t>(), elements, (size_t)h->count * array_element_size(type_element(type)));
        return;
    }
    switch (type) {
    case AGES_AG_TYPE_AUDIO: memset(slot, 0, (size_t)block_frames * sizeof(float)); break;
    case AGES_AG_TYPE_TRIGGER: static_cast<Trigger*>(slot)->init(block_frames, bits != 0); break;
    case AGES_AG_TYPE_TIME:
    case AGES_AG_TYPE_BUFFER: memcpy(slot, &bits, 8); break;
    case AGES_AG_TYPE_STRING: {
        const StringSlot s = {(uint32_t)bits, string_length};
        memcpy(slot, &s, sizeof s);
        break;
    }
    case AGES_AG_TYPE_BOOL: {
        const int32_t v = bits != 0 ? 1 : 0;
        memcpy(slot, &v, 4);
        break;
    }
    default: {
        const uint32_t v = (uint32_t)bits;
        memcpy(slot, &v, 4);
        break;
    }
    }
}

// Capacity of an op's array output: the sum of the capacities of its array inputs of
// the same type (concatenate needs both, get/set/subset/shuffle no more than one), or
// AGES_AG_MAX_ARRAY if it has none; never more than AGES_AG_MAX_ARRAY.
// `input_capacity[i]` is the capacity of input i's slot (0 for non-arrays).
inline uint32_t output_array_capacity(const OpDesc& op, int32_t output_type, const uint32_t* input_capacity)
{
    uint64_t sum = 0;
    bool any = false;
    for (uint32_t i = 0; i < op.input_count; ++i) {
        if (op.inputs[i].type != output_type) continue;
        any = true;
        sum += input_capacity[i];
    }
    if (!any || sum > AGES_AG_MAX_ARRAY) return AGES_AG_MAX_ARRAY;
    return (uint32_t)sum;
}

} // namespace ag
} // namespace ages

#endif
