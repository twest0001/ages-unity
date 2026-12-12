// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Compiler diagnostics: each broken graph is refused with the right code.
#include "rigvm_test.hpp"

using namespace rv_test;

namespace {

bool reports(const std::vector<ages_rigvm_diagnostic>& found, int32_t severity, int32_t code)
{
    for (const ages_rigvm_diagnostic& d : found) {
        if (d.severity == severity && d.code == code) return true;
    }
    return false;
}

void refused(Lib& lib, const Graph& g, int32_t code)
{
    Blob out;
    std::vector<ages_rigvm_diagnostic> found;
    CHECK(g.compile(lib, out, &found) == AGES_ERR_RIGVM_COMPILE);
    CHECK(reports(found, AGES_RIGVM_SEVERITY_ERROR, code));
}

}  // namespace

int main()
{
    Lib lib;
    {
        Graph g = set_root_graph();
        g.node("no.such.node");
        refused(lib, g, AGES_RIGVM_DIAG_UNKNOWN_NODE);
    }
    {
        Graph g = set_root_graph();
        const uint32_t add = g.node("math.float.add");
        g.links.erase(g.links.begin() + 1);  // the item link
        g.link(add, 2, 2, 1);
        refused(lib, g, AGES_RIGVM_DIAG_TYPE_MISMATCH);
    }
    {
        Graph g = set_root_graph();
        const uint32_t second = g.bone("b1");
        g.link(second, 2, 2, 1);
        refused(lib, g, AGES_RIGVM_DIAG_DUPLICATE_INPUT);
    }
    {
        Graph g;
        g.bone("b0");
        refused(lib, g, AGES_RIGVM_DIAG_NO_ENTRY);
    }
    {
        Graph g = set_root_graph();
        const uint32_t a = g.node("math.int.add");
        const uint32_t b = g.node("math.int.add");
        g.link(a, 2, b, 0);
        g.link(b, 2, a, 0);
        refused(lib, g, AGES_RIGVM_DIAG_CYCLE);
    }
    {
        // The variable is an int; the node that reads it says float.
        Graph g = loop_graph();
        g.node("var.get", AGES_RIGVM_TYPE_FLOAT, 0);
        refused(lib, g, AGES_RIGVM_DIAG_TYPE_MISMATCH);
    }
    {
        // A node no exec flow reaches is a warning, not an error.
        Graph g = set_root_graph();
        g.node("rig.set_transform");
        Blob out;
        std::vector<ages_rigvm_diagnostic> found;
        CHECK(g.compile(lib, out, &found) == AGES_OK);
        CHECK(reports(found, AGES_RIGVM_SEVERITY_WARNING, AGES_RIGVM_DIAG_UNREACHABLE));
    }
    return 0;
}
