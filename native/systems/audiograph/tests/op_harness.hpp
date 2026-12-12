// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// OpHarness runs ONE op without a graph blob (DESIGN section 11). It lays out input
// slots, output slots and the op's state like the runtime does, then runs blocks:
//     on_block(h, block) -> execute -> post_execute -> advance the input triggers
//
//     OpHarness h("ages.osc.sine.audio");           // or an OpDesc
//     h.set_float("Frequency", 440.0f);             // before or after create()
//     CHECK(h.create());
//     std::vector<float> audio = h.run_audio("Audio", 10);
//     h.trigger("Play", 100);                       // 100 frames into the next block
//     h.run();                                      // h.audio_out(), h.trig_out() ...
//
// The harness aborts if an op writes past its state block. load_state() copies the
// saved bytes into a fresh arena at another address and poisons the old one, so a
// pointer stored in state shows up at once.
#ifndef AGES_AG_OP_HARNESS_HPP
#define AGES_AG_OP_HARNESS_HPP

#include <functional>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "ag/trigger.hpp"
#include "src/catalog.hpp"
#include "src/node_runtime.hpp"
#include "src/slots.hpp"
#include "tests/test_support.hpp"

namespace ages {
namespace ag {
namespace test {

class OpHarness {
public:
    explicit OpHarness(const OpDesc& op, int32_t sample_rate = 48000, int32_t block_frames = 480) : op_(&op)
    {
        init_common(sample_rate, block_frames);
    }
    explicit OpHarness(const char* op_name, int32_t sample_rate = 48000, int32_t block_frames = 480)
        : op_(catalog_find_name(op_name))
    {
        if (!op_) die("unknown op", op_name);
        init_common(sample_rate, block_frames);
    }
    ~OpHarness()
    {
        if (arena_) {
            node_release_holds(node_);
            free64(arena_);
        }
        buffers_.shutdown();
    }
    OpHarness(const OpHarness&) = delete;
    OpHarness& operator=(const OpHarness&) = delete;

    // ---- before create() -------------------------------------------------------
    uint64_t seed = 1;
    uint64_t node_uid = 1;
    void set_config(int32_t type, uint64_t bits) { config_ = LiteralView{type, 1, bits, nullptr}; }
    // Capacity of an array input or output (otherwise: the elements set, and the
    // runtime's rule for outputs).
    // Mark an input as bound, as an edge into it would (OpCreate::bound_inputs).
    void connect(const char* name)
    {
        uint32_t i;
        if (!find(op_->inputs, op_->input_count, name, &i)) die("no input", name);
        if (i < 64) bound_ |= (uint64_t)1 << i;
    }
    void set_capacity(const char* name, uint32_t capacity)
    {
        uint32_t i;
        if (find(op_->inputs, op_->input_count, name, &i)) in_[i].capacity = capacity;
        else out_capacity_[output_index(name)] = capacity;
    }

    // ---- inputs (any time) -----------------------------------------------------
    void set_float(const char* name, float v)
    {
        uint32_t b;
        memcpy(&b, &v, 4);
        set_bits(name, AGES_AG_TYPE_FLOAT, b);
    }
    void set_int(const char* name, int32_t v) { set_bits(name, AGES_AG_TYPE_INT32, (uint32_t)v); }
    void set_bool(const char* name, bool v) { set_bits(name, AGES_AG_TYPE_BOOL, v ? 1 : 0); }
    void set_enum(const char* name, int32_t v) { set_bits(name, AGES_AG_TYPE_ENUM, (uint32_t)v); }
    void set_time(const char* name, double v)
    {
        uint64_t b;
        memcpy(&b, &v, 8);
        set_bits(name, AGES_AG_TYPE_TIME, b);
    }
    void set_buffer(const char* name, uint64_t id) { set_bits(name, AGES_AG_TYPE_BUFFER, id); }
    void set_string(const char* name, const char* text)
    {
        const uint32_t i = input_index(name, AGES_AG_TYPE_STRING);
        in_[i].bits = strings_.size();
        in_[i].string_length = (uint32_t)strlen(text);
        strings_.insert(strings_.end(), text, text + strlen(text) + 1);
        node_.strings = strings_.data();
        node_.string_bytes = (uint32_t)strings_.size();
        apply(i);
    }
    // Array input: `values` must match the element size of the input's type.
    template <class T>
    void set_array(const char* name, const std::vector<T>& values)
    {
        uint32_t i;
        if (!find(op_->inputs, op_->input_count, name, &i)) die("no input", name);
        const int32_t type = op_->inputs[i].type;
        if (!type_is_array(type) || array_element_size(type_element(type)) != sizeof(T)) die("array type", name);
        in_[i].count = (uint32_t)values.size();
        const uint8_t* p = reinterpret_cast<const uint8_t*>(values.data());
        in_[i].elements.assign(p, p + values.size() * sizeof(T));
        if (in_[i].capacity < in_[i].count) {
            if (arena_) die("array larger than its capacity after create()", name);
            in_[i].capacity = in_[i].count;
        }
        apply(i);
    }
    // Fire a trigger input `frame` frames into the next block (may be beyond it).
    void trigger(const char* name, int32_t frame = 0)
    {
        const uint32_t i = input_index(name, AGES_AG_TYPE_TRIGGER);
        if (arena_) static_cast<Trigger*>(in_ptrs_w_[i])->trigger_frame(frame);
        else {
            if (frame != 0) die("before create() a trigger can only fire at frame 0", name);
            in_[i].bits = 1;
        }
    }
    // An audio input's block, to write before run().
    float* audio_in(const char* name)
    {
        require_created();
        return static_cast<float*>(in_ptrs_w_[input_index(name, AGES_AG_TYPE_AUDIO)]);
    }
    // Called before every block.
    std::function<void(OpHarness&, uint64_t block)> on_block;

    bool register_buffer(uint64_t id, const std::vector<float>& interleaved, uint32_t channels, uint32_t rate,
                         const std::vector<ages_ag_cue>& cues = {})
    {
        ages_ag_buffer_desc d = {};
        d.size = sizeof d;
        d.version = AGES_AG_BUFFER_DESC_VERSION;
        d.frames = interleaved.data();
        d.frame_count = interleaved.size() / channels;
        d.channels = channels;
        d.sample_rate = rate;
        d.format = AGES_AG_PCM_F32;
        d.cues = cues.empty() ? nullptr : cues.data();
        d.cue_count = (uint32_t)cues.size();
        return buffers_.register_buffer(id, &d) == AGES_OK;
    }
    BufferRegistry& buffers() { return buffers_; }
    const Settings& settings() const { return settings_; }

    // ---- lifecycle ---------------------------------------------------------------
    bool create()
    {
        if (arena_) die("create() twice", op_->name);
        layout();
        arena_ = aligned64(total_);
        memset(arena_, 0, total_);
        std::vector<uint32_t> caps(op_->input_count);
        for (uint32_t i = 0; i < op_->input_count; ++i) caps[i] = in_[i].capacity;
        bind(arena_);
        for (uint32_t i = 0; i < op_->input_count; ++i) apply(i);
        for (uint32_t i = 0; i < op_->output_count; ++i) {
            const int32_t type = op_->outputs[i].type;
            slot_init(out_ptrs_[i], type, out_capacity_[i], settings_.block_frames, 0);
        }

        OpCreate c = create_args();
        state_bytes_ = op_->state_size(c);
        if (state_bytes_ > state_room_) { // lay out again with the real state size
            uint8_t* old = arena_;
            const uint64_t slots = state_at_;
            state_room_ = state_bytes_;
            layout();
            arena_ = aligned64(total_);
            memset(arena_, 0, total_);
            memcpy(arena_, old, slots);
            free64(old);
            bind(arena_);
            c = create_args();
        }
        memset(arena_ + state_at_ + state_bytes_, kGuard, state_room_ - state_bytes_ + kGuardBytes);
        const ages_result r = op_->init(c, context());
        check_guard();
        return r == AGES_OK;
    }

    void run(int blocks = 1)
    {
        require_created();
        for (int b = 0; b < blocks; ++b) {
            if (on_block) on_block(*this, block_);
            const OpContext ctx = context();
            op_->execute(ctx);
            if (op_->post_execute) op_->post_execute(ctx);
            for (uint32_t i = 0; i < op_->input_count; ++i)
                if (op_->inputs[i].type == AGES_AG_TYPE_TRIGGER) static_cast<Trigger*>(in_ptrs_w_[i])->advance_block();
            frame_ += (uint64_t)settings_.block_frames;
            ++block_;
            check_guard();
        }
    }
    // AGES_AG_CMD_RESET: the op's reset, then trigger inputs bound to "fire" fire again.
    void reset()
    {
        require_created();
        if (op_->reset) op_->reset(context());
        for (uint32_t i = 0; i < op_->input_count; ++i)
            if (op_->inputs[i].type == AGES_AG_TYPE_TRIGGER && in_[i].bits)
                static_cast<Trigger*>(in_ptrs_w_[i])->trigger_frame(0);
        check_guard();
    }

    // Overwrites what state_save would leave out, which the op must not read again.
    // Returns the number of bytes.
    uint64_t scrub_state_holes(uint8_t with = 0xFF) // 0xFF: every float a NaN
    {
        require_created();
        StateHoles holes;
        if (op_->state_holes) op_->state_holes(context(), &holes);
        uint64_t bytes = 0;
        for (uint32_t i = 0; i < holes.count; ++i) {
            memset(arena_ + state_at_ + holes.hole[i].offset, with, holes.hole[i].bytes);
            bytes += holes.hole[i].bytes;
        }
        return bytes;
    }

    // ---- outputs (of the last block) ----------------------------------------------
    const float* audio_out(const char* name) { return static_cast<const float*>(out(name, AGES_AG_TYPE_AUDIO)); }
    const Trigger& trig_out(const char* name) { return *static_cast<const Trigger*>(out(name, AGES_AG_TYPE_TRIGGER)); }
    float float_out(const char* name) { return *static_cast<const float*>(out(name, AGES_AG_TYPE_FLOAT)); }
    int32_t int_out(const char* name) { return *static_cast<const int32_t*>(out(name, AGES_AG_TYPE_INT32)); }
    int32_t enum_out(const char* name) { return *static_cast<const int32_t*>(out(name, AGES_AG_TYPE_ENUM)); }
    bool bool_out(const char* name) { return *static_cast<const int32_t*>(out(name, AGES_AG_TYPE_BOOL)) != 0; }
    double time_out(const char* name) { return *static_cast<const double*>(out(name, AGES_AG_TYPE_TIME)); }
    uint64_t buffer_out(const char* name) { return static_cast<const BufferSlot*>(out(name, AGES_AG_TYPE_BUFFER))->id; }
    const ArrayHeader& array_out(const char* name) { return *static_cast<const ArrayHeader*>(out_ptrs_[output_index(name)]); }
    // Frames of the last block (< block_frames) at which a trigger output fired.
    std::vector<int32_t> fired(const char* name)
    {
        const Trigger& t = trig_out(name);
        return std::vector<int32_t>(t.frames, t.frames + t.num_triggered_in_block());
    }

    // Run `blocks` blocks and append an audio output.
    std::vector<float> run_audio(const char* name, int blocks)
    {
        std::vector<float> all;
        for (int b = 0; b < blocks; ++b) {
            run();
            const float* a = audio_out(name);
            all.insert(all.end(), a, a + settings_.block_frames);
        }
        return all;
    }
    // Run `blocks` blocks and collect a trigger output as frames since create().
    std::vector<uint64_t> run_triggers(const char* name, int blocks)
    {
        std::vector<uint64_t> all;
        for (int b = 0; b < blocks; ++b) {
            run();
            for (int32_t f : fired(name)) all.push_back(frame_ - (uint64_t)settings_.block_frames + (uint64_t)f);
        }
        return all;
    }

    // ---- state ---------------------------------------------------------------------
    std::vector<uint8_t> save_state()
    {
        require_created();
        return std::vector<uint8_t>(arena_, arena_ + total_);
    }
    void load_state(const std::vector<uint8_t>& bytes)
    {
        require_created();
        if (bytes.size() != total_) die("state size", op_->name);
        uint8_t* fresh = aligned64(total_);
        memcpy(fresh, bytes.data(), total_);
        memset(arena_, 0xCD, total_); // anything still pointing here is wrong
        free64(arena_);
        arena_ = fresh;
        bind(arena_);
    }
    uint64_t state_bytes() const { return state_bytes_; }

private:
    struct Input {
        uint64_t bits = 0;
        uint32_t capacity = 0;
        uint32_t count = 0;
        uint32_t string_length = 0;
        std::vector<uint8_t> elements;
    };
    static constexpr uint8_t kGuard = 0xA5;
    static constexpr uint64_t kGuardBytes = 256;

    // 64-byte aligned malloc (MinGW has no aligned_alloc).
    static uint8_t* aligned64(uint64_t bytes)
    {
        uint8_t* raw = static_cast<uint8_t*>(malloc((size_t)bytes + 64 + sizeof(void*)));
        if (!raw) die("out of memory", "harness arena");
        uint8_t* p = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + sizeof(void*) + 63) & ~(uintptr_t)63);
        reinterpret_cast<uint8_t**>(p)[-1] = raw;
        return p;
    }
    static void free64(uint8_t* p) { free(reinterpret_cast<uint8_t**>(p)[-1]); }
    [[noreturn]] static void die(const char* what, const char* detail)
    {
        fprintf(stderr, "OpHarness: %s: %s\n", what, detail);
        exit(1);
    }
    void require_created() const
    {
        if (!arena_) die("call create() first", op_->name);
    }
    void init_common(int32_t sample_rate, int32_t block_frames)
    {
        settings_ = Settings{sample_rate, block_frames, (float)sample_rate / (float)block_frames, 0};
        if (!buffers_.init(Host(&host_.api))) die("buffer registry", op_->name);
        strings_.assign(1, '\0');
        in_.resize(op_->input_count);
        out_capacity_.assign(op_->output_count, 0);
        for (uint32_t i = 0; i < op_->input_count; ++i) in_[i].bits = op_->inputs[i].default_bits;
        node_ = NodeRuntime{&buffers_, strings_.data(), (uint32_t)strings_.size(), 0, nullptr};
    }
    static bool find(const OpVertex* v, uint32_t n, const char* name, uint32_t* index)
    {
        for (uint32_t i = 0; i < n; ++i)
            if (strcmp(v[i].name, name) == 0) {
                *index = i;
                return true;
            }
        return false;
    }
    uint32_t input_index(const char* name, int32_t type) const
    {
        uint32_t i;
        if (!find(op_->inputs, op_->input_count, name, &i)) die("no input", name);
        if (op_->inputs[i].type != type) die("input has another type", name);
        return i;
    }
    uint32_t output_index(const char* name) const
    {
        uint32_t i;
        if (!find(op_->outputs, op_->output_count, name, &i)) die("no output", name);
        return i;
    }
    void* out(const char* name, int32_t type)
    {
        require_created();
        const uint32_t i = output_index(name);
        if (op_->outputs[i].type != type) die("output has another type", name);
        return out_ptrs_[i];
    }
    void set_bits(const char* name, int32_t type, uint64_t bits)
    {
        const uint32_t i = input_index(name, type);
        in_[i].bits = bits;
        apply(i);
    }
    void apply(uint32_t i)
    {
        if (!arena_) return;
        const int32_t type = op_->inputs[i].type;
        if (type == AGES_AG_TYPE_AUDIO) return; // the caller writes audio_in()
        slot_init(in_ptrs_w_[i], type, in_[i].capacity, settings_.block_frames, in_[i].bits,
                  in_[i].elements.data(), in_[i].count, in_[i].string_length);
    }
    static uint64_t up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }
    void layout()
    {
        uint64_t at = 0;
        in_at_.resize(op_->input_count);
        out_at_.resize(op_->output_count);
        std::vector<uint32_t> caps(op_->input_count);
        bool uses_buffers = false;
        for (uint32_t i = 0; i < op_->input_count; ++i) {
            in_at_[i] = at;
            at = up(at + slot_size(op_->inputs[i].type, in_[i].capacity, settings_.block_frames), kSlotAlign);
            caps[i] = in_[i].capacity;
            if (type_element(op_->inputs[i].type) == AGES_AG_TYPE_BUFFER) uses_buffers = true;
        }
        for (uint32_t i = 0; i < op_->output_count; ++i) {
            const int32_t type = op_->outputs[i].type;
            if (type_is_array(type) && !out_capacity_[i])
                out_capacity_[i] = output_array_capacity(*op_, type, caps.data());
            out_at_[i] = at;
            at = up(at + slot_size(type, out_capacity_[i], settings_.block_frames), kSlotAlign);
        }
        holds_at_ = at;
        node_.hold_capacity = uses_buffers ? kNodeBufferHolds : 0;
        at += kNodeBufferHolds * sizeof(uint64_t);
        state_at_ = up(at, 64);
        total_ = up(state_at_ + state_room_ + kGuardBytes, 64);
    }
    void bind(uint8_t* base)
    {
        in_ptrs_.resize(op_->input_count);
        in_ptrs_w_.resize(op_->input_count);
        out_ptrs_.resize(op_->output_count);
        for (uint32_t i = 0; i < op_->input_count; ++i) in_ptrs_[i] = in_ptrs_w_[i] = base + in_at_[i];
        for (uint32_t i = 0; i < op_->output_count; ++i) out_ptrs_[i] = base + out_at_[i];
        node_.holds = reinterpret_cast<uint64_t*>(base + holds_at_);
    }
    OpCreate create_args()
    {
        return OpCreate{&settings_, in_ptrs_.data(), config_, seed ^ (node_uid * 0x9E3779B97F4A7C15ull), node_uid, &node_, bound_};
    }
    OpContext context()
    {
        return OpContext{arena_ + state_at_, in_ptrs_.data(), out_ptrs_.data(), &settings_, frame_, &node_, bound_};
    }
    void check_guard() const
    {
        for (uint64_t i = state_at_ + state_bytes_; i < total_; ++i)
            if (arena_[i] != kGuard && i < state_at_ + state_room_ + kGuardBytes) die("state overrun", op_->name);
    }

    const OpDesc* op_;
    TestHost host_;
    Settings settings_{};
    BufferRegistry buffers_;
    NodeRuntime node_{};
    uint64_t bound_ = 0;
    LiteralView config_{AGES_AG_TYPE_NONE, 0, 0, nullptr};
    std::vector<Input> in_;
    std::vector<uint32_t> out_capacity_;
    std::vector<char> strings_;
    std::vector<uint64_t> in_at_, out_at_;
    std::vector<const void*> in_ptrs_;
    std::vector<void*> in_ptrs_w_, out_ptrs_;
    uint8_t* arena_ = nullptr;
    uint64_t holds_at_ = 0, state_at_ = 0, state_room_ = 0, state_bytes_ = 0, total_ = 0;
    uint64_t frame_ = 0, block_ = 0;
};

} // namespace test
} // namespace ag
} // namespace ages

#endif
