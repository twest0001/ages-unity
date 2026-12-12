// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    /// <summary>Shared look of the physics inspectors: the AGES-world banner, sections, live readouts.</summary>
    public abstract class PhysicsInspector : AgesInspector
    {
        protected virtual string BannerText => "AGES Physics — the second physics world. Unity's physics does not see this.";

        protected override void BuildBody(VisualElement body)
        {
            PhysicsStyles.Apply(body);
            if (BannerText != null) body.Add(PhysicsStyles.Banner(BannerText));
            BuildFields(body);
        }

        protected virtual void BuildFields(VisualElement body) => AddFields(body);

        protected override IEnumerable<AgesIssue> Validate(Object target) => PhysicsValidation.Validate(target);

        protected AgesSection Section(VisualElement parent, string title, bool open, params string[] paths)
        {
            var section = new AgesSection(title, target.GetType().Name + "." + title, open);
            foreach (var path in paths) section.Add(Field(path));
            parent.Add(section);
            return section;
        }

        /// <summary>A stats panel refreshed while the inspector is visible.</summary>
        protected static StatsPanel Readout(VisualElement parent, System.Action<StatsPanel> refresh)
        {
            var stats = new StatsPanel();
            stats.AddToClassList("ages-phys-readout");
            parent.Add(stats);
            stats.schedule.Execute(() => refresh(stats)).Every(200);
            refresh(stats);
            return stats;
        }
    }

    [CustomEditor(typeof(AgesPhysicsWorld))]
    public sealed class AgesPhysicsWorldEditor : PhysicsInspector
    {
        protected override string BannerText => "AGES Physics World — a second physics world beside Unity's PhysX. It steps after FixedUpdate.";

        protected override void BuildFields(VisualElement body)
        {
            Section(body, "Simulation", true, "substeps", "positionIterations", "velocityIterations", "projectionIterations", "autoSimulate");
            var gravity = Section(body, "Gravity and contacts", true, "gravityMode", "customGravity", "maxDepenetrationSpeed",
                                  "allowSleeping", "continuousCollision", "contactImpulseThreshold");
            var custom = gravity.Query<UnityEditor.UIElements.PropertyField>().ToList()[1];
            void ShowCustom() => custom.style.display =
                serializedObject.FindProperty("gravityMode").enumValueIndex == (int)AgesGravity.Custom ? DisplayStyle.Flex : DisplayStyle.None;
            body.TrackPropertyValue(serializedObject.FindProperty("gravityMode"), _ => ShowCustom());
            ShowCustom();
            Section(body, "Filtering", true, "collisionSettings");
            Section(body, "Advanced", false, "serial");
            var world = (AgesPhysicsWorld)target;
            Readout(body, stats =>
            {
                if (world == null) return;
                if (!world.IsBuilt)
                {
                    stats.Set("World", "built in Play mode", AgesStatus.Off);
                    return;
                }
                var s = world.Stats();
                stats.Set("Bodies", $"{s.bodies_dynamic} dynamic ({s.bodies_awake} awake), {s.bodies_kinematic} kinematic, {s.bodies_static} static");
                stats.Set("Joints", s.joints.ToString());
                stats.Set("Contacts", $"{s.contact_points} points in {s.contact_pairs} pairs, {s.islands} islands");
                stats.Set("Step", $"{world.LastStepMilliseconds:F2} ms");
            });
        }
    }

    [CustomEditor(typeof(AgesBody))]
    [CanEditMultipleObjects]
    public sealed class AgesBodyEditor : PhysicsInspector
    {
        protected override void BuildFields(VisualElement body)
        {
            var type = serializedObject.FindProperty("type");
            body.Add(Field("type"));
            var mass = Section(body, "Mass", true, "autoMass", "mass", "overrideCenterOfMass", "centerOfMass");
            var fields = mass.Query<UnityEditor.UIElements.PropertyField>().ToList();
            void ShowMass()
            {
                mass.style.display = type.enumValueIndex == (int)AgesBodyType.Dynamic || type.hasMultipleDifferentValues
                    ? DisplayStyle.Flex : DisplayStyle.None;
                fields[1].SetEnabled(!serializedObject.FindProperty("autoMass").boolValue);
                fields[3].SetEnabled(serializedObject.FindProperty("overrideCenterOfMass").boolValue);
            }
            body.TrackSerializedObjectValue(serializedObject, _ => ShowMass());
            ShowMass();
            Section(body, "Motion", true, "useGravity", "linearDamping", "angularDamping", "maxLinearSpeed", "maxAngularSpeed",
                    "initialVelocity", "initialAngularVelocity", "interpolation");
            Section(body, "Collision", true, "continuousCollision", "speculativeContacts", "collisionGroup");
            Section(body, "Advanced", false, "startAsleep", "neverSleep", "gyroscopic", "inertiaConditioning", "smoothEdges");

            var b = (AgesBody)target;
            if (targets.Length > 1) return;
            Readout(body, stats =>
            {
                if (b == null) return;
                if (b.TryGetInfo(out var info))
                {
                    b.TryGetState(out var state);
                    stats.Set("Mass", info.type == (int)AgesBodyType.Dynamic ? $"{info.mass:F3} kg" : "—");
                    stats.Set("Inertia", $"({info.inertia.x:F4}, {info.inertia.y:F4}, {info.inertia.z:F4}) kg·m²");
                    stats.Set("Center of mass", info.center_of_mass.ToUnity().ToString("F3") + " m");
                    stats.Set("Shapes", info.shape_count.ToString());
                    bool asleep = (state.flags & AgesPhysH.AGES_PHYS_STATE_SLEEPING) != 0;
                    stats.Set("State", asleep ? "asleep" : "awake", asleep ? AgesStatus.Off : AgesStatus.Ok);
                    stats.Set("Speed", $"{state.linear_velocity.ToUnity().magnitude:F2} m/s");
                }
                else
                {
                    var preview = PhysicsPreview.Mass(b);
                    stats.Set("Mass (estimate)", preview);
                    stats.Set("Inertia", "computed by the library in Play mode");
                }
            });
        }
    }

    [CustomEditor(typeof(AgesSurface))]
    [CanEditMultipleObjects]
    public sealed class AgesSurfaceEditor : PhysicsInspector
    {
        protected override string BannerText => null;
    }

    [CustomEditor(typeof(AgesPhysXMirror))]
    public sealed class AgesPhysXMirrorEditor : PhysicsInspector
    {
        protected override string BannerText => "Copies Unity (PhysX) colliders into the AGES world. One way: PhysX never sees AGES bodies.";

        protected override void BuildFields(VisualElement body)
        {
            AddFields(body);
            var mirror = (AgesPhysXMirror)target;
            var row = new VisualElement();
            row.AddToClassList("ages-row");
            var again = new Button(() => { if (Application.isPlaying) mirror.Mirror(); }) { text = "Mirror again", tooltip = "Play mode only" };
            again.SetEnabled(Application.isPlaying);
            row.Add(again);
            body.Add(row);
            Readout(body, stats =>
            {
                if (mirror == null) return;
                stats.Set("Mirrored", Application.isPlaying ? $"{mirror.ShapeCount} colliders in {mirror.BodyCount} bodies" : "in Play mode");
            });
        }
    }

    static class PhysicsPreview
    {
        /// <summary>A quick edit-mode estimate from primitive volumes (the library computes the real value).</summary>
        public static string Mass(AgesBody body)
        {
            if (!body.autoMass) return $"{body.mass:F3} kg (explicit)";
            float total = 0;
            bool partial = false;
            foreach (var c in body.GetComponentsInChildren<AgesCollider>().Where(x => x.GetComponentInParent<AgesBody>() == body))
            {
                if (c.isTrigger || !c.contributesMass) continue;
                float density = c.material != null ? c.material.density : 1000f;
                var s = c.transform.lossyScale.Abs();
                switch (c)
                {
                    case AgesBoxCollider box:
                        var size = Vector3.Scale(box.size, s).Abs();
                        total += size.x * size.y * size.z * density;
                        break;
                    case AgesSphereCollider sphere:
                        total += 4f / 3f * Mathf.PI * Mathf.Pow(sphere.WorldRadius, 3) * density;
                        break;
                    case AgesCapsuleCollider capsule:
                        capsule.WorldSize(out float r, out float half);
                        total += (Mathf.PI * r * r * 2 * half + 4f / 3f * Mathf.PI * r * r * r) * density;
                        break;
                    default: partial = true; break;
                }
            }
            return $"≈ {total:F2} kg" + (partial ? " + hull and mesh shapes" : "");
        }
    }
}
