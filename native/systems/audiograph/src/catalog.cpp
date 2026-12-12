// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "src/catalog.hpp"

#include <string.h>

#include "src/slots.hpp"

namespace ages {
namespace ag {
namespace {

constexpr uint32_t kTables = 3;
void builtin_tables(const OpTable* (&t)[kTables])
{
    t[0] = &g_ops_core;
    t[1] = &g_ops_fx;
    t[2] = &g_ops_gen;
}

const OpDesc* table_op(const OpTable* const* tables, uint32_t table_count, uint32_t index)
{
    for (uint32_t t = 0; t < table_count; ++t) {
        if (index < tables[t]->op_count) return tables[t]->ops[index];
        index -= tables[t]->op_count;
    }
    return nullptr;
}

const EnumDesc* table_enum(const OpTable* const* tables, uint32_t table_count, uint32_t enum_id)
{
    for (uint32_t t = 0; t < table_count; ++t)
        for (uint32_t i = 0; i < tables[t]->enum_count; ++i)
            if (ages_name_id(tables[t]->enums[i]->name) == enum_id) return tables[t]->enums[i];
    return nullptr;
}

bool same_enum(const EnumDesc& a, const EnumDesc& b)
{
    if (a.entry_count != b.entry_count) return false;
    for (uint32_t i = 0; i < a.entry_count; ++i)
        if (a.entries[i].value != b.entries[i].value || strcmp(a.entries[i].name, b.entries[i].name) != 0) return false;
    return true;
}

} // namespace

uint32_t catalog_count()
{
    const OpTable* t[kTables];
    builtin_tables(t);
    return t[0]->op_count + t[1]->op_count + t[2]->op_count;
}

const OpDesc* catalog_at(uint32_t index)
{
    const OpTable* t[kTables];
    builtin_tables(t);
    return table_op(t, kTables, index);
}

const OpDesc* catalog_find_name(const char* name)
{
    const uint32_t n = catalog_count();
    for (uint32_t i = 0; i < n; ++i) {
        const OpDesc* op = catalog_at(i);
        if (strcmp(op->name, name) == 0) return op;
    }
    return nullptr;
}

const EnumDesc* catalog_find_enum(uint32_t enum_id)
{
    const OpTable* t[kTables];
    builtin_tables(t);
    return table_enum(t, kTables, enum_id);
}

bool CatalogIndex::init(Host host)
{
    host_ = host;
    count_ = catalog_count();
    if (!count_) return true;
    entries_ = host.alloc<Entry>(count_, AGES_MEM_STATE);
    if (!entries_) return false;
    for (uint32_t i = 0; i < count_; ++i) {
        const Entry e = {ages_name_id(catalog_at(i)->name), i};
        uint32_t at = i;
        for (; at > 0 && entries_[at - 1].kind_id > e.kind_id; --at) entries_[at] = entries_[at - 1];
        entries_[at] = e;
    }
    return true;
}

void CatalogIndex::shutdown()
{
    host_.free(entries_);
    entries_ = nullptr;
    count_ = 0;
}

const OpDesc* CatalogIndex::find(uint32_t kind_id) const
{
    uint32_t lo = 0, hi = count_;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (entries_[mid].kind_id < kind_id) lo = mid + 1;
        else hi = mid;
    }
    return lo < count_ && entries_[lo].kind_id == kind_id ? catalog_at(entries_[lo].op) : nullptr;
}

bool catalog_self_check_tables(const Host& host, const OpTable* const* tables, uint32_t table_count)
{
    bool ok = true;
    const auto bad = [&](const char* name, const char* what) {
        host.logf(AGES_LOG_ERROR, "audiograph", "catalogue: %s: %s", name ? name : "?", what);
        ok = false;
    };

    for (uint32_t t = 0; t < table_count; ++t)
        for (uint32_t i = 0; i < tables[t]->enum_count; ++i) {
            const EnumDesc* e = tables[t]->enums[i];
            if (!e || !e->name || !e->entries || !e->entry_count) {
                bad(e ? e->name : nullptr, "malformed enum");
                continue;
            }
            // The same enum may appear in two tables if it is identical.
            const EnumDesc* first = table_enum(tables, table_count, ages_name_id(e->name));
            if (first != e && (strcmp(first->name, e->name) != 0 || !same_enum(*first, *e)))
                bad(e->name, "enum name or id declared twice with different content");
        }

    uint32_t total = 0;
    for (uint32_t t = 0; t < table_count; ++t) total += tables[t]->op_count;
    for (uint32_t i = 0; i < total; ++i) {
        const OpDesc* op = table_op(tables, table_count, i);
        if (!op || !op->name || !op->base_name || !op->variant || !op->display_name || !op->category ||
            !op->description) {
            bad(op ? op->name : nullptr, "missing op or text");
            continue;
        }
        const uint32_t kind = ages_name_id(op->name);
        for (uint32_t k = 0; k < i; ++k) {
            const OpDesc* other = table_op(tables, table_count, k);
            if (other && other->name && ages_name_id(other->name) == kind) bad(op->name, "duplicate name or kind id");
        }
        if (!op->op_version) bad(op->name, "op_version is 0");
        if (!op->state_size || !op->init || !op->execute) bad(op->name, "state_size, init or execute is null");
        if (!op->state_align || (op->state_align & (op->state_align - 1)) || op->state_align > 64)
            bad(op->name, "state_align must be a power of two <= 64");
        if ((op->input_count && !op->inputs) || (op->output_count && !op->outputs) ||
            op->input_count > AGES_AG_MAX_GRAPH_VERTICES || op->output_count > AGES_AG_MAX_GRAPH_VERTICES) {
            bad(op->name, "vertex count does not match the vertex table");
            continue;
        }
        for (uint32_t side = 0; side < 2; ++side) {
            const OpVertex* v = side ? op->outputs : op->inputs;
            const uint32_t n = side ? op->output_count : op->input_count;
            for (uint32_t a = 0; a < n; ++a) {
                if (!v[a].name || !v[a].display_name || !v[a].description) {
                    bad(op->name, "vertex without name, display name or description");
                    continue;
                }
                for (uint32_t b = 0; b < a; ++b)
                    if (v[b].name && strcmp(v[a].name, v[b].name) == 0) bad(op->name, "duplicate vertex name");
                if (!type_valid(v[a].type)) bad(op->name, "vertex type is invalid");
                if (type_element(v[a].type) == AGES_AG_TYPE_ENUM && !table_enum(tables, table_count, v[a].enum_id))
                    bad(op->name, "enum id does not resolve");
            }
        }
    }
    return ok;
}

bool catalog_self_check(const Host& host)
{
    const OpTable* t[kTables];
    builtin_tables(t);
    return catalog_self_check_tables(host, t, kTables);
}

} // namespace ag
} // namespace ages
