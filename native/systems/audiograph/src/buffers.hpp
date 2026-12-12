// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The PCM buffer registry (DESIGN section 4.4): a fixed hash table keyed by host id.
// register/unregister are MAIN; acquire/release are AUDIO (lock-free, atomic use
// counts) and may run while MAIN registers other ids.
#ifndef AGES_AG_BUFFERS_HPP
#define AGES_AG_BUFFERS_HPP

#include "ages/core/host.hpp"
#include "src/ag_op.hpp"

namespace ages {
namespace ag {

class BufferRegistry {
public:
    bool init(Host host);   // false: out of memory
    void shutdown();        // frees everything; no audio call may be running

    ages_result register_buffer(uint64_t id, const ages_ag_buffer_desc* desc);
    ages_result unregister_buffer(uint64_t id);

    bool acquire(uint64_t id, PcmView* out);
    void release(uint64_t id);
    uint32_t use_count(uint64_t id) const;

private:
    struct Entry {
        uint64_t id;      // atomic
        uint32_t state;   // atomic: kEmpty, kLive, kRetiring, kDead
        uint32_t uses;    // atomic
        PcmView view;     // written only while not live and unused
        void* owned;      // the copied samples, or null (RETAIN)
        ages_ag_cue* cues;
    };
    int32_t find(uint64_t id) const; // slot of a live entry, or -1
    void free_data(Entry& e);

    Host host_;
    Entry* entries_ = nullptr;
    uint32_t max_probe_ = 0; // atomic: longest displacement ever used
    uint32_t live_ = 0;      // MAIN
};

} // namespace ag
} // namespace ages

#endif
