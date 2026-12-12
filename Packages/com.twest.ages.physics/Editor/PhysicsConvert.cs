// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Physics.EditorTools
{
    /// <summary>
    /// Tools > AGES > Physics > Convert Selection: adds AGES components that match the
    /// selection's PhysX Rigidbodies, colliders and joints, and switches the PhysX
    /// ones off. One Undo step.
    /// </summary>
    public static class PhysicsConvert
    {
        public sealed class Report
        {
            public int bodies, colliders, joints;
            public readonly List<string> skipped = new List<string>();
            public override string ToString() => $"{bodies} bodies, {colliders} colliders, {joints} joints" +
                                                 (skipped.Count > 0 ? $"; skipped {string.Join(", ", skipped.Distinct())}" : "");
        }

        [MenuItem("Tools/AGES/Physics/Convert Selection from PhysX", false, 1)]
        static void ConvertSelection() => Run(Selection.gameObjects, true);

        [MenuItem("Tools/AGES/Physics/Convert Selection from PhysX (keep PhysX enabled)", false, 2)]
        static void ConvertSelectionKeep() => Run(Selection.gameObjects, false);

        /// <summary>Converts every object of the open scenes. One Undo step.</summary>
        [MenuItem("Tools/AGES/Physics/Convert Open Scenes from PhysX", false, 3)]
        static void ConvertOpenScenes() => RunOpenScenes(true);

        public static Report RunOpenScenes(bool disablePhysX)
        {
            var roots = new List<GameObject>();
            for (int i = 0; i < UnityEngine.SceneManagement.SceneManager.sceneCount; i++)
            {
                var scene = UnityEngine.SceneManagement.SceneManager.GetSceneAt(i);
                if (scene.isLoaded) roots.AddRange(scene.GetRootGameObjects());
            }
            int progress = Progress.Start("AGES: converting scenes to AGES Physics");
            try { return Run(roots, disablePhysX); }
            finally { Progress.Finish(progress); }
        }

        [MenuItem("Tools/AGES/Physics/Convert Selection from PhysX", true)]
        [MenuItem("Tools/AGES/Physics/Convert Selection from PhysX (keep PhysX enabled)", true)]
        static bool HasSelection() => Selection.gameObjects.Length > 0;

        public static Report Run(IEnumerable<GameObject> roots, bool disablePhysX)
        {
            var report = new Report();
            var objects = roots.SelectMany(r => r.GetComponentsInChildren<Transform>(true)).Select(t => t.gameObject).Distinct().ToList();
            // A joint's partner needs a body too.
            foreach (var go in objects.ToList())
                foreach (var joint in go.GetComponents<Joint>())
                    if (joint.connectedBody != null && !objects.Contains(joint.connectedBody.gameObject))
                        objects.Add(joint.connectedBody.gameObject);

            using (AgesUndo.Group("Convert to AGES Physics"))
            {
                foreach (var go in objects)
                {
                    if (go.TryGetComponent<Rigidbody>(out var rb)) Body(go, rb, report);
                    foreach (var c in go.GetComponents<UnityEngine.Collider>()) Collider(go, c, report);
                    if (go.TryGetComponent<Terrain>(out var terrain) && terrain.terrainData != null &&
                        go.GetComponent<AgesTerrainCollider>() == null && go.GetComponent<TerrainCollider>() == null)
                        Undo.AddComponent<AgesTerrainCollider>(go).terrain = terrain.terrainData;
                }
                foreach (var go in objects)
                    foreach (var joint in go.GetComponents<Joint>())
                        Joint(go, joint, report);

                if (disablePhysX)
                    foreach (var go in objects)
                    {
                        foreach (var c in go.GetComponents<UnityEngine.Collider>())
                        {
                            if (!c.enabled) continue;
                            Undo.RecordObject(c, "Disable Unity Collider");
                            c.enabled = false;
                            AgesUndo.Changed(c);
                        }
                        if (go.TryGetComponent<Rigidbody>(out var rb))
                        {
                            Undo.RecordObject(rb, "Disable Rigidbody");
                            rb.isKinematic = true;
                            rb.detectCollisions = false;
                            AgesUndo.Changed(rb);
                        }
                    }
            }
            Debug.Log($"[ages:phys] converted {report}");
            return report;
        }

        static void Body(GameObject go, Rigidbody rb, Report report)
        {
            if (go.GetComponent<AgesBody>() != null) return;
            var body = Undo.AddComponent<AgesBody>(go);
            body.Type = rb.isKinematic ? AgesBodyType.Kinematic : AgesBodyType.Dynamic;
            body.autoMass = false;
            body.mass = rb.mass;
            body.linearDamping = rb.linearDamping;
            body.angularDamping = rb.angularDamping;
            body.useGravity = rb.useGravity;
            body.interpolation = rb.interpolation == RigidbodyInterpolation.Interpolate ? AgesInterpolation.Interpolate
                : rb.interpolation == RigidbodyInterpolation.Extrapolate ? AgesInterpolation.Extrapolate : AgesInterpolation.None;
            body.continuousCollision = rb.collisionDetectionMode == CollisionDetectionMode.Continuous ||
                                       rb.collisionDetectionMode == CollisionDetectionMode.ContinuousDynamic;
            body.speculativeContacts = rb.collisionDetectionMode == CollisionDetectionMode.ContinuousSpeculative;
            if (!rb.automaticCenterOfMass)
            {
                body.overrideCenterOfMass = true;
                body.centerOfMass = rb.centerOfMass;
            }
            AgesUndo.Changed(body);
            report.bodies++;
        }

        static void Collider(GameObject go, UnityEngine.Collider c, Report report)
        {
            AgesCollider added;
            switch (c)
            {
                case BoxCollider box:
                {
                    var a = Undo.AddComponent<AgesBoxCollider>(go);
                    a.center = box.center;
                    a.size = box.size;
                    added = a;
                    break;
                }
                case SphereCollider sphere:
                {
                    var a = Undo.AddComponent<AgesSphereCollider>(go);
                    a.center = sphere.center;
                    a.radius = sphere.radius;
                    added = a;
                    break;
                }
                case CapsuleCollider capsule:
                {
                    var a = Undo.AddComponent<AgesCapsuleCollider>(go);
                    a.center = capsule.center;
                    a.radius = capsule.radius;
                    a.height = capsule.height;
                    a.direction = (AgesCapsuleCollider.Axis)capsule.direction;
                    added = a;
                    break;
                }
                case MeshCollider mesh when mesh.convex:
                {
                    var a = Undo.AddComponent<AgesConvexCollider>(go);
                    a.mesh = mesh.sharedMesh;
                    added = a;
                    break;
                }
                case MeshCollider mesh:
                {
                    var a = Undo.AddComponent<AgesMeshCollider>(go);
                    a.mesh = mesh.sharedMesh;
                    added = a;
                    break;
                }
                case TerrainCollider terrain:
                {
                    var a = Undo.AddComponent<AgesTerrainCollider>(go);
                    a.terrain = terrain.terrainData;
                    added = a;
                    break;
                }
                default:
                    report.skipped.Add(c.GetType().Name);
                    return;
            }
            added.isTrigger = c.isTrigger;
            added.material = Material(c.sharedMaterial);
            AgesUndo.Changed(added);
            report.colliders++;
        }

        /// <summary>An AGES material next to a physics material asset (reused on the next conversion).</summary>
        static AgesPhysicsMaterial Material(PhysicsMaterial source)
        {
            if (source == null) return null;
            string path = AssetDatabase.GetAssetPath(source);
            if (string.IsNullOrEmpty(path) || !path.StartsWith("Assets/")) return null;
            string target = System.IO.Path.ChangeExtension(path, null) + "_AGES.asset";
            var existing = AssetDatabase.LoadAssetAtPath<AgesPhysicsMaterial>(target);
            if (existing != null) return existing;
            var m = ScriptableObject.CreateInstance<AgesPhysicsMaterial>();
            m.friction = source.dynamicFriction;
            m.staticFriction = source.staticFriction;
            m.restitution = source.bounciness;
            AssetDatabase.CreateAsset(m, target);
            return m;
        }

        static void Joint(GameObject go, Joint source, Report report)
        {
            if (!(source is ConfigurableJoint || source is HingeJoint || source is CharacterJoint || source is FixedJoint))
            {
                report.skipped.Add(source.GetType().Name);
                return;
            }
            var j = Undo.AddComponent<AgesJoint>(go);
            if (source.connectedBody != null) j.connectedBody = source.connectedBody.GetComponent<AgesBody>();
            j.anchor = source.anchor;
            j.axis = source.axis;
            j.secondaryAxis = Perpendicular(source.axis);
            j.autoConnectedAnchor = source.autoConfigureConnectedAnchor;
            j.connectedAnchor = source.connectedAnchor;
            j.enableCollision = source.enableCollision;
            j.breakForce = float.IsInfinity(source.breakForce) ? 0 : source.breakForce;
            j.breakTorque = float.IsInfinity(source.breakTorque) ? 0 : source.breakTorque;
            switch (source)
            {
                case FixedJoint _:
                    j.preset = AgesJointPreset.Fixed;
                    break;
                case HingeJoint hinge:
                {
                    j.preset = AgesJointPreset.Hinge;
                    if (hinge.useLimits)
                    {
                        j.useLimits = true;
                        var l = hinge.limits;
                        j.twistLimit = (l.max - l.min) * 0.5f;
                        j.twistCenter = (l.max + l.min) * 0.5f;
                    }
                    if (hinge.useMotor)
                    {
                        j.angularDrive = AgesAngularDrive.TwistAndSwing;
                        j.targetAngularVelocity = new Vector3(hinge.motor.targetVelocity * Mathf.Deg2Rad, 0, 0);
                        j.angularDamper = 100;
                        j.angularMaxTorque = hinge.motor.force;
                        j.driveIsAcceleration = true;
                    }
                    else if (hinge.useSpring)
                    {
                        j.angularDrive = AgesAngularDrive.TwistAndSwing;
                        j.targetRotation = new Vector3(hinge.spring.targetPosition, 0, 0);
                        j.angularSpring = hinge.spring.spring * Mathf.Rad2Deg;
                        j.angularDamper = hinge.spring.damper * Mathf.Rad2Deg;
                        j.driveIsAcceleration = false;
                    }
                    break;
                }
                case CharacterJoint character:
                {
                    j.preset = AgesJointPreset.ConeTwist;
                    j.secondaryAxis = character.swingAxis;
                    float low = character.lowTwistLimit.limit, high = character.highTwistLimit.limit;
                    j.twistLimit = (high - low) * 0.5f;
                    j.twistCenter = (high + low) * 0.5f;
                    j.swing2Limit = character.swing1Limit.limit; // about the swing axis (frame Y)
                    j.swing1Limit = character.swing2Limit.limit; // about the third axis (frame Z)
                    break;
                }
                case ConfigurableJoint c:
                {
                    j.preset = AgesJointPreset.Custom;
                    j.secondaryAxis = c.secondaryAxis;
                    j.xMotion = Motion(c.xMotion);
                    j.yMotion = Motion(c.yMotion);
                    j.zMotion = Motion(c.zMotion);
                    j.twistMotion = Motion(c.angularXMotion);
                    j.swing2Motion = Motion(c.angularYMotion);
                    j.swing1Motion = Motion(c.angularZMotion);
                    j.linearLimit = c.linearLimit.limit;
                    float low = c.lowAngularXLimit.limit, high = c.highAngularXLimit.limit;
                    j.twistLimit = (high - low) * 0.5f;
                    j.twistCenter = (high + low) * 0.5f;
                    j.swing2Limit = c.angularYLimit.limit;
                    j.swing1Limit = c.angularZLimit.limit;
                    var drive = c.rotationDriveMode == RotationDriveMode.Slerp ? c.slerpDrive : c.angularXDrive;
                    if (drive.positionSpring > 0 || drive.positionDamper > 0)
                    {
                        j.angularDrive = c.rotationDriveMode == RotationDriveMode.Slerp ? AgesAngularDrive.Slerp : AgesAngularDrive.TwistAndSwing;
                        j.angularSpring = drive.positionSpring;
                        j.angularDamper = drive.positionDamper;
                        j.angularMaxTorque = drive.maximumForce >= float.MaxValue ? 0 : drive.maximumForce;
                        j.targetRotation = Quaternion.Inverse(c.targetRotation).eulerAngles;
                        j.targetAngularVelocity = -c.targetAngularVelocity;
                        j.driveIsAcceleration = drive.useAcceleration;
                    }
                    var linear = c.xDrive;
                    if (linear.positionSpring > 0 || linear.positionDamper > 0)
                    {
                        j.linearDrive = true;
                        j.linearSpring = linear.positionSpring;
                        j.linearDamper = linear.positionDamper;
                        j.targetPosition = c.targetPosition;
                        j.targetVelocity = c.targetVelocity;
                        j.driveIsAcceleration = linear.useAcceleration;
                    }
                    j.projection = c.projectionMode != JointProjectionMode.None;
                    break;
                }
            }
            AgesUndo.Changed(j);
            report.joints++;
        }

        static AgesJointMotion Motion(ConfigurableJointMotion m) =>
            m == ConfigurableJointMotion.Free ? AgesJointMotion.Free
            : m == ConfigurableJointMotion.Limited ? AgesJointMotion.Limited : AgesJointMotion.Locked;

        static Vector3 Perpendicular(Vector3 a)
        {
            var n = a.normalized;
            var p = Mathf.Abs(n.y) < 0.9f ? Vector3.up : Vector3.right;
            return Vector3.ProjectOnPlane(p, n).normalized;
        }
    }
}
