// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Physics.EditorTools
{
    /// <summary>The rules behind every inline issue and Tools > AGES > Physics > Validate All.</summary>
    public static class PhysicsValidation
    {
        public static IEnumerable<AgesIssue> Validate(Object target)
        {
            switch (target)
            {
                case AgesCollider c: return Collider(c);
                case AgesBody b: return Body(b);
                case AgesJoint j: return Joint(j);
                case AgesPhysicsWorld w: return World(w);
                case AgesGeometryAsset g: return Geometry(g);
                case AgesCollisionSettings s: return Settings(s);
                case AgesPhysXMirror m: return Mirror(m);
                default: return Enumerable.Empty<AgesIssue>();
            }
        }

        static IEnumerable<AgesIssue> Collider(AgesCollider c)
        {
            var go = c.gameObject;
            var unity = go.GetComponents<UnityEngine.Collider>().Where(u => u.enabled).ToArray();
            if (unity.Length > 0)
                yield return AgesIssue.Warning($"'{go.name}' also has a Unity collider: both physics worlds collide with it, " +
                                               "and they don't see each other.", c)
                    .WithFix("Disable Unity colliders", () =>
                    {
                        foreach (var u in unity)
                        {
                            AgesUndo.Record(u, "Disable Unity Collider");
                            u.enabled = false;
                            AgesUndo.Changed(u);
                        }
                    });

            var body = c.GetComponentInParent<AgesBody>();
            bool dynamic = body != null && body.Type == AgesBodyType.Dynamic;
            var scale = c.transform.lossyScale.Abs();
            bool uneven = Mathf.Abs(scale.x - scale.y) > 1e-3f || Mathf.Abs(scale.x - scale.z) > 1e-3f;

            switch (c)
            {
                case AgesSphereCollider _ when uneven:
                    yield return AgesIssue.Warning($"'{go.name}' is scaled unevenly: the sphere uses the largest axis. Scale it evenly to avoid surprises.", c);
                    break;
                case AgesConvexCollider convex:
                    if (convex.mesh == null && convex.cooked == null)
                    {
                        var issue = AgesIssue.Error($"'{go.name}' has no mesh.", c).At("mesh");
                        if (go.TryGetComponent<MeshFilter>(out var mf) && mf.sharedMesh != null)
                            issue.WithFix("Use the Mesh Filter's mesh", () => Set(convex, "mesh", mf.sharedMesh));
                        yield return issue;
                    }
                    if (convex.cooked != null && convex.cooked.IsStale)
                        yield return Stale(convex.cooked);
                    break;
                case AgesMeshCollider mesh:
                    if (mesh.mesh == null && mesh.cooked == null)
                    {
                        var issue = AgesIssue.Error($"'{go.name}' has no mesh.", c).At("mesh");
                        if (go.TryGetComponent<MeshFilter>(out var mf) && mf.sharedMesh != null)
                            issue.WithFix("Use the Mesh Filter's mesh", () => Set(mesh, "mesh", mf.sharedMesh));
                        yield return issue;
                    }
                    if (dynamic)
                        yield return AgesIssue.Error($"'{go.name}': triangle meshes only work on static or kinematic bodies.", c)
                            .WithFix("Use a convex hull", () =>
                            {
                                using (AgesUndo.Group("Use Convex Collider"))
                                {
                                    var convex = Undo.AddComponent<AgesConvexCollider>(go);
                                    convex.mesh = mesh.mesh;
                                    convex.material = mesh.material;
                                    convex.preset = mesh.preset;
                                    Undo.DestroyObjectImmediate(mesh);
                                }
                            });
                    if (mesh.cooked != null && mesh.cooked.IsStale)
                        yield return Stale(mesh.cooked);
                    break;
                case AgesTerrainCollider terrain:
                    if (terrain.terrain == null && terrain.cooked == null)
                    {
                        var issue = AgesIssue.Error($"'{go.name}' has no TerrainData.", c).At("terrain");
                        if (go.TryGetComponent<Terrain>(out var t) && t.terrainData != null)
                            issue.WithFix("Use the Terrain's data", () => Set(terrain, "terrain", t.terrainData));
                        yield return issue;
                    }
                    if (dynamic)
                        yield return AgesIssue.Error($"'{go.name}': terrain only works on static bodies: set the body type to Static.", c);
                    break;
            }

            var settings = ProjectSettings();
            if (!string.IsNullOrEmpty(c.preset) && settings != null && !settings.TryGetPreset(c.preset, out _))
                yield return AgesIssue.Error($"Preset '{c.preset}' is not in the collision settings.", c).At("preset")
                    .WithFix("Use the default", () => Set(c, "preset", ""));
        }

        static AgesCollisionSettings ProjectSettings()
        {
            var world = Object.FindAnyObjectByType<AgesPhysicsWorld>();
            return world != null ? world.Settings : AgesCollisionSettings.ProjectDefault;
        }

        static AgesIssue Stale(AgesGeometryAsset asset) =>
            AgesIssue.Warning($"'{asset.name}' is stale: its source changed since the last cook.", asset)
                .WithFix("Cook", () => { asset.Cook(); AssetDatabase.SaveAssetIfDirty(asset); });

        static IEnumerable<AgesIssue> Body(AgesBody b)
        {
            var go = b.gameObject;
            if (go.TryGetComponent<Rigidbody>(out var rb) && !rb.isKinematic)
                yield return AgesIssue.Error($"'{go.name}' has a Rigidbody too: two physics worlds drive its transform.", b)
                    .WithFix("Make the Rigidbody kinematic", () =>
                    {
                        AgesUndo.Record(rb, "Make Rigidbody Kinematic");
                        rb.isKinematic = true;
                        rb.detectCollisions = false;
                        AgesUndo.Changed(rb);
                    });
            var shapes = b.GetComponentsInChildren<AgesCollider>().Where(c => c.GetComponentInParent<AgesBody>() == b).ToArray();
            if (shapes.Length == 0)
                yield return AgesIssue.Warning($"'{go.name}' has no AGES collider: it collides with nothing.", b)
                    .WithFix("Add a box collider", () => Undo.AddComponent<AgesBoxCollider>(go));
            if (b.Type == AgesBodyType.Dynamic && shapes.Length > 0 && shapes.All(s => s.isTrigger))
                yield return AgesIssue.Warning($"'{go.name}' only has triggers: it will fall through everything. Add a non-trigger collider, or make the body kinematic.", b);
            if (!b.autoMass && b.mass <= 0)
                yield return AgesIssue.Error("Mass must be greater than zero.", b).At("mass")
                    .WithFix("Use automatic mass", () => AgesUndo.Modify(b, "Use automatic mass", () => b.autoMass = true));
        }

        static IEnumerable<AgesIssue> Joint(AgesJoint j)
        {
            var go = j.gameObject;
            var body = j.GetComponent<AgesBody>();
            if (body == null)
                yield return AgesIssue.Error($"'{go.name}' needs an AGES Body on the same object.", j)
                    .WithFix("Add AGES Body", () => Undo.AddComponent<AgesBody>(go));
            if (j.connectedBody != null && j.connectedBody == body)
                yield return AgesIssue.Error("A joint can't connect a body to itself.", j).At("connectedBody")
                    .WithFix("Connect to the world", () => Set(j, "connectedBody", (Object)null));
            if (body != null && body.Type == AgesBodyType.Static && (j.connectedBody == null || j.connectedBody.Type != AgesBodyType.Dynamic))
                yield return AgesIssue.Warning("Neither side can move: the joint does nothing. Connect it to a dynamic body, or make this body dynamic.", j);
            if (j.axis.sqrMagnitude < 1e-6f || Vector3.Cross(j.axis.normalized, j.secondaryAxis.normalized).sqrMagnitude < 1e-4f)
                yield return AgesIssue.Error("Axis and secondary axis must be two different directions.", j).At("axis")
                    .WithFix("Use X and Y", () => AgesUndo.Modify(j, "Set joint axes", () => { j.axis = Vector3.right; j.secondaryAxis = Vector3.up; }));
        }

        static IEnumerable<AgesIssue> World(AgesPhysicsWorld w)
        {
            var others = Object.FindObjectsByType<AgesPhysicsWorld>().Where(o => o != w && o.gameObject.scene == w.gameObject.scene).ToArray();
            if (others.Length > 0)
                yield return AgesIssue.Error("This scene has more than one AGES Physics World; bodies join only one of them. Delete the extra worlds.", others[0]);
            if (w.substeps > 4)
                yield return AgesIssue.Info($"{w.substeps} sub-steps cost about {w.substeps}× the time of one.", w);
        }

        static IEnumerable<AgesIssue> Geometry(AgesGeometryAsset g)
        {
            bool source = g.kind == AgesGeometryKind.HeightField ? g.sourceTerrain != null : g.sourceMesh != null;
            if (!source) yield return AgesIssue.Error("No source assigned: set the source mesh (or terrain for a height field).", g);
            else if (!string.IsNullOrEmpty(g.CookError)) yield return AgesIssue.Error("Last cook failed: " + g.CookError, g);
            else if (g.IsStale) yield return Stale(g);
        }

        static IEnumerable<AgesIssue> Settings(AgesCollisionSettings s)
        {
            var names = new HashSet<string>();
            foreach (var p in s.presets)
            {
                if (string.IsNullOrEmpty(p.name)) yield return AgesIssue.Error("A preset has no name: type one in each preset.", s);
                else if (!names.Add(p.name)) yield return AgesIssue.Error($"Two presets are named '{p.name}': rename one of them.", s);
            }
            foreach (var name in new[] { AgesCollisionSettings.DefaultStatic, AgesCollisionSettings.DefaultDynamic })
                if (!names.Contains(name))
                    yield return AgesIssue.Warning($"No preset named '{name}': defaults fall back to block everything. Add a preset with that name, or pick another default.", s);
        }

        static IEnumerable<AgesIssue> Mirror(AgesPhysXMirror m)
        {
            if (m.layers.value == 0)
                yield return AgesIssue.Warning("No layers selected: nothing is mirrored. Tick at least one layer.", m).At("layers");
        }

        static void Set(Object target, string property, Object value)
        {
            var so = new SerializedObject(target);
            so.FindProperty(property).objectReferenceValue = value;
            so.ApplyModifiedProperties();
        }

        static void Set(Object target, string property, string value)
        {
            var so = new SerializedObject(target);
            so.FindProperty(property).stringValue = value;
            so.ApplyModifiedProperties();
        }

        /// <summary>Every AGES component in the open scenes and every AGES physics asset in the project.</summary>
        public static List<AgesIssue> ValidateAll()
        {
            var issues = new List<AgesIssue>();
            foreach (var w in Object.FindObjectsByType<AgesPhysicsWorld>()) issues.AddRange(Validate(w));
            foreach (var b in Object.FindObjectsByType<AgesBody>()) issues.AddRange(Validate(b));
            foreach (var c in Object.FindObjectsByType<AgesCollider>()) issues.AddRange(Validate(c));
            foreach (var j in Object.FindObjectsByType<AgesJoint>()) issues.AddRange(Validate(j));
            foreach (var m in Object.FindObjectsByType<AgesPhysXMirror>()) issues.AddRange(Validate(m));
            foreach (var g in Assets<AgesGeometryAsset>()) issues.AddRange(Validate(g));
            foreach (var s in Assets<AgesCollisionSettings>()) issues.AddRange(Validate(s));
            return issues;
        }

        public static IEnumerable<T> Assets<T>() where T : Object =>
            AssetDatabase.FindAssets("t:" + typeof(T).Name)
                .Select(g => AssetDatabase.LoadAssetAtPath<T>(AssetDatabase.GUIDToAssetPath(g)))
                .Where(a => a != null);
    }
}
