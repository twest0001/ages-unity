// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Private/MuR/OpMeshMerge.cpp, OpMeshMorph.cpp,
//           OpMeshPrepareLayout.cpp, OpMeshApplyLayout.h, OpMeshExtractLayoutBlock.cpp, OpMeshRemove.cpp,
//           OpMeshClipWithMesh.cpp, OpMeshDifference.h, OpMeshFormat.cpp, OpMeshTransform.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* Ported onto the structure-of-arrays Mesh: UE's buffer-format branches are
 * gone. Block ids on vertices are the low 32 bits of the block's id. */
#include "../internal/kernel_util.hpp"

namespace ages {
namespace custom {
namespace {

constexpr uint32_t NO_BLOCK = 0xffffffffu;

/* A mesh's optional per-vertex stream: `n` elements each, padded with `fill`. */
template <class T>
void append_stream(TArray<T>& out, const TArray<T>& base, const TArray<T>& added, uint32_t base_count,
                   uint32_t added_count, uint32_t n, const T& fill)
{
    if (!base.Num() && !added.Num()) return;
    out.Reserve(int32((base_count + added_count) * n));
    for (uint32_t i = 0; i < base_count * n; ++i) out.Add(base.Num() ? base[int32(i)] : fill);
    for (uint32_t i = 0; i < added_count * n; ++i) out.Add(added.Num() ? added[int32(i)] : fill);
}

template <class T>
void keep_stream(TArray<T>& stream, const TArray<uint32>& kept, uint32_t n)
{
    if (!stream.Num()) return;
    TArray<T> out;
    out.Reserve(kept.Num() * int32(n));
    for (uint32 v : kept)
        for (uint32_t k = 0; k < n; ++k) out.Add(stream[int32(v * n + k)]);
    stream = out;
}

/* UE's remove-with-cull-set: a face goes when all (require_all) or any of its
 * vertices are culled; vertices no face uses any more go with it. */
void remove_culled(Mesh& mesh, const TArray<uint8>& culled, bool require_all)
{
    TArray<uint32> remap;
    remap.SetNumZeroed(int32(mesh.vertex_count()));
    TArray<uint32> kept_indices, kept;
    for (int32 i = 0; i + 2 < mesh.indices.Num(); i += 3) {
        uint32_t hits = 0;
        for (int k = 0; k < 3; ++k) hits += culled[int32(mesh.indices[i + k])] ? 1u : 0u;
        if (require_all ? hits == 3 : hits > 0) continue;
        for (int k = 0; k < 3; ++k) kept_indices.Add(mesh.indices[i + k]);
    }
    TArray<uint8> used;
    used.SetNumZeroed(int32(mesh.vertex_count()));
    for (uint32 v : kept_indices) used[int32(v)] = 1;
    for (uint32_t v = 0; v < mesh.vertex_count(); ++v)
        if (used[int32(v)]) {
            remap[int32(v)] = uint32(kept.Num());
            kept.Add(v);
        }
    for (uint32& v : kept_indices) v = remap[int32(v)];

    keep_stream(mesh.normals, kept, 1);
    keep_stream(mesh.tangents, kept, 1);
    keep_stream(mesh.colors, kept, 1);
    for (auto& uv : mesh.uvs) keep_stream(uv, kept, 1);
    keep_stream(mesh.bone_indices, kept, mesh.influences);
    keep_stream(mesh.bone_weights, kept, mesh.influences);
    keep_stream(mesh.vertex_ids, kept, 1);
    keep_stream(mesh.block_ids, kept, 1);
    keep_stream(mesh.positions, kept, 1);
    mesh.indices = kept_indices;
    mesh.surfaces.Empty();
}

/* Inside a closed mesh: odd number of crossings along a fixed, skewed ray. */
bool inside(const Mesh& closed, const FVector3f& p)
{
    const float d[3] = {0.5773f, 0.5801f, 0.5746f};
    uint32_t crossings = 0;
    for (int32 i = 0; i + 2 < closed.indices.Num(); i += 3) {
        const FVector3f& a = closed.positions[int32(closed.indices[i])];
        const FVector3f& b = closed.positions[int32(closed.indices[i + 1])];
        const FVector3f& c = closed.positions[int32(closed.indices[i + 2])];
        const float e1[3] = {b.X - a.X, b.Y - a.Y, b.Z - a.Z}, e2[3] = {c.X - a.X, c.Y - a.Y, c.Z - a.Z};
        const float h[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
        const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
        if (det > -1e-12f && det < 1e-12f) continue;
        const float inv = 1.0f / det;
        const float s[3] = {p.X - a.X, p.Y - a.Y, p.Z - a.Z};
        const float u = inv * (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]);
        if (u < 0.0f || u > 1.0f) continue;
        const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
        const float v = inv * (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]);
        if (v < 0.0f || u + v > 1.0f) continue;
        if (inv * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) > 0.0f) ++crossings;
    }
    return (crossings & 1u) != 0;
}

/* A mask is a mesh holding the positions and ids of the selected vertices. */
void add_to_mask(Mesh& mask, const Mesh& source, uint32_t v)
{
    mask.positions.Add(source.positions[int32(v)]);
    mask.vertex_ids.Add(source.vertex_ids.Num() ? source.vertex_ids[int32(v)] : v);
}

FVector3f normalized(float x, float y, float z, const FVector3f& fallback)
{
    const float length = __builtin_sqrtf(x * x + y * y + z * z);
    return length > 1e-8f ? FVector3f(x / length, y / length, z / length) : fallback;
}

int64_t hash_cell(float v)
{
    const float c = v * 1e4f; /* cells of 1e-4, wider than the weld radius */
    if (!(c > -1e15f && c < 1e15f)) return 0;
    const int64_t i = int64_t(c);
    return c < float(i) ? i - 1 : i;
}

uint64 hash_key(int64_t x, int64_t y, int64_t z)
{
    return uint64(x) * 0x9e3779b97f4a7c15ull ^ uint64(y) * 0xc2b2ae3d27d4eb4full ^ uint64(z) * 0x165667b19e3779f9ull;
}

/* UE MeshCreateCollapsedVertexMap: vertices within 1e-5 of a seed vertex share
 * its index. Two cells that hash alike only add candidates. */
void collapsed_vertex_map(const TArray<FVector3f>& positions, TArray<int32>& collapsed)
{
    const int32 count = positions.Num();
    TMap<uint64, int32> head;
    TArray<int32> next;
    next.SetNumZeroed(count);
    collapsed.SetNumZeroed(count);
    for (int32 v = 0; v < count; ++v) {
        const FVector3f& p = positions[v];
        const uint64 key = hash_key(hash_cell(p.X), hash_cell(p.Y), hash_cell(p.Z));
        int32* first = head.Find(key);
        next[v] = first ? *first : -1;
        if (first) *first = v;
        else head.Add(key, v);
        collapsed[v] = -1;
    }
    for (int32 v = 0; v < count; ++v) {
        if (collapsed[v] != -1) continue;
        const FVector3f p = positions[v];
        for (int64_t x = hash_cell(p.X - 1e-5f); x <= hash_cell(p.X + 1e-5f); ++x)
            for (int64_t y = hash_cell(p.Y - 1e-5f); y <= hash_cell(p.Y + 1e-5f); ++y)
                for (int64_t z = hash_cell(p.Z - 1e-5f); z <= hash_cell(p.Z + 1e-5f); ++z) {
                    const int32* first = head.Find(hash_key(x, y, z));
                    for (int32 o = first ? *first : -1; o >= 0; o = next[o]) {
                        const float dx = positions[o].X - p.X, dy = positions[o].Y - p.Y, dz = positions[o].Z - p.Z;
                        if (dx * dx + dy * dy + dz * dz < 1e-10f) collapsed[o] = v;
                    }
                }
        collapsed[v] = v; /* a NaN position matches nothing, itself included */
    }
}

bool same_uv(const FVector2f& a, const FVector2f& b)
{
    const float dx = a.X - b.X, dy = a.Y - b.Y;
    return dx <= 1e-5f && dx >= -1e-5f && dy <= 1e-5f && dy >= -1e-5f;
}

/* UE ClassifyMeshVerticesInLayout, bClampUVIslands: every triangle whose corners
 * chose different blocks moves its whole UV island to the block most corners of
 * the island chose, clamping the moved UVs inside it. */
void clamp_uv_islands(const TArray<uint32>& indices, const TArray<FVector3f>& positions, const Layout& layout,
                      TArray<FVector2f>& uv, TArray<int32>& chosen)
{
    const int32 triangles = indices.Num() / 3, corners = triangles * 3, vertices = positions.Num();
    TArray<int32> conflicting;
    for (int32 t = 0; t < triangles; ++t) {
        const int32 a = chosen[int32(indices[t * 3])];
        if (a != chosen[int32(indices[t * 3 + 1])] || a != chosen[int32(indices[t * 3 + 2])]) conflicting.Add(t);
    }
    if (!conflicting.Num()) return;

    TArray<int32> collapsed;
    collapsed_vertex_map(positions, collapsed);

    TArray<int32> welded, block_of, first_face, faces, fill, seen, island;
    TArray<uint8> fixed;
    welded.SetNumZeroed(corners);
    block_of.SetNumZeroed(corners);
    first_face.SetNumZeroed(vertices + 1);
    faces.SetNumZeroed(corners);
    fill.SetNumZeroed(vertices);
    seen.SetNumZeroed(triangles);
    fixed.SetNumZeroed(triangles);
    for (int32 c = 0; c < corners; ++c) {
        welded[c] = collapsed[int32(indices[c])];
        block_of[c] = chosen[int32(indices[c])];
        ++first_face[welded[c] + 1];
    }
    for (int32 v = 0; v < vertices; ++v) first_face[v + 1] += first_face[v];
    for (int32 c = 0; c < corners; ++c) faces[first_face[welded[c]] + fill[welded[c]]++] = c / 3;

    TArray<uint32> votes;
    votes.SetNumZeroed(layout.blocks.Num());
    int32 stamp = 0;
    TArray<int32> pending;
    for (int32 start : conflicting) {
        if (fixed[start]) continue;
        ++stamp;
        island.Empty();
        pending.Empty();
        island.Add(start);
        pending.Add(start);
        seen[start] = stamp;
        for (int32 head = 0; head < pending.Num(); ++head) {
            const int32 t = pending[head];
            /* Neighbours across each edge, joined when the shared corner has the same UV. */
            auto join = [&](int32 around, int corner_a, int corner_b) {
                for (int32 f = first_face[around]; f < first_face[around + 1]; ++f) {
                    const int32 other = faces[f];
                    for (int k = 0; k < 3; ++k) {
                        const int32 w = welded[other * 3 + k];
                        int mine = -1;
                        if (corner_a >= 0 && w == welded[t * 3 + corner_a]) mine = corner_a;
                        else if (w == welded[t * 3 + corner_b]) mine = corner_b;
                        if (mine < 0) continue;
                        if (seen[other] != stamp &&
                            same_uv(uv[int32(indices[t * 3 + mine])], uv[int32(indices[other * 3 + k])])) {
                            seen[other] = stamp;
                            island.Add(other);
                            pending.Add(other);
                        }
                        break;
                    }
                }
            };
            join(welded[t * 3], 1, 2);
            join(welded[t * 3 + 1], -1, 2);
        }

        for (uint32& n : votes) n = 0;
        for (int32 t : island)
            for (int k = 0; k < 3; ++k)
                if (block_of[t * 3 + k] >= 0) ++votes[block_of[t * 3 + k]];
        int32 best = 0;
        uint32 most = 0;
        for (int32 i = 0; i < votes.Num(); ++i)
            if (votes[i] > most) {
                best = i;
                most = votes[i];
            }

        const Block& block = layout.blocks[best];
        const float small = 0.000001f;
        const float min_x = float(block.min_x) / float(layout.grid_x) + small;
        const float min_y = float(block.min_y) / float(layout.grid_y) + small;
        const float max_x = float(block.size_x + block.min_x) / float(layout.grid_x) - 2 * small;
        const float max_y = float(block.size_y + block.min_y) / float(layout.grid_y) - 2 * small;
        auto clamp = [](float v, float lo, float hi) { return v < lo ? lo : (v < hi ? v : hi); };
        for (int32 t : island) {
            for (int k = 0; k < 3; ++k) {
                if (block_of[t * 3 + k] == best) continue;
                block_of[t * 3 + k] = best;
                const int32 v = int32(indices[t * 3 + k]);
                uv[v] = FVector2f(clamp(uv[v].X, min_x, max_x), clamp(uv[v].Y, min_y, max_y));
                chosen[v] = best;
            }
            fixed[t] = 1;
        }
    }
}

} // namespace

bool op_mesh_merge(const Context& context, Mesh& out, const Mesh& base, const Mesh& added)
{
    const uint32_t a = base.vertex_count(), b = added.vertex_count();
    if (uint64_t(a) + b > 0x0fffffffu) return kernel_fail(context, "mesh merge: too many vertices");
    append_stream(out.positions, base.positions, added.positions, a, b, 1, FVector3f(0, 0, 0));
    append_stream(out.normals, base.normals, added.normals, a, b, 1, FVector3f(0, 0, 1));
    append_stream(out.tangents, base.tangents, added.tangents, a, b, 1, FVector4f(1, 0, 0, 1));
    append_stream(out.colors, base.colors, added.colors, a, b, 1, FVector4f(1, 1, 1, 1));
    for (uint32_t i = 0; i < AGES_CUSTOM_MAX_UVS; ++i)
        append_stream(out.uvs[i], base.uvs[i], added.uvs[i], a, b, 1, FVector2f(0, 0));
    append_stream(out.block_ids, base.block_ids, added.block_ids, a, b, 1, uint32(NO_BLOCK));
    for (uint32_t i = 0; i < a; ++i) out.vertex_ids.Add(base.vertex_ids.Num() ? base.vertex_ids[int32(i)] : i);
    for (uint32_t i = 0; i < b; ++i) out.vertex_ids.Add(added.vertex_ids.Num() ? added.vertex_ids[int32(i)] : a + i);

    out.indices = base.indices;
    for (uint32 index : added.indices) out.indices.Add(index + a);

    /* Bones by name, base first. */
    out.bones = base.bones;
    TArray<uint16> remap;
    for (const ages_custom_bone& bone : added.bones) {
        int32 at = 0;
        while (at < out.bones.Num() && out.bones[at].name_id != bone.name_id) ++at;
        if (at == out.bones.Num()) {
            ages_custom_bone copy = bone;
            copy.parent = bone.parent >= 0 && bone.parent < remap.Num() ? int32(remap[bone.parent]) : -1;
            out.bones.Add(copy);
        }
        remap.Add(uint16(at));
    }
    out.influences = base.influences > added.influences ? base.influences : added.influences;
    const Mesh* parts[2] = {&base, &added};
    for (int p = 0; p < 2 && out.influences; ++p) {
        const Mesh& part = *parts[p];
        for (uint32_t v = 0; v < part.vertex_count(); ++v)
            for (uint32_t k = 0; k < out.influences; ++k) {
                const bool have = k < part.influences;
                const uint16 bone = have ? part.bone_indices[int32(v * part.influences + k)] : uint16(0);
                out.bone_indices.Add(p && have ? remap[int32(bone)] : bone);
                out.bone_weights.Add(have ? part.bone_weights[int32(v * part.influences + k)] : 0.0f);
            }
    }

    /* Morphs by name; deltas are keyed by vertex id, so they just join. */
    out.morphs = base.morphs;
    for (const Morph& morph : added.morphs) {
        int32 at = 0;
        while (at < out.morphs.Num() && out.morphs[at].name_id != morph.name_id) ++at;
        if (at == out.morphs.Num()) out.morphs.Add(morph);
        else
            for (const MorphDelta& delta : morph.deltas) out.morphs[at].deltas.Add(delta);
    }
    return true;
}

bool op_mesh_morph(const Context&, Mesh& out, const Mesh& base, uint32_t name_id, float factor)
{
    out = base;
    for (const Morph& morph : base.morphs) {
        if (morph.name_id != name_id) continue;
        TMap<uint32, int32> by_id;
        for (int32 d = 0; d < morph.deltas.Num(); ++d) by_id.Add(uint32(morph.deltas[d].vertex_id), d);
        for (uint32_t v = 0; v < out.vertex_count(); ++v) {
            const int32* d = by_id.Find(out.vertex_ids.Num() ? out.vertex_ids[int32(v)] : uint32(v));
            if (!d) continue;
            const MorphDelta& delta = morph.deltas[*d];
            FVector3f& p = out.positions[int32(v)];
            p = FVector3f(p.X + delta.position[0] * factor, p.Y + delta.position[1] * factor,
                          p.Z + delta.position[2] * factor);
            if (!out.normals.Num()) continue;
            FVector3f& n = out.normals[int32(v)];
            n = normalized(n.X + delta.normal[0] * factor, n.Y + delta.normal[1] * factor,
                           n.Z + delta.normal[2] * factor, n);
            if (!out.tangents.Num()) continue;
            FVector4f& t = out.tangents[int32(v)]; /* keep it orthogonal to the new normal */
            const float dot = n.X * t.X + n.Y * t.Y + n.Z * t.Z;
            const FVector3f fixed_t = normalized(t.X - dot * n.X, t.Y - dot * n.Y, t.Z - dot * n.Z,
                                                 FVector3f(t.X, t.Y, t.Z));
            t = FVector4f(fixed_t.X, fixed_t.Y, fixed_t.Z, t.W);
        }
    }
    return true;
}

/* As UE (ClassifyMeshVerticesInLayout and MeshPrepareLayout, without block
 * masks): a vertex belongs to the first block covering the grid cell its UV
 * falls in; its UV then becomes relative to that block, and an unclaimed vertex
 * gets no block (block 0 with all_vertices_in_block). */
bool op_mesh_prepare_layout(const Context& context, Mesh& out, const Mesh& source, const Layout& layout,
                            const MeshPrepareLayoutArgs& args)
{
    out = source;
    if (!out.vertex_count()) return true;
    if (args.channel >= AGES_CUSTOM_MAX_UVS || !out.uvs[args.channel].Num() || !layout.grid_x || !layout.grid_y)
        return kernel_fail(context, "prepare layout: no such UV set");
    TArray<FVector2f>& uv = out.uvs[args.channel];
    auto unit = [](float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; };
    if (args.normalize_uvs && layout.strategy != 2 /* overlay */)
        for (FVector2f& t : uv) t = FVector2f(unit(t.X), unit(t.Y));

    const uint32_t count = out.vertex_count();
    auto cell = [](float v, uint32_t grid) {
        const float c = v * float(grid);
        return c > 0.0f ? (c < float(grid) ? uint32_t(c) : grid - 1) : 0u;
    };
    TArray<int32> chosen; /* block index per vertex, -1 none */
    for (uint32_t v = 0; v < count; ++v) {
        const uint32_t x = cell(uv[int32(v)].X, layout.grid_x), y = cell(uv[int32(v)].Y, layout.grid_y);
        int32 found = -1;
        for (int32 i = 0; i < layout.blocks.Num() && found < 0; ++i) {
            const Block& block = layout.blocks[i];
            if (x >= block.min_x && x < uint32_t(block.min_x) + block.size_x && y >= block.min_y &&
                y < uint32_t(block.min_y) + block.size_y)
                found = i;
        }
        chosen.Add(found);
    }

    if (args.clamp_islands && layout.blocks.Num()) clamp_uv_islands(out.indices, out.positions, layout, uv, chosen);

    out.block_ids.Empty();
    for (uint32_t v = 0; v < count; ++v) {
        if (chosen[int32(v)] < 0) {
            out.block_ids.Add(args.all_vertices_in_block ? 0u : NO_BLOCK);
            continue;
        }
        const Block& block = layout.blocks[chosen[int32(v)]];
        out.block_ids.Add(uint32(block.id));
        FVector2f& t = uv[int32(v)];
        const float min_x = float(block.min_x) / float(layout.grid_x), min_y = float(block.min_y) / float(layout.grid_y);
        const float size_x = float(block.size_x) / float(layout.grid_x), size_y = float(block.size_y) / float(layout.grid_y);
        t = FVector2f((t.X - min_x) / size_x, (t.Y - min_y) / size_y);
    }
    return true;
}

bool op_mesh_apply_layout(const Context& context, Mesh& out, const Mesh& source, const Layout& layout, uint32_t channel)
{
    out = source;
    if (channel >= AGES_CUSTOM_MAX_UVS || !out.uvs[channel].Num() || !out.block_ids.Num()) return true;
    if (!layout.grid_x || !layout.grid_y) return kernel_fail(context, "apply layout: empty grid");
    TArray<uint8> missing;
    missing.SetNumZeroed(int32(out.vertex_count()));
    bool any_missing = false;
    for (uint32_t v = 0; v < out.vertex_count(); ++v) {
        const Block* found = nullptr;
        for (const Block& block : layout.blocks)
            if (uint32(block.id) == out.block_ids[int32(v)]) { found = &block; break; }
        if (!found) {
            missing[int32(v)] = 1;
            any_missing = true;
            continue;
        }
        FVector2f& t = out.uvs[channel][int32(v)];
        t.X = t.X * (float(found->size_x) / layout.grid_x) + float(found->min_x) / layout.grid_x;
        t.Y = t.Y * (float(found->size_y) / layout.grid_y) + float(found->min_y) / layout.grid_y;
    }
    if (any_missing) remove_culled(out, missing, true);
    return true;
}

bool op_mesh_extract_blocks(const Context&, Mesh& out, const Mesh& source, uint32_t, const uint64_t* block_ids,
                            uint32_t block_count)
{
    out = source;
    if (!out.block_ids.Num()) return true;
    TArray<uint8> culled;
    culled.SetNumZeroed(int32(out.vertex_count()));
    for (uint32_t v = 0; v < out.vertex_count(); ++v) {
        const uint32 id = out.block_ids[int32(v)];
        bool keep = !block_count && id != NO_BLOCK;
        for (uint32_t i = 0; i < block_count && !keep; ++i) keep = uint32(block_ids[i]) == id;
        culled[int32(v)] = !keep;
    }
    remove_culled(out, culled, true);
    return true;
}

bool op_mesh_mask_clip_mesh(const Context& context, Mesh& out, const Mesh& source, const Mesh& clip)
{
    TArray<uint8> hit;
    hit.SetNumZeroed(int32(source.vertex_count()));
    for_range(context, source.vertex_count(), 64, [&](uint32_t begin, uint32_t end) {
        for (uint32_t v = begin; v < end; ++v) hit[int32(v)] = inside(clip, source.positions[int32(v)]);
    });
    for (uint32_t v = 0; v < source.vertex_count(); ++v)
        if (hit[int32(v)]) add_to_mask(out, source, v);
    return true;
}

bool op_mesh_mask_diff(const Context&, Mesh& out, const Mesh& source, const Mesh& removed)
{
    TMap<uint32, uint8> ids;
    for (uint32 id : removed.vertex_ids) ids.Add(id, uint8(1));
    for (uint32_t v = 0; v < source.vertex_count(); ++v)
        if (ids.Find(source.vertex_ids.Num() ? source.vertex_ids[int32(v)] : uint32(v))) add_to_mask(out, source, v);
    return true;
}

bool op_mesh_remove_mask(const Context&, Mesh& out, const Mesh& source, const Mesh& mask, uint32_t cull)
{
    TMap<uint32, uint8> ids;
    for (uint32 id : mask.vertex_ids) ids.Add(id, uint8(1));
    out = source;
    TArray<uint8> culled;
    culled.SetNumZeroed(int32(out.vertex_count()));
    for (uint32_t v = 0; v < out.vertex_count(); ++v)
        culled[int32(v)] = ids.Find(out.vertex_ids.Num() ? out.vertex_ids[int32(v)] : uint32(v)) != nullptr;
    remove_culled(out, culled, cull == 0);
    return true;
}

bool op_mesh_clip_with_mesh(const Context& context, Mesh& out, const Mesh& source, const Mesh& clip, uint32_t cull)
{
    Mesh mask;
    if (!op_mesh_mask_clip_mesh(context, mask, source, clip)) return false;
    return op_mesh_remove_mask(context, out, source, mask, cull);
}

/* As UE (MeshDifference): `out` is `base` with one morph (name id 0) holding the
 * vertices, matched by index, whose position or normal differs in `target`. The
 * morph is empty when the meshes differ in vertex or index count. */
bool op_mesh_difference(const Context&, Mesh& out, const Mesh& base, const Mesh& target)
{
    Morph morph;
    morph.name_id = 0;
    const uint32_t count = base.vertex_count();
    const bool comparable = count == target.vertex_count() && base.indices.Num() == target.indices.Num();
    const bool normals = comparable && base.normals.Num() && target.normals.Num();
    auto differs = [](float d) { return d > 1e-8f || d < -1e-8f; };
    for (uint32_t v = 0; comparable && v < count; ++v) {
        MorphDelta delta = {};
        delta.vertex_id = base.vertex_ids.Num() ? base.vertex_ids[int32(v)] : uint32(v);
        const FVector3f &p = base.positions[int32(v)], &q = target.positions[int32(v)];
        delta.position[0] = q.X - p.X;
        delta.position[1] = q.Y - p.Y;
        delta.position[2] = q.Z - p.Z;
        if (normals) {
            const FVector3f &m = base.normals[int32(v)], &o = target.normals[int32(v)];
            delta.normal[0] = o.X - m.X;
            delta.normal[1] = o.Y - m.Y;
            delta.normal[2] = o.Z - m.Z;
        }
        bool changed = false;
        for (int k = 0; k < 3; ++k) changed = changed || differs(delta.position[k]) || differs(delta.normal[k]);
        if (changed) morph.deltas.Add(delta);
    }
    out = base;
    out.morphs.Empty();
    out.morphs.Add(morph);
    return true;
}

/* `out` carries the optional streams `format` has; ones the source lacks are
 * filled with defaults. */
bool op_mesh_format(const Context&, Mesh& out, const Mesh& source, const Mesh& format, uint32_t)
{
    out = source;
    const int32 count = int32(source.vertex_count());
    auto match = [count](auto& stream, bool wanted, const auto& fill) {
        if (!wanted) stream.Empty();
        else if (!stream.Num())
            for (int32 i = 0; i < count; ++i) stream.Add(fill);
    };
    match(out.normals, format.normals.Num() != 0, FVector3f(0, 0, 1));
    match(out.tangents, format.tangents.Num() != 0, FVector4f(1, 0, 0, 1));
    match(out.colors, format.colors.Num() != 0, FVector4f(1, 1, 1, 1));
    for (uint32_t i = 0; i < AGES_CUSTOM_MAX_UVS; ++i) match(out.uvs[i], format.uvs[i].Num() != 0, FVector2f(0, 0));
    return true;
}

/* matrix is column-major with column vectors. As UE's MeshTransform: positions by
 * the matrix, normals and tangents by its inverse transpose; the winding is kept,
 * mirrored or not. */
bool op_mesh_transform(const Context&, Mesh& out, const Mesh& source, const float* m)
{
    out = source;
    for (FVector3f& p : out.positions)
        p = FVector3f(m[0] * p.X + m[4] * p.Y + m[8] * p.Z + m[12], m[1] * p.X + m[5] * p.Y + m[9] * p.Z + m[13],
                      m[2] * p.X + m[6] * p.Y + m[10] * p.Z + m[14]);
    /* Cofactors of the 3x3 part: the inverse transpose times the determinant. */
    const float c[9] = {m[5] * m[10] - m[6] * m[9], m[6] * m[8] - m[4] * m[10], m[4] * m[9] - m[5] * m[8],
                        m[2] * m[9] - m[1] * m[10], m[0] * m[10] - m[2] * m[8], m[1] * m[8] - m[0] * m[9],
                        m[1] * m[6] - m[2] * m[5], m[2] * m[4] - m[0] * m[6], m[0] * m[5] - m[1] * m[4]};
    const float det = m[0] * c[0] + m[4] * c[3] + m[8] * c[6];
    const float sign = det < 0.0f ? -1.0f : 1.0f;
    auto direction = [&](float x, float y, float z, const FVector3f& fallback) {
        return normalized(sign * (c[0] * x + c[1] * y + c[2] * z), sign * (c[3] * x + c[4] * y + c[5] * z),
                          sign * (c[6] * x + c[7] * y + c[8] * z), fallback);
    };
    for (FVector3f& n : out.normals) n = direction(n.X, n.Y, n.Z, n);
    for (FVector4f& t : out.tangents) {
        const FVector3f r = direction(t.X, t.Y, t.Z, FVector3f(t.X, t.Y, t.Z));
        t = FVector4f(r.X, r.Y, r.Z, t.W);
    }
    return true;
}

} // namespace custom
} // namespace ages
