// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The sample's own graphs and kernels.
using System.Collections.Generic;
using UnityEngine;
using G = Ages.Deform.DeformGraphAsset;
using T = Ages.Deform.DeformGraphAsset.ValueType;

namespace Ages.Samples.Deform
{
    static class DeformGraphs
    {
        static G.Pin In(string name, T type, string domain = "Vertex") =>
            new G.Pin { name = name, type = type, domain = domain };

        static G.Pin Out(string name, T type, string domain = "Vertex") =>
            new G.Pin { name = name, type = type, domain = domain, output = true };

        static void Node(G g, string name, G.NodeKind kind, G.DataInterface di, params G.Pin[] pins)
        {
            var node = new G.Node { name = name, kind = kind, dataInterface = di };
            node.pins.AddRange(pins);
            g.graphs[0].nodes.Add(node);
        }

        static void Interface(G g, string name, G.DataInterface di, params G.Pin[] pins) =>
            Node(g, name, G.NodeKind.Interface, di, pins);

        static void Kernel(G g, string source, params G.Pin[] pins)
        {
            Node(g, "kernel", G.NodeKind.Kernel, G.DataInterface.None, pins);
            var node = g.graphs[0].nodes[g.graphs[0].nodes.Count - 1];
            node.source = source;
            node.domain = "Vertex";
        }

        static void Link(G g, string from, string to)
        {
            var a = from.Split('.');
            var b = to.Split('.');
            g.graphs[0].links.Add(new G.Link { fromNode = a[0], fromPin = a[1], toNode = b[0], toPin = b[1] });
        }

        public static G Morph()
        {
            var g = ScriptableObject.CreateInstance<G>();
            Interface(g, "mesh", G.DataInterface.Mesh, Out("ReadPosition", T.Float3), Out("ReadTangentZ", T.Float4));
            Interface(g, "morph", G.DataInterface.Morph, Out("ReadDeltaPosition", T.Float3),
                Out("ReadDeltaNormal", T.Float3));
            Kernel(g, @"KERNEL
{
    Position(Index, Rest(Index) + Delta(Index));
    const float4 N = RestNormal(Index);
    Normal(Index, float4(normalize(N.xyz + DeltaNormal(Index)), N.w));
}
", In("Rest", T.Float3), In("RestNormal", T.Float4), In("Delta", T.Float3), In("DeltaNormal", T.Float3),
                Out("Position", T.Float3), Out("Normal", T.Float4));
            Interface(g, "output", G.DataInterface.Output, In("WritePosition", T.Float3), In("WriteTangentZ", T.Float4));
            Link(g, "mesh.ReadPosition", "kernel.Rest");
            Link(g, "mesh.ReadTangentZ", "kernel.RestNormal");
            Link(g, "morph.ReadDeltaPosition", "kernel.Delta");
            Link(g, "morph.ReadDeltaNormal", "kernel.DeltaNormal");
            Link(g, "kernel.Position", "output.WritePosition");
            Link(g, "kernel.Normal", "output.WriteTangentZ");
            return g;
        }

        // A flag in the xy plane, held at x = 0, facing -z.
        public static G Wave()
        {
            var g = ScriptableObject.CreateInstance<G>();
            g.variables.Add(new G.Variable { name = "Amplitude", type = T.Float, value = new[] { 0f } });
            Interface(g, "mesh", G.DataInterface.Mesh, Out("ReadPosition", T.Float3));
            Interface(g, "scene", G.DataInterface.Scene, Out("ReadGameTime", T.Float, ""));
            Node(g, "amplitude", G.NodeKind.Variable, G.DataInterface.None, Out("Value", T.Float, ""));
            g.graphs[0].nodes[g.graphs[0].nodes.Count - 1].reference = "Amplitude";
            Kernel(g, @"KERNEL
{
    const float3 P = Rest(Index);
    const float A = Amplitude();
    const float Phase = P.x * 4.5 - Time() * 7.0 + P.y * 2.0;
    const float Hold = saturate(P.x * 1.5);
    const float dHold = P.x < 1.0 / 1.5 ? 1.5 : 0.0;
    const float3 Slope = float3(A * (dHold * sin(Phase) + Hold * 4.5 * cos(Phase)), A * Hold * 2.0 * cos(Phase), -1.0);
    Position(Index, P + float3(0.0, 0.0, A * Hold * sin(Phase)));
    Normal(Index, float4(normalize(Slope), 1.0));
}
", In("Rest", T.Float3), In("Time", T.Float, ""), In("Amplitude", T.Float, ""), Out("Position", T.Float3),
                Out("Normal", T.Float4));
            Interface(g, "output", G.DataInterface.Output, In("WritePosition", T.Float3), In("WriteTangentZ", T.Float4));
            Link(g, "mesh.ReadPosition", "kernel.Rest");
            Link(g, "scene.ReadGameTime", "kernel.Time");
            Link(g, "amplitude.Value", "kernel.Amplitude");
            Link(g, "kernel.Position", "output.WritePosition");
            Link(g, "kernel.Normal", "output.WriteTangentZ");
            return g;
        }

        // Every vertex is a damped spring pulled to where the transform puts it,
        // softer the higher it sits. Position and velocity live in persistent buffers.
        public static G Jiggle()
        {
            var g = ScriptableObject.CreateInstance<G>();
            g.resources.Add(new G.Resource { name = "positions", type = T.Float4, persistent = true });
            g.resources.Add(new G.Resource { name = "velocities", type = T.Float4, persistent = true });
            Interface(g, "mesh", G.DataInterface.Mesh, Out("ReadPosition", T.Float3), Out("ReadTangentZ", T.Float4));
            Interface(g, "component", G.DataInterface.Component, Out("ReadWorldTransform", T.Float3x4, ""));
            Interface(g, "scene", G.DataInterface.Scene, Out("ReadGameTimeDelta", T.Float, ""));
            foreach (var (node, resource, output) in new[]
            {
                ("oldPosition", "positions", true), ("oldVelocity", "velocities", true),
                ("newPosition", "positions", false), ("newVelocity", "velocities", false),
            })
            {
                Node(g, node, G.NodeKind.Resource, G.DataInterface.None,
                    output ? Out("Value", T.Float4) : In("Value", T.Float4));
                g.graphs[0].nodes[g.graphs[0].nodes.Count - 1].reference = resource;
            }
            Kernel(g, @"KERNEL
{
    const float3x4 W = World();
    const float3 Local = Rest(Index);
    const float3 Target = mul(W, float4(Local, 1.0));
    const float4 Old = OldPosition(Index);
    float3 P = Old.w > 0.5 ? Old.xyz : Target;
    float3 V = Old.w > 0.5 ? OldVelocity(Index).xyz : float3(0.0, 0.0, 0.0);
    const float Height = saturate(Local.y / 1.8);
    const float Stiffness = lerp(900.0, 55.0, sqrt(Height));
    const float H = Dt() / 8.0;
    for (int Step = 0; Step < 8; ++Step)
    {
        V += ((Target - P) * Stiffness - V * 3.5) * H;
        P += V * H;
    }
    NewPosition(Index, float4(P, 1.0));
    NewVelocity(Index, float4(V, 0.0));
    // Back to mesh space (the transform has no scale).
    const float3 Offset = P - float3(W[0].w, W[1].w, W[2].w);
    Position(Index, mul(transpose((float3x3)W), Offset));
    Normal(Index, RestNormal(Index));
}
", In("Rest", T.Float3), In("RestNormal", T.Float4), In("World", T.Float3x4, ""), In("Dt", T.Float, ""),
                In("OldPosition", T.Float4), In("OldVelocity", T.Float4), Out("NewPosition", T.Float4),
                Out("NewVelocity", T.Float4), Out("Position", T.Float3), Out("Normal", T.Float4));
            Interface(g, "output", G.DataInterface.Output, In("WritePosition", T.Float3), In("WriteTangentZ", T.Float4));
            Link(g, "mesh.ReadPosition", "kernel.Rest");
            Link(g, "mesh.ReadTangentZ", "kernel.RestNormal");
            Link(g, "component.ReadWorldTransform", "kernel.World");
            Link(g, "scene.ReadGameTimeDelta", "kernel.Dt");
            Link(g, "oldPosition.Value", "kernel.OldPosition");
            Link(g, "oldVelocity.Value", "kernel.OldVelocity");
            Link(g, "kernel.NewPosition", "newPosition.Value");
            Link(g, "kernel.NewVelocity", "newVelocity.Value");
            Link(g, "kernel.Position", "output.WritePosition");
            Link(g, "kernel.Normal", "output.WriteTangentZ");
            return g;
        }

        // Three iterations of "add one on y": the loop test.
        public static G Loop()
        {
            var g = ScriptableObject.CreateInstance<G>();
            Interface(g, "mesh", G.DataInterface.Mesh, Out("ReadPosition", T.Float3));
            Node(g, "entry", G.NodeKind.LoopEntry, G.DataInterface.None, In("P", T.Float3), Out("P", T.Float3));
            Kernel(g, "KERNEL { Out(Index, In(Index) + float3(0.0, 1.0, 0.0)); }", In("In", T.Float3),
                Out("Out", T.Float3));
            Node(g, "return", G.NodeKind.LoopReturn, G.DataInterface.None, In("P", T.Float3), Out("P", T.Float3));
            var nodes = g.graphs[0].nodes;
            nodes[1].pair = "return";
            nodes[3].pair = "entry";
            nodes[3].loopCount = 3;
            Interface(g, "output", G.DataInterface.Output, In("WritePosition", T.Float3));
            Link(g, "mesh.ReadPosition", "entry.P");
            Link(g, "entry.P", "kernel.In");
            Link(g, "kernel.Out", "return.P");
            Link(g, "return.P", "output.WritePosition");
            return g;
        }
    }
}
