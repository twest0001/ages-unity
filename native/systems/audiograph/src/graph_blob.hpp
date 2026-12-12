// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Validation of the untrusted "AAGR" graph blob (DESIGN section 4.1).
#ifndef AGES_AG_GRAPH_BLOB_HPP
#define AGES_AG_GRAPH_BLOB_HPP

#include "src/catalog.hpp"

namespace ages {
namespace ag {

// The sections of a validated blob. All point into the blob.
struct GraphView {
    const ages_ag_graph_header* header;
    const ages_ag_node_def* nodes;
    const ages_ag_binding_def* bindings;
    const ages_ag_input_def* inputs;
    const ages_ag_output_def* outputs;
    const ages_ag_literal_def* literals;
    const uint8_t* literal_data;
    const ages_ag_order_def* orders;
    const ages_ag_variable_def* variables;
    const char* strings;
};

// Check everything that can be checked node by node (not cycles or variable use,
// which need the plan). `data` must be 8-byte aligned. AGES_ERR_CORRUPT_DATA or
// AGES_ERR_VERSION (unknown op or version) on failure, with the reason logged.
ages_result graph_validate(const Host& host, const CatalogIndex& catalog, const uint8_t* data, uint64_t size,
                           GraphView* out);

uint64_t graph_content_hash(const void* data, uint64_t size); // FNV-1a 64

} // namespace ag
} // namespace ages

#endif
