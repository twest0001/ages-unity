// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosSpatialPartitions/Public/ChaosSpatialPartitions/ISpatialPartition.h,
//           Collections/DefaultSpatialPartitionCollection.h, Library/DynamicAabbTree.h, Library/StaticAabbTree.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: one balanced AABB tree per category, one entry per leaf. The static tree is
// kept usable at all times and improved by tick(): rebuilt top-down when the budget is
// 0, otherwise a few leaves are reinserted per step. Leaves are always tested with the
// entry's own bounds, so results do not depend on the tree's shape; only the order a
// visitor sees them in does. max_leaf_elements is not used.
// collect_pairs finds dynamic-dynamic pairs by sort and sweep over the entries' own
// bounds instead of one tree query per entry (the same pair set, much less pointer
// chasing), along the axis whose estimated candidate count is smallest, and sorts
// packed pair keys; the tree walk stays as the fallback.

#include <float.h>

#include "ages/phys/spatial.hpp"

#include "ages/core/array.hpp"

#include "../queries/primitives.hpp"
#include "systems/phys/common/sort.hpp"

namespace ages {
namespace phys {
namespace {

constexpr int32_t kNone = -1;
constexpr int32_t kStack = 128;    // far above the height of a balanced tree
constexpr uint32_t kTrees = 3;     // by SpatialCategory

struct Node {
    AABB3 box;
    int32_t parent;       // next free node while unused
    int32_t child[2];     // child[0] == kNone: leaf
    int32_t height;
    uint32_t entry;       // leaves only
};

struct Entry {
    uint64_t user_data;
    AABB3 bounds;
    int32_t node;         // kNone: free slot
    uint32_t next_free;
    uint8_t category;
    uint8_t _pad0[7];
};

AABB3 merged(const AABB3& a, const AABB3& b)
{
    AABB3 r = a;
    r.grow_to_include(b);
    return r;
}
Real area(const AABB3& b)
{
    const Vec3 e = b.extents();
    return e.x * e.y + e.y * e.z + e.z * e.x;
}
bool contains(const AABB3& outer, const AABB3& inner) { return outer.contains(inner.min) && outer.contains(inner.max); }

struct Tree {
    Array<Node> nodes;
    int32_t root = kNone;
    int32_t free_head = kNone;
    uint32_t leaves = 0;

    void init(Host host) { nodes.init(host); }
    // Room for one more leaf and its parent, so an insert cannot fail halfway.
    bool reserve_insert() { return nodes.reserve(nodes.size() + 2); }
    int32_t alloc()
    {
        int32_t i = free_head;
        if (i != kNone) {
            free_head = nodes[uint32_t(i)].parent;
        } else {
            i = int32_t(nodes.size());
            if (!nodes.push(Node())) return kNone;
        }
        Node& n = nodes[uint32_t(i)];
        n.parent = n.child[0] = n.child[1] = kNone;
        n.height = 0;
        n.entry = 0;
        return i;
    }
    void release(int32_t i)
    {
        nodes[uint32_t(i)].parent = free_head;
        free_head = i;
    }
    Node& at(int32_t i) { return nodes[uint32_t(i)]; }
    const Node& at(int32_t i) const { return nodes[uint32_t(i)]; }
    bool is_leaf(int32_t i) const { return at(i).child[0] == kNone; }

    void refit(int32_t i)
    {
        Node& n = at(i);
        const Node &a = at(n.child[0]), &b = at(n.child[1]);
        n.box = merged(a.box, b.box);
        n.height = 1 + (a.height > b.height ? a.height : b.height);
    }
    void replace_child(int32_t parent, int32_t from, int32_t to)
    {
        if (parent == kNone) {
            root = to;
            return;
        }
        at(parent).child[at(parent).child[0] == from ? 0 : 1] = to;
    }
    // Rotate a grandchild up when one side is two levels taller. Returns the node
    // now at this position.
    int32_t balance(int32_t i)
    {
        if (is_leaf(i) || at(i).height < 2) return i;
        const int32_t lean = at(at(i).child[1]).height - at(at(i).child[0]).height;
        if (lean >= -1 && lean <= 1) return i;
        const int32_t side = lean > 1 ? 1 : 0;
        const int32_t up = at(i).child[side];
        const int32_t a = at(up).child[0], b = at(up).child[1];
        const int32_t tall = at(a).height >= at(b).height ? a : b;
        const int32_t low = tall == a ? b : a;
        // up takes i's place; i keeps its short child and adopts up's short child.
        at(up).parent = at(i).parent;
        replace_child(at(i).parent, i, up);
        at(up).child[0] = i;
        at(up).child[1] = tall;
        at(i).parent = up;
        at(i).child[side] = low;
        at(low).parent = i;
        refit(i);
        refit(up);
        return up;
    }
    void fix_upwards(int32_t i)
    {
        while (i != kNone) {
            refit(i);
            i = balance(i);
            i = at(i).parent;
        }
    }
    // Surface-area-heuristic descent to the cheapest sibling.
    void insert_leaf(int32_t leaf)
    {
        ++leaves;
        if (root == kNone) {
            root = leaf;
            at(leaf).parent = kNone;
            return;
        }
        const AABB3 box = at(leaf).box;
        int32_t i = root;
        while (!is_leaf(i)) {
            const Real combined = area(merged(at(i).box, box));
            const Real here = 2 * combined;
            const Real inherited = 2 * (combined - area(at(i).box));
            Real cost[2];
            for (int32_t k = 0; k < 2; ++k) {
                const int32_t c = at(i).child[k];
                cost[k] = area(merged(at(c).box, box)) - (is_leaf(c) ? Real(0) : area(at(c).box)) + inherited;
            }
            if (here < cost[0] && here < cost[1]) break;
            i = at(i).child[cost[1] < cost[0] ? 1 : 0];
        }
        const int32_t parent = alloc();    // reserved by the caller
        const int32_t old = at(i).parent;
        at(parent).parent = old;
        at(parent).child[0] = i;
        at(parent).child[1] = leaf;
        replace_child(old, i, parent);
        at(i).parent = parent;
        at(leaf).parent = parent;
        fix_upwards(parent);
    }
    // Unlink the leaf; its node stays allocated.
    void remove_leaf(int32_t leaf)
    {
        --leaves;
        if (leaf == root) {
            root = kNone;
            return;
        }
        const int32_t parent = at(leaf).parent;
        const int32_t grand = at(parent).parent;
        const int32_t sibling = at(parent).child[at(parent).child[0] == leaf ? 1 : 0];
        replace_child(grand, parent, sibling);
        at(sibling).parent = grand;
        release(parent);
        fix_upwards(grand);
    }
    // Top-down median build over the leaf nodes in work[0, count).
    int32_t build(int32_t* work, uint32_t count)
    {
        if (count == 1) return work[0];
        AABB3 centres = AABB3::empty_aabb();
        for (uint32_t i = 0; i < count; ++i) centres.grow_to_include(at(work[i]).box.center());
        const Vec3 e = centres.extents();
        const int32_t axis = e[0] >= e[1] && e[0] >= e[2] ? 0 : (e[1] >= e[2] ? 1 : 2);
        core::heap_sort(work, count, [&](int32_t a, int32_t b) {
            const Real ca = at(a).box.center()[axis], cb = at(b).box.center()[axis];
            return ca < cb || (ca == cb && at(a).entry < at(b).entry);
        });
        const uint32_t half = count / 2;
        const int32_t left = build(work, half);
        const int32_t right = build(work + half, count - half);
        const int32_t i = alloc();    // the old internal nodes were all released
        at(i).child[0] = left;
        at(i).child[1] = right;
        at(left).parent = at(right).parent = i;
        refit(i);
        return i;
    }
};

struct Impl {
    Host host;
    SpatialPartitionConfig config;
    Tree trees[kTrees];
    Array<Entry> entries;
    uint32_t free_entry = 0xFFFFFFFFu;
    Array<int32_t> work;          // leaf list for a full static rebuild
    uint32_t static_pending = 0;  // entry slots still to refresh (0 budget: dirty flag)
    uint32_t cursor = 0;
    // collect_pairs scratch, kept between calls.
    struct SweepItem {
        Real min, max;            // along the sweep axis
        uint32_t entry;
        uint32_t _pad0;
    };
    Array<SweepItem> sweep;
    Array<uint32_t> loose;        // dynamic entries with a NaN on the sweep axis
    Array<uint64_t> keys, keys_tmp;
};

Impl* impl_of(void* p) { return static_cast<Impl*>(p); }

void static_changed(Impl& impl)
{
    impl.static_pending = impl.config.static_rebuild_budget ? impl.entries.size() : 1;
}

void rebuild_static(Impl& impl)
{
    Tree& tree = impl.trees[uint32_t(SpatialCategory::Static)];
    if (tree.leaves < 3) return;
    if (!impl.work.reserve(tree.leaves)) return;    // the incremental tree stays
    impl.work.clear();
    for (uint32_t i = 0; i < impl.entries.size(); ++i) {
        const Entry& e = impl.entries[i];
        if (e.node != kNone && e.category == uint8_t(SpatialCategory::Static)) impl.work.push(e.node);
    }
    // Release every internal node; the leaves stay where they are.
    int32_t stack[kStack];
    int32_t n = 0;
    stack[n++] = tree.root;
    while (n > 0) {
        const int32_t i = stack[--n];
        if (tree.is_leaf(i)) continue;
        if (n + 2 <= kStack) {
            stack[n++] = tree.at(i).child[0];
            stack[n++] = tree.at(i).child[1];
        }
        tree.release(i);
    }
    tree.root = tree.build(impl.work.data(), impl.work.size());
    tree.at(tree.root).parent = kNone;
}

}  // namespace

bool SpatialPartition::init(const ages_host_api* host, const SpatialPartitionConfig& config)
{
    shutdown();
    const Host h(host);
    Impl* impl = h.create<Impl>();
    if (!impl) return false;
    impl->host = h;
    impl->config = config;
    for (Tree& t : impl->trees) t.init(h);
    impl->entries.init(h);
    impl->work.init(h);
    impl->sweep.init(h, AGES_MEM_GENERAL);
    impl->loose.init(h, AGES_MEM_GENERAL);
    impl->keys.init(h, AGES_MEM_GENERAL);
    impl->keys_tmp.init(h, AGES_MEM_GENERAL);
    impl_ = impl;
    return true;
}

void SpatialPartition::shutdown()
{
    if (!impl_) return;
    const Host host = impl_of(impl_)->host;
    host.destroy(impl_of(impl_));
    impl_ = nullptr;
}

void SpatialPartition::insert(uint64_t user_data, const AABB3& bounds, SpatialCategory category, SpatialHandle& out)
{
    out = SpatialHandle();
    Impl* impl = impl_of(impl_);
    if (!impl || uint32_t(category) >= kTrees) return;
    Tree& tree = impl->trees[uint32_t(category)];
    if (!tree.reserve_insert()) return;
    uint32_t index = impl->free_entry;
    if (index != 0xFFFFFFFFu) {
        impl->free_entry = impl->entries[index].next_free;
    } else {
        index = impl->entries.size();
        if (!impl->entries.push(Entry())) return;
    }
    const int32_t leaf = tree.alloc();
    AABB3 fat = bounds;
    if (category != SpatialCategory::Static) fat.thicken(impl->config.dynamic_fat_margin);
    tree.at(leaf).box = fat;
    tree.at(leaf).entry = index;
    tree.insert_leaf(leaf);
    Entry& e = impl->entries[index];
    e = Entry();
    e.user_data = user_data;
    e.bounds = bounds;
    e.node = leaf;
    e.category = uint8_t(category);
    if (category == SpatialCategory::Static) static_changed(*impl);
    out.index = index;
    out.category = uint8_t(category);
}

void SpatialPartition::update(uint64_t user_data, const AABB3& bounds, SpatialCategory category, SpatialHandle& handle)
{
    Impl* impl = impl_of(impl_);
    if (!impl) return;
    if (handle.index >= impl->entries.size() || impl->entries[handle.index].node == kNone) {
        insert(user_data, bounds, category, handle);
        return;
    }
    Entry& e = impl->entries[handle.index];
    if (e.category != uint8_t(category)) {
        remove(handle);
        insert(user_data, bounds, category, handle);
        return;
    }
    e.user_data = user_data;
    e.bounds = bounds;
    Tree& tree = impl->trees[e.category];
    if (contains(tree.at(e.node).box, bounds)) return;
    AABB3 fat = bounds;
    if (category != SpatialCategory::Static) fat.thicken(impl->config.dynamic_fat_margin);
    tree.remove_leaf(e.node);          // frees the parent the reinsert needs
    tree.at(e.node).box = fat;
    tree.insert_leaf(e.node);
    if (category == SpatialCategory::Static) static_changed(*impl);
}

void SpatialPartition::remove(SpatialHandle& handle)
{
    Impl* impl = impl_of(impl_);
    if (impl && handle.index < impl->entries.size() && impl->entries[handle.index].node != kNone) {
        Entry& e = impl->entries[handle.index];
        Tree& tree = impl->trees[e.category];
        tree.remove_leaf(e.node);
        tree.release(e.node);
        e.node = kNone;
        e.next_free = impl->free_entry;
        impl->free_entry = handle.index;
        if (e.category == uint8_t(SpatialCategory::Static)) static_changed(*impl);
    }
    handle = SpatialHandle();
}

void SpatialPartition::tick()
{
    Impl* impl = impl_of(impl_);
    if (!impl || impl->static_pending == 0) return;
    const uint32_t budget = impl->config.static_rebuild_budget;
    if (budget == 0) {
        rebuild_static(*impl);
        impl->static_pending = 0;
        return;
    }
    Tree& tree = impl->trees[uint32_t(SpatialCategory::Static)];
    uint32_t done = 0;
    while (impl->static_pending > 0 && done < budget) {
        --impl->static_pending;
        if (impl->cursor >= impl->entries.size()) impl->cursor = 0;
        if (impl->entries.empty()) break;
        const Entry& e = impl->entries[impl->cursor++];
        if (e.node == kNone || e.category != uint8_t(SpatialCategory::Static)) continue;
        tree.remove_leaf(e.node);
        tree.insert_leaf(e.node);
        ++done;
    }
}

void SpatialPartition::overlap(const AABB3& bounds, OverlapVisitor& visitor, uint8_t mask) const
{
    const Impl* impl = impl_of(impl_);
    if (!impl) return;
    for (uint32_t t = 0; t < kTrees; ++t) {
        const Tree& tree = impl->trees[t];
        if (!(mask & (1u << t)) || tree.root == kNone) continue;
        int32_t stack[kStack];
        int32_t n = 0;
        stack[n++] = tree.root;
        while (n > 0) {
            const int32_t i = stack[--n];
            const Node& node = tree.at(i);
            if (!node.box.intersects(bounds)) continue;
            if (!tree.is_leaf(i)) {
                if (n + 2 <= kStack) {
                    stack[n++] = node.child[1];
                    stack[n++] = node.child[0];
                }
                continue;
            }
            const Entry& e = impl->entries[node.entry];
            if (!e.bounds.intersects(bounds)) continue;
            if (visitor.visit(visitor.user, e.user_data, e.bounds) == VisitResult::Stop) return;
        }
    }
}

namespace {

// Nearest child first, so a closest-hit visitor can clip the ray early.
template <class Visitor>
void cast(const Impl& impl, const Vec3& start, const Vec3& dir, Real length, const Vec3& half, Visitor& visitor,
          uint8_t mask)
{
    for (uint32_t t = 0; t < kTrees; ++t) {
        const Tree& tree = impl.trees[t];
        if (!(mask & (1u << t)) || tree.root == kNone) continue;
        const auto enter = [&](const AABB3& box, Real& time) {
            Vec3 normal;
            return core::ray_box(box.min - half, box.max + half, start, dir, length, time, normal);
        };
        int32_t stack[kStack];
        int32_t n = 0;
        stack[n++] = tree.root;
        while (n > 0) {
            const int32_t i = stack[--n];
            const Node& node = tree.at(i);
            Real time;
            if (!enter(node.box, time)) continue;
            if (!tree.is_leaf(i)) {
                if (n + 2 > kStack) continue;
                Real t0 = 0, t1 = 0;
                const bool h0 = enter(tree.at(node.child[0]).box, t0);
                const bool h1 = enter(tree.at(node.child[1]).box, t1);
                const int32_t near = h0 && (!h1 || t0 <= t1) ? 0 : 1;
                if (near == 0 ? h1 : h0) stack[n++] = node.child[1 - near];
                if (near == 0 ? h0 : h1) stack[n++] = node.child[near];
                continue;
            }
            const Entry& e = impl.entries[node.entry];
            if (!enter(e.bounds, time)) continue;
            if (visitor.visit(visitor.user, e.user_data, e.bounds, &length) == VisitResult::Stop) return;
        }
    }
}

// A max-heap of (lo, hi) pairs in the caller's output, keeping the smallest ones.
struct PairHeap {
    uint64_t* data;
    uint64_t capacity;
    uint64_t total = 0;

    bool less(uint64_t a, uint64_t b) const
    {
        return data[2 * a] < data[2 * b] || (data[2 * a] == data[2 * b] && data[2 * a + 1] < data[2 * b + 1]);
    }
    void swap(uint64_t a, uint64_t b)
    {
        for (uint64_t k = 0; k < 2; ++k) {
            const uint64_t t = data[2 * a + k];
            data[2 * a + k] = data[2 * b + k];
            data[2 * b + k] = t;
        }
    }
    void sift_down(uint64_t i, uint64_t end)
    {
        for (;;) {
            uint64_t child = 2 * i + 1;
            if (child >= end) return;
            if (child + 1 < end && less(child, child + 1)) ++child;
            if (!less(i, child)) return;
            swap(i, child);
            i = child;
        }
    }
    void add(uint64_t lo, uint64_t hi)
    {
        const uint64_t at = total++;
        if (!data || capacity == 0) return;
        if (at < capacity) {
            data[2 * at] = lo;
            data[2 * at + 1] = hi;
            for (uint64_t i = at; i > 0 && less((i - 1) / 2, i); i = (i - 1) / 2) swap((i - 1) / 2, i);
        } else if (lo < data[0] || (lo == data[0] && hi < data[1])) {
            data[0] = lo;
            data[1] = hi;
            sift_down(0, capacity);
        }
    }
    void sort()
    {
        if (!data) return;
        const uint64_t n = total < capacity ? total : capacity;
        for (uint64_t end = n; end > 1; --end) {
            swap(0, end - 1);
            sift_down(0, end - 1);
        }
    }
};

}  // namespace

void SpatialPartition::raycast(const Vec3& start, const Vec3& dir, Real length, RaycastVisitor& visitor,
                               uint8_t mask) const
{
    if (impl_) cast(*impl_of(impl_), start, dir, length, Vec3(), visitor, mask);
}

void SpatialPartition::sweep(const Vec3& start, const Vec3& dir, Real length, const Vec3& half_extents,
                             SweepVisitor& visitor, uint8_t mask) const
{
    if (impl_) cast(*impl_of(impl_), start, dir, length, half_extents, visitor, mask);
}

namespace {

// Every (dynamic entry, entry of trees [first_tree, end_tree)) pair whose own bounds
// overlap, each once, as emit(user_data a, user_data b): one tree walk per dynamic entry.
template <class Emit>
void tree_pairs(const Impl& impl, uint32_t first_tree, uint32_t end_tree, Emit&& emit)
{
    const uint8_t dynamic = uint8_t(SpatialCategory::Dynamic);
    for (uint32_t a = 0; a < impl.entries.size(); ++a) {
        const Entry& ea = impl.entries[a];
        if (ea.node == kNone || ea.category != dynamic) continue;
        for (uint32_t t = first_tree; t < end_tree; ++t) {
            const Tree& tree = impl.trees[t];
            if (tree.root == kNone) continue;
            int32_t stack[kStack];
            int32_t n = 0;
            stack[n++] = tree.root;
            while (n > 0) {
                const int32_t i = stack[--n];
                const Node& node = tree.at(i);
                if (!node.box.intersects(ea.bounds)) continue;
                if (!tree.is_leaf(i)) {
                    if (n + 2 <= kStack) {
                        stack[n++] = node.child[1];
                        stack[n++] = node.child[0];
                    }
                    continue;
                }
                const uint32_t b = node.entry;
                const Entry& eb = impl.entries[b];
                // Two dynamic entries meet twice: keep the visit from the lower slot.
                if (t == dynamic && b <= a) continue;
                if (!ea.bounds.intersects(eb.bounds)) continue;
                emit(ea.user_data, eb.user_data);
            }
        }
    }
}

// The dynamic-dynamic pairs of tree_pairs by sort and sweep along the axis where the
// entries spread most. Returns false (nothing emitted) if the scratch cannot grow.
template <class Emit>
bool sweep_pairs(Impl& impl, Emit&& emit)
{
    const uint8_t dynamic = uint8_t(SpatialCategory::Dynamic);
    const Tree& tree = impl.trees[dynamic];
    if (!impl.sweep.reserve(tree.leaves) || !impl.loose.reserve(tree.leaves)) return false;
    impl.sweep.clear();
    impl.loose.clear();
    if (tree.leaves < 2) return true;

    // Sweep the axis with the fewest candidates. Centre variance is a poor guide: a
    // dense heap under a spread-out cloud (bodies raining on a pile) has the largest
    // variance along the axis on which the heap overlaps most. Estimate each axis's
    // candidate count from a histogram of the minimums instead: for every entry, the
    // number of minimums in the bins its own extent spans.
    constexpr int kBins = 256;
    Real lo_all[3], hi_all[3];
    for (int k = 0; k < 3; ++k) {
        lo_all[k] = Real(DBL_MAX);
        hi_all[k] = -Real(DBL_MAX);
    }
    for (uint32_t a = 0; a < impl.entries.size(); ++a) {
        const Entry& e = impl.entries[a];
        if (e.node == kNone || e.category != dynamic) continue;
        for (int k = 0; k < 3; ++k) {
            if (e.bounds.min[k] < lo_all[k]) lo_all[k] = e.bounds.min[k];   // false for NaN
            if (e.bounds.max[k] > hi_all[k]) hi_all[k] = e.bounds.max[k];
        }
    }
    int axis = 0;
    double best = -1;
    for (int k = 0; k < 3; ++k) {
        const Real span = hi_all[k] - lo_all[k];
        if (!(span > 0 && span < Real(DBL_MAX))) continue;   // empty, NaN or infinite
        const Real scale = Real(kBins) / span;
        auto bin = [&](Real v) {
            const Real f = (v - lo_all[k]) * scale;
            return f >= Real(kBins - 1) ? kBins - 1 : (f > 0 ? int(f) : 0);   // NaN and infinities clamp
        };
        uint32_t prefix[kBins + 1] = {};
        for (uint32_t a = 0; a < impl.entries.size(); ++a) {
            const Entry& e = impl.entries[a];
            if (e.node == kNone || e.category != dynamic) continue;
            ++prefix[bin(e.bounds.min[k]) + 1];
        }
        for (int b = 0; b < kBins; ++b) prefix[b + 1] += prefix[b];
        double cost = 0;
        for (uint32_t a = 0; a < impl.entries.size(); ++a) {
            const Entry& e = impl.entries[a];
            if (e.node == kNone || e.category != dynamic) continue;
            cost += double(prefix[bin(e.bounds.max[k]) + 1] - prefix[bin(e.bounds.min[k])]);
        }
        if (best < 0 || cost < best) {
            best = cost;
            axis = k;
        }
    }

    for (uint32_t a = 0; a < impl.entries.size(); ++a) {
        const Entry& e = impl.entries[a];
        if (e.node == kNone || e.category != dynamic) continue;
        const Real lo = e.bounds.min[axis], hi = e.bounds.max[axis];
        if (lo != lo || hi != hi) {   // NaN: overlaps everything on this axis
            if (!impl.loose.push(a)) return false;
            continue;
        }
        if (!impl.sweep.push(Impl::SweepItem{lo, hi, a, 0})) return false;
    }
    Impl::SweepItem* items = impl.sweep.data();
    const uint32_t n = impl.sweep.size();
    core::heap_sort(items, n, [](const Impl::SweepItem& x, const Impl::SweepItem& y) {
        return x.min < y.min || (x.min == y.min && x.entry < y.entry);
    });
    // Sorted by min: j can overlap i on the axis only while min_j <= max_i.
    for (uint32_t i = 0; i < n; ++i) {
        const Entry& ea = impl.entries[items[i].entry];
        const Real reach = items[i].max;
        for (uint32_t j = i + 1; j < n && !(items[j].min > reach); ++j) {
            const Entry& eb = impl.entries[items[j].entry];
            if (ea.bounds.intersects(eb.bounds)) emit(ea.user_data, eb.user_data);
        }
    }
    for (uint32_t i = 0; i < impl.loose.size(); ++i) {
        const Entry& ea = impl.entries[impl.loose[i]];
        for (uint32_t j = i + 1; j < impl.loose.size(); ++j) {
            const Entry& eb = impl.entries[impl.loose[j]];
            if (ea.bounds.intersects(eb.bounds)) emit(ea.user_data, eb.user_data);
        }
        for (uint32_t j = 0; j < n; ++j) {
            const Entry& eb = impl.entries[items[j].entry];
            if (ea.bounds.intersects(eb.bounds)) emit(ea.user_data, eb.user_data);
        }
    }
    return true;
}

// Ascending LSD radix sort of keys, 8 bits a pass, skipping bytes all keys share.
bool radix_sort(Array<uint64_t>& keys, Array<uint64_t>& tmp)
{
    const uint32_t n = keys.size();
    if (n < 2) return true;
    if (!tmp.resize(n)) return false;
    uint64_t* src = keys.data();
    uint64_t* dst = tmp.data();
    uint64_t differ = 0;
    for (uint32_t i = 1; i < n; ++i) differ |= src[i] ^ src[0];
    for (uint32_t shift = 0; shift < 64; shift += 8) {
        if (!((differ >> shift) & 0xFF)) continue;
        uint32_t count[257] = {};
        for (uint32_t i = 0; i < n; ++i) ++count[((src[i] >> shift) & 0xFF) + 1];
        for (uint32_t b = 0; b < 256; ++b) count[b + 1] += count[b];
        for (uint32_t i = 0; i < n; ++i) dst[count[(src[i] >> shift) & 0xFF]++] = src[i];
        uint64_t* t = src;
        src = dst;
        dst = t;
    }
    if (src != keys.data()) keys.swap(tmp);
    return true;
}

}  // namespace

uint64_t SpatialPartition::collect_pairs(uint64_t* out_pairs, uint64_t capacity, void*, uint64_t) const
{
    Impl* impl = impl_of(impl_);
    if (!impl) return 0;

    // Fast path: user data below 2^32 (body slots), pairs packed as (lo << 32 | hi).
    bool ok = true;
    impl->keys.clear();
    const auto pack = [&](uint64_t a, uint64_t b) {
        if (!ok) return;
        if ((a | b) >> 32) {
            ok = false;
            return;
        }
        const uint64_t lo = a < b ? a : b, hi = a < b ? b : a;
        ok = impl->keys.push(lo << 32 | hi);
    };
    const uint32_t static_tree = uint32_t(SpatialCategory::Static), dynamic_tree = uint32_t(SpatialCategory::Dynamic);
    if (sweep_pairs(*impl, pack))
        tree_pairs(*impl, static_tree, static_tree + 1, pack);
    else
        ok = false;
    if (ok && radix_sort(impl->keys, impl->keys_tmp)) {
        const uint64_t total = impl->keys.size();
        const uint64_t n = total < capacity ? total : capacity;
        if (out_pairs)
            for (uint64_t i = 0; i < n; ++i) {
                out_pairs[2 * i] = impl->keys[uint32_t(i)] >> 32;
                out_pairs[2 * i + 1] = impl->keys[uint32_t(i)] & 0xFFFFFFFFu;
            }
        return total;
    }

    PairHeap heap = {out_pairs, capacity};
    tree_pairs(*impl, static_tree, dynamic_tree + 1, [&](uint64_t a, uint64_t b) {
        const bool first = a < b;
        heap.add(first ? a : b, first ? b : a);
    });
    heap.sort();
    return heap.total;
}

}  // namespace phys
}  // namespace ages
