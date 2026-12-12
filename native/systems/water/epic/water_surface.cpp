// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/Water/Source/Runtime/Private/WaterQuadTree.cpp, Engine/Plugins/Experimental/Water/Source/Runtime/Public/WaterQuadTree.h, Engine/Plugins/Experimental/Water/Source/Runtime/Private/WaterMeshSceneProxy.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
#include "src/water_core.h"

#include <string.h>

#include "ages/core/dmath.hpp"

// FWaterQuadTree. Coordinates are in the wave plane, relative to the surface
// centre. Left out: transition materials between bodies, node pruning (a memory
// optimisation; selection recurses the real children instead), occlusion
// culling and the GPU quadtree.

namespace ages {
namespace water {

namespace {

constexpr uint32_t kMaxNodes = 1u << 21; // building fails beyond this

struct Node {
    float min_x, min_y, size_x, size_y;
    float min_z, max_z;
    int32_t body;         // footprint index, -1 none
    uint32_t children[4]; // 0 = none (node 0 is the root)
    uint32_t same;        // IsSubtreeSameWaterBody
    uint32_t complete;    // HasCompleteSubtree
};

struct TreeBody {
    int32_t type, priority;
    uint32_t body_index;
    float surface_height;
};

struct Point {
    float x, y;
};

struct Box {
    float min_x, min_y, max_x, max_y;
};

float abs_f(float v) { return v < 0.0f ? -v : v; }

} // namespace

struct SurfaceTree {
    Allocator memory;
    ages_water_surface_desc desc;
    Node* nodes;
    uint32_t count, capacity;
    TreeBody* bodies;
    uint32_t body_count;
    int32_t depth;
    float leaf;
    bool failed;
};

namespace {

template <class T>
T* take(const Allocator& memory, uint32_t n)
{
    return static_cast<T*>(memory.alloc(memory.user, uint64_t(n ? n : 1) * sizeof(T), alignof(T)));
}

void give(const Allocator& memory, void* p)
{
    if (p) memory.free(memory.user, p);
}

uint32_t add_node(SurfaceTree& tree, float min_x, float min_y, float size_x, float size_y, float min_z, float max_z)
{
    if (tree.count == tree.capacity) {
        const uint32_t capacity = tree.capacity ? tree.capacity * 2 : 256;
        Node* nodes = capacity <= kMaxNodes ? take<Node>(tree.memory, capacity) : nullptr;
        if (!nodes) {
            tree.failed = true;
            return 0;
        }
        if (tree.count) memcpy(nodes, tree.nodes, size_t(tree.count) * sizeof(Node));
        give(tree.memory, tree.nodes);
        tree.nodes = nodes;
        tree.capacity = capacity;
    }
    const Node node = {min_x, min_y, size_x, size_y, min_z, max_z, -1, {0, 0, 0, 0}, 0, 0};
    tree.nodes[tree.count] = node;
    return tree.count++;
}

bool overlaps(float min_x, float min_y, float size_x, float size_y, const Box& b)
{
    return !(min_x > b.max_x || b.min_x > min_x + size_x || min_y > b.max_y || b.min_y > min_y + size_y);
}

// FNode::AddNodes. Nodes are addressed by index: the array may move.
void add_nodes(SurfaceTree& tree, uint32_t index, const Box& mesh, const Box& water, float min_z, float max_z,
               int32_t body, int32_t level)
{
    {
        Node& node = tree.nodes[index];
        if (min_z < node.min_z) node.min_z = min_z;
        if (max_z > node.max_z) node.max_z = max_z;
        if (node.body < 0 || tree.bodies[body].priority >= tree.bodies[node.body].priority) node.body = body;
        node.same = 1;
        node.complete = 1;
    }
    if (level == 0) return;
    const float half_x = tree.nodes[index].size_x * 0.5f, half_y = tree.nodes[index].size_y * 0.5f;
    int32_t first_body = -2;
    uint32_t same = 1, complete = 1;
    for (int i = 0; i < 4; ++i) {
        uint32_t child = tree.nodes[index].children[i];
        if (child) {
            const Node& c = tree.nodes[child];
            if (overlaps(c.min_x, c.min_y, c.size_x, c.size_y, water))
                add_nodes(tree, child, mesh, water, min_z, max_z, body, level - 1);
        } else {
            const float x = tree.nodes[index].min_x + ((i & 1) ? half_x : 0.0f);
            const float y = tree.nodes[index].min_y + ((i & 2) ? half_y : 0.0f);
            if (overlaps(x, y, half_x, half_y, water) && overlaps(x, y, half_x, half_y, mesh)) {
                child = add_node(tree, x, y, half_x, half_y, min_z, max_z);
                if (tree.failed) return;
                tree.nodes[index].children[i] = child;
                add_nodes(tree, child, mesh, water, min_z, max_z, body, level - 1);
            }
        }
        if (tree.failed) return;
        if (!child) {
            complete = 0;
            continue;
        }
        const Node& c = tree.nodes[child];
        if (first_body == -2) first_body = c.body;
        if (!c.same || c.body != first_body) same = 0;
        if (!c.complete) complete = 0;
    }
    tree.nodes[index].same = same;
    tree.nodes[index].complete = complete;
}

float area_of(const Point* p, uint32_t n)
{
    float twice = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        const Point &a = p[i], &b = p[(i + 1) % n];
        twice += (a.x - p[0].x) * (b.y - p[0].y) - (b.x - p[0].x) * (a.y - p[0].y);
    }
    return abs_f(twice) * 0.5f;
}

// One side of SplitPolyWithLine: keep sign * (coordinate - at) >= 0. `out`
// holds at least 2 n points. axis 0 = x, 1 = y.
uint32_t clip(const Point* p, uint32_t n, int axis, float at, float sign, Point* out)
{
    uint32_t m = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const Point &a = p[i], &b = p[(i + 1) % n];
        const float da = sign * ((axis ? a.y : a.x) - at), db = sign * ((axis ? b.y : b.x) - at);
        if (da >= 0.0f) out[m++] = a;
        if ((da > 0.0f && db < 0.0f) || (da < 0.0f && db > 0.0f)) {
            const float t = da / (da - db);
            const Point q = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            out[m++] = q;
        }
    }
    return m;
}

struct Area {
    SurfaceTree* tree;
    Box mesh;
    float min_z, max_z;
    int32_t body;
    bool ocean; // the polygon is land, water is outside it
};

void fill(const Area& area, const Box& box)
{
    const float shrink = area.tree->leaf * (area.ocean ? 0.25f : 0.01f);
    const Box water = {box.min_x + shrink, box.min_y + shrink, box.max_x - shrink, box.max_y - shrink};
    add_nodes(*area.tree, 0, area.mesh, water, area.min_z, area.max_z, area.body, area.tree->depth);
}

// AddOceanRecursive and AddLakeRecursive: halve the box until a half is wholly
// water or wholly dry.
void add_area(const Area& area, const Point* poly, uint32_t n, const Box& box, bool split_y, int32_t depth)
{
    SurfaceTree& tree = *area.tree;
    if (tree.failed || box.min_x > area.mesh.max_x || box.min_y > area.mesh.max_y) return;
    const float box_area = (box.max_x - box.min_x) * (box.max_y - box.min_y);
    const float epsilon = box_area * 0.0001f;
    if (depth == 0) {
        const float covered = n >= 3 ? area_of(poly, n) : 0.0f;
        if (area.ocean ? covered < box_area - epsilon : covered > 0.0f) fill(area, box);
        return;
    }
    Point* part = take<Point>(tree.memory, 2 * n);
    if (!part) {
        tree.failed = true;
        return;
    }
    const int axis = split_y ? 1 : 0;
    const float middle = split_y ? 0.5f * (box.min_y + box.max_y) : 0.5f * (box.min_x + box.max_x);
    for (int side = 0; side < 2 && !tree.failed; ++side) {
        Box half = box;
        if (side == 0) (split_y ? half.min_y : half.min_x) = middle;
        else (split_y ? half.max_y : half.max_x) = middle;
        const uint32_t m = clip(poly, n, axis, middle, side == 0 ? 1.0f : -1.0f, part);
        const float covered = m >= 3 ? area_of(part, m) : 0.0f;
        if (area.ocean) {
            if (covered > epsilon) add_area(area, part, m, half, !split_y, depth - 1);
            else fill(area, half);
        } else {
            const float half_area = box_area * 0.5f;
            if (covered > half_area - epsilon) fill(area, half);
            else if (covered > 0.0f) add_area(area, part, m, half, !split_y, depth - 1);
        }
    }
    give(tree.memory, part);
}

// ---- selection ---------------------------------------------------------------

struct Traversal {
    const SurfaceTree* tree;
    const Frame* frame;
    const ages_water_select_params* params;
    float center_height, camera_x, camera_y, morph;
    int32_t lowest_lod;
    ages_water_tile* out;
    uint32_t capacity, count;
};

ages_vec3 world_at(const Traversal& t, float x, float y, float height)
{
    return dmath::add(t.tree->desc.center,
                      dmath::add(dmath::add(dmath::scale(t.frame->forward, x), dmath::scale(t.frame->right, y)),
                                 dmath::scale(t.frame->up, height - t.center_height)));
}

bool in_frustum(const Traversal& t, float x, float y, float half_x, float half_y, float min_z, float max_z)
{
    const ages_vec3 center = world_at(t, x, y, 0.5f * (min_z + max_z));
    const float half_z = 0.5f * (max_z - min_z);
    for (uint32_t i = 0; i < t.params->plane_count; ++i) {
        const float* p = t.params->planes + 4 * i;
        const ages_vec3 n = dmath::v3(p[0], p[1], p[2]);
        const float radius = abs_f(dmath::dot(n, t.frame->forward)) * half_x +
                             abs_f(dmath::dot(n, t.frame->right)) * half_y + abs_f(dmath::dot(n, t.frame->up)) * half_z;
        if (dmath::dot(n, center) + p[3] < -radius) return false;
    }
    return true;
}

bool visible(const Traversal& t, const Node& n)
{
    const ages_water_surface_desc& d = t.tree->desc;
    if (n.min_x > d.half_extent_forward || n.min_x + n.size_x < -d.half_extent_forward ||
        n.min_y > d.half_extent_right || n.min_y + n.size_y < -d.half_extent_right)
        return false;
    return in_frustum(t, n.min_x + 0.5f * n.size_x, n.min_y + 0.5f * n.size_y, 0.5f * n.size_x, 0.5f * n.size_y,
                      n.min_z, n.max_z);
}

// CanRender, with no forced collapse.
bool can_render(const Node& n) { return n.body >= 0 && n.same && n.complete; }

void emit(Traversal& t, const ages_water_tile& tile)
{
    if (t.count < t.capacity) t.out[t.count] = tile;
    ++t.count;
}

// AddNodeForRender.
void render(Traversal& t, const Node& n, int32_t density, int32_t lod)
{
    const TreeBody& body = t.tree->bodies[n.body];
    const int32_t densities = int32_t(t.tree->desc.lod_count);
    const int32_t index = density < densities - 1 ? density : densities - 1;
    const float height = body.type == AGES_WATER_BODY_RIVER ? n.max_z : body.surface_height;
    ages_water_tile tile = {};
    tile.center = world_at(t, n.min_x + 0.5f * n.size_x, n.min_y + 0.5f * n.size_y, height);
    tile.height_morph = lod == t.lowest_lod ? t.morph : 0.0f;
    tile.size_forward = n.size_x;
    tile.size_right = n.size_y;
    tile.lod = uint32_t(lod);
    tile.density = uint32_t(index);
    tile.body_index = body.body_index;
    if (index != densities - 1) tile.flags |= AGES_WATER_TILE_MORPH;
    if (index < densities - 2) tile.flags |= AGES_WATER_TILE_MORPH_TWICE;
    emit(t, tile);
}

// SelectLODRefinement: the level is fixed, split until the node can be drawn.
void refine(Traversal& t, uint32_t index, int32_t density, int32_t lod)
{
    const Node& n = t.tree->nodes[index];
    if (!visible(t, n)) return;
    if (can_render(n)) {
        render(t, n, density, lod);
        return;
    }
    for (int i = 0; i < 4; ++i)
        if (n.children[i]) refine(t, n.children[i], density + 1, lod);
}

// FWaterQuadTree::GetLODDistance with LODScale = lod_scale / 2.
float lod_distance(const SurfaceTree& tree, int32_t level)
{
    return float(1u << (level + 1)) * (0.5f * tree.desc.lod_scale);
}

// SelectLOD.
void select(Traversal& t, uint32_t index, int32_t level)
{
    const Node& n = t.tree->nodes[index];
    if (!visible(t, n)) return;
    const float dx = t.camera_x < n.min_x ? n.min_x - t.camera_x
                                          : (t.camera_x > n.min_x + n.size_x ? t.camera_x - n.min_x - n.size_x : 0.0f);
    const float dy = t.camera_y < n.min_y ? n.min_y - t.camera_y
                                          : (t.camera_y > n.min_y + n.size_y ? t.camera_y - n.min_y - n.size_y : 0.0f);
    const float distance = dmath::sqrt(dx * dx + dy * dy);

    if (distance > lod_distance(*t.tree, level)) {
        if (can_render(n)) render(t, n, 1, level + 1);
        else
            for (int i = 0; i < 4; ++i)
                if (n.children[i]) refine(t, n.children[i], 2, level + 1);
        return;
    }
    if (level == 0) {
        if (can_render(n)) render(t, n, 0, level);
        return;
    }
    if (distance > lod_distance(*t.tree, level - 1) || level == t.lowest_lod) {
        if (can_render(n)) render(t, n, 0, level);
        else
            for (int i = 0; i < 4; ++i)
                if (n.children[i]) refine(t, n.children[i], 1, level);
        return;
    }
    for (int i = 0; i < 4; ++i)
        if (n.children[i]) select(t, n.children[i], level - 1);
}

// AddFarMesh: eight quads around the zone, at the ocean's height.
void far_mesh(Traversal& t)
{
    const ages_water_surface_desc& d = t.tree->desc;
    if (!(d.far_extent > 0.0f)) return;
    const TreeBody* ocean = nullptr;
    for (uint32_t i = 0; i < t.tree->body_count && !ocean; ++i)
        if (t.tree->bodies[i].type == AGES_WATER_BODY_OCEAN) ocean = &t.tree->bodies[i];
    if (!ocean) return;
    static const int kOffsets[8][2] = {{-1, 1}, {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}};
    for (int i = 0; i < 8; ++i) {
        const int ox = kOffsets[i][0], oy = kOffsets[i][1];
        const float x = float(ox) * (d.half_extent_forward + 0.5f * d.far_extent);
        const float y = float(oy) * (d.half_extent_right + 0.5f * d.far_extent);
        ages_water_tile tile = {};
        tile.size_forward = ox ? d.far_extent : 2.0f * d.half_extent_forward;
        tile.size_right = oy ? d.far_extent : 2.0f * d.half_extent_right;
        if (!in_frustum(t, x, y, 0.5f * tile.size_forward, 0.5f * tile.size_right, ocean->surface_height,
                        ocean->surface_height))
            continue;
        tile.center = world_at(t, x, y, ocean->surface_height);
        tile.lod = uint32_t(t.tree->depth);
        tile.density = d.lod_count - 1;
        tile.body_index = ocean->body_index;
        tile.flags = AGES_WATER_TILE_FAR;
        emit(t, tile);
    }
}

} // namespace

// InitTree, then AddOcean / AddLake / river segment boxes per body.
SurfaceTree* surface_tree_build(const Allocator& memory, const Frame&, const ages_water_surface_desc& desc,
                                const Footprint* footprints, uint32_t count)
{
    SurfaceTree* tree = take<SurfaceTree>(memory, 1);
    if (!tree) return nullptr;
    *tree = SurfaceTree{memory, desc, nullptr, 0, 0, nullptr, count, 0, desc.tile_size, false};

    const float tiles_x = 2.0f * desc.half_extent_forward / desc.tile_size;
    const float tiles_y = 2.0f * desc.half_extent_right / desc.tile_size;
    const float longest = tiles_x > tiles_y ? tiles_x : tiles_y;
    uint32_t side = 1;
    while (float(side) < longest && side < 8192u) {
        side *= 2;
        ++tree->depth;
    }
    const float root = float(side) * desc.tile_size;
    const Box mesh = {-desc.half_extent_forward, -desc.half_extent_right, desc.half_extent_forward,
                      desc.half_extent_right};
    tree->bodies = take<TreeBody>(memory, count);
    if (!tree->bodies) tree->failed = true;
    if (!tree->failed) add_node(*tree, mesh.min_x, mesh.min_y, root, root, 3.0e38f, -3.0e38f);

    for (uint32_t i = 0; i < count && !tree->failed; ++i) {
        const Footprint& f = footprints[i];
        tree->bodies[i] = TreeBody{f.type, f.priority, f.body_index, f.surface_height};
        if (f.type == AGES_WATER_BODY_RIVER) {
            for (uint32_t k = 0; k + 1 < f.point_count && !tree->failed; ++k) {
                const float ax = f.points[2 * k], ay = f.points[2 * k + 1];
                const float bx = f.points[2 * k + 2], by = f.points[2 * k + 3];
                const float half = 0.5f * (f.widths[k] > f.widths[k + 1] ? f.widths[k] : f.widths[k + 1]);
                // Long segments in leaf-sized pieces, so a diagonal one stays narrow.
                const float length = dmath::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
                uint32_t pieces = 1;
                while (pieces < 1024u && length > float(pieces) * desc.tile_size) pieces *= 2;
                for (uint32_t j = 0; j < pieces && !tree->failed; ++j) {
                    const float t0 = float(j) / float(pieces), t1 = float(j + 1) / float(pieces);
                    const float x0 = ax + (bx - ax) * t0, x1 = ax + (bx - ax) * t1;
                    const float y0 = ay + (by - ay) * t0, y1 = ay + (by - ay) * t1;
                    const Box water = {(x0 < x1 ? x0 : x1) - half, (y0 < y1 ? y0 : y1) - half,
                                       (x0 < x1 ? x1 : x0) + half, (y0 < y1 ? y1 : y0) + half};
                    if (overlaps(mesh.min_x, mesh.min_y, root, root, water))
                        add_nodes(*tree, 0, mesh, water, f.min_height, f.max_height, int32_t(i), tree->depth);
                }
            }
            continue;
        }
        // Clip the outline to the root square, so areas compare with box areas.
        Point* a = take<Point>(memory, 16 * f.point_count);
        Point* b = take<Point>(memory, 16 * f.point_count);
        if (!a || !b) {
            tree->failed = true;
        } else {
            for (uint32_t k = 0; k < f.point_count; ++k) a[k] = Point{f.points[2 * k], f.points[2 * k + 1]};
            uint32_t n = clip(a, f.point_count, 0, mesh.min_x, 1.0f, b);
            n = clip(b, n, 0, mesh.min_x + root, -1.0f, a);
            n = clip(a, n, 1, mesh.min_y, 1.0f, b);
            n = clip(b, n, 1, mesh.min_y + root, -1.0f, a);
            const Area area = {tree, mesh, f.min_height, f.max_height, int32_t(i),
                               f.type == AGES_WATER_BODY_OCEAN};
            const Box box = {mesh.min_x, mesh.min_y, mesh.min_x + root, mesh.min_y + root};
            add_area(area, a, n, box, true, tree->depth * 2);
        }
        give(memory, a);
        give(memory, b);
    }

    if (tree->failed) {
        surface_tree_destroy(tree);
        return nullptr;
    }
    return tree;
}

void surface_tree_destroy(SurfaceTree* tree)
{
    if (!tree) return;
    const Allocator memory = tree->memory;
    give(memory, tree->nodes);
    give(memory, tree->bodies);
    give(memory, tree);
}

// FViewWaterQuadTree::GetWaterLODParams and BuildWaterTileInstanceData.
uint32_t surface_tree_select(const SurfaceTree& tree, const Frame& frame, const ages_water_select_params& params,
                             ages_water_tile* out, uint32_t capacity)
{
    Traversal t = {&tree, &frame, &params, 0, 0, 0, 0, 0, out, capacity, 0};
    t.center_height = dmath::dot(tree.desc.center, frame.up);
    const ages_vec3 relative = dmath::sub(params.camera, tree.desc.center);
    t.camera_x = dmath::dot(relative, frame.forward);
    t.camera_y = dmath::dot(relative, frame.right);

    // The finest level in use rises with the camera's height over the water.
    float water = t.center_height;
    for (uint32_t index = 0;;) {
        const Node& n = tree.nodes[index];
        if (n.body >= 0 && n.same) {
            const TreeBody& body = tree.bodies[n.body];
            water = body.type == AGES_WATER_BODY_RIVER ? n.max_z : body.surface_height;
            break;
        }
        uint32_t next = 0;
        for (int i = 0; i < 4 && !next; ++i) {
            const uint32_t c = n.children[i];
            if (c && t.camera_x >= tree.nodes[c].min_x && t.camera_x <= tree.nodes[c].min_x + tree.nodes[c].size_x &&
                t.camera_y >= tree.nodes[c].min_y && t.camera_y <= tree.nodes[c].min_y + tree.nodes[c].size_y)
                next = c;
        }
        if (!next) break;
        index = next;
    }
    float levels = abs_f(dmath::dot(params.camera, frame.up) - water) / (0.5f * tree.desc.lod_scale);
    levels = (levels > 2.0f ? levels - 2.0f : 0.0f) * 2.0f;
    float lod = levels > 1.0f ? log2_det(levels) : 0.0f;
    const float last = tree.depth > 0 ? float(tree.depth - 1) : 0.0f;
    if (lod > last) lod = last;
    t.lowest_lod = int32_t(lod);
    t.morph = lod - float(t.lowest_lod);

    select(t, 0, tree.depth);
    far_mesh(t);
    return t.count;
}

} // namespace water
} // namespace ages
