// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#include "codec_acl.hpp"

#include <string.h>

#include <acl/compression/compress.h>
#include <acl/compression/track_array.h>
#include <acl/compression/track_error.h>
#include <acl/compression/transform_error_metrics.h>
#include <acl/core/iallocator.h>
#include <acl/decompression/decompress.h>

#include "ages/animcore/math.hpp"

namespace ages {
namespace anim {
namespace {

// ACL does not check for a failed allocation, so a host that runs out of memory
// during cooking will crash here. Cooking is offline work.
class HostAllocator final : public acl::iallocator {
public:
    explicit HostAllocator(Host host) : host_(host) {}
    void* allocate(size_t size, size_t alignment) override
    {
        return host_.alloc_bytes(size ? size : 1, alignment < 16 ? 16 : alignment, AGES_MEM_TEMP);
    }
    void deallocate(void* ptr, size_t) override { host_.free(ptr); }

private:
    Host host_;
};

struct PoseWriter : public acl::track_writer {
    ages_transform* out = nullptr;
    uint32_t count = 0;
    RTM_FORCE_INLINE void RTM_SIMD_CALL write_rotation(uint32_t i, rtm::quatf_arg0 v)
    {
        if (i < count) rtm::quat_store(v, &out[i].rot.x);
    }
    RTM_FORCE_INLINE void RTM_SIMD_CALL write_translation(uint32_t i, rtm::vector4f_arg0 v)
    {
        if (i < count) rtm::vector_store3(v, &out[i].pos.x);
    }
    RTM_FORCE_INLINE void RTM_SIMD_CALL write_scale(uint32_t i, rtm::vector4f_arg0 v)
    {
        if (i < count) rtm::vector_store3(v, &out[i].scale.x);
    }
};

using DecompressionContext = acl::decompression_context<acl::default_transform_decompression_settings>;

}  // namespace

ages_result acl_compress(Host host, const int32_t* parents, const ages_transform* frames, uint32_t track_count,
                         uint32_t frame_count, float sample_rate, float max_error, float shell_distance, bool safe,
                         Array<uint8_t>* out, float* measured_error)
{
    HostAllocator allocator(host);
    acl::track_array_qvvf tracks(allocator, track_count);
    for (uint32_t t = 0; t < track_count; ++t) {
        acl::track_desc_transformf desc;
        desc.output_index = t;
        desc.parent_index = parents[t] < 0 ? acl::k_invalid_track_index : uint32_t(parents[t]);
        desc.precision = safe ? max_error * 0.5f : max_error;
        desc.shell_distance = shell_distance;
        acl::track_qvvf track = acl::track_qvvf::make_reserve(desc, allocator, frame_count, sample_rate);
        for (uint32_t f = 0; f < frame_count; ++f) {
            const ages_transform& x = frames[uint64_t(f) * track_count + t];
            track[f] = rtm::qvv_set(rtm::quat_set(x.rot.x, x.rot.y, x.rot.z, x.rot.w),
                                    rtm::vector_set(x.pos.x, x.pos.y, x.pos.z),
                                    rtm::vector_set(x.scale.x, x.scale.y, x.scale.z));
        }
        tracks[t] = static_cast<acl::track_qvvf&&>(track);
    }

    acl::qvvf_transform_error_metric metric;
    acl::compression_settings settings = acl::get_default_compression_settings();
    settings.level = safe ? acl::compression_level8::highest : acl::compression_level8::medium;
    settings.error_metric = &metric;
    // Both are off so acl_validate has one layout to check.
    settings.optimize_loops = false;
    settings.keyframe_stripping.strip_trivial = false;

    // ACL's search does not guarantee the budget, so tighten its precision until
    // the measured error is within it.
    constexpr int kAttempts = 5;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        acl::output_stats stats;
        acl::compressed_tracks* compressed = nullptr;
        const acl::error_result result = acl::compress_track_list(allocator, tracks, settings, compressed, stats);
        if (result.any() || !compressed) {
            host.logf(AGES_LOG_ERROR, "anim", "ACL compression failed: %s", result.c_str());
            return AGES_ERR_INVALID_ARG;
        }
        const uint32_t size = compressed->get_size();
        ages_result status = AGES_OK;
        {
            DecompressionContext context;
            if (!context.initialize(*compressed)) status = AGES_ERR_INTERNAL;
            else *measured_error = acl::calculate_compression_error(allocator, tracks, context, metric).error;
        }
        const bool done = status != AGES_OK || *measured_error <= max_error || attempt + 1 == kAttempts;
        if (done && status == AGES_OK && !out->append(reinterpret_cast<const uint8_t*>(compressed), size))
            status = AGES_ERR_OUT_OF_MEMORY;
        allocator.deallocate(compressed, size);
        if (done) {
            if (status == AGES_OK && *measured_error > max_error)
                host.logf(AGES_LOG_WARN, "anim", "clip error %g exceeds the budget %g", double(*measured_error),
                          double(max_error));
            return status;
        }
        for (uint32_t t = 0; t < track_count; ++t) tracks[t].get_description().precision *= 0.5f;
        settings.level = acl::compression_level8::highest;
    }
    return AGES_ERR_INTERNAL;
}

bool acl_validate(const void* data, uint64_t size, uint64_t available, uint32_t track_count, uint32_t frame_count,
                  float sample_rate)
{
    namespace impl = acl::acl_impl;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    const uint64_t header_at = sizeof(impl::raw_buffer_header) + sizeof(impl::tracks_header);
    if (reinterpret_cast<uintptr_t>(bytes) % 16 != 0 || size > available ||
        size < header_at + sizeof(impl::transform_tracks_header))
        return false;
    impl::raw_buffer_header raw;
    memcpy(&raw, bytes, sizeof raw);
    if (raw.size != size) return false;
    const acl::compressed_tracks* tracks = reinterpret_cast<const acl::compressed_tracks*>(bytes);
    if (tracks->is_valid(true).any()) return false;

    const impl::tracks_header& h = impl::get_tracks_header(*tracks);
    if (h.track_type != acl::track_type8::qvvf || h.algorithm_type != acl::algorithm_type8::uniformly_sampled ||
        h.version != acl::compressed_tracks_version16::latest || h.num_tracks != track_count ||
        h.num_samples != frame_count || h.sample_rate != sample_rate ||
        h.get_rotation_format() != acl::rotation_format8::quatf_drop_w_variable ||
        h.get_translation_format() != acl::vector_format8::vector3f_variable ||
        h.get_scale_format() != acl::vector_format8::vector3f_variable || h.get_has_database() ||
        h.get_has_stripped_keyframes() || h.get_is_wrap_optimized() || h.get_has_metadata())
        return false;

    const impl::transform_tracks_header& t = impl::get_transform_tracks_header(*tracks);
    const uint8_t* base = bytes + header_at;
    const uint64_t room = available - header_at;  // readable bytes from `base`
    const uint32_t rot = t.num_animated_rotation_sub_tracks, trn = t.num_animated_translation_sub_tracks,
                   scl = t.num_animated_scale_sub_tracks, variable = t.num_animated_variable_sub_tracks;
    const uint32_t limit = track_count + 3;
    if (t.num_segments == 0 || t.num_segments > frame_count || rot > limit || trn > limit || scl > limit ||
        t.num_constant_rotation_samples > limit || t.num_constant_translation_samples > limit ||
        t.num_constant_scale_samples > limit || variable > ((rot + 3) & ~3u) + ((trn + 3) & ~3u) + ((scl + 3) & ~3u))
        return false;

    const auto fits = [room](uint64_t offset, uint64_t length) { return offset <= room && length <= room - offset; };

    // Sub-track types: two bits per sub-track, per category, and their counts.
    const uint32_t categories = h.get_has_scale() ? 3u : 2u;
    const uint32_t entries = (track_count + 15) / 16;
    const uint32_t types_at = uint32_t(t.sub_track_types_offset);
    if (types_at % 4 != 0 || !fits(types_at, uint64_t(categories) * entries * 4)) return false;
    const uint32_t constant_counts[3] = {t.num_constant_rotation_samples, t.num_constant_translation_samples,
                                         t.num_constant_scale_samples};
    const uint32_t animated_counts[3] = {rot, trn, scl};
    for (uint32_t c = 0; c < 3; ++c) {
        uint32_t constant = 0, animated = 0;
        for (uint32_t e = 0; c < categories && e < entries; ++e) {
            uint32_t word;
            memcpy(&word, base + types_at + (uint64_t(c) * entries + e) * 4, 4);
            for (uint32_t k = 0; k < 16; ++k) {
                const uint32_t type = (word >> (2 * k)) & 3u;
                if (type == 3) return false;
                constant += type == 1;
                animated += type == 2;
            }
        }
        if (constant != constant_counts[c] || animated != animated_counts[c]) return false;
    }

    // Constant samples and clip ranges (read in groups of four).
    const uint64_t constant_bytes = 16ull * (constant_counts[0] + 4) + 12ull * (constant_counts[1] + 4) +
                                    12ull * (constant_counts[2] + 4) + 64;
    if (!fits(uint32_t(t.constant_track_data_offset), constant_bytes)) return false;
    if (!fits(uint32_t(t.clip_range_data_offset), 24ull * (uint64_t(variable) + 12) + 64)) return false;

    const bool multi = t.num_segments > 1;
    const uint32_t* starts = nullptr;
    if (multi) {
        const uint64_t at = (sizeof(impl::transform_tracks_header) + 3) & ~size_t(3);
        if (!fits(at, (uint64_t(t.num_segments) + 1) * 4)) return false;
        starts = reinterpret_cast<const uint32_t*>(base + at);
        if (starts[0] != 0 || starts[t.num_segments] != 0xFFFFFFFFu) return false;
        for (uint32_t s = 1; s < t.num_segments; ++s)
            if (starts[s] <= starts[s - 1] || starts[s] >= frame_count) return false;
        // ACL guesses a segment from the key frame and searches four starts from
        // there; every key frame must be found inside that window.
        const uint32_t per_segment = frame_count / t.num_segments;
        uint32_t s = 0;
        for (uint32_t k = 0; k < frame_count; ++k) {
            while (s + 1 < t.num_segments && starts[s + 1] <= k) ++s;
            const uint32_t guess = k / per_segment;
            const uint32_t first = guess > 0 ? guess - 1 : 0;
            if (s < first || s > first + 2) return false;
        }
    }

    const uint32_t headers_at = uint32_t(t.segment_headers_offset);
    if (headers_at % 4 != 0 || !fits(headers_at, uint64_t(t.num_segments) * sizeof(impl::segment_header))) return false;
    const impl::segment_header* segments = reinterpret_cast<const impl::segment_header*>(base + headers_at);
    for (uint32_t s = 0; s < t.num_segments; ++s) {
        const impl::segment_header& seg = segments[s];
        const uint32_t samples = !multi ? frame_count
                                        : (s + 1 < t.num_segments ? starts[s + 1] : frame_count) - starts[s];
        const uint64_t pose_bits = seg.animated_pose_bit_size;
        if (pose_bits > uint64_t(variable) * 96 ||
            uint64_t(seg.animated_rotation_bit_size) + seg.animated_translation_bit_size > pose_bits)
            return false;
        const uint64_t format_at = uint32_t(seg.segment_data);
        if (!fits(format_at, variable)) return false;
        uint64_t frame_bits = 0;
        for (uint32_t i = 0; i < variable; ++i) {
            // Each byte is a bit count per component: 0 (constant), up to 23
            // (the unpacking table's size), or 31, which stands for 32-bit raw
            // floats in v02_01_00 streams (the only version accepted above).
            const uint8_t bits = base[format_at + i];
            if (bits > 23 && bits != 31) return false;
            frame_bits += 3ull * (bits == 31 ? 32 : bits);
        }
        const uint64_t range_at = (format_at + variable + 1) & ~uint64_t(1);
        const uint64_t range_bytes = multi ? 6ull * variable : 0;
        const uint64_t animated_at = (range_at + range_bytes + 3) & ~uint64_t(3);
        if (!fits(animated_at, (uint64_t(samples) * pose_bits + frame_bits) / 8 + 64)) return false;
    }
    return true;
}

void acl_sample(const void* data, float time, ages_transform* out, uint32_t track_count)
{
    const ages_transform identity = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 0.0f, {1.0f, 1.0f, 1.0f}, 0.0f};
    for (uint32_t i = 0; i < track_count; ++i) out[i] = identity;
    DecompressionContext context;
    if (!context.initialize(*static_cast<const acl::compressed_tracks*>(data))) return;
    context.seek(time, acl::sample_rounding_policy::none);
    PoseWriter writer;
    writer.out = out;
    writer.count = track_count;
    context.decompress_tracks(writer);
}

}  // namespace anim
}  // namespace ages
