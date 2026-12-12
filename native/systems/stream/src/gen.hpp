/* Copyright (c) Tanner West. SPDX-License-Identifier: MIT
 *
 * gen.hpp - internal contract between the runtime glue (track WS-A, plugin.cpp)
 * and scene generation (track WS-B, gen*.cpp) of the `stream` system library.
 *
 * Awesome Game Engine Systems (AGES). Our own code, not Epic-derived.
 * Port-lead owned: change only via the world-streaming port lead.
 * C++17, never crosses the ABI (the C entry point is ages_stream_api.generate).
 */
#ifndef AGES_STREAM_GEN_HPP
#define AGES_STREAM_GEN_HPP

#include "ages/ages_stream.h"

namespace ages {
namespace stream {

/* Implements ages_stream_api.generate (docs/systems/worldstream/DESIGN.md §9).
 * `host` supplies memory (tag AGES_MEM_TEMP for scratch), logging and the optional
 * parallel_for; results must not depend on the worker count. Two-call sizing:
 * returns AGES_ERR_BUFFER_TOO_SMALL with every *_count set when a view is too small. */
ages_result generate(const ages_host_api* host,
                     const ages_stream_gen_input* in,
                     ages_stream_gen_output* out);

} /* namespace stream */
} /* namespace ages */

#endif /* AGES_STREAM_GEN_HPP */
