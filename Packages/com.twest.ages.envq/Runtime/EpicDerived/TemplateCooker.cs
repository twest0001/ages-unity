// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h (FEnvTraceData, FEnvDirection),
//           EnvQueryTest.h (test settings), Generators/*.h, Tests/*.h (settings);
//           Engine/Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h and
//           Private/GameplayTagContainer.cpp (FGameplayTagQuery::QueryTokenStream layout)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Cooks the authoring model into the flat ages_envq_template_desc.
using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;
using D = Ages.Envq.AgesEnvqDefsH;

namespace Ages.Envq
{
    /// <summary>
    /// A cooked template: plain arrays that can be registered into any image of
    /// the library (again after a hot-swap).
    /// </summary>
    public sealed unsafe class CookedTemplate
    {
        public AgesEnvqOptionDesc[] options;
        public AgesEnvqGeneratorDesc[] generators;
        public AgesEnvqTestDesc[] tests;
        public byte[][] tagQueries; // by test index, null when the test has none
        public byte[] name;
        public uint maxItems;
        /// <summary>Parameter names bound to angles: hosts pass degrees, the library wants radians.</summary>
        public readonly HashSet<uint> angleParams = new HashSet<uint>();
        /// <summary>Every run parameter the template reads, by id.</summary>
        public readonly Dictionary<uint, string> parameters = new Dictionary<uint, string>();
        /// <summary>Host contexts the template reads, by id.</summary>
        public readonly Dictionary<uint, AgesQueryContext> contexts = new Dictionary<uint, AgesQueryContext>();

        public int Register(void* ctx, ref AgesEnvqApi api, ulong id)
        {
            var pins = new List<System.Runtime.InteropServices.GCHandle>();
            var testCopy = (AgesEnvqTestDesc[])tests.Clone();
            try
            {
                for (int i = 0; i < testCopy.Length; i++)
                {
                    if (tagQueries[i] == null) continue;
                    var h = System.Runtime.InteropServices.GCHandle.Alloc(tagQueries[i], System.Runtime.InteropServices.GCHandleType.Pinned);
                    testCopy[i].tag_query = (void*)h.AddrOfPinnedObject();
                    testCopy[i].tag_query_size = (ulong)tagQueries[i].Length;
                    pins.Add(h);
                }
                fixed (AgesEnvqOptionDesc* o = options)
                fixed (AgesEnvqGeneratorDesc* g = generators)
                fixed (AgesEnvqTestDesc* t = testCopy)
                fixed (byte* n = name)
                {
                    var desc = new AgesEnvqTemplateDesc
                    {
                        size = (uint)sizeof(AgesEnvqTemplateDesc),
                        version = D.AGES_ENVQ_TEMPLATE_DESC_VERSION,
                        option_count = (uint)options.Length,
                        generator_count = (uint)generators.Length,
                        test_count = (uint)tests.Length,
                        max_items = maxItems,
                        options = o,
                        generators = g,
                        tests = t,
                        name = n,
                    };
                    return api.template_register(ctx, id, &desc);
                }
            }
            finally
            {
                foreach (var h in pins) h.Free();
            }
        }
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class TemplateCooker
    {
        public static CookedTemplate Cook(string name, IReadOnlyList<EnvqOption> source, int maxItems)
        {
            var c = s_Cooking = new CookedTemplate { name = AgesCore.Utf8(name ?? ""), maxItems = (uint)Mathf.Max(0, maxItems) };
            var options = new List<AgesEnvqOptionDesc>();
            var generators = new List<AgesEnvqGeneratorDesc>();
            var tests = new List<AgesEnvqTestDesc>();
            var blobs = new List<byte[]>();
            // Breadth-first, so that every composite's children are one contiguous run.
            var queue = new Queue<(int index, EnvqGenerator g)>();

            foreach (var option in source)
            {
                if (option == null || option.generator == null) continue;
                int root = generators.Count;
                generators.Add(default);
                queue.Enqueue((root, option.generator));
                while (queue.Count > 0)
                {
                    var (index, g) = queue.Dequeue();
                    var desc = Generator(c, g);
                    if (g is CompositeGenerator composite)
                    {
                        desc.first_child = (uint)generators.Count;
                        foreach (var child in composite.children)
                        {
                            if (child == null) continue;
                            queue.Enqueue((generators.Count, child));
                            generators.Add(default);
                            desc.child_count++;
                        }
                    }
                    generators[index] = desc;
                }

                int first = tests.Count;
                foreach (var test in option.tests)
                {
                    if (test == null || !test.enabled) continue;
                    tests.Add(Test(c, test, out var blob));
                    blobs.Add(blob);
                }
                options.Add(new AgesEnvqOptionDesc { generator = (uint)root, first_test = (uint)first, test_count = (uint)(tests.Count - first) });
            }

            c.options = options.ToArray();
            c.generators = generators.ToArray();
            c.tests = tests.ToArray();
            c.tagQueries = blobs.ToArray();
            return c;
        }

        // ---- values -------------------------------------------------------

        static AgesEnvqValue Num(in EnvqFloat f) => new AgesEnvqValue { value = f.value, param = ParamId(f.param) };

        static AgesEnvqValue Flag(in EnvqBool b) => new AgesEnvqValue { value = b.value ? 1f : 0f, param = ParamId(b.param) };

        static AgesEnvqValue Angle(CookedTemplate c, in EnvqFloat f)
        {
            uint p = ParamId(f.param);
            if (p != 0) c.angleParams.Add(p);
            return new AgesEnvqValue { value = f.value * Mathf.Deg2Rad, param = p };
        }

        static CookedTemplate s_Cooking; // main thread only

        static uint ParamId(string name)
        {
            if (string.IsNullOrEmpty(name)) return 0u;
            uint id = AgesCore.NameId(name);
            s_Cooking.parameters[id] = name;
            return id;
        }

        static uint Context(CookedTemplate c, in EnvqContext x)
        {
            switch (x.kind)
            {
                case EnvqContextKind.Querier: return D.AGES_ENVQ_CTX_QUERIER;
                case EnvqContextKind.Item: return D.AGES_ENVQ_CTX_ITEM;
                default:
                    if (x.context == null) return D.AGES_ENVQ_CTX_NONE;
                    c.contexts[x.context.Id] = x.context;
                    return x.context.Id;
            }
        }

        static AgesEnvqDirection Direction(CookedTemplate c, in EnvqDirection d)
        {
            var r = new AgesEnvqDirection { mode = (int)d.mode };
            if (d.mode == EnvqDirectionMode.Rotation) r.rotation = Context(c, d.rotation);
            else { r.from = Context(c, d.from); r.to = Context(c, d.to); }
            return r;
        }

        static AgesEnvqTrace Trace(EnvqTraceData t)
        {
            if (t == null) return default;
            return new AgesEnvqTrace
            {
                mode = (int)t.mode,
                shape = (int)t.shape,
                channel = unchecked((uint)t.layers.value),
                nav_filter = unchecked((uint)t.navAreaMask),
                project_down = t.projectDown,
                project_up = t.projectUp,
                extent_x = t.extentX,
                extent_y = t.extentY,
                extent_z = t.extentZ,
                post_projection_vertical_offset = t.postProjectionVerticalOffset,
            };
        }

        // ---- generators ---------------------------------------------------

        static AgesEnvqGeneratorDesc Generator(CookedTemplate c, EnvqGenerator g)
        {
            var d = new AgesEnvqGeneratorDesc
            {
                kind = g.Kind,
                item_type = (int)g.ItemType,
                flags = g.autoSortTests ? D.AGES_ENVQ_GEN_AUTO_SORT_TESTS : 0u,
                normalization = (int)g.normalization,
                projection = Trace(g.Projection),
            };
            if (!(g is CompositeGenerator)) d.center = Context(c, g.Center);

            switch (g)
            {
                case SimpleGridGenerator s:
                    d.v_0 = Num(s.gridHalfSize);
                    d.v_1 = Num(s.spaceBetween);
                    break;
                case PathingGridGenerator p:
                    d.v_0 = Num(p.gridHalfSize);
                    d.v_1 = Num(p.spaceBetween);
                    d.v_2 = Flag(p.pathToItem);
                    d.v_3 = Num(p.scanRangeMultiplier);
                    d.projection.mode = D.AGES_ENVQ_TRACE_NAVIGATION;
                    break;
                case DonutGenerator n:
                    if (n.defineArc) d.flags |= D.AGES_ENVQ_GEN_DEFINE_ARC;
                    if (n.spiralPattern) d.flags |= D.AGES_ENVQ_GEN_SPIRAL;
                    d.spacing = (int)n.spacing;
                    d.arc = Direction(c, n.arcDirection);
                    d.v_0 = Num(n.innerRadius);
                    d.v_1 = Num(n.outerRadius);
                    d.v_2 = Num(n.numberOfRings);
                    d.v_3 = Num(n.pointsPerRing);
                    d.v_4 = Num(n.spaceBetweenPoints);
                    d.v_5 = Angle(c, n.arcAngle);
                    break;
                case OnCircleGenerator o:
                    if (o.defineArc) d.flags |= D.AGES_ENVQ_GEN_DEFINE_ARC;
                    if (o.ignoreContextEntities) d.flags |= D.AGES_ENVQ_GEN_IGNORE_CONTEXT_ENTITIES;
                    d.spacing = (int)o.spacing;
                    d.arc = Direction(c, o.arcDirection);
                    d.v_0 = Num(o.radius);
                    d.v_1 = Num(o.spaceBetween);
                    d.v_2 = Num(o.numberOfPoints);
                    d.v_3 = Angle(c, o.arcAngle);
                    d.v_4 = Num(o.centerHeightOffset);
                    d.v_5 = Angle(c, o.arcDirectionOffset);
                    d.trace = Trace(o.trace);
                    break;
                case ConeGenerator k:
                    if (k.includeContextLocation) d.flags |= D.AGES_ENVQ_GEN_INCLUDE_CONTEXT;
                    d.v_0 = Num(k.alignedPointsDistance);
                    d.v_1 = Angle(c, k.coneAngle);
                    d.v_2 = Angle(c, k.angleStep);
                    d.v_3 = Num(k.range);
                    break;
                case EntitiesGenerator e:
                    d.category = unchecked((int)(string.IsNullOrEmpty(e.category) ? 0u : AgesCore.TagId(e.category)));
                    d.v_0 = Flag(e.onlyWithinRadius);
                    d.v_1 = Num(e.searchRadius);
                    break;
                case PerceivedGenerator p:
                    if (p.includeKnownEntities) d.flags |= D.AGES_ENVQ_GEN_KNOWN_ACTORS;
                    d.category = (int)p.sense;
                    d.v_0 = Num(p.searchRadius);
                    if (d.v_0.param == 0 && d.v_0.value < 0f) d.v_0.value = 0f;
                    break;
                case CompositeGenerator m:
                    if (m.allowMixedTypes) d.flags |= D.AGES_ENVQ_GEN_ALLOW_MIXED_TYPES;
                    break;
            }
            return d;
        }

        // ---- tests ----------------------------------------------------------

        static AgesEnvqTestDesc Test(CookedTemplate c, EnvqTest t, out byte[] tagQuery)
        {
            tagQuery = null;
            var d = new AgesEnvqTestDesc
            {
                kind = t.Kind,
                purpose = (int)t.purpose,
                // 5.9 SetWorkOnFloatValues(false): bool tests always filter by match.
                filter_type = t.IsBoolTest ? D.AGES_ENVQ_FILTER_MATCH : (int)t.filterType,
                cost = (int)t.cost,
                score_equation = (int)t.scoringEquation,
                clamp_min_type = (int)t.clampMinType,
                clamp_max_type = (int)t.clampMaxType,
                normalization_type = (int)t.normalizationType,
                context_filter_op = (int)t.multipleContextFilter,
                context_score_op = (int)t.multipleContextScore,
                flags = t.defineReferenceValue ? D.AGES_ENVQ_TEST_DEFINE_REFERENCE : 0u,
                bool_value = Flag(t.boolValue),
                float_min = Num(t.floatMin),
                float_max = Num(t.floatMax),
                clamp_min = Num(t.clampMin),
                clamp_max = Num(t.clampMax),
                scoring_factor = Num(t.scoringFactor),
                reference = Num(t.referenceValue),
            };

            switch (t)
            {
                case DistanceTest x:
                    d.mode = (int)x.mode;
                    d.context = Context(c, x.distanceTo);
                    break;
                case DotTest x:
                    d.mode = (int)x.mode;
                    d.line_a = Direction(c, x.lineA);
                    d.line_b = Direction(c, x.lineB);
                    if (x.absoluteValue) d.flags |= D.AGES_ENVQ_TEST_ABSOLUTE_VALUE;
                    break;
                case TraceTest x:
                    d.context = Context(c, x.context);
                    d.trace = Trace(x.trace);
                    d.v_0 = Flag(x.traceFromContext);
                    d.v_1 = Num(x.itemHeightOffset);
                    d.v_2 = Num(x.contextHeightOffset);
                    break;
                case OverlapTest x:
                    d.trace.shape = (int)x.shape;
                    d.trace.extent_x = x.extentX;
                    d.trace.extent_y = x.extentY;
                    d.trace.extent_z = x.extentZ;
                    d.trace.channel = unchecked((uint)x.layers.value);
                    if (x.onlyBlockingHits) d.trace.flags |= D.AGES_ENVQ_TRACE_ONLY_BLOCKING;
                    d.overlap_offset = Envq.Vec(x.shapeOffset);
                    if (x.skipQuerier) d.flags |= D.AGES_ENVQ_TEST_SKIP_QUERIER;
                    break;
                case ProjectTest x:
                    d.trace = Trace(x.projection);
                    break;
                case PathfindingTest x: // also the batch test
                    d.mode = (int)x.mode;
                    d.context = Context(c, x.context);
                    d.trace.nav_filter = unchecked((uint)x.navAreaMask);
                    d.v_0 = Flag(x.pathFromContext);
                    d.v_1 = Flag(x.skipUnreachable);
                    if (x is PathfindingBatchTest batch) d.v_2 = Num(batch.scanRangeMultiplier);
                    break;
                case VolumeTest x:
                    d.host_test = AgesCore.NameId(x.volumeSet);
                    if (x.complexVolumeTest) d.trace.flags |= D.AGES_ENVQ_TRACE_COMPLEX;
                    break;
                case TagsTest x:
                    tagQuery = TagQuery(x.requireAll, x.requireAny, x.requireNone);
                    if (x.rejectIncompatibleItems) d.flags |= D.AGES_ENVQ_TEST_REJECT_INCOMPATIBLE;
                    break;
                case HostTest x:
                    if (x.test != null)
                    {
                        AgesHostTest.Register(x.test);
                        d.host_test = x.test.Id;
                        if (x.test.ReturnsBool) d.flags |= D.AGES_ENVQ_TEST_BOOL_RESULT;
                    }
                    break;
            }
            return d;
        }

        // ---- tag query blob ('AGTQ', ages_tags_defs.h) -----------------------

        // AGES_TAGQ_* expression types and the blob header constants.
        const uint AllExprMatch = 5, AnyTags = 1, AllTags = 2, NoTags = 3;
        const uint BlobMagic = (uint)('A' | ('G' << 8) | ('T' << 16) | ('Q' << 24));

        /// <summary>All of `all`, any of `any` and none of `none`; empty lists are left out.</summary>
        public static byte[] TagQuery(IReadOnlyList<string> all, IReadOnlyList<string> any, IReadOnlyList<string> none)
        {
            var ids = new List<uint>();
            var exprs = new List<List<byte>>();
            void Add(uint type, IReadOnlyList<string> tags)
            {
                if (tags == null) return;
                var tokens = new List<byte> { (byte)type, 0 };
                foreach (var tag in tags)
                {
                    if (string.IsNullOrEmpty(tag)) continue;
                    uint id = AgesCore.TagId(tag);
                    int at = ids.IndexOf(id);
                    if (at < 0) { at = ids.Count; ids.Add(id); }
                    tokens.Add((byte)at);
                    tokens[1]++;
                }
                if (tokens[1] != 0) exprs.Add(tokens);
            }
            Add(AllTags, all);
            Add(AnyTags, any);
            Add(NoTags, none);
            if (ids.Count > 255) throw new ArgumentException("a tag query takes at most 255 tags");

            var stream = new List<byte> { 0 /* stream version */, (byte)(exprs.Count > 0 ? 1 : 0) };
            if (exprs.Count > 1) { stream.Add((byte)AllExprMatch); stream.Add((byte)exprs.Count); }
            foreach (var e in exprs) stream.AddRange(e);

            int padded = (stream.Count + 3) & ~3;
            var blob = new byte[24 + padded + ids.Count * 4];
            void U32(int offset, uint value) => Buffer.BlockCopy(BitConverter.GetBytes(value), 0, blob, offset, 4);
            U32(0, BlobMagic);
            U32(4, 1); // AGES_TAGQ_VERSION
            U32(8, (uint)stream.Count);
            U32(12, (uint)ids.Count);
            U32(16, (uint)blob.Length);
            stream.CopyTo(blob, 24);
            for (int i = 0; i < ids.Count; i++) U32(24 + padded + i * 4, ids[i]);
            return blob;
        }
    }
}
