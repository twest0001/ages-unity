// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Graph to program. Our own compiler.
//
// Nodes with exec pins run when exec flow reaches them. A pure node is run again
// before each consumer, so it sees the latest values; a pure node with state
// runs once per evaluation and loop slice (RUN_LAZY). A control-flow node is
//     ZERO block; top: CALL; JUMP_TO_BRANCH; <block> JUMP top; ... <completed>
// var.get has no code (its output is the variable) and var.set is a COPY.
// assets.cpp validates the result again on register.
#include <string.h>

#include "../context.hpp"
#include "ages/animcore/asset_blob.hpp"

namespace ages {
namespace rigvm {
namespace {

constexpr uint32_t kNone = ~0u;
constexpr uint32_t kMaxInstructions = 1u << 20;
constexpr uint32_t kMaxOperands = 1u << 20;
constexpr uint32_t kMaxLiteralBytes = 1u << 20;
constexpr uint32_t kMaxWorkBytes = 1u << 22;
constexpr uint32_t kMaxStateBytes = 1u << 20;
constexpr uint32_t kMaxExternalBytes = 1u << 16;
constexpr uint32_t kMaxNodeSlices = 1u << 16;

struct NodeInfo {
    const NodeDef* def;
    uint32_t pin_base;      // first entry of this node in the pin arrays
    uint32_t slices;        // state copies needed
    uint32_t block_operand;
    uint32_t memo_operand;
    uint32_t stamp;         // dependency walk that last saw the node
    uint32_t reached;
    uint32_t color;         // cycle search
};

struct PinInfo {
    uint32_t source_node;  // data input: linked node, or kNone
    uint32_t source_pin;
    uint32_t target_node;  // exec output: linked node, or kNone
    uint32_t default_index;
    uint32_t operand;
    uint32_t exec_used;    // exec input already linked
};

class Compiler {
public:
    Compiler(ages_plugin_ctx* ctx, const ages_rigvm_graph_desc& desc, ages_rigvm_diagnostic* diagnostics,
             uint32_t capacity)
        : ctx_(ctx), desc_(desc), diagnostics_(diagnostics), capacity_(capacity)
    {
        nodes_.init(ctx->host);
        pins_.init(ctx->host);
        code_.init(ctx->host);
        operands_.init(ctx->host);
        branches_.init(ctx->host);
        entries_.init(ctx->host);
        literals_.init(ctx->host);
        variables_.init(ctx->host);
        strings_.init(ctx->host);
        stack_.init(ctx->host);
        order_.init(ctx->host);
    }

    uint32_t count() const { return count_; }

    ages_result run(const ages_writer* out)
    {
        declare_variables();
        declare_nodes();
        if (!failed_) connect();
        if (!failed_) defaults();
        if (!failed_) find_cycles();
        if (!failed_) allocate();
        if (!failed_) emit_events();
        if (!failed_) layout();
        if (oom_) return AGES_ERR_OUT_OF_MEMORY;
        if (failed_) return AGES_ERR_RIGVM_COMPILE;
        return write(out);
    }

private:
    void report(int32_t severity, int32_t code, uint32_t node, int32_t pin, const char* message)
    {
        if (severity == AGES_RIGVM_SEVERITY_ERROR) failed_ = true;
        if (count_ < capacity_) {
            ages_rigvm_diagnostic& d = diagnostics_[count_];
            memset(&d, 0, sizeof d);
            d.severity = severity;
            d.code = code;
            d.node_id = node < desc_.node_count ? desc_.nodes[node].node_id : 0;
            d.pin = pin;
            for (uint32_t i = 0; i + 1 < sizeof d.message && message[i]; ++i) d.message[i] = message[i];
        }
        ++count_;
    }
    void error(int32_t code, uint32_t node, int32_t pin, const char* message)
    {
        report(AGES_RIGVM_SEVERITY_ERROR, code, node, pin, message);
    }
    void too_large(const char* message)
    {
        if (!full_) error(AGES_RIGVM_DIAG_TOO_LARGE, kNone, -1, message);
        full_ = true;
    }

    bool is_var_get(const NodeInfo& n) const { return strcmp(n.def->name, "var.get") == 0; }
    bool is_var_set(const NodeInfo& n) const { return strcmp(n.def->name, "var.set") == 0; }
    static bool is_event(const NodeInfo& n) { return (n.def->flags & AGES_RIGVM_NODE_EVENT) != 0; }

    static bool has_exec(const NodeInfo& n)
    {
        for (uint32_t p = 0; p < n.def->pin_count; ++p) {
            if (n.def->pins[p].type == AGES_RIGVM_TYPE_EXEC) return true;
        }
        return false;
    }

    int32_t pin_type(uint32_t node, uint32_t pin) const
    {
        const NodeDef& def = *nodes_[node].def;
        if (def.pins[pin].type != AGES_RIGVM_TYPE_GENERIC) return def.pins[pin].type;
        if (is_var_get(nodes_[node]) || is_var_set(nodes_[node])) return desc_.variables[desc_.nodes[node].arg].type;
        return desc_.nodes[node].value_type;
    }

    PinInfo& pin(uint32_t node, uint32_t index) { return pins_[nodes_[node].pin_base + index]; }

    uint32_t find_pin(uint32_t node, const char* name, int32_t direction) const
    {
        const NodeDef& def = *nodes_[node].def;
        for (uint32_t p = 0; p < def.pin_count; ++p) {
            if (def.pins[p].direction == direction && strcmp(def.pins[p].name, name) == 0) return p;
        }
        return kNone;
    }

    static bool finite_value(int32_t type, const uint32_t* words)
    {
        if (type == AGES_RIGVM_TYPE_BOOL || type == AGES_RIGVM_TYPE_INT || type == AGES_RIGVM_TYPE_NAME ||
            type == AGES_RIGVM_TYPE_ITEM) {
            return true;
        }
        for (uint32_t i = 0; i < type_bytes(type) / 4; ++i) {
            if ((words[i] & 0x7f800000u) == 0x7f800000u) return false;
        }
        return true;
    }

    void declare_variables()
    {
        uint32_t offset = 0;
        for (uint32_t i = 0; i < desc_.variable_count; ++i) {
            const ages_rigvm_variable_desc& v = desc_.variables[i];
            const uint32_t bytes = type_bytes(v.type);
            if (!v.name || !v.name[0] || bytes == 0 || !finite_value(v.type, v.value)) {
                error(AGES_RIGVM_DIAG_BAD_LITERAL, kNone, -1, "a variable has no name, a bad type or a bad value");
                return;
            }
            ages_rigvm_variable_record r = {};
            r.name_id = ages_name_id(v.name);
            r.type = v.type;
            r.flags = v.flags & AGES_RIGVM_VARIABLE_PUBLIC;
            r.offset = offset;
            r.name_offset = strings_.size();
            memcpy(r.initial, v.value, bytes);
            for (uint32_t k = 0; k < variables_.size(); ++k) {
                if (variables_[k].name_id == r.name_id) {
                    error(AGES_RIGVM_DIAG_DUPLICATE_INPUT, kNone, -1, "two variables have the same name");
                }
            }
            const uint32_t length = static_cast<uint32_t>(strnlen(v.name, 1024));
            if (!strings_.append(v.name, length) || !strings_.push(0) || !variables_.push(r)) oom_ = failed_ = true;
            offset += bytes;
        }
        external_bytes_ = offset;
        if (offset > kMaxExternalBytes) too_large("too many variable bytes");
    }

    void declare_nodes()
    {
        uint32_t total = 0;
        if (!nodes_.resize(desc_.node_count)) {
            oom_ = failed_ = true;
            return;
        }
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            const ages_rigvm_node_desc& d = desc_.nodes[i];
            const int32_t index = find_node(ctx_, d.type_id);
            if (index < 0) {
                error(AGES_RIGVM_DIAG_UNKNOWN_NODE, i, -1, "unknown node type");
                continue;
            }
            NodeInfo& n = nodes_[i];
            n.def = ctx_->nodes[static_cast<uint32_t>(index)];
            n.pin_base = total;
            n.block_operand = n.memo_operand = kNone;
            total += n.def->pin_count;
            if (d.node_id == 0) error(AGES_RIGVM_DIAG_BAD_LINK, i, -1, "node_id is zero");
            for (uint32_t k = 0; k < i; ++k) {
                if (desc_.nodes[k].node_id == d.node_id) error(AGES_RIGVM_DIAG_BAD_LINK, i, -1, "node_id is not unique");
            }
            if (is_var_get(n) || is_var_set(n)) {
                if (d.arg >= desc_.variable_count) {
                    error(AGES_RIGVM_DIAG_BAD_LITERAL, i, -1, "no such variable");
                } else if (d.value_type != desc_.variables[d.arg].type) {
                    error(AGES_RIGVM_DIAG_TYPE_MISMATCH, i, -1, "node type differs from the variable");
                }
            } else if ((n.def->flags & AGES_RIGVM_NODE_GENERIC) && type_bytes(d.value_type) == 0) {
                error(AGES_RIGVM_DIAG_TYPE_MISMATCH, i, -1, "choose a value type");
            }
            if (d.max_slices > AGES_RIGVM_MAX_SLICE) too_large("max_slices is too large");
        }
        if (failed_) return;
        if (!pins_.resize(total)) {
            oom_ = failed_ = true;
            return;
        }
        for (uint32_t i = 0; i < total; ++i) {
            pins_[i] = PinInfo{kNone, kNone, kNone, kNone, 0, 0};
        }
    }

    void connect()
    {
        for (uint32_t i = 0; i < desc_.link_count; ++i) {
            const ages_rigvm_link_desc& l = desc_.links[i];
            if (l.from_node >= desc_.node_count || l.to_node >= desc_.node_count ||
                l.from_pin >= nodes_[l.from_node].def->pin_count || l.to_pin >= nodes_[l.to_node].def->pin_count) {
                error(AGES_RIGVM_DIAG_BAD_LINK, kNone, -1, "a link names a node or pin that does not exist");
                continue;
            }
            const PinDef& from = nodes_[l.from_node].def->pins[l.from_pin];
            const PinDef& to = nodes_[l.to_node].def->pins[l.to_pin];
            const int32_t at = static_cast<int32_t>(l.to_pin);
            if (from.direction != AGES_RIGVM_PIN_OUTPUT || to.direction != AGES_RIGVM_PIN_INPUT ||
                (to.flags & AGES_RIGVM_PIN_LITERAL_ONLY)) {
                error(AGES_RIGVM_DIAG_BAD_LINK, l.to_node, at, "this pin cannot be linked that way");
                continue;
            }
            if (pin_type(l.from_node, l.from_pin) != pin_type(l.to_node, l.to_pin)) {
                error(AGES_RIGVM_DIAG_TYPE_MISMATCH, l.to_node, at, "pin types differ");
                continue;
            }
            if (from.type == AGES_RIGVM_TYPE_EXEC) {
                PinInfo& out = pin(l.from_node, l.from_pin);
                PinInfo& in = pin(l.to_node, l.to_pin);
                if (out.target_node != kNone || in.exec_used) {
                    error(AGES_RIGVM_DIAG_DUPLICATE_INPUT, l.to_node, at, "an exec pin takes one link");
                    continue;
                }
                out.target_node = l.to_node;
                in.exec_used = 1;
            } else {
                PinInfo& in = pin(l.to_node, l.to_pin);
                if (in.source_node != kNone) {
                    error(AGES_RIGVM_DIAG_DUPLICATE_INPUT, l.to_node, at, "an input takes one link");
                    continue;
                }
                in.source_node = l.from_node;
                in.source_pin = l.from_pin;
            }
        }
    }

    void defaults()
    {
        for (uint32_t i = 0; i < desc_.default_count; ++i) {
            const ages_rigvm_default_desc& d = desc_.defaults[i];
            if (d.node >= desc_.node_count || d.pin >= nodes_[d.node].def->pin_count) {
                error(AGES_RIGVM_DIAG_BAD_LITERAL, kNone, -1, "a value names a pin that does not exist");
                continue;
            }
            const PinDef& p = nodes_[d.node].def->pins[d.pin];
            const int32_t at = static_cast<int32_t>(d.pin);
            if (p.direction != AGES_RIGVM_PIN_INPUT || p.type == AGES_RIGVM_TYPE_EXEC ||
                d.type != pin_type(d.node, d.pin)) {
                error(AGES_RIGVM_DIAG_TYPE_MISMATCH, d.node, at, "value type differs from the pin");
            } else if (!finite_value(d.type, d.value)) {
                error(AGES_RIGVM_DIAG_BAD_LITERAL, d.node, at, "value is not finite");
            } else {
                pin(d.node, d.pin).default_index = i;
            }
        }
    }

    // The node a link leaves to or comes from through pin p, for the cycle search.
    uint32_t neighbour(uint32_t node, uint32_t p)
    {
        const PinDef& d = nodes_[node].def->pins[p];
        if (d.type == AGES_RIGVM_TYPE_EXEC) {
            return d.direction == AGES_RIGVM_PIN_OUTPUT ? pin(node, p).target_node : kNone;
        }
        return kNone;
    }

    void find_cycles()
    {
        // Edges run from producer to consumer: data links backwards from each
        // input, exec links forwards. Searching the reverse graph needs both as
        // "predecessors", so exec predecessors are found first.
        Array<uint32_t> exec_from;
        exec_from.init(ctx_->host);
        if (!exec_from.resize(desc_.node_count)) {
            oom_ = failed_ = true;
            return;
        }
        for (uint32_t i = 0; i < desc_.node_count; ++i) exec_from[i] = kNone;
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            for (uint32_t p = 0; p < nodes_[i].def->pin_count; ++p) {
                const uint32_t to = neighbour(i, p);
                if (to != kNone) exec_from[to] = i;
            }
        }
        for (uint32_t root = 0; root < desc_.node_count; ++root) {
            if (nodes_[root].color) continue;
            stack_.clear();
            if (!stack_.push(root) || !stack_.push(0)) {
                oom_ = failed_ = true;
                return;
            }
            nodes_[root].color = 1;
            while (!stack_.empty()) {
                const uint32_t next = stack_.back();
                const uint32_t node = stack_[stack_.size() - 2];
                const uint32_t pins = nodes_[node].def->pin_count;
                if (next > pins) {
                    nodes_[node].color = 2;
                    stack_.pop();
                    stack_.pop();
                    continue;
                }
                stack_.back() = next + 1;
                uint32_t from = kNone;
                if (next == pins) from = exec_from[node];
                else if (nodes_[node].def->pins[next].type != AGES_RIGVM_TYPE_EXEC) from = pin(node, next).source_node;
                if (from == kNone) continue;
                if (nodes_[from].color == 1) {
                    error(AGES_RIGVM_DIAG_CYCLE, node, -1, "the links form a cycle");
                    return;
                }
                if (nodes_[from].color == 0) {
                    nodes_[from].color = 1;
                    if (!stack_.push(from) || !stack_.push(0)) {
                        oom_ = failed_ = true;
                        return;
                    }
                }
            }
        }
    }

    uint32_t work(uint32_t bytes)
    {
        const uint32_t at = work_bytes_;
        if (bytes > kMaxWorkBytes - work_bytes_) {
            too_large("too much work memory");
            return AGES_RIGVM_OPERAND(AGES_RIGVM_MEMORY_WORK, 0);
        }
        work_bytes_ += bytes;
        return AGES_RIGVM_OPERAND(AGES_RIGVM_MEMORY_WORK, at);
    }

    void allocate()
    {
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            NodeInfo& n = nodes_[i];
            for (uint32_t p = 0; p < n.def->pin_count; ++p) {
                const PinDef& d = n.def->pins[p];
                if (d.type == AGES_RIGVM_TYPE_EXEC || d.direction == AGES_RIGVM_PIN_INPUT) continue;
                pin(i, p).operand =
                    is_var_get(n) ? AGES_RIGVM_OPERAND(AGES_RIGVM_MEMORY_EXTERNAL, variables_[desc_.nodes[i].arg].offset)
                                  : work(type_bytes(pin_type(i, p)));
            }
            if (n.def->flags & AGES_RIGVM_NODE_CONTROL_FLOW) n.block_operand = work(4);
            if (!has_exec(n) && n.def->state_size) n.memo_operand = work(8);
        }
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            for (uint32_t p = 0; p < nodes_[i].def->pin_count; ++p) {
                const PinDef& d = nodes_[i].def->pins[p];
                if (d.type == AGES_RIGVM_TYPE_EXEC || d.direction != AGES_RIGVM_PIN_INPUT) continue;
                PinInfo& in = pin(i, p);
                if (in.source_node != kNone) in.operand = pin(in.source_node, in.source_pin).operand;
                else literal(i, p);
            }
        }
    }

    void literal(uint32_t node, uint32_t p)
    {
        const int32_t type = pin_type(node, p);
        const uint32_t bytes = type_bytes(type);
        PinInfo& in = pin(node, p);
        uint32_t value[AGES_RIGVM_VALUE_WORDS] = {};
        if (in.default_index != kNone) {
            memcpy(value, desc_.defaults[in.default_index].value, bytes);
        } else {
            memcpy(value, nodes_[node].def->pins[p].default_value, bytes);
            // An unset rotation or transform is the identity, not zero.
            bool zero = true;
            for (uint32_t k = 0; k < bytes / 4; ++k) zero = zero && value[k] == 0;
            if (zero && type == AGES_RIGVM_TYPE_QUAT) value[3] = AGES_RIGVM_F(1.0f);
            if (zero && type == AGES_RIGVM_TYPE_TRANSFORM) {
                value[3] = value[8] = value[9] = value[10] = AGES_RIGVM_F(1.0f);
            }
        }
        const uint32_t at = literals_.size();
        if (at + bytes > kMaxLiteralBytes) {
            too_large("too many constant bytes");
            return;
        }
        if (!literals_.append(reinterpret_cast<const uint8_t*>(value), bytes)) oom_ = failed_ = true;
        in.operand = AGES_RIGVM_OPERAND(AGES_RIGVM_MEMORY_LITERAL, at);
    }

    uint32_t here() const { return code_.size(); }

    // Appends an instruction with the operands in `ops` and returns its index.
    uint32_t emit(uint16_t op, const uint32_t* ops, uint32_t op_count, uint32_t a = 0, uint32_t b = 0)
    {
        const uint32_t at = code_.size();
        if (full_ || at >= kMaxInstructions || operands_.size() + op_count > kMaxOperands) {
            too_large("the program is too large");
            return at;
        }
        const ages_rigvm_instruction in = {op, static_cast<uint16_t>(op_count), operands_.size(), a, b};
        if (!operands_.append(ops, op_count) || !code_.push(in)) {
            oom_ = failed_ = full_ = true;
        }
        return at;
    }

    void patch_a(uint32_t instruction, uint32_t a)
    {
        if (instruction < code_.size()) code_[instruction].a = a;
    }

    void emit_call(uint32_t node)
    {
        const NodeInfo& n = nodes_[node];
        uint32_t ops[AGES_RIGVM_MAX_PINS + 1];
        uint32_t k = 0;
        for (uint32_t p = 0; p < n.def->pin_count; ++p) {
            if (n.def->pins[p].type != AGES_RIGVM_TYPE_EXEC) ops[k++] = pin(node, p).operand;
        }
        if (n.def->flags & AGES_RIGVM_NODE_CONTROL_FLOW) ops[k++] = n.block_operand;
        emit(AGES_RIGVM_OP_CALL, ops, k, node);
    }

    void need_slices(uint32_t node, uint32_t slices)
    {
        if (nodes_[node].slices < slices) nodes_[node].slices = slices;
    }

    // Emits the pure nodes `node` reads from, producers first, each once.
    void emit_inputs(uint32_t node, uint32_t slices)
    {
        ++walk_;
        stack_.clear();
        order_.clear();
        if (!stack_.push(node) || !stack_.push(0)) {
            oom_ = failed_ = full_ = true;
            return;
        }
        while (!stack_.empty() && !full_) {
            const uint32_t next = stack_.back();
            const uint32_t at = stack_[stack_.size() - 2];
            if (next >= nodes_[at].def->pin_count) {
                if (at != node && !order_.push(at)) oom_ = failed_ = full_ = true;
                stack_.pop();
                stack_.pop();
                continue;
            }
            stack_.back() = next + 1;
            if (nodes_[at].def->pins[next].type == AGES_RIGVM_TYPE_EXEC) continue;
            const uint32_t from = pin(at, next).source_node;
            if (from == kNone || nodes_[from].stamp == walk_ || has_exec(nodes_[from]) || !nodes_[from].def->fn) {
                continue;
            }
            nodes_[from].stamp = walk_;
            if (!stack_.push(from) || !stack_.push(0)) oom_ = failed_ = full_ = true;
        }
        for (uint32_t i = 0; i < order_.size(); ++i) {
            const uint32_t at = order_[i];
            nodes_[at].reached = 1;
            need_slices(at, slices);
            if (nodes_[at].memo_operand != kNone) {
                const uint32_t start = here();
                emit(AGES_RIGVM_OP_RUN_LAZY, &nodes_[at].memo_operand, 1, start + 2, start + 2);
                emit(AGES_RIGVM_OP_JUMP, nullptr, 0, start + 3);
            }
            emit_call(at);
        }
        // Variables read directly count as used.
        for (uint32_t p = 0; p < nodes_[node].def->pin_count; ++p) {
            const uint32_t from = nodes_[node].def->pins[p].type == AGES_RIGVM_TYPE_EXEC ? kNone
                                                                                         : pin(node, p).source_node;
            if (from != kNone) nodes_[from].reached = 1;
        }
    }

    uint32_t then_target(uint32_t node)
    {
        const NodeDef& def = *nodes_[node].def;
        for (uint32_t p = 0; p < def.pin_count; ++p) {
            if (def.pins[p].type == AGES_RIGVM_TYPE_EXEC && def.pins[p].direction == AGES_RIGVM_PIN_OUTPUT &&
                !(def.pins[p].flags & AGES_RIGVM_PIN_EXEC_BLOCK)) {
                return pin(node, p).target_node;
            }
        }
        return kNone;
    }

    // `node` and everything its "then" pins lead to.
    void emit_chain(uint32_t node, uint32_t slices, uint32_t depth)
    {
        while (node != kNone && !full_) {
            NodeInfo& n = nodes_[node];
            n.reached = 1;
            need_slices(node, slices);
            emit_inputs(node, slices);
            if (is_var_set(n)) {
                const uint32_t value = find_pin(node, "value", AGES_RIGVM_PIN_INPUT);
                const ages_rigvm_variable_record& v = variables_[desc_.nodes[node].arg];
                const uint32_t ops[2] = {pin(node, value).operand,
                                         AGES_RIGVM_OPERAND(AGES_RIGVM_MEMORY_EXTERNAL, v.offset)};
                emit(AGES_RIGVM_OP_COPY, ops, 2, type_bytes(v.type));
            } else if (n.def->flags & AGES_RIGVM_NODE_CONTROL_FLOW) {
                emit_blocks(node, slices, depth);
                return;
            } else {
                emit_call(node);
            }
            node = then_target(node);
        }
    }

    void emit_blocks(uint32_t node, uint32_t slices, uint32_t depth)
    {
        if (depth >= AGES_RIGVM_MAX_DEPTH) {
            too_large("blocks are nested too deeply");
            return;
        }
        const NodeDef& def = *nodes_[node].def;
        const uint32_t block = nodes_[node].block_operand;
        emit(AGES_RIGVM_OP_ZERO, &block, 1, 4);
        const uint32_t top = here();
        emit_call(node);
        const uint32_t first_branch = branches_.size();
        const uint32_t jump = emit(AGES_RIGVM_OP_JUMP_TO_BRANCH, &block, 1, first_branch);
        uint32_t blocks[AGES_RIGVM_MAX_PINS];
        uint32_t block_count = 0;
        uint32_t completed = kNone;
        for (uint32_t p = 0; p < def.pin_count; ++p) {
            if (!(def.pins[p].flags & AGES_RIGVM_PIN_EXEC_BLOCK)) continue;
            if (strcmp(def.pins[p].name, AGES_RIGVM_BRANCH_COMPLETED) == 0) completed = p;
            else blocks[block_count++] = p;
        }
        if (completed != kNone) blocks[block_count++] = completed;  // emitted last
        // The branches of one jump are contiguous: reserve them before nested ones.
        for (uint32_t i = 0; i < block_count; ++i) {
            const ages_rigvm_branch b = {jump, ages_name_id(def.pins[blocks[i]].name), 0, 0};
            if (!branches_.push(b)) {
                oom_ = failed_ = full_ = true;
                return;
            }
        }
        for (uint32_t i = 0; i < block_count && !full_; ++i) {
            const uint32_t p = blocks[i];
            const uint32_t first = here();
            const bool loop = (def.flags & AGES_RIGVM_NODE_LOOP) && p != completed;
            uint32_t inner = slices;
            if (loop) {
                const uint32_t count_pin = find_pin(node, "count", AGES_RIGVM_PIN_INPUT);
                const uint32_t index_pin = find_pin(node, "index", AGES_RIGVM_PIN_OUTPUT);
                if (count_pin == kNone || index_pin == kNone) {
                    error(AGES_RIGVM_DIAG_UNKNOWN_NODE, node, -1, "loop node without count and index pins");
                    return;
                }
                const uint32_t ops[2] = {pin(node, count_pin).operand, pin(node, index_pin).operand};
                emit(AGES_RIGVM_OP_BEGIN_SLICE, ops, 2);
                const uint32_t asked = desc_.nodes[node].max_slices;
                const uint64_t product = uint64_t(slices) * (asked ? asked : AGES_RIGVM_DEFAULT_SLICE);
                inner = product > kMaxNodeSlices ? kMaxNodeSlices : static_cast<uint32_t>(product);
            }
            if (pin(node, p).target_node != kNone) emit_chain(pin(node, p).target_node, inner, depth + 1);
            if (loop) emit(AGES_RIGVM_OP_END_SLICE, nullptr, 0);
            if (p != completed) emit(AGES_RIGVM_OP_JUMP, nullptr, 0, top);
            if (full_) return;
            // An empty "completed" block points at whatever follows this node.
            branches_[first_branch + i].first = first;
            branches_[first_branch + i].last = here() > first ? here() - 1 : first;
        }
    }

    void emit_events()
    {
        for (uint32_t i = 0; i < desc_.node_count && !full_; ++i) {
            if (!is_event(nodes_[i])) continue;
            ages_rigvm_entry e = {};
            if (strcmp(nodes_[i].def->name, "event.setup") == 0) e.event = AGES_RIGVM_EVENT_SETUP;
            else if (strcmp(nodes_[i].def->name, "event.solve") == 0) e.event = AGES_RIGVM_EVENT_SOLVE;
            else {
                e.event = AGES_RIGVM_EVENT_NAMED;
                e.name_id = desc_.nodes[i].arg;
            }
            for (uint32_t k = 0; k < entries_.size(); ++k) {
                if (entries_[k].event == e.event && entries_[k].name_id == e.name_id) {
                    error(AGES_RIGVM_DIAG_DUPLICATE_INPUT, i, -1, "this event appears twice");
                }
            }
            nodes_[i].reached = 1;
            e.instruction = here();
            if (!entries_.push(e)) oom_ = failed_ = full_ = true;
            const uint32_t first = then_target(i);
            if (first != kNone) emit_chain(first, 1, 0);
            emit(AGES_RIGVM_OP_EXIT, nullptr, 0);
        }
        if (entries_.empty()) error(AGES_RIGVM_DIAG_NO_ENTRY, kNone, -1, "add an event node");
    }

    void layout()
    {
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            NodeInfo& n = nodes_[i];
            if (!n.reached && !is_var_get(n)) {
                report(AGES_RIGVM_SEVERITY_WARNING, AGES_RIGVM_DIAG_UNREACHABLE, i, -1, "this node never runs");
            }
            if (n.slices == 0) n.slices = 1;
        }
    }

    ages_result write(const ages_writer* out)
    {
        Array<ages_rigvm_node_record> records;
        records.init(ctx_->host);
        Array<uint8_t> initial;
        initial.init(ctx_->host);
        if (!records.resize(desc_.node_count) || !initial.resize(work_bytes_)) return AGES_ERR_OUT_OF_MEMORY;
        uint32_t state = 0, queries = 0;
        for (uint32_t i = 0; i < desc_.node_count; ++i) {
            const NodeInfo& n = nodes_[i];
            ages_rigvm_node_record& r = records[i];
            r.node_id = desc_.nodes[i].node_id;
            r.type_id = desc_.nodes[i].type_id;
            r.value_type = (n.def->flags & AGES_RIGVM_NODE_GENERIC) ? desc_.nodes[i].value_type : 0;
            r.arg = desc_.nodes[i].arg;
            r.max_slices = n.slices;
            r.state_stride = n.def->state_size;
            if (r.state_stride) {
                const uint64_t bytes = uint64_t(r.state_stride) * n.slices;
                if (bytes > kMaxStateBytes - state) {
                    too_large("too much node state");
                    return AGES_ERR_RIGVM_COMPILE;
                }
                r.state_offset = state;
                state += static_cast<uint32_t>(bytes);
            }
            if (n.def->flags & AGES_RIGVM_NODE_QUERY) {
                r.query_slot = queries;
                queries += n.slices;
                if (queries > AGES_RIGVM_MAX_NODES) {
                    too_large("too many queries");
                    return AGES_ERR_RIGVM_COMPILE;
                }
            }
        }

        ages_rigvm_program_header h = {};
        h.instruction_count = code_.size();
        h.operand_count = operands_.size();
        h.branch_count = branches_.size();
        h.entry_count = entries_.size();
        h.variable_count = variables_.size();
        h.node_count = records.size();
        h.literal_bytes = literals_.size();
        h.work_bytes = work_bytes_;
        h.state_bytes = state;
        h.external_bytes = external_bytes_;
        h.query_count = queries;

        ages::anim::AssetBuilder b(ctx_->host);
        const uint32_t body = static_cast<uint32_t>(sizeof h - sizeof h.asset);
        const uint32_t body_at = b.append(nullptr, body, 8);
        h.instructions_offset = b.append_array(code_.data(), code_.size());
        h.operands_offset = b.append_array(operands_.data(), operands_.size());
        h.branches_offset = b.append_array(branches_.data(), branches_.size());
        h.entries_offset = b.append_array(entries_.data(), entries_.size());
        h.variables_offset = b.append_array(variables_.data(), variables_.size());
        h.nodes_offset = b.append_array(records.data(), records.size());
        h.literals_offset = b.append_array(literals_.data(), literals_.size());
        h.work_init_offset = b.append_array(initial.data(), initial.size());
        h.strings_offset = b.append_array(strings_.data(), strings_.size());
        h.strings_size = strings_.size();
        if (b.ok()) memcpy(b.at(body_at), &h.instruction_count, body);
        return b.finish(AGES_ASSET_RIGVM_PROGRAM, AGES_RIGVM_PROGRAM_BLOB_VERSION, out);
    }

    ages_plugin_ctx* ctx_;
    const ages_rigvm_graph_desc& desc_;
    ages_rigvm_diagnostic* diagnostics_;
    uint32_t capacity_;
    uint32_t count_ = 0;
    bool failed_ = false;
    bool oom_ = false;
    bool full_ = false;  // a size limit or allocation failure: stop emitting
    uint32_t work_bytes_ = 0;
    uint32_t external_bytes_ = 0;
    uint32_t walk_ = 0;

    Array<NodeInfo> nodes_;
    Array<PinInfo> pins_;
    Array<ages_rigvm_instruction> code_;
    Array<uint32_t> operands_;
    Array<ages_rigvm_branch> branches_;
    Array<ages_rigvm_entry> entries_;
    Array<uint8_t> literals_;
    Array<ages_rigvm_variable_record> variables_;
    Array<char> strings_;
    Array<uint32_t> stack_;
    Array<uint32_t> order_;
};

}  // namespace

ages_result AGES_CALL compile(ages_plugin_ctx* ctx, const ages_rigvm_graph_desc* desc,
                              ages_rigvm_diagnostic* diagnostics, uint32_t capacity, uint32_t* out_count,
                              const ages_writer* out)
{
    if (out_count) *out_count = 0;
    if (!ctx || !desc || !out || !out_count || (!diagnostics && capacity) || desc->size < sizeof(*desc) ||
        desc->version != AGES_RIGVM_GRAPH_DESC_VERSION || (!desc->nodes && desc->node_count) ||
        (!desc->links && desc->link_count) || (!desc->defaults && desc->default_count) ||
        (!desc->variables && desc->variable_count)) {
        return AGES_ERR_INVALID_ARG;
    }
    if (desc->node_count > AGES_RIGVM_MAX_NODES || desc->variable_count > AGES_RIGVM_MAX_VARIABLES ||
        desc->link_count > AGES_RIGVM_MAX_NODES * AGES_RIGVM_MAX_PINS ||
        desc->default_count > AGES_RIGVM_MAX_NODES * AGES_RIGVM_MAX_PINS) {
        return AGES_ERR_RIGVM_LIMIT;
    }
    Compiler compiler(ctx, *desc, diagnostics, capacity);
    const ages_result result = compiler.run(out);
    *out_count = compiler.count();
    return result;
}

}  // namespace rigvm
}  // namespace ages
