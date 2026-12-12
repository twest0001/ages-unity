// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Cooked blobs (asset_view.hpp): the writer the cook uses, and the validation of
// untrusted CLTH and CRBD bytes. Every offset, size, count, index and float is
// checked here once; the views are never re-checked.
#include <string.h>

#include "ages/epic/ages_cloth_config.h"

#include "blob_sections.hpp"
#include "context.hpp"
#include "epic/cook/cook.hpp"

namespace ages {
namespace cloth {

// ---- writing -----------------------------------------------------------------

uint64_t fnv1a64(const void* data, uint64_t size, uint64_t seed)
{
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (uint64_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 0x100000001b3ull;
    return h;
}

namespace {

uint64_t align16(uint64_t v) { return (v + 15u) & ~uint64_t(15u); }

bool entry_before(const Section& a, const Section& b)
{
    return a.lod != b.lod ? a.lod < b.lod : a.tag < b.tag;
}

}  // namespace

BlobBuilder::BlobBuilder(Host host) : host_(host), entries_(host, AGES_MEM_TEMP), data_(host, AGES_MEM_TEMP) {}

void BlobBuilder::add(uint32_t tag, int32_t lod, uint32_t flags, uint32_t stride, const void* data, uint64_t count)
{
    if (failed_ || count == 0) return;   // an absent section is an empty view
    const uint64_t bytes = count * uint64_t(stride);
    const uint64_t at = data_.size();
    if (count > 0x7FFFFFFFu || at + bytes > 0x7FFFFFFFu || !data_.append(static_cast<const uint8_t*>(data), uint32_t(bytes))) {
        failed_ = true;
        return;
    }
    Entry e = {};
    e.section.tag = tag;
    e.section.flags = flags;
    e.section.lod = lod;
    e.section.stride = stride;
    e.section.count = count;
    e.data_at = at;
    if (!entries_.push(e)) failed_ = true;
}

ages_result BlobBuilder::finish(uint32_t kind, uint32_t lod_count, uint64_t fixed_hash, bool integrity,
                                const ages_writer* out)
{
    const uint64_t zero = 0;
    if (integrity) add(kTagBHSH, -1, kSectionRequired, 8, &zero, 1);
    if (failed_) return AGES_ERR_OUT_OF_MEMORY;

    for (uint32_t i = 1; i < entries_.size(); ++i) {
        const Entry e = entries_[i];
        uint32_t at = i;
        while (at > 0 && entry_before(e.section, entries_[at - 1].section)) {
            entries_[at] = entries_[at - 1];
            --at;
        }
        entries_[at] = e;
    }

    uint64_t size = sizeof(BlobHeader) + uint64_t(entries_.size()) * sizeof(Section);
    for (uint32_t i = 0; i < entries_.size(); ++i) {
        Section& s = entries_[i].section;
        s.offset = align16(size);
        size = s.offset + s.count * s.stride;
    }
    if (size > (1ull << 30)) return AGES_ERR_OUT_OF_MEMORY;

    Array<uint8_t> blob(host_, AGES_MEM_TEMP);
    if (!blob.resize(uint32_t(size))) return AGES_ERR_OUT_OF_MEMORY;   // zero-filled, so the gaps are zero
    uint64_t integrity_at = 0;
    for (uint32_t i = 0; i < entries_.size(); ++i) {
        const Entry& e = entries_[i];
        const Section& s = e.section;
        memcpy(blob.data() + sizeof(BlobHeader) + i * sizeof(Section), &s, sizeof s);
        memcpy(blob.data() + s.offset, data_.data() + e.data_at, size_t(s.count * s.stride));
        if (s.tag == kTagBHSH) integrity_at = s.offset;
    }
    BlobHeader header = {};
    header.kind = kind;
    header.version = kBlobVersion;
    header.size = size;
    header.section_count = entries_.size();
    header.lod_count = lod_count;
    header.content_hash = fixed_hash ? fixed_hash : fnv1a64(blob.data() + sizeof header, size - sizeof header);
    memcpy(blob.data(), &header, sizeof header);
    if (integrity) {
        const uint64_t hash = fnv1a64(blob.data(), size);   // the payload is still zero
        memcpy(blob.data() + integrity_at, &hash, sizeof hash);
    }
    return out->write(out->user, blob.data(), size);
}

// ---- validation --------------------------------------------------------------

namespace {

constexpr uint32_t kMaxSections = 512;
constexpr int32_t kMaxWeightMaps = 32;

bool finite_reals(const void* data, uint64_t count)
{
    const Real* r = static_cast<const Real*>(data);
    for (uint64_t i = 0; i < count; ++i)
        if (!__builtin_isfinite(r[i])) return false;
    return true;
}

bool indices_below(const int32_t* data, uint64_t count, int32_t limit)
{
    for (uint64_t i = 0; i < count; ++i)
        if (data[i] < 0 || data[i] >= limit) return false;
    return true;
}

bool influences_valid(const BoneInfluence* influences, uint64_t count, uint32_t bone_count)
{
    for (uint64_t i = 0; i < count; ++i) {
        const BoneInfluence& f = influences[i];
        if (f.count < 0 || f.count > 12 || !finite_reals(f.weights, 12)) return false;
        for (int32_t k = 0; k < f.count; ++k)
            if (f.bones[k] >= bone_count) return false;
    }
    return true;
}

// Header and section table: alignment, version, sizes, order, bounds, no overlap.
ages_result check_container(const void* blob, uint64_t size, uint32_t kind)
{
    if (!blob || (reinterpret_cast<uintptr_t>(blob) & 15u)) return AGES_ERR_INVALID_ARG;
    if (size < sizeof(BlobHeader)) return AGES_ERR_CORRUPT_DATA;
    const BlobHeader* h = static_cast<const BlobHeader*>(blob);
    if (h->kind != kind) return AGES_ERR_CORRUPT_DATA;
    if (h->version != kBlobVersion) return AGES_ERR_VERSION;
    if (h->size != size || h->lod_count < 1 || h->lod_count > AGES_CLOTH_MAX_LODS || h->section_count > kMaxSections)
        return AGES_ERR_CORRUPT_DATA;
    const uint64_t table_end = sizeof(BlobHeader) + uint64_t(h->section_count) * sizeof(Section);
    if (table_end > size) return AGES_ERR_CORRUPT_DATA;
    const Section* table = reinterpret_cast<const Section*>(h + 1);
    uint64_t used = table_end;
    for (uint32_t i = 0; i < h->section_count; ++i) {
        const Section& s = table[i];
        if (s.lod < -1 || s.lod >= int32_t(h->lod_count) || s.stride == 0 || s.stride > 4096 || s.count > size
            || (s.offset & 15u) || s.offset < used || s.offset > size || s.count * s.stride > size - s.offset)
            return AGES_ERR_CORRUPT_DATA;
        used = s.offset + s.count * s.stride;
        if (i && !(table[i - 1].lod != s.lod ? table[i - 1].lod < s.lod : table[i - 1].tag < s.tag))
            return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

// Every section is either a known tag with its element size and scope, or optional.
struct Known {
    uint32_t tag;
    uint32_t stride;
    bool per_lod;
};

bool check_tags(const BlobHeader* h, const Known* known, uint32_t known_count)
{
    const Section* table = reinterpret_cast<const Section*>(h + 1);
    for (uint32_t i = 0; i < h->section_count; ++i) {
        const Section& s = table[i];
        const Known* k = nullptr;
        for (uint32_t j = 0; j < known_count && !k; ++j)
            if (known[j].tag == s.tag) k = &known[j];
        if (!k) {
            if (s.flags & kSectionRequired) return false;
        } else if (s.stride != k->stride || (s.lod >= 0) != k->per_lod) {
            return false;
        }
    }
    return true;
}

// The view of an optional section (empty when absent).
template <class T>
View<const T> view_of(const BlobHeader* h, uint32_t tag, int32_t lod)
{
    const Section* s = find_section(h, tag, lod);
    if (!s) return View<const T>{nullptr, 0};
    return View<const T>{section_data<T>(h, tag, lod), int32_t(s->count)};
}

bool check_lod(const BlobHeader* h, int32_t l, uint32_t bone_count, LodView& lod)
{
    const View<const Vec3> positions = view_of<Vec3>(h, kTagPOSN, l);
    const View<const Vec3> normals = view_of<Vec3>(h, kTagNORM, l);
    const View<const Tri> elements = view_of<Tri>(h, kTagTRIS, l);
    const View<const BoneInfluence> influences = view_of<BoneInfluence>(h, kTagINFL, l);
    const View<const Real> inv_mass = view_of<Real>(h, kTagINVM, l);
    const int32_t n = positions.count;
    if (n < 1 || n > int32_t(AGES_CLOTH_MAX_PARTICLES) || normals.count != n || influences.count != n
        || inv_mass.count != n || elements.count < 1)
        return false;
    if (!finite_reals(positions.data, uint64_t(n) * 3) || !finite_reals(normals.data, uint64_t(n) * 3)
        || !finite_reals(inv_mass.data, uint64_t(n)) || !influences_valid(influences.data, uint64_t(n), bone_count))
        return false;
    int32_t kinematic = 0;
    for (int32_t i = 0; i < n; ++i) {
        if (inv_mass[i] < 0) return false;
        if (inv_mass[i] == 0) ++kinematic;
    }
    if (!indices_below(&elements.data->v[0], uint64_t(elements.count) * 3, n)) return false;

    TriangleMeshView& mesh = lod.mesh;
    mesh.elements = elements;
    mesh.edges = view_of<int32_t>(h, kTagEDGE, l);
    mesh.bending_elements = view_of<int32_t>(h, kTagBEND, l);
    mesh.crossing_edges = view_of<int32_t>(h, kTagXBND, l);
    mesh.point_to_triangle_offsets = view_of<int32_t>(h, kTagPTRO, l);
    mesh.point_to_triangle = view_of<int32_t>(h, kTagPTRI, l);
    if (mesh.edges.count % 2 || mesh.bending_elements.count % 4
        || mesh.crossing_edges.count != mesh.bending_elements.count / 2
        || !indices_below(mesh.edges.data, uint64_t(mesh.edges.count), n)
        || !indices_below(mesh.bending_elements.data, uint64_t(mesh.bending_elements.count), n)
        || !indices_below(mesh.crossing_edges.data, uint64_t(mesh.crossing_edges.count), n))
        return false;
    // The point-to-triangle map is needed by every normal computation.
    const View<const int32_t> offsets = mesh.point_to_triangle_offsets;
    if (offsets.count != n + 1 || offsets[0] != 0 || offsets[n] != mesh.point_to_triangle.count) return false;
    for (int32_t i = 0; i < n; ++i)
        if (offsets[i + 1] < offsets[i]) return false;
    if (!indices_below(mesh.point_to_triangle.data, uint64_t(mesh.point_to_triangle.count), elements.count))
        return false;

    lod.tethers = view_of<Tether>(h, kTagTETH, l);
    lod.tether_batch_offsets = view_of<int32_t>(h, kTagTETB, l);
    for (int32_t i = 0; i < lod.tethers.count; ++i) {
        const Tether& t = lod.tethers[i];
        // The kinematic end is only read, so a batch stays race-free (the cook's tether
        // ends use the same max-distance rule as its zero inverse masses).
        if (t.kinematic < 0 || t.kinematic >= n || t.dynamic < 0 || t.dynamic >= n || inv_mass[t.kinematic] != 0
            || !__builtin_isfinite(t.reference_length) || t.reference_length < 0)
            return false;
    }
    const View<const int32_t> batches = lod.tether_batch_offsets;
    if (lod.tethers.count) {
        if (batches.count < 2 || batches.count > kMaxTethersPerParticle + 1 || batches[0] != 0
            || batches[batches.count - 1] != lod.tethers.count)
            return false;
        for (int32_t b = 0; b + 1 < batches.count; ++b) {
            if (batches[b + 1] < batches[b] || batches[b + 1] > lod.tethers.count) return false;
            // One writer per particle inside a batch, so a batch can run in parallel.
            for (int32_t i = batches[b] + 1; i < batches[b + 1]; ++i)
                if (lod.tethers[i].dynamic <= lod.tethers[i - 1].dynamic) return false;
        }
    } else if (batches.count) {
        return false;
    }

    lod.maps = view_of<Real>(h, kTagMAPS, l);
    lod.map_targets = view_of<uint32_t>(h, kTagMAPT, l);
    const int32_t maps = lod.map_targets.count;
    if (maps > kMaxWeightMaps || int64_t(lod.maps.count) != int64_t(maps) * n
        || !finite_reals(lod.maps.data, uint64_t(lod.maps.count)))
        return false;
    for (int32_t i = 1; i < maps; ++i)
        if (lod.map_targets[i] <= lod.map_targets[i - 1]) return false;

    lod.self_collision_vertices = view_of<int32_t>(h, kTagSELF, l);
    if (!indices_below(lod.self_collision_vertices.data, uint64_t(lod.self_collision_vertices.count), n)) return false;
    for (int32_t i = 1; i < lod.self_collision_vertices.count; ++i)
        if (lod.self_collision_vertices[i] <= lod.self_collision_vertices[i - 1]) return false;

    lod.positions = positions;
    lod.normals = normals;
    lod.influences = influences;
    lod.inv_mass = inv_mass;
    lod.color_offsets = View<const int32_t>{nullptr, 0};
    lod.particle_count = n;
    lod.kinematic_count = kinematic;
    return true;
}

// Mapping entries point at three particles of a LOD with `particles` of them.
bool mapping_valid(const MeshToMeshVertData* data, uint64_t count, int32_t particles)
{
    for (uint64_t i = 0; i < count; ++i) {
        const MeshToMeshVertData& d = data[i];
        for (int k = 0; k < 3; ++k)
            if (int32_t(d.source_mesh_vert_indices[k]) >= particles) return false;
        if (!finite_reals(d.position_bary_and_dist, 4) || !finite_reals(d.normal_bary_and_dist, 4)
            || !finite_reals(d.tangent_bary_and_dist, 4) || !__builtin_isfinite(d.weight) || d.weight < 0)
            return false;
    }
    return true;
}

}  // namespace

ages_result validate_asset(const void* blob, uint64_t size, AssetView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    const ages_result container = check_container(blob, size, AGES_CLOTH_BLOB_ASSET);
    if (container != AGES_OK) return container;
    const BlobHeader* h = static_cast<const BlobHeader*>(blob);
    const uint8_t* bytes = static_cast<const uint8_t*>(blob);
    if (fnv1a64(bytes + sizeof(BlobHeader), size - sizeof(BlobHeader)) != h->content_hash) return AGES_ERR_CORRUPT_DATA;

    const Known known[] = {
        {kTagCONF, uint32_t(sizeof(ages_cloth_config)), false},
        {kTagBONE, 4, false},
        {kTagIBND, uint32_t(sizeof(RigidTransform3)), false},
        {kTagREFB, 4, false},
        {kTagPOSN, uint32_t(sizeof(Vec3)), true},
        {kTagNORM, uint32_t(sizeof(Vec3)), true},
        {kTagTRIS, uint32_t(sizeof(Tri)), true},
        {kTagINFL, uint32_t(sizeof(BoneInfluence)), true},
        {kTagINVM, 4, true},
        {kTagEDGE, 4, true},
        {kTagBEND, 4, true},
        {kTagXBND, 4, true},
        {kTagPTRO, 4, true},
        {kTagPTRI, 4, true},
        {kTagTETH, uint32_t(sizeof(Tether)), true},
        {kTagTETB, 4, true},
        {kTagMAPS, 4, true},
        {kTagMAPT, 4, true},
        {kTagSELF, 4, true},
        {kTagLODU, uint32_t(sizeof(MeshToMeshVertData)), true},
        {kTagLODD, uint32_t(sizeof(MeshToMeshVertData)), true},
    };
    if (!check_tags(h, known, uint32_t(sizeof known / sizeof known[0]))) return AGES_ERR_CORRUPT_DATA;

    const Section* conf = find_section(h, kTagCONF, -1);
    const View<const uint32_t> bones = view_of<uint32_t>(h, kTagBONE, -1);
    const View<const RigidTransform3> binds = view_of<RigidTransform3>(h, kTagIBND, -1);
    const View<const uint32_t> reference = view_of<uint32_t>(h, kTagREFB, -1);
    if (!conf || conf->count != 1 || bones.count < 1 || bones.count > int32_t(AGES_CLOTH_MAX_BONES)
        || binds.count != bones.count || reference.count != 1 || reference[0] >= uint32_t(bones.count)
        || !finite_reals(binds.data, uint64_t(binds.count) * (sizeof(RigidTransform3) / sizeof(Real))))
        return AGES_ERR_CORRUPT_DATA;
    const void* config = bytes + conf->offset;
    if (validate_config(config, nullptr) != AGES_OK) return AGES_ERR_CORRUPT_DATA;

    AssetView view = {};
    view.header = h;
    view.config = config;
    view.bone_names = bones;
    view.inverse_bind_poses = binds;
    view.reference_bone = reference[0];
    view.lod_count = int32_t(h->lod_count);
    for (int32_t l = 0; l < view.lod_count; ++l)
        if (!check_lod(h, l, uint32_t(bones.count), view.lods[l])) return AGES_ERR_CORRUPT_DATA;

    // LOD embeddings index the neighbouring LOD, so they come after all particle counts.
    for (int32_t l = 0; l < view.lod_count; ++l) {
        LodView& lod = view.lods[l];
        lod.lod_up = view_of<MeshToMeshVertData>(h, kTagLODU, l);
        lod.lod_down = view_of<MeshToMeshVertData>(h, kTagLODD, l);
        if (lod.lod_up.count
            && (l == 0 || lod.lod_up.count != lod.particle_count
                || !mapping_valid(lod.lod_up.data, uint64_t(lod.lod_up.count), view.lods[l - 1].particle_count)))
            return AGES_ERR_CORRUPT_DATA;
        if (lod.lod_down.count
            && (l + 1 >= view.lod_count || lod.lod_down.count != lod.particle_count
                || !mapping_valid(lod.lod_down.data, uint64_t(lod.lod_down.count), view.lods[l + 1].particle_count)))
            return AGES_ERR_CORRUPT_DATA;
    }
    *out = view;
    return AGES_OK;
}

ages_result validate_binding(const void* blob, uint64_t size, const AssetView& asset, BindingView* out)
{
    if (!out) return AGES_ERR_INVALID_ARG;
    const ages_result container = check_container(blob, size, AGES_CLOTH_BLOB_BINDING);
    if (container != AGES_OK) return container;
    const BlobHeader* h = static_cast<const BlobHeader*>(blob);
    const uint8_t* bytes = static_cast<const uint8_t*>(blob);

    const Known known[] = {
        {kTagBHSH, 8, false},
        {kTagRINF, 4, true},
        {kTagRMAP, uint32_t(sizeof(MeshToMeshVertData)), true},
        {kTagRPOS, uint32_t(sizeof(Vec3)), true},
        {kTagRNRM, uint32_t(sizeof(Vec3)), true},
        {kTagRTAN, uint32_t(sizeof(Vec4)), true},
        {kTagRINL, uint32_t(sizeof(BoneInfluence)), true},
    };
    if (!check_tags(h, known, uint32_t(sizeof known / sizeof known[0]))) return AGES_ERR_CORRUPT_DATA;

    // Integrity: the whole blob, with the stored hash read as zero.
    const Section* hash_section = find_section(h, kTagBHSH, -1);
    if (!hash_section || hash_section->count != 1) return AGES_ERR_CORRUPT_DATA;
    const uint64_t at = hash_section->offset;
    const uint64_t zero = 0;
    uint64_t stored;
    memcpy(&stored, bytes + at, 8);
    uint64_t hash = fnv1a64(bytes, at);
    hash = fnv1a64(&zero, 8, hash);
    hash = fnv1a64(bytes + at + 8, size - at - 8, hash);
    if (hash != stored) return AGES_ERR_CORRUPT_DATA;
    if (h->content_hash != asset.header->content_hash || h->lod_count != uint32_t(asset.lod_count))
        return AGES_CLOTH_ERR_ASSET_MISMATCH;

    BindingView view = {};
    view.header = h;
    view.asset_hash = h->content_hash;
    view.lod_count = asset.lod_count;
    int32_t bound = 0;
    for (int32_t l = 0; l < view.lod_count; ++l) {
        const View<const uint32_t> info = view_of<uint32_t>(h, kTagRINF, l);
        const View<const MeshToMeshVertData> mapping = view_of<MeshToMeshVertData>(h, kTagRMAP, l);
        if (!info.count && !mapping.count) continue;
        if (info.count != 2) return AGES_ERR_CORRUPT_DATA;
        const uint32_t vertices = info[0], influences = info[1];
        if (vertices < 1 || vertices > AGES_CLOTH_MAX_RENDER_VERTICES
            || (influences != 1 && influences != uint32_t(kMaxInfluencesPerRenderVertex))
            || uint64_t(mapping.count) != uint64_t(vertices) * influences
            || !mapping_valid(mapping.data, uint64_t(mapping.count), asset.lods[l].particle_count))
            return AGES_ERR_CORRUPT_DATA;

        const View<const Vec3> positions = view_of<Vec3>(h, kTagRPOS, l);
        const View<const Vec3> normals = view_of<Vec3>(h, kTagRNRM, l);
        const View<const Vec4> tangents = view_of<Vec4>(h, kTagRTAN, l);
        const View<const BoneInfluence> skin = view_of<BoneInfluence>(h, kTagRINL, l);
        const int32_t v = int32_t(vertices);
        if (skin.count) {   // the skinned render vertices come as a set; tangents are optional
            if (skin.count != v || positions.count != v || normals.count != v || (tangents.count && tangents.count != v)
                || !finite_reals(positions.data, uint64_t(v) * 3) || !finite_reals(normals.data, uint64_t(v) * 3)
                || !finite_reals(tangents.data, uint64_t(tangents.count) * 4)
                || !influences_valid(skin.data, uint64_t(v), uint32_t(asset.bone_names.count)))
                return AGES_ERR_CORRUPT_DATA;
        } else if (positions.count || normals.count || tangents.count) {
            return AGES_ERR_CORRUPT_DATA;
        }
        view.lods[l].mapping = mapping;
        view.lods[l].render_vertex_count = v;
        view.lods[l].influence_count = int32_t(influences);
        ++bound;
    }
    if (!bound) return AGES_ERR_CORRUPT_DATA;
    *out = view;
    return AGES_OK;
}

View<const Real> LodView::map(uint32_t target) const
{
    for (int32_t i = 0; i < map_targets.count; ++i)
        if (map_targets[i] == target) return View<const Real>{maps.data + size_t(i) * size_t(particle_count), particle_count};
    return View<const Real>{nullptr, 0};
}

}  // namespace cloth
}  // namespace ages
