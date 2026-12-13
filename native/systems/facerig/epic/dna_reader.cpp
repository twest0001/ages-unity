// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/RigLogic/Source/RigLogicLib/Private/dna/DNA.h, Private/dna/ReaderImpl.h; Private/riglogic/rbf/cpu/CPURBFBehaviorFactory.h, psdnet/PSDNetFactory.cpp (how the data is read)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The .dna reader: descriptor, definition, behaviour and the RBF layers of a
// binary DNA file (2.1 to 2.8) into the description rig_cook takes. Joint rows
// and neutrals stay in the file's axes and units; the blob writer records them.
//
// The file is untrusted. Every count is checked against the bytes left before it
// is used, and every index against what it indexes; a bad file returns
// AGES_ERR_CORRUPT_DATA and frees everything.
//
// Input-buffer layout. RigLogic's control buffer is raw | psd | ml | rbf; AGES's
// is raw | corrective | network | pose with no network controls yet. Values the
// machine-learned layer would write read as 0 here: a matrix column, a binding
// or a map row that reads one is dropped, a corrective that multiplies one gets
// weight 0, and pose controls move down by the ml count. The rig is flagged.

#include "ages/core/core.hpp"
#include "dna_format.hpp"

namespace ages {
namespace facerig {
namespace {

using dna::Cursor;

constexpr uint32_t kDropped = 0xFFFFFFFFu;


// Where one group's arrays sit in the shared u16 and float stores, until the
// stores stop growing and the pointers can be set.
struct GroupAt {
    uint32_t lods, inputs, outputs, values;
};
struct SolverAt {
    uint32_t inputs, poses, targets;
};
struct PoseAt {
    uint32_t inputs, outputs, weights;
};

struct Store {
    explicit Store(Host h)
        : host(h), chars(h, AGES_MEM_TEMP), name_at(h, AGES_MEM_TEMP), names(h, AGES_MEM_TEMP),
          parents(h, AGES_MEM_TEMP), neutral(h, AGES_MEM_TEMP), gui_rows(h, AGES_MEM_TEMP),
          map_rows(h, AGES_MEM_TEMP), terms(h, AGES_MEM_TEMP), groups(h, AGES_MEM_TEMP),
          group_at(h, AGES_MEM_TEMP), u16s(h, AGES_MEM_TEMP), floats(h, AGES_MEM_TEMP),
          bindings(h, AGES_MEM_TEMP), lod_bindings(h, AGES_MEM_TEMP), lod_maps(h, AGES_MEM_TEMP),
          lod_solvers(h, AGES_MEM_TEMP), lod_joint_counts(h, AGES_MEM_TEMP), lod_joints(h, AGES_MEM_TEMP),
          solvers(h, AGES_MEM_TEMP), solver_at(h, AGES_MEM_TEMP), poses(h, AGES_MEM_TEMP),
          pose_at(h, AGES_MEM_TEMP)
    {
    }

    Host host;
    Array<char> chars;          // every name, NUL-terminated
    Array<uint32_t> name_at;    // offsets into chars, in kind order
    Array<const char*> names;   // set by finish()
    Array<int32_t> parents;
    Array<ages_transform> neutral;
    Array<ages_facerig_map_row> gui_rows, map_rows;
    Array<ages_facerig_corrective_term> terms;
    Array<ages_facerig_joint_group> groups;
    Array<GroupAt> group_at;
    Array<uint16_t> u16s;
    Array<float> floats;
    Array<ages_facerig_blend_binding> bindings;
    Array<uint32_t> lod_bindings, lod_maps, lod_solvers, lod_joint_counts;
    Array<uint16_t> lod_joints;
    Array<ages_facerig_pose_solver> solvers;
    Array<SolverAt> solver_at;
    Array<ages_facerig_pose> poses;
    Array<PoseAt> pose_at;
    uint32_t kind_count[AGES_FACERIG_KIND_COUNT] = {};
    uint32_t name_first[AGES_FACERIG_KIND_COUNT] = {};
    uint32_t source_name = kDropped;  // into chars
};

// ---- small readers --------------------------------------------------------------

bool read_u16s(Cursor& c, Array<uint16_t>& out)
{
    const uint32_t n = c.count(2);
    if (!c.ok || !out.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) out[i] = c.u16();
    return c.ok;
}

bool read_floats(Cursor& c, Array<float>& out)
{
    const uint32_t n = c.count(4);
    if (!c.ok || !out.resize(n)) return false;
    for (uint32_t i = 0; i < n; ++i) out[i] = c.f32();
    return c.ok;
}

// A NUL-terminated copy at the end of `chars`; returns its offset.
uint32_t read_string(Cursor& c, Array<char>& chars)
{
    const uint32_t n = c.count(1);
    if (!c.ok) return kDropped;
    const uint32_t at = chars.size();
    if (!chars.resize(at + n + 1u)) {
        c.ok = false;
        return kDropped;
    }
    memcpy(chars.data() + at, c.p + c.at, n);
    chars[at + n] = 0;
    c.skip(n);
    return at;
}

bool read_names(Cursor& c, Store& s, int kind)
{
    const uint32_t n = c.count(4);
    s.name_first[kind] = s.name_at.size();
    s.kind_count[kind] = n;
    for (uint32_t i = 0; i < n && c.ok; ++i) {
        const uint32_t at = read_string(c, s.chars);
        if (!c.ok || !s.name_at.push(at)) return false;
    }
    return c.ok;
}

// LOD mapping: per LOD a row index, rows of item indices.
struct LodMapping {
    explicit LodMapping(Host h) : lods(h, AGES_MEM_TEMP), row_first(h, AGES_MEM_TEMP), row_size(h, AGES_MEM_TEMP), items(h, AGES_MEM_TEMP) {}
    Array<uint16_t> lods;
    Array<uint32_t> row_first, row_size;
    Array<uint16_t> items;
};

bool read_lod_mapping(Cursor& c, LodMapping& m)
{
    if (!read_u16s(c, m.lods)) return false;
    const uint32_t rows = c.count(4);
    if (!c.ok || !m.row_first.resize(rows) || !m.row_size.resize(rows)) return false;
    for (uint32_t r = 0; r < rows && c.ok; ++r) {
        const uint32_t n = c.count(2);
        m.row_first[r] = m.items.size();
        m.row_size[r] = n;
        if (!c.ok || !m.items.resize(m.items.size() + n)) return false;
        for (uint32_t i = 0; i < n; ++i) m.items[m.row_first[r] + i] = c.u16();
    }
    for (uint32_t l = 0; l < m.lods.size(); ++l)
        if (m.lods[l] >= rows) return false;
    return c.ok;
}

// ---- input remapping (see the header comment) -------------------------------------

struct Inputs {
    uint32_t raw, psd, ml, rbf;
    uint32_t total() const { return raw + psd + ml + rbf; }
    // File input index -> AGES input index, or kDropped (an ml control).
    uint32_t map(uint32_t i) const
    {
        if (i < raw + psd) return i;
        if (i < raw + psd + ml) return kDropped;
        if (i < total()) return i - ml;
        return kDropped - 1u;  // out of range: the caller treats it as corrupt
    }
};

bool bad(uint32_t mapped) { return mapped == kDropped - 1u; }

// Conditional table rows whose inputs pass through `inputs` (null: GUI rows, used
// as stored) into `rows`; the per-LOD leading counts in `lods` are cut to match.
bool read_table(Cursor& c, const Inputs* inputs, uint32_t input_count, uint32_t output_count, Host host,
                Array<ages_facerig_map_row>& rows, Array<uint32_t>* lods)
{
    Array<uint16_t> in(host, AGES_MEM_TEMP), out(host, AGES_MEM_TEMP);
    Array<float> from(host, AGES_MEM_TEMP), to(host, AGES_MEM_TEMP), slope(host, AGES_MEM_TEMP), cut(host, AGES_MEM_TEMP);
    if (!read_u16s(c, in) || !read_u16s(c, out) || !read_floats(c, from) || !read_floats(c, to) ||
        !read_floats(c, slope) || !read_floats(c, cut))
        return false;
    const uint32_t n = in.size();
    if (out.size() != n || from.size() != n || to.size() != n || slope.size() != n || cut.size() != n) return false;
    Array<uint32_t> kept_before(host, AGES_MEM_TEMP);  // rows kept among the first i
    if (!kept_before.resize(n + 1u)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        kept_before[i] = rows.size();
        uint32_t input = in[i];
        if (inputs) {
            input = inputs->map(input);
            if (bad(input)) return false;
            if (input == kDropped) continue;
        } else if (input >= input_count) {
            return false;
        }
        if (out[i] >= output_count) return false;
        const ages_facerig_map_row r = {uint16_t(input), out[i], from[i], to[i], slope[i], cut[i]};
        if (!rows.push(r)) return false;
    }
    kept_before[n] = rows.size();
    if (lods)
        for (uint32_t l = 0; l < lods->size(); ++l) (*lods)[l] = kept_before[(*lods)[l] < n ? (*lods)[l] : n];
    return true;
}

// ---- the layers --------------------------------------------------------------------

struct Parse {
    Parse(Cursor& cur, Store& store) : c(cur), s(store) {}
    Cursor& c;
    Store& s;
    dna::Layout layout;
    dna::Descriptor descriptor;
    uint32_t lod_first = 0, lod_count = 0;  // kept LODs of the file
    uint32_t flags = 0;                     // AGES_FACERIG_DNA_SKIP_*
    uint32_t rig_flags = 0;
    uint32_t psd_count = 0, ml_names = 0;
    uint32_t pose_control_count = 0;
    Inputs inputs = {};
};

// The file's LOD l of the kept range.
uint32_t file_lod(const Parse& p, uint32_t l) { return p.lod_first + l; }

// A behaviour LOD count. Files without the items (a body without blend shapes)
// may store fewer entries than LODs: the rest are 0.
uint32_t lod_rows(const Array<uint16_t>& lods, uint32_t file_lod) { return file_lod < lods.size() ? lods[file_lod] : 0u; }

ages_result read_definition(Parse& p)
{
    Cursor& c = p.c;
    Store& s = p.s;
    const Host host = s.host;
    c.seek(p.layout.defn);
    LodMapping joints(host);
    if (!read_lod_mapping(c, joints)) return AGES_ERR_CORRUPT_DATA;
    c.skip_lod_mapping();  // blend shapes: the behaviour's own LOD counts are used
    c.skip_lod_mapping();  // animated maps: likewise
    c.skip_lod_mapping();  // meshes
    if (!c.ok || joints.lods.size() < p.descriptor.lod_count) return AGES_ERR_CORRUPT_DATA;

    static const int kinds[6] = {AGES_FACERIG_KIND_GUI_CONTROL, AGES_FACERIG_KIND_RAW_CONTROL, AGES_FACERIG_KIND_JOINT,
                                 AGES_FACERIG_KIND_BLEND_SHAPE, AGES_FACERIG_KIND_ANIM_MAP, AGES_FACERIG_KIND_MESH};
    for (int k : kinds)
        if (!read_names(c, s, k)) return AGES_ERR_CORRUPT_DATA;
    // mesh -> blend shape channel mapping: not needed for evaluation.
    c.skip_array(2);
    c.skip_array(2);

    const uint32_t joint_count = s.kind_count[AGES_FACERIG_KIND_JOINT];
    Array<uint16_t> hierarchy(host, AGES_MEM_TEMP);
    if (!read_u16s(c, hierarchy) || hierarchy.size() != joint_count) return AGES_ERR_CORRUPT_DATA;
    Array<float> t[3] = {Array<float>(host, AGES_MEM_TEMP), Array<float>(host, AGES_MEM_TEMP), Array<float>(host, AGES_MEM_TEMP)};
    Array<float> r[3] = {Array<float>(host, AGES_MEM_TEMP), Array<float>(host, AGES_MEM_TEMP), Array<float>(host, AGES_MEM_TEMP)};
    for (auto& a : t)
        if (!read_floats(c, a) || a.size() != joint_count) return AGES_ERR_CORRUPT_DATA;
    for (auto& a : r)
        if (!read_floats(c, a) || a.size() != joint_count) return AGES_ERR_CORRUPT_DATA;

    if (!s.parents.resize(joint_count) || !s.neutral.resize(joint_count)) return AGES_ERR_OUT_OF_MEMORY;
    const float angle = p.descriptor.rotation_unit == dna::kUnitDegrees ? dmath::kPi / 180.0f : 1.0f;
    for (uint32_t j = 0; j < joint_count; ++j) {
        // The root is its own parent. AGES needs parents before children; files
        // written by the DNA tools keep that order.
        const uint32_t parent = hierarchy[j];
        if (parent == j) s.parents[j] = -1;
        else if (parent < j) s.parents[j] = int32_t(parent);
        else return AGES_ERR_UNSUPPORTED;
        ages_transform& n = s.neutral[j];
        n.pos = ages_vec3{t[0][j], t[1][j], t[2][j]};
        n.rot = ages_facerig_epic_euler_to_quat(r[0][j] * angle, r[1][j] * angle, r[2][j] * angle,
                                                p.descriptor.sequence, p.descriptor.sign);
        n.scale = ages_vec3{1.0f, 1.0f, 1.0f};
    }

    // Joints active per kept LOD.
    for (uint32_t l = 0; l < p.lod_count; ++l) {
        const uint32_t row = joints.lods[file_lod(p, l)];
        const uint32_t n = joints.row_size[row];
        for (uint32_t i = 0; i < n; ++i)
            if (joints.items[joints.row_first[row] + i] >= joint_count) return AGES_ERR_CORRUPT_DATA;
        if (!s.lod_joint_counts.push(n) || !s.lod_joints.append(joints.items.data() + joints.row_first[row], n))
            return AGES_ERR_OUT_OF_MEMORY;
    }
    return c.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// Optional layers that change the input layout or the flags. Read before the
// behaviour so its indices can be mapped.
ages_result read_extensions(Parse& p)
{
    Cursor& c = p.c;
    if (p.layout.mlbh) {
        c.seek(p.layout.mlbh);
        p.ml_names = c.count(4);
        if (!c.ok) return AGES_ERR_CORRUPT_DATA;
        if (p.ml_names) p.rig_flags |= AGES_FACERIG_RIG_UNSUPPORTED_NETWORKS;
    }
    if (p.layout.jbmd) {
        c.seek(p.layout.jbmd);
        const uint32_t n = c.count(6);
        for (uint32_t i = 0; i < n && c.ok; ++i) {
            c.u16();
            if (c.u16() == dna::kRotationQuaternion) p.rig_flags |= AGES_FACERIG_RIG_UNSUPPORTED_QUAT_JOINTS;
            c.u16();
        }
        if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    }
    if (p.layout.twsw) {
        c.seek(p.layout.twsw);
        const uint32_t twists = c.count(4 * 3 + 2);
        if (twists) p.rig_flags |= AGES_FACERIG_RIG_UNSUPPORTED_TWIST_SWING;
        if (!twists) {
            const uint32_t swings = c.count(4 * 3 + 2);
            if (swings) p.rig_flags |= AGES_FACERIG_RIG_UNSUPPORTED_TWIST_SWING;
        }
        if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    }
    return AGES_OK;
}

ages_result read_behavior(Parse& p)
{
    Cursor& c = p.c;
    Store& s = p.s;
    const Host host = s.host;
    const uint32_t gui = s.kind_count[AGES_FACERIG_KIND_GUI_CONTROL];
    const uint32_t raw = s.kind_count[AGES_FACERIG_KIND_RAW_CONTROL];
    const uint32_t joint_count = s.kind_count[AGES_FACERIG_KIND_JOINT];
    const uint32_t channels = s.kind_count[AGES_FACERIG_KIND_BLEND_SHAPE];
    const uint32_t maps = s.kind_count[AGES_FACERIG_KIND_ANIM_MAP];
    const bool v21 = p.layout.version == dna::kVersion21;

    // Controls: GUI -> raw table, then the correctives.
    c.seek(v21 ? p.layout.controls : p.layout.bhvr);
    p.psd_count = c.u16();
    if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    p.inputs.raw = raw;
    p.inputs.psd = p.psd_count;
    p.inputs.ml = p.ml_names;
    p.inputs.rbf = p.pose_control_count;
    if (!read_table(c, nullptr, gui, raw, host, s.gui_rows, nullptr)) return AGES_ERR_CORRUPT_DATA;
    {
        Array<uint16_t> rows(host, AGES_MEM_TEMP), cols(host, AGES_MEM_TEMP);
        Array<float> values(host, AGES_MEM_TEMP);
        if (!read_u16s(c, rows) || !read_u16s(c, cols) || !read_floats(c, values) || cols.size() != rows.size() ||
            values.size() != rows.size())
            return AGES_ERR_CORRUPT_DATA;
        for (uint32_t i = 0; i < rows.size(); ++i) {
            // A row that names no corrective has nowhere to go (RigLogic's own
            // behaviour test file has one): it is ignored.
            if (rows[i] < raw || rows[i] >= raw + p.psd_count) continue;
            uint32_t input = p.inputs.map(cols[i]);
            if (bad(input)) return AGES_ERR_CORRUPT_DATA;
            float weight = values[i];
            // An ml control reads 0 here. So does another corrective: RigLogic clamps
            // every corrective input before it writes any corrective of the frame.
            if (input == kDropped || (input >= raw && input < raw + p.psd_count)) {
                input = 0;
                weight = 0.0f;
            }
            const ages_facerig_corrective_term term = {uint16_t(rows[i] - raw), uint16_t(input), weight};
            if (!s.terms.push(term)) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // Joints.
    const uint32_t input_count = p.inputs.total() - p.inputs.ml;
    if (v21) c.seek(p.layout.joints);
    c.u16();  // row count = joint count * 9
    c.u16();  // column count = input count
    const uint32_t group_count = c.count(4 * 5);
    if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    Array<uint16_t> lods(host, AGES_MEM_TEMP), in(host, AGES_MEM_TEMP), out(host, AGES_MEM_TEMP);
    Array<float> values(host, AGES_MEM_TEMP);
    Array<uint32_t> keep(host, AGES_MEM_TEMP);
    for (uint32_t g = 0; g < group_count; ++g) {
        if (!read_u16s(c, lods) || !read_u16s(c, in) || !read_u16s(c, out) || !read_floats(c, values))
            return AGES_ERR_CORRUPT_DATA;
        c.skip_array(2);  // joint indices: implied by the outputs
        const uint32_t rows = out.size(), cols = in.size();
        if (!c.ok || uint64_t(rows) * cols != values.size())
            return AGES_ERR_CORRUPT_DATA;
        if (p.flags & AGES_FACERIG_DNA_SKIP_JOINTS) continue;
        for (uint32_t r = 0; r < rows; ++r)
            if (out[r] >= joint_count * AGES_FACERIG_JOINT_ATTRS) return AGES_ERR_CORRUPT_DATA;
        keep.clear();
        for (uint32_t col = 0; col < cols; ++col) {
            const uint32_t mapped = p.inputs.map(in[col]);
            if (bad(mapped)) return AGES_ERR_CORRUPT_DATA;
            if (mapped != kDropped && !keep.push(col)) return AGES_ERR_OUT_OF_MEMORY;
        }
        // Rows past the most detailed kept LOD are never evaluated.
        const uint32_t lod0 = lod_rows(lods, file_lod(p, 0));
        const uint32_t used_rows = lod0 < rows ? lod0 : rows;
        if (used_rows == 0 || keep.size() == 0) continue;
        GroupAt at;
        at.lods = s.u16s.size();
        for (uint32_t l = 0; l < p.lod_count; ++l) {
            const uint32_t n = lod_rows(lods, file_lod(p, l));
            if (!s.u16s.push(uint16_t(n < used_rows ? n : used_rows))) return AGES_ERR_OUT_OF_MEMORY;
        }
        at.inputs = s.u16s.size();
        for (uint32_t k = 0; k < keep.size(); ++k)
            if (!s.u16s.push(uint16_t(p.inputs.map(in[keep[k]])))) return AGES_ERR_OUT_OF_MEMORY;
        at.outputs = s.u16s.size();
        if (!s.u16s.append(out.data(), used_rows)) return AGES_ERR_OUT_OF_MEMORY;
        at.values = s.floats.size();
        if (!s.floats.resize(at.values + used_rows * keep.size())) return AGES_ERR_OUT_OF_MEMORY;
        float* dst = s.floats.data() + at.values;
        for (uint32_t r = 0; r < used_rows; ++r)
            for (uint32_t k = 0; k < keep.size(); ++k) *dst++ = values[r * cols + keep[k]];
        ages_facerig_joint_group group = {};
        group.row_count = used_rows;
        group.col_count = keep.size();
        if (!s.groups.push(group) || !s.group_at.push(at)) return AGES_ERR_OUT_OF_MEMORY;
    }

    // Blend shape channels: binding i copies input[in[i]] to channel out[i].
    if (v21) c.seek(p.layout.blend);
    if (!read_u16s(c, lods) || !read_u16s(c, in) || !read_u16s(c, out) || in.size() != out.size())
        return AGES_ERR_CORRUPT_DATA;
    {
        Array<uint32_t> kept_before(host, AGES_MEM_TEMP);
        if (!kept_before.resize(in.size() + 1u)) return AGES_ERR_OUT_OF_MEMORY;
        for (uint32_t i = 0; i < in.size(); ++i) {
            kept_before[i] = s.bindings.size();
            const uint32_t input = p.inputs.map(in[i]);
            if (bad(input) || out[i] >= channels) return AGES_ERR_CORRUPT_DATA;
            if (input == kDropped || (p.flags & AGES_FACERIG_DNA_SKIP_BLEND_SHAPES)) continue;
            const ages_facerig_blend_binding b = {uint16_t(input), out[i]};
            if (!s.bindings.push(b)) return AGES_ERR_OUT_OF_MEMORY;
        }
        kept_before[in.size()] = s.bindings.size();
        for (uint32_t l = 0; l < p.lod_count; ++l) {
            const uint32_t n = lod_rows(lods, file_lod(p, l));
            if (!s.lod_bindings.push(kept_before[n < in.size() ? n : in.size()])) return AGES_ERR_OUT_OF_MEMORY;
        }
    }

    // Animated maps.
    if (v21) c.seek(p.layout.maps);
    if (!read_u16s(c, lods)) return AGES_ERR_CORRUPT_DATA;
    if (!s.lod_maps.resize(p.lod_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t l = 0; l < p.lod_count; ++l) s.lod_maps[l] = lod_rows(lods, file_lod(p, l));
    if (!read_table(c, &p.inputs, input_count, maps, host, s.map_rows, &s.lod_maps)) return AGES_ERR_CORRUPT_DATA;
    if (p.flags & AGES_FACERIG_DNA_SKIP_ANIM_MAPS) {
        s.map_rows.clear();
        for (uint32_t l = 0; l < p.lod_count; ++l) s.lod_maps[l] = 0;
    }
    return c.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

// The pose control count, which the behaviour's index mapping needs first.
ages_result read_pose_control_count(Parse& p)
{
    Cursor& c = p.c;
    p.pose_control_count = 0;
    if (!p.layout.rbfb) return AGES_OK;
    if (p.layout.rbfe) {
        c.seek(p.layout.rbfe);
        p.pose_control_count = c.count(4);
    } else {  // one control per pose
        c.seek(p.layout.rbfb);
        c.skip_lod_mapping();
        const uint32_t solvers = c.count(4);
        for (uint32_t i = 0; i < solvers && c.ok; ++i) {
            const uint32_t size = c.u32();
            c.seek(c.at + size);
        }
        p.pose_control_count = c.count(8);
    }
    return c.ok ? AGES_OK : AGES_ERR_CORRUPT_DATA;
}

ages_result read_rbf(Parse& p)
{
    if (!p.layout.rbfb) return AGES_OK;
    Cursor& c = p.c;
    Store& s = p.s;
    const Host host = s.host;
    const uint32_t raw = s.kind_count[AGES_FACERIG_KIND_RAW_CONTROL];
    const uint32_t pose_first = raw + p.psd_count;  // AGES input index of pose control 0

    c.seek(p.layout.rbfb);
    LodMapping lod_solvers(host);
    if (!read_lod_mapping(c, lod_solvers)) return AGES_ERR_CORRUPT_DATA;  // an empty layer lists no LODs
    const uint32_t solver_count = c.count(4);
    if (!c.ok) return AGES_ERR_CORRUPT_DATA;

    // Solver records, kept in file order until the LOD ordering below.
    Array<ages_facerig_pose_solver> solvers(host, AGES_MEM_TEMP);
    Array<SolverAt> at(host, AGES_MEM_TEMP);
    Array<uint8_t> usable(host, AGES_MEM_TEMP);
    Array<uint16_t> idx(host, AGES_MEM_TEMP), pose_idx(host, AGES_MEM_TEMP);
    Array<float> targets(host, AGES_MEM_TEMP);
    const float angle = p.descriptor.rotation_unit == dna::kUnitDegrees ? dmath::kPi / 180.0f : 1.0f;
    for (uint32_t i = 0; i < solver_count; ++i) {
        const uint32_t size = c.u32();
        const uint64_t base = c.at;
        if (!c.ok || size > c.size - base) return AGES_ERR_CORRUPT_DATA;
        c.skip_string();  // name
        if (!read_u16s(c, idx) || !read_u16s(c, pose_idx) || !read_floats(c, targets)) return AGES_ERR_CORRUPT_DATA;
        ages_facerig_pose_solver r = {};
        r.radius = c.f32() * angle;  // RigLogic converts it with the rotation unit
        r.weight_threshold = c.f32();
        const uint16_t type = c.u16(), automatic = c.u16(), distance = c.u16(), normalize = c.u16(),
                       kernel = c.u16(), twist = c.u16();
        if (!c.ok || c.at > base + size) return AGES_ERR_CORRUPT_DATA;
        c.seek(base + size);
        r.input_count = idx.size();
        r.pose_count = pose_idx.size();
        r.solver_type = uint8_t(type);
        r.automatic_radius = automatic == 0 ? 1 : 0;  // the file stores On = 0
        r.distance_method = uint8_t(distance);
        r.normalize_method = uint8_t(normalize);
        r.weight_function = uint8_t(kernel);
        r.twist_axis = uint8_t(twist);
        bool ok = r.input_count && r.pose_count && r.input_count <= AGES_FACERIG_MAX_SOLVER_POSES &&
                  r.pose_count <= AGES_FACERIG_MAX_SOLVER_POSES && type <= AGES_FACERIG_POSE_INTERPOLATIVE &&
                  distance <= AGES_FACERIG_DISTANCE_TWIST && normalize <= AGES_FACERIG_NORMALIZE_ALWAYS &&
                  kernel <= AGES_FACERIG_KERNEL_QUINTIC && twist <= 2 &&
                  (distance == AGES_FACERIG_DISTANCE_EUCLIDEAN || r.input_count % 4u == 0) &&
                  (r.automatic_radius || r.radius > 0.0f);
        if (targets.size() != uint64_t(r.input_count) * r.pose_count) return AGES_ERR_CORRUPT_DATA;
        for (uint32_t k = 0; k < idx.size(); ++k)
            if (idx[k] >= raw) return AGES_ERR_CORRUPT_DATA;  // solvers read raw controls
        SolverAt a;
        a.inputs = s.u16s.size();
        a.poses = s.u16s.size() + idx.size();
        a.targets = s.floats.size();
        if (!s.u16s.append(idx.data(), idx.size()) || !s.u16s.append(pose_idx.data(), pose_idx.size()) ||
            !s.floats.append(targets.data(), targets.size()) || !solvers.push(r) || !at.push(a) ||
            !usable.push(uint8_t(ok)))
            return AGES_ERR_OUT_OF_MEMORY;
        if (!ok) p.rig_flags |= AGES_FACERIG_RIG_UNSUPPORTED_POSE_DRIVERS;
    }

    // Poses: scale from rbfb, controls from rbfe (or one control each).
    const uint32_t pose_count = c.count(8);
    if (!c.ok || pose_count > AGES_FACERIG_MAX_DRIVER_POSES) return AGES_ERR_CORRUPT_DATA;
    Array<float> scales(host, AGES_MEM_TEMP);
    if (!scales.resize(pose_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t i = 0; i < pose_count; ++i) {
        c.skip_string();
        scales[i] = c.f32();
    }
    if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    for (uint32_t k = 0; k < solvers.size(); ++k)
        for (uint32_t i = 0; i < solvers[k].pose_count; ++i)
            if (s.u16s[at[k].poses + i] >= pose_count) return AGES_ERR_CORRUPT_DATA;

    bool ext = p.layout.rbfe != 0;
    if (ext) {
        c.seek(p.layout.rbfe);
        c.skip_strings();
        if (c.count(12) != pose_count) ext = false;  // as RigLogic: no usable extension, one control per pose
        if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    }
    if (!ext && p.pose_control_count != pose_count) return AGES_ERR_CORRUPT_DATA;
    Array<uint16_t> outs(host, AGES_MEM_TEMP);
    Array<float> weights(host, AGES_MEM_TEMP);
    for (uint32_t i = 0; i < pose_count; ++i) {
        ages_facerig_pose pose = {};
        pose.scale = scales[i];
        PoseAt a;
        a.inputs = s.u16s.size();
        if (ext) {
            if (!read_u16s(c, idx) || !read_u16s(c, outs) || !read_floats(c, weights) || weights.size() != outs.size())
                return AGES_ERR_CORRUPT_DATA;
        } else {
            idx.clear();
            if (!outs.resize(1) || !weights.resize(1)) return AGES_ERR_OUT_OF_MEMORY;
            outs[0] = uint16_t(raw + p.psd_count + p.ml_names + i);
            weights[0] = 1.0f;
        }
        for (uint32_t k = 0; k < idx.size(); ++k) {
            const uint32_t m = p.inputs.map(idx[k]);
            if (bad(m) || (m >= raw && m < raw + p.psd_count)) return AGES_ERR_CORRUPT_DATA;
            if (m == kDropped) {  // multiplied by an ml control: never fires here
                pose.scale = 0.0f;
                continue;
            }
            if (!s.u16s.push(uint16_t(m))) return AGES_ERR_OUT_OF_MEMORY;
        }
        pose.input_count = s.u16s.size() - a.inputs;
        a.outputs = s.u16s.size();
        for (uint32_t k = 0; k < outs.size(); ++k) {
            const uint32_t m = p.inputs.map(outs[k]);
            if (bad(m) || m == kDropped || m < pose_first || m >= pose_first + p.pose_control_count)
                return AGES_ERR_CORRUPT_DATA;
            if (!s.u16s.push(uint16_t(m))) return AGES_ERR_OUT_OF_MEMORY;
        }
        pose.output_count = outs.size();
        a.weights = s.floats.size();
        if (!s.floats.append(weights.data(), weights.size()) || !s.poses.push(pose) || !s.pose_at.push(a))
            return AGES_ERR_OUT_OF_MEMORY;
    }

    // Order the usable solvers so every kept LOD runs a leading run of them: by
    // the last kept LOD that lists them, most detailed LODs last. RigLogic's LOD
    // lists are nested, so the counts are exact; otherwise a LOD runs a superset.
    Array<int32_t> depth(host, AGES_MEM_TEMP);
    if (!depth.resize(solvers.size())) return AGES_ERR_OUT_OF_MEMORY;
    for (uint32_t k = 0; k < solvers.size(); ++k) depth[k] = -1;
    for (uint32_t l = 0; l < p.lod_count && file_lod(p, l) < lod_solvers.lods.size(); ++l) {
        const uint32_t row = lod_solvers.lods[file_lod(p, l)];
        for (uint32_t i = 0; i < lod_solvers.row_size[row]; ++i) {
            const uint32_t k = lod_solvers.items[lod_solvers.row_first[row] + i];
            if (k >= solvers.size()) return AGES_ERR_CORRUPT_DATA;
            if (int32_t(l) > depth[k]) depth[k] = int32_t(l);
        }
    }
    if (!s.lod_solvers.resize(p.lod_count)) return AGES_ERR_OUT_OF_MEMORY;
    for (int32_t d = int32_t(p.lod_count) - 1; d >= 0; --d)
        for (uint32_t k = 0; k < solvers.size(); ++k) {
            if (depth[k] != d || !usable[k]) continue;
            if (!s.solvers.push(solvers[k]) || !s.solver_at.push(at[k])) return AGES_ERR_OUT_OF_MEMORY;
            for (int32_t l = 0; l <= d; ++l) ++s.lod_solvers[uint32_t(l)];
        }
    return AGES_OK;
}

// Pointers into the stores, now that they no longer move.
void finish(Parse& p, ages_facerig_epic_parsed* out)
{
    Store& s = p.s;
    s.names.resize(s.name_at.size());
    for (uint32_t i = 0; i < s.name_at.size(); ++i) s.names[i] = s.chars.data() + s.name_at[i];
    for (uint32_t g = 0; g < s.groups.size(); ++g) {
        const GroupAt& a = s.group_at[g];
        s.groups[g].lod_row_counts = s.u16s.data() + a.lods;
        s.groups[g].input_indices = s.u16s.data() + a.inputs;
        s.groups[g].output_indices = s.u16s.data() + a.outputs;
        s.groups[g].values = s.floats.data() + a.values;
    }
    for (uint32_t k = 0; k < s.solvers.size(); ++k) {
        s.solvers[k].inputs = s.u16s.data() + s.solver_at[k].inputs;
        s.solvers[k].poses = s.u16s.data() + s.solver_at[k].poses;
        s.solvers[k].targets = s.floats.data() + s.solver_at[k].targets;
    }
    for (uint32_t i = 0; i < s.poses.size(); ++i) {
        s.poses[i].inputs = s.u16s.data() + s.pose_at[i].inputs;
        s.poses[i].outputs = s.u16s.data() + s.pose_at[i].outputs;
        s.poses[i].weights = s.floats.data() + s.pose_at[i].weights;
    }
    auto names_of = [&](int kind) { return s.names.data() + s.name_first[kind]; };

    ages_facerig_rig_desc& d = out->desc;
    memset(&d, 0, sizeof(d));
    d.size = sizeof(d);
    d.version = AGES_FACERIG_RIG_DESC_VERSION;
    d.lod_count = p.lod_count;
    d.joint_count = s.kind_count[AGES_FACERIG_KIND_JOINT];
    d.gui_count = s.kind_count[AGES_FACERIG_KIND_GUI_CONTROL];
    d.raw_count = s.kind_count[AGES_FACERIG_KIND_RAW_CONTROL];
    d.corrective_count = p.psd_count;
    d.blend_shape_count = s.kind_count[AGES_FACERIG_KIND_BLEND_SHAPE];
    d.anim_map_count = s.kind_count[AGES_FACERIG_KIND_ANIM_MAP];
    d.gui_row_count = s.gui_rows.size();
    d.corrective_term_count = s.terms.size();
    d.joint_group_count = s.groups.size();
    d.blend_binding_count = s.bindings.size();
    d.map_row_count = s.map_rows.size();
    d.joint_parents = s.parents.data();
    d.joint_neutral = s.neutral.data();
    d.gui_names = names_of(AGES_FACERIG_KIND_GUI_CONTROL);
    d.raw_names = names_of(AGES_FACERIG_KIND_RAW_CONTROL);
    d.joint_names = names_of(AGES_FACERIG_KIND_JOINT);
    d.blend_shape_names = names_of(AGES_FACERIG_KIND_BLEND_SHAPE);
    d.anim_map_names = names_of(AGES_FACERIG_KIND_ANIM_MAP);
    d.gui_rows = s.gui_rows.data();
    d.corrective_terms = s.terms.data();
    d.joint_groups = s.groups.data();
    d.blend_bindings = s.bindings.data();
    d.lod_blend_binding_counts = s.lod_bindings.data();
    d.map_rows = s.map_rows.data();
    d.lod_map_row_counts = s.lod_maps.data();
    d.pose_control_count = p.pose_control_count;
    d.pose_solver_count = s.solvers.size();
    d.driver_pose_count = s.solvers.size() ? s.poses.size() : 0u;
    d.pose_solvers = s.solvers.data();
    d.poses = s.poses.data();
    d.lod_pose_solver_counts = s.lod_solvers.data();
    d.raw_defaults = nullptr;

    ages_facerig_epic_source& src = out->source;
    memset(&src, 0, sizeof(src));
    src.axis_x = p.descriptor.axis[0];
    src.axis_y = p.descriptor.axis[1];
    src.axis_z = p.descriptor.axis[2];
    src.translation_unit_cm = p.descriptor.translation_unit == dna::kUnitCm ? 1 : 0;
    src.angle_unit_radians = p.descriptor.rotation_unit == dna::kUnitDegrees ? 0 : 1;
    src.sequence = p.descriptor.sequence;
    for (int a = 0; a < 3; ++a) src.sign[a] = p.descriptor.sign[a];
    src.file_version = p.layout.version;
    src.rig_flags = p.rig_flags;
    src.network_mask_count = 0;
    src.lod_joint_counts = s.lod_joint_counts.data();
    src.lod_joint_indices = s.lod_joints.data();
    src.name = s.source_name == kDropped ? "" : s.chars.data() + s.source_name;
    src.mesh_names = names_of(AGES_FACERIG_KIND_MESH);
    src.mesh_count = s.kind_count[AGES_FACERIG_KIND_MESH];
}

ages_result parse(Parse& p, const ages_facerig_dna_options* options, ages_facerig_epic_parsed* out)
{
    ages_result res = dna::locate(p.c, p.layout);
    if (res != AGES_OK) return res;
    if (!dna::read_descriptor(p.c, p.layout, p.descriptor)) return AGES_ERR_CORRUPT_DATA;
    if (p.descriptor.lod_count > AGES_FACERIG_MAX_LODS) return AGES_ERR_UNSUPPORTED;
    // Three different directions, or the file has no usable coordinate system
    // (model templates leave it at 0, 0, 0).
    const uint32_t a0 = p.descriptor.axis[0] / 2u, a1 = p.descriptor.axis[1] / 2u, a2 = p.descriptor.axis[2] / 2u;
    if (a0 == a1 || a1 == a2 || a0 == a2) return AGES_ERR_UNSUPPORTED;

    const uint32_t first = options ? options->first_lod : 0u;
    if (first >= p.descriptor.lod_count) return AGES_ERR_INVALID_ARG;
    uint32_t keep = p.descriptor.lod_count - first;
    if (options && options->lod_limit && options->lod_limit < keep) keep = options->lod_limit;
    p.lod_first = first;
    p.lod_count = keep;
    p.flags = options ? options->flags : 0u;

    // The rig's name: the descriptor's.
    {
        Cursor& c = p.c;
        c.seek(p.descriptor.name_at - 4u);
        p.s.source_name = read_string(c, p.s.chars);
        if (!c.ok) return AGES_ERR_CORRUPT_DATA;
    }
    if ((res = read_definition(p)) != AGES_OK) return res;
    if ((res = read_extensions(p)) != AGES_OK) return res;
    if ((res = read_pose_control_count(p)) != AGES_OK) return res;
    if ((res = read_behavior(p)) != AGES_OK) return res;
    if ((res = read_rbf(p)) != AGES_OK) return res;
    if (p.s.solvers.size()) p.rig_flags |= AGES_FACERIG_RIG_HAS_POSE_DRIVERS;
    finish(p, out);
    return AGES_OK;
}

}  // namespace
}  // namespace facerig
}  // namespace ages

ages_result ages_facerig_epic_dna_parse(const ages_host_api* host, const void* bytes, uint64_t byte_count,
                                        const ages_facerig_dna_options* options, ages_facerig_epic_parsed* out)
{
    using namespace ages::facerig;
    if (!host || !bytes || !out) return AGES_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    const ages::Host h(host);
    Store* store = h.create<Store>(h);
    if (!store) return AGES_ERR_OUT_OF_MEMORY;
    ages::facerig::dna::Cursor c(bytes, byte_count);
    Parse p(c, *store);
    const ages_result res = parse(p, options, out);
    if (res != AGES_OK) {
        h.destroy(store);
        memset(out, 0, sizeof(*out));
        return res;
    }
    out->arena = store;
    out->arena_size = sizeof(Store);
    return AGES_OK;
}

void ages_facerig_epic_dna_free(const ages_host_api* host, ages_facerig_epic_parsed* parsed)
{
    if (!host || !parsed || !parsed->arena) return;
    ages::Host(host).destroy(static_cast<ages::facerig::Store*>(parsed->arena));
    memset(parsed, 0, sizeof(*parsed));
}
