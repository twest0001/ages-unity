// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release
// Original: Engine/Plugins/Mutable/Source/MutableRuntime/Internal/MuR/Model.h, ProgramCache.h,
//           Private/MuR/CodeRunner.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

/* The loaded model and the serial, resumable VM. Used by native/systems/custom/src/. */
#pragma once

#include <string.h>

#include "CoreMinimal.h"
#include "ages/epic/custom_data.hpp"

namespace ages {
namespace custom {

/* A validated, read-only view of a model blob. The blob bytes are 8-byte
 * aligned and outlive the Model (owned or retained by the plugin). */
struct Model {
    const uint8_t* blob = nullptr;
    uint64_t size = 0;
    uint64_t content_hash = 0;
    const ModelHeader* header = nullptr;

    template <class T>
    const T* section(Section s) const { return reinterpret_cast<const T*>(blob + header->sections[s].offset); }
    template <class T>
    uint64_t section_count(Section s) const { return header->sections[s].size / sizeof(T); }

    uint32_t op_count() const { return header->op_count; }
    const uint8_t* op(Address a) const { return section<uint8_t>(SEC_CODE) + section<uint32_t>(SEC_OP_OFFSETS)[a]; }
    OpHeader op_header(Address a) const { OpHeader h; memcpy(&h, op(a), sizeof h); return h; }
    template <class T>
    T args(Address a) const { T t; memcpy(&t, op(a) + sizeof(OpHeader), sizeof t); return t; }
    /* Bytes that follow the fixed arguments T (switch cases, address lists). */
    template <class T>
    const uint8_t* tail(Address a) const { return op(a) + sizeof(OpHeader) + sizeof(T); }

    uint32_t param_count() const { return uint32_t(section_count<ParamRec>(SEC_PARAMS)); }
    const ParamRec* params() const { return section<ParamRec>(SEC_PARAMS); }
};

/* Checks everything the VM later relies on. `log` gets one line on failure. */
ages_result model_load(const ages_host_api* host, const void* blob, uint64_t size, Model& out);

/* ---- values -------------------------------------------------------------------- */
template <class T>
struct Box {
    T value;
    uint32_t refs = 1;
    uint64_t bytes = 0;
};

struct Value {
    float color[4] = {0, 0, 0, 0}; /* Scalar in [0] */
    int32_t i = 0;                 /* Bool, Int */
    Box<Image>* image = nullptr;
    Box<Layout>* layout = nullptr;
    Box<Mesh>* mesh = nullptr;
};

/* ---- results -------------------------------------------------------------------- */
struct ResultSurface {
    uint32_t name_id;
    uint64_t material_ref;
    uint32_t first_index, index_count;
    TArray<ages_custom_surface_value> values;
};
struct ResultLod {
    Mesh mesh;
    TArray<ResultSurface> surfaces;
};
struct ResultComponent {
    uint32_t name_id = 0;
    TArray<ResultLod> lods;
    TArray<ages_custom_bone> bones;
};
struct ResultImage {
    Image image;
    uint64_t content_hash = 0;
};
struct Results {
    TArray<ResultComponent> components;
    TArray<ResultImage> images;
};

/* ---- the VM ------------------------------------------------------------------------ */
struct VmOptions {
    uint32_t lod_first = 0;
    uint32_t lod_count = 0; /* 0 = all */
    uint32_t mips_to_skip = 0;
    bool parallel = false;
    uint64_t memory_budget = 0; /* 0 = unlimited */
};

class Vm {
public:
    Vm() = default;
    ~Vm() { release(); }
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

    /* `values` has one entry per model parameter and is copied. */
    void start(const ages_host_api* host, const Model* model, const ages_custom_value* values,
               const VmOptions& options);
    /* AGES_OK when done, AGES_CUSTOM_PENDING, or an error (then FAILED). */
    ages_result step(uint64_t budget_ns, const int32_t* cancel);
    void release();

    const Results& results() const { return results_; }
    uint32_t ops_done() const { return ops_done_; }
    uint32_t ops_scheduled() const { return ops_scheduled_; }
    uint64_t memory_bytes() const { return memory_; }

private:
    struct Task { Address at; uint32_t stage; };
    struct Slot { Value value; uint32_t users = 0; bool done = false; };

    ages_result run_op(const Task& task);
    void schedule(Address at);
    void finish(Address at, const Value& v);
    void consume(Address at);           /* one user of `at` is done with it */
    void drop(Value& v);
    const Value& get(Address at) const;
    ages_result assemble();
    ages_result assemble_lod(Address lod, ResultLod& out);
    uint32_t add_image(const Box<Image>* image);

    template <class T>
    Box<T>* new_box();
    template <class T>
    Box<T>* share(Box<T>* box) { if (box) ++box->refs; return box; }
    template <class T>
    void unref(Box<T>*& box);
    void account(uint64_t& box_bytes, uint64_t bytes) { box_bytes = bytes; memory_ += bytes; }

    const ages_host_api* host_ = nullptr;
    const Model* model_ = nullptr;
    Context context_ = {nullptr, false};
    VmOptions options_;
    TArray<ages_custom_value> values_;
    TArray<Slot> slots_;
    TArray<Task> stack_;
    Results results_;
    uint32_t ops_done_ = 0;
    uint32_t ops_scheduled_ = 0;
    uint64_t memory_ = 0;
    ages_result status_ = AGES_CUSTOM_PENDING;
};

/* Calls fn(address) for every input of the op at `at` that must be computed
 * before it, in a fixed order. Conditional and Switch report only their
 * selector: the VM schedules the chosen branch itself. */
template <class Fn>
void for_each_input(const Model& m, Address at, uint32_t lod_first, uint32_t lod_count, Fn&& fn);

} // namespace custom
} // namespace ages

#include "ages/epic/custom_inputs.inl"
