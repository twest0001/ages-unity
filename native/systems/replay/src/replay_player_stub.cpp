// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// replay_player_stub.cpp - the player half until src/replay_player.cpp exists (AGES own code,
// MIT). CMake drops this file once it does.
#include "replay_internal.hpp"

namespace ages {
namespace replay {

template <class... A> static ages_result AGES_CALL unsupported(A...) { return AGES_ERR_UNSUPPORTED; }

void fill_player_api(ages_replay_api* api) {
    api->create_player = unsupported;
    api->destroy_player = unsupported;
    api->set_source_memory = unsupported;
    api->get_requests = unsupported;
    api->provide = unsupported;
    api->get_info = unsupported;
    api->get_class = unsupported;
    api->get_text = unsupported;
    api->get_keyframe_times = unsupported;
    api->get_markers = unsupported;
    api->read_marker_data = unsupported;
    api->advance = unsupported;
    api->seek = unsupported;
    api->jump_to_live = unsupported;
    api->get_state = unsupported;
    api->get_changes = unsupported;
    api->get_events = unsupported;
    api->sample_channel = unsupported;
    api->read_value = unsupported;
    api->find_slot = unsupported;
}

void destroy_all_players(Ctx*) {}
ages_result save_players(Ctx*, const ages_writer*, uint32_t*) { return AGES_OK; }
ages_result load_player_chunk(Ctx*, uint32_t, const void*, uint64_t) { return AGES_ERR_UNSUPPORTED; }
void on_recorder_destroyed(Ctx*, ages_replay_recorder) {}

} // namespace replay
} // namespace ages
