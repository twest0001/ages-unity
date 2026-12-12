// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The op catalogue: g_ops_core, g_ops_fx, g_ops_gen in that order (DESIGN section 6).
// Kind id = ages_name_id(op name).
#ifndef AGES_AG_CATALOG_HPP
#define AGES_AG_CATALOG_HPP

#include "ages/core/host.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {

uint32_t catalog_count();
const OpDesc* catalog_at(uint32_t index);          // null out of range
const OpDesc* catalog_find_name(const char* name); // linear; for setup code and tests
const EnumDesc* catalog_find_enum(uint32_t enum_id);

// Kind-id lookup, built once at init.
class CatalogIndex {
public:
    bool init(Host host); // false: out of memory
    void shutdown();
    const OpDesc* find(uint32_t kind_id) const;

private:
    struct Entry {
        uint32_t kind_id;
        uint32_t op;
    };
    Host host_;
    Entry* entries_ = nullptr; // sorted by kind_id
    uint32_t count_ = 0;
};

// Rejects duplicate names or kind ids, malformed vertex tables, missing functions and
// enum ids that do not resolve, and logs each problem. True if the tables are sound.
bool catalog_self_check(const Host& host);
bool catalog_self_check_tables(const Host& host, const OpTable* const* tables, uint32_t table_count);

} // namespace ag
} // namespace ages

#endif
