// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Sockets;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>Builds one lot: lawn, house, path, fence, trees and yard props. Lot space: origin at the lot centre on the ground, +Z toward the road.</summary>
    public static class LotBuilder
    {
        public static Lot Build(LotPlan plan, BuildContext ctx, Transform parent)
        {
            var kit = ctx.kit;
            var go = new GameObject(plan.Name);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = plan.center;
            go.transform.localRotation = plan.Rotation;
            var lot = go.AddComponent<Lot>();
            lot.street = plan.street; lot.side = plan.side; lot.index = plan.index;
            lot.width = plan.width; lot.depth = plan.depth; lot.seed = plan.seed;

            var rng = new System.Random(plan.seed);
            ctx.Box(go.transform, "Lawn", new Vector3(0, -0.1f, 0), new Vector3(plan.width, 0.2f, plan.depth), kit.lawnColor);

            // House: its back is plan.depth/2 - setback - houseDepth behind the front line.
            var spec = plan.house;
            float houseD = spec.baysDeep * kit.moduleWidth;
            float houseZ = plan.depth * 0.5f - plan.setback - houseD * 0.5f;
            var house = HouseBuilder.Build(spec, kit, go.transform, "House");
            house.transform.localPosition = new Vector3(plan.houseOffsetX, 0, houseZ);
            var authoring = house.GetComponent<HouseAuthoring>();
            lot.house = authoring;

            // Path from the front door to the sidewalk.
            float pathX = plan.houseOffsetX + authoring.FrontDoorX;
            float pathStart = houseZ + houseD * 0.5f + 0.6f;
            float pathEnd = plan.depth * 0.5f;
            if (pathEnd > pathStart)
                ctx.Box(go.transform, "Path", new Vector3(pathX, 0.01f, (pathStart + pathEnd) * 0.5f), new Vector3(1.2f, 0.06f, pathEnd - pathStart), kit.sidewalkColor);

            if (plan.fence != FenceMode.None) BuildFence(ctx, go.transform, plan, pathX);

            // Trees stay off the house, the path and the lot edge.
            var houseRect = new Rect(plan.houseOffsetX - spec.baysWide * kit.moduleWidth * 0.5f - 2f, houseZ - houseD * 0.5f - 2f, spec.baysWide * kit.moduleWidth + 4f, houseD + 4f);
            for (int i = 0; i < plan.trees; i++)
            {
                for (int attempt = 0; attempt < 12; attempt++)
                {
                    float x = ((float)rng.NextDouble() - 0.5f) * (plan.width - 3f);
                    float z = ((float)rng.NextDouble() - 0.5f) * (plan.depth - 3f);
                    if (houseRect.Contains(new Vector2(x, z))) continue;
                    if (z > houseZ && Mathf.Abs(x - pathX) < 1.5f) continue;
                    BuildTree(ctx, go.transform, new Vector3(x, 0, z), rng, i);
                    break;
                }
            }

            // Yard props from the kit, if it has any.
            if (kit.yardProps != null && kit.yardProps.Length > 0)
            {
                int n = rng.Next(1, 4);
                for (int i = 0; i < n; i++)
                {
                    var prefab = kit.yardProps[rng.Next(kit.yardProps.Length)];
                    if (prefab == null) continue;
                    float x = ((float)rng.NextDouble() - 0.5f) * (plan.width - 3f);
                    float z = Mathf.Lerp(houseZ - houseD * 0.5f - 6f, houseZ - houseD * 0.5f - 1.5f, (float)rng.NextDouble());
                    ctx.Instance(prefab, go.transform, prefab.name, new Vector3(x, 0, z), Quaternion.Euler(0, rng.Next(360), 0), Vector3.one);
                }
            }

            return lot;
        }

        static void BuildTree(BuildContext ctx, Transform parent, Vector3 at, System.Random rng, int i)
        {
            var kit = ctx.kit;
            if (kit.treePrefabs != null && kit.treePrefabs.Length > 0 && kit.treePrefabs[rng.Next(kit.treePrefabs.Length)] is GameObject prefab)
            {
                ctx.Instance(prefab, parent, "Tree " + (i + 1), at, Quaternion.Euler(0, rng.Next(360), 0), Vector3.one * Mathf.Lerp(0.85f, 1.2f, (float)rng.NextDouble()));
                return;
            }
            float h = Mathf.Lerp(2.6f, 4.2f, (float)rng.NextDouble());
            float crown = Mathf.Lerp(2.2f, 3.4f, (float)rng.NextDouble());
            var tree = new GameObject("Tree " + (i + 1)).transform;
            tree.SetParent(parent, false);
            tree.localPosition = at;
            ctx.Primitive(PrimitiveType.Cylinder, tree, "Trunk", new Vector3(0, h * 0.5f, 0), new Vector3(0.35f, h * 0.5f, 0.35f), kit.woodColor);
            ctx.Primitive(PrimitiveType.Sphere, tree, "Crown", new Vector3(0, h + crown * 0.3f, 0), new Vector3(crown, crown, crown), kit.foliageColor, false);
        }

        static void BuildFence(BuildContext ctx, Transform parent, LotPlan plan, float pathX)
        {
            var kit = ctx.kit;
            var fence = new GameObject("Fence").transform;
            fence.SetParent(parent, false);
            float fh = kit.fenceHeight, inset = 0.4f;
            float x0 = -plan.width * 0.5f + inset, x1 = plan.width * 0.5f - inset;
            float zFront = plan.depth * 0.5f - inset, zBack = -plan.depth * 0.5f + inset;
            void Run(Vector3 a, Vector3 b, bool skipPath)
            {
                float len = Vector3.Distance(a, b);
                int sections = Mathf.Max(1, Mathf.RoundToInt(len / kit.moduleWidth));
                var dir = (b - a).normalized;
                var rot = Quaternion.LookRotation(dir == Vector3.zero ? Vector3.forward : dir);
                float sectionLen = len / sections;
                for (int i = 0; i < sections; i++)
                {
                    var c = a + dir * (sectionLen * (i + 0.5f));
                    if (skipPath && Mathf.Abs(c.x - pathX) < 0.9f && Mathf.Abs(c.z - zFront) < 0.5f) continue;
                    if (kit.fencePrefab != null)
                    {
                        ctx.Instance(kit.fencePrefab, fence, "Fence section", c, rot * Quaternion.Euler(0, 90, 0), new Vector3(1, 1, sectionLen / kit.moduleWidth));
                        continue;
                    }
                    var section = new GameObject("Fence section").transform;
                    section.SetParent(fence, false);
                    section.localPosition = c;
                    section.localRotation = rot;
                    ctx.Box(section, "Post", new Vector3(0, fh * 0.5f, sectionLen * 0.5f), new Vector3(0.1f, fh, 0.1f), kit.woodColor);
                    ctx.Box(section, "Top rail", new Vector3(0, fh * 0.85f, 0), new Vector3(0.05f, 0.1f, sectionLen), kit.woodColor);
                    ctx.Box(section, "Low rail", new Vector3(0, fh * 0.4f, 0), new Vector3(0.05f, 0.1f, sectionLen), kit.woodColor);
                }
            }
            Run(new Vector3(x0, 0, zFront), new Vector3(x1, 0, zFront), true);
            if (plan.fence == FenceMode.Full)
            {
                Run(new Vector3(x0, 0, zBack), new Vector3(x1, 0, zBack), false);
                Run(new Vector3(x0, 0, zFront), new Vector3(x0, 0, zBack), false);
                Run(new Vector3(x1, 0, zFront), new Vector3(x1, 0, zBack), false);
            }
        }
    }
}
