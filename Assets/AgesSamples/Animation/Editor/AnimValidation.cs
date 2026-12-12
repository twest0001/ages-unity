// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using Ages.EditorTools;
using Ages.Motion;
using Ages.Retarget;
using Ages.Retarget.EditorTools;
using Ages.Samples.Animation;
using Unity.Burst;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Anim.EditorTests
{
    /// <summary>
    /// Animation acceptance run (batch mode, no -quit):
    ///   -executeMethod Ages.Anim.EditorTests.AnimValidation.Run
    /// Needs scripts/build.sh all release --install first. Logs AGES-PASS and
    /// AGES-FAIL lines and exits with 1 if anything failed. Everything runs in
    /// edit mode, stepping the animation world by hand.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AnimValidation
    {
        const float Step = 1f / 60f;
        const string TempFolder = "Assets/AgesSamples/Animation/ValidationTemp";

        static int s_Failed;

        static void Report(bool ok, string name, string detail)
        {
            if (!ok) s_Failed++;
            Debug.Log($"AGES-{(ok ? "PASS" : "FAIL")} {name} | {detail}");
        }

        public static void Run()
        {
            s_Failed = 0;
            Application.SetStackTraceLogType(LogType.Log, StackTraceLogType.None);
            Application.SetStackTraceLogType(LogType.Warning, StackTraceLogType.None);
            BurstCompiler.Options.EnableBurstCompileSynchronously = true;

            Section("anim bindings layout", Layout);
            Section("anim import", Import);
            Section("anim inertialization", Inertialization);
            Section("anim retarget bake", RetargetBake);
            Section("anim retarget live", RetargetLive);
            Section("anim fbik", FullBody);
            Section("anim motion matching", MotionMatching);
            Section("anim warp", Warp);
            Section("anim hot swap", HotSwapMidPlay);
            Section("anim crowd perf", CrowdPerf);
            Section("editor audit", EditorChecks);

            Debug.Log($"AGES-INFO anim validation finished, {s_Failed} failed");
            // AGES_ANIM_VIDEOS=1: render the review videos' frames in the same run, if all passed.
            // "always" renders them even so, for looking at what failed.
            string videos = Environment.GetEnvironmentVariable("AGES_ANIM_VIDEOS");
            if (videos == "always" || videos == "1" && s_Failed == 0)
                s_Failed += Ages.Samples.Animation.AnimVideos.RecordAll();
            if (Application.isBatchMode) EditorApplication.Exit(s_Failed == 0 ? 0 : 1);
        }

        static void Section(string name, Action body)
        {
            // AGES_ANIM_ONLY="anim fbik,anim warp" runs just those while working on them.
            string only = Environment.GetEnvironmentVariable("AGES_ANIM_ONLY");
            if (!string.IsNullOrEmpty(only) && Array.IndexOf(only.Split(','), name) < 0) return;
            try { body(); }
            catch (Exception e) { Report(false, name, "exception: " + e); }
            AgesHost.DrainLog();
        }

        // ---- fixtures ---------------------------------------------------------------------

        /// <summary>Objects made by one check; disposed (world released first) when it ends.</summary>
        sealed class Scene : IDisposable
        {
            public readonly AgesAnimationWorld world;
            readonly List<Object> _objects = new List<Object>();

            public Scene()
            {
                world = Keep(new GameObject("validation world")).AddComponent<AgesAnimationWorld>();
                world.automatic = false;
            }

            public T Keep<T>(T o) where T : Object
            {
                _objects.Add(o);
                return o;
            }

            public ProceduralRig Rig(ProceduralRig rig)
            {
                Keep(rig.gameObject);
                Keep(rig.mesh);
                Keep(rig.avatar);
                return rig;
            }

            public T Asset<T>(string name) where T : ScriptableObject
            {
                var a = Keep(ScriptableObject.CreateInstance<T>());
                a.name = name;
                return a;
            }

            public AgesSkeleton Skeleton(ProceduralRig rig)
            {
                var s = Asset<AgesSkeleton>(rig.gameObject.name + " skeleton");
                s.source = rig.gameObject;
                s.avatar = rig.avatar;
                Cooked(s);
                return s;
            }

            public AgesClip Clip(AgesSkeleton skeleton, AnimationClip source)
            {
                var c = Asset<AgesClip>(source.name);
                c.skeleton = skeleton;
                c.source = Keep(source);
                c.rootMotionBone = "root";
                Cooked(c);
                return c;
            }

            public GameObject Instance(ProceduralRig rig, string name, Vector3 at = default)
            {
                var go = Keep(Object.Instantiate(rig.gameObject));
                go.name = name;
                go.transform.position = at;
                return go;
            }

            public void Dispose()
            {
                world.Release();
                for (int i = _objects.Count - 1; i >= 0; i--)
                    if (_objects[i] != null) Object.DestroyImmediate(_objects[i]);
            }
        }

        static void Cooked(AgesCookedAsset asset)
        {
            if (!AgesCooker.Cook(asset)) throw new InvalidOperationException($"{asset.name}: {asset.CookError}");
        }

        /// <summary>Model-space positions and rotations of a skeleton's bones under `root`.</summary>
        static (Vector3[] p, Quaternion[] r) ModelPose(Transform root, Transform[] bones)
        {
            var p = new Vector3[bones.Length];
            var r = new Quaternion[bones.Length];
            var inverse = Quaternion.Inverse(root.rotation);
            for (int i = 1; i < bones.Length; i++)
            {
                p[i] = root.InverseTransformPoint(bones[i].position);
                r[i] = inverse * bones[i].rotation;
            }
            return (p, r);
        }

        static (float metres, float degrees) Difference((Vector3[] p, Quaternion[] r) a, (Vector3[] p, Quaternion[] r) b)
        {
            float metres = 0, degrees = 0;
            for (int i = 1; i < a.p.Length; i++)
            {
                metres = Mathf.Max(metres, Vector3.Distance(a.p[i], b.p[i]));
                degrees = Mathf.Max(degrees, Quaternion.Angle(a.r[i], b.r[i]));
            }
            return (metres, degrees);
        }

        // ---- checks -------------------------------------------------------------------------

        static void Layout()
        {
            var r = BindingLayoutCheck.Check();
            Report(r.Problems.Count == 0 && r.Structs > 0, "anim bindings layout",
                $"{r.Headers} headers, {r.Structs} structs, {r.Fields} fields, {r.Constants} constants" +
                (r.Problems.Count == 0 ? " match gcc" : ": " + string.Join("; ", r.Problems.Take(20))));
        }

        static void Import()
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);
            // The cooker keeps one pose per baked frame and the player blends linearly between them:
            // the import is judged on those frames, and the error in between is reported.
            float metres = 0, degrees = 0, moved = 0, between = 0;
            int root = skeleton.FindBone(rig.roles.root);
            var names = new[] { GaitSpec.Loop("Walk", GaitGenerator.Walk), GaitSpec.Loop("Run", GaitGenerator.Run) };
            foreach (var spec in names)
            {
                var source = GaitGenerator.Generate(rig, spec);
                var clip = scene.Clip(skeleton, source);
                var instance = scene.Instance(rig, "native " + spec.name);
                var animator = instance.AddComponent<AgesAnimator>();
                animator.skeleton = skeleton;
                animator.rootMotion = AgesRootMotionTarget.None;
                animator.Join(scene.world);
                animator.Play(clip, blendTime: 0, rate: 0);
                scene.world.Step(0);
                using var sampler = new PoseSampler(skeleton, source);
                (Vector3[] p, Quaternion[] r)? first = null;
                int intervals = clip.FrameCount - 1;
                for (int half = 0; half < intervals * 2; half++)
                {
                    float time = clip.Duration * half / (intervals * 2);
                    sampler.AdvanceTo(time, out _, out _);
                    animator.SetTime(time);
                    scene.world.Step(Step);
                    // Relative to the root motion bone: native playback moves that motion to the character.
                    var unity = ModelPose(sampler.Bones[root], sampler.Bones);
                    var native = ModelPose(animator.Bones[root], animator.Bones);
                    var d = Difference(unity, native);
                    if (half % 2 == 0)
                    {
                        metres = Mathf.Max(metres, d.metres);
                        degrees = Mathf.Max(degrees, d.degrees);
                    }
                    else between = Mathf.Max(between, d.metres);
                    first ??= native;
                    moved = Mathf.Max(moved, Difference(first.Value, native).metres);
                }
                animator.Leave();
            }
            Report(metres <= 0.001f && degrees <= 0.5f && moved > 0.1f, "anim import",
                $"Rig A ({skeleton.BoneCount} bones), walk and run, every baked frame: native pose vs Unity at most " +
                $"{metres * 1000:F3} mm and {degrees:F3} deg; halfway between 30 Hz frames at most {between * 1000:F1} mm " +
                $"(bones travel {moved:F2} m, so the clips are not static)");
        }

        static AnimatorController Controller(AnimationClip idle, AnimationClip walk)
        {
            Directory.CreateDirectory(TempFolder);
            AssetDatabase.Refresh();
            var controller = AnimatorController.CreateAnimatorControllerAtPath(TempFolder + "/Inertialization.controller");
            AssetDatabase.AddObjectToAsset(idle, controller);
            AssetDatabase.AddObjectToAsset(walk, controller);
            controller.AddParameter("Go", AnimatorControllerParameterType.Trigger);
            var machine = controller.layers[0].stateMachine;
            var from = machine.AddState("Idle");
            from.motion = idle;
            var to = machine.AddState("Walk");
            to.motion = walk;
            machine.defaultState = from;
            var transition = from.AddTransition(to);
            transition.hasExitTime = false;
            transition.duration = 0f;
            transition.AddCondition(AnimatorConditionMode.If, 0, "Go");
            AssetDatabase.SaveAssets();
            return controller;
        }

        static void Inertialization()
        {
            try
            {
                using var scene = new Scene();
                var rig = scene.Rig(ProceduralRig.RigA());
                var skeleton = scene.Skeleton(rig);
                var controller = Controller(GaitGenerator.Generate(rig, GaitSpec.Loop("Idle", 0)),
                    GaitGenerator.Generate(rig, GaitSpec.Loop("Walk", GaitGenerator.Walk)));

                Animator Mecanim(GameObject go)
                {
                    var a = go.GetComponent<Animator>();
                    a.runtimeAnimatorController = controller;
                    a.applyRootMotion = false;
                    a.cullingMode = AnimatorCullingMode.AlwaysAnimate;
                    a.Rebind();
                    return a;
                }

                var subject = scene.Instance(rig, "inertialized");
                var reference = scene.Instance(rig, "reference", new Vector3(3, 0, 0));
                var subjectAnimator = Mecanim(subject);
                var referenceAnimator = Mecanim(reference);
                var inertialization = subject.AddComponent<AgesInertialization>();
                inertialization.skeleton = skeleton;
                inertialization.Attach(scene.world);
                var subjectBones = skeleton.Bind(subject.transform);
                var referenceBones = skeleton.Bind(reference.transform);

                const int switchFrame = 30;
                const float duration = 0.3f;
                int endFrame = switchFrame + Mathf.CeilToInt(duration / Step) + 1;
                (Vector3[] p, Quaternion[] r) previous = default, previousReference = default;
                float jump = 0, referenceJump = 0, midDifference = 0, endMetres = 0, endDegrees = 0;
                for (int frame = 0; frame <= endFrame; frame++)
                {
                    if (frame == switchFrame)
                    {
                        subjectAnimator.SetTrigger("Go");
                        referenceAnimator.SetTrigger("Go");
                        inertialization.Request(duration);
                    }
                    subjectAnimator.Update(Step);
                    referenceAnimator.Update(Step);
                    scene.world.Step(Step);
                    var pose = ModelPose(subject.transform, subjectBones);
                    var target = ModelPose(reference.transform, referenceBones);
                    if (frame == switchFrame)
                    {
                        jump = Difference(previous, pose).metres;
                        referenceJump = Difference(previousReference, target).metres;
                    }
                    if (frame == switchFrame + 6) midDifference = Difference(pose, target).metres;
                    if (frame == endFrame) (endMetres, endDegrees) = Difference(pose, target);
                    previous = pose;
                    previousReference = target;
                }
                Report(jump <= 0.001f && referenceJump > 0.05f && endMetres <= 0.001f && endDegrees * Mathf.Deg2Rad <= 0.001f,
                    "anim inertialization",
                    $"zero-length Mecanim transition: switch-frame jump {jump * 1000:F3} mm (without inertialization " +
                    $"{referenceJump * 1000:F0} mm); {midDifference * 1000:F0} mm from the target 0.1 s later; at {duration} s " +
                    $"{endMetres * 1000:F3} mm and {endDegrees:F3} deg from the target state");
            }
            finally { AssetDatabase.DeleteAsset(TempFolder); }
        }

        static AgesRig HumanRig(Scene scene, ProceduralRig rig, AgesSkeleton skeleton)
        {
            var asset = scene.Asset<AgesRig>(rig.gameObject.name + " rig");
            SampleContent.FillRig(asset, rig, skeleton);
            Cooked(asset);
            return asset;
        }

        static void RetargetBake()
        {
            using var scene = new Scene();
            var a = scene.Rig(ProceduralRig.RigA());
            var b = scene.Rig(ProceduralRig.RigB());
            var skeletonA = scene.Skeleton(a);
            var skeletonB = scene.Skeleton(b);
            var retargeter = scene.Asset<AgesRetargeter>("A to B");
            retargeter.sourceRig = HumanRig(scene, a, skeletonA);
            retargeter.targetRig = HumanRig(scene, b, skeletonB);
            AgesRigCooker.MapChainsByName(retargeter);
            retargeter.targetPoses.Add(SampleContent.TPose(b));
            retargeter.AddDefaultOps();
            Cooked(retargeter);

            var walk = scene.Keep(GaitGenerator.Generate(a, GaitSpec.Loop("Walk", GaitGenerator.Walk)));
            var baked = scene.Keep(AgesRetargetBaker.BakeAnimationClip(retargeter, walk, 0, a.roles.root));
            using var source = new PoseSampler(skeletonA, walk);
            using var target = new PoseSampler(skeletonB, baked);

            var feet = new[]
            {
                (skeletonA.FindBone(a.roles.left.foot), skeletonB.FindBone(b.roles.left.foot), a[a.roles.left.foot], b[b.roles.left.foot]),
                (skeletonA.FindBone(a.roles.right.foot), skeletonB.FindBone(b.roles.right.foot), a[a.roles.right.foot], b[b.roles.right.foot]),
            };
            var rest = feet.Select(f => (f.Item3.position.y, f.Item4.position.y)).ToArray();
            float worst = 0;
            int planted = 0;
            float travelled = 0;
            const int samples = 60;
            for (int i = 0; i < samples; i++)
            {
                float time = walk.length * i / samples;
                source.AdvanceTo(time, out _, out _);
                target.AdvanceTo(time, out _, out _);
                travelled = Mathf.Max(travelled, target.Instance.transform.InverseTransformPoint(
                    target.Bones[skeletonB.FindBone(b.roles.root)].position).z);
                for (int s = 0; s < feet.Length; s++)
                {
                    float heightA = source.Instance.transform.InverseTransformPoint(source.Bones[feet[s].Item1].position).y;
                    if (heightA > rest[s].Item1 + 0.003f) continue;
                    float heightB = target.Instance.transform.InverseTransformPoint(target.Bones[feet[s].Item2].position).y;
                    worst = Mathf.Max(worst, Mathf.Abs(heightB - rest[s].Item2));
                    planted++;
                }
            }
            Report(planted > samples / 2 && worst <= 0.01f && travelled > 0.5f, "anim retarget bake",
                $"Rig A walk ({skeletonA.BoneCount} bones) baked to Rig B ({skeletonB.BoneCount} bones): planted-foot height " +
                $"error at most {worst * 100:F2} cm over {planted} planted samples; the clip plays in plain Mecanim and " +
                $"travels {travelled:F2} m forward");
        }

        static void RetargetLive()
        {
            using var scene = new Scene();
            var a = scene.Rig(ProceduralRig.RigA());
            var b = scene.Rig(ProceduralRig.RigB());
            var skeletonA = scene.Skeleton(a);
            var skeletonB = scene.Skeleton(b);
            var retargeter = scene.Asset<AgesRetargeter>("A to B live");
            retargeter.sourceRig = HumanRig(scene, a, skeletonA);
            retargeter.targetRig = HumanRig(scene, b, skeletonB);
            AgesRigCooker.MapChainsByName(retargeter);
            retargeter.targetPoses.Add(SampleContent.TPose(b));
            retargeter.AddDefaultOps();
            Cooked(retargeter);
            var walk = scene.Clip(skeletonA, GaitGenerator.Generate(a, GaitSpec.Loop("Walk", GaitGenerator.Walk)));

            var source = scene.Instance(a, "live source").AddComponent<AgesAnimator>();
            source.skeleton = skeletonA;
            source.rootMotion = AgesRootMotionTarget.None;
            var go = scene.Instance(b, "live target");
            var target = go.AddComponent<AgesRetargetRuntime>();
            target.skeleton = skeletonB;
            target.retargeter = retargeter;
            target.source = source;
            source.Join(scene.world);
            target.Join(scene.world);
            source.Play(walk, blendTime: 0);

            var foot = skeletonB.Bind(go.transform)[skeletonB.FindBone(b.roles.left.foot)];
            float lowest = float.MaxValue, highest = float.MinValue, back = float.MaxValue, front = float.MinValue;
            for (int f = 0; f < 60; f++)
            {
                scene.world.Step(Step);
                var p = go.transform.InverseTransformPoint(foot.position);
                lowest = Mathf.Min(lowest, p.y);
                highest = Mathf.Max(highest, p.y);
                back = Mathf.Min(back, p.z);
                front = Mathf.Max(front, p.z);
            }
            Report(highest - lowest > 0.05f && front - back > 0.4f, "anim retarget live",
                $"Rig B follows Rig A's walk at run time for 60 frames: left foot lifts {(highest - lowest) * 100:F1} cm " +
                $"and swings {(front - back) * 100:F1} cm");
        }

        static void FullBody()
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);
            var asset = HumanRig(scene, rig, skeleton);
            var instance = scene.Instance(rig, "ik");
            var bones = skeleton.Bind(instance.transform);
            var ik = instance.AddComponent<AgesIK>();
            ik.rig = asset;
            var offsets = new Dictionary<string, Vector3>
            {
                { "LeftHand", new Vector3(0.30f, -0.18f, 0.25f) }, { "RightHand", new Vector3(-0.28f, -0.22f, 0.22f) },
                { "LeftFoot", new Vector3(0, 0.20f, 0.10f) }, { "RightFoot", new Vector3(0.02f, 0.20f, -0.05f) },
            };
            var targets = new Dictionary<string, Vector3>();
            foreach (var goal in asset.goals)
            {
                var bone = bones[skeleton.FindBone(goal.bone)];
                var at = bone.position + offsets[goal.name];
                targets[goal.name] = at;
                ik.SetGoal(goal.name, at, bone.rotation);
            }
            ik.Attach(scene.world);
            scene.world.Step(Step);
            var errors = asset.goals.Select(g => Vector3.Distance(bones[skeleton.FindBone(g.bone)].position, targets[g.name])).ToArray();
            Report(errors.Max() <= 0.001f, "anim fbik",
                "4 goals on Rig A, one solve: " + string.Join(", ", asset.goals.Select((g, i) => $"{g.name} {errors[i] * 1000:F3} mm")));
        }

        // ---- motion matching, warping, hot swap -----------------------------------------------

        static AgesMotionDatabase Locomotion(Scene scene, ProceduralRig rig, AgesSkeleton skeleton)
        {
            var roles = rig.roles;
            var schema = scene.Asset<AgesMotionSchema>("locomotion schema");
            schema.skeleton = skeleton;
            schema.AddLocomotionChannels(roles.left.foot, roles.right.foot);
            Cooked(schema);
            var database = scene.Asset<AgesMotionDatabase>("locomotion");
            database.schema = schema;
            foreach (var spec in GaitGenerator.Library())
            {
                var clip = scene.Clip(skeleton, GaitGenerator.Generate(rig, spec));
                database.entries.Add(new AgesMotionEntry { clip = clip, loop = spec.loop });
            }
            Cooked(database);
            return database;
        }

        static AgesMotionMatcher Matcher(Scene scene, ProceduralRig rig, AgesSkeleton skeleton, AgesMotionDatabase database,
            string name, Vector3 at)
        {
            var go = scene.Instance(rig, name, at);
            var matcher = go.AddComponent<AgesMotionMatcher>();
            matcher.skeleton = skeleton;
            matcher.databases.Add(database);
            matcher.playRateMin = 0.85f;
            matcher.playRateMax = 1.15f;
            matcher.Join(scene.world);
            if (!matcher.IsRegistered) throw new InvalidOperationException(name + " did not join the world");
            return matcher;
        }

        // The "stick": until this many seconds, this speed (m/s) along this heading (degrees).
        static readonly (float until, float speed, float heading)[] Stick =
        {
            (1f, 0f, 0f), (3f, GaitGenerator.Walk, 0f), (5f, GaitGenerator.Run, 0f),
            (7f, GaitGenerator.Walk, 90f), (8.5f, GaitGenerator.Jog, -90f), (10f, 0f, -90f),
        };

        static int Segment(int frame)
        {
            float time = frame * Step;
            for (int i = 0; i < Stick.Length; i++)
                if (time < Stick[i].until) return i;
            return Stick.Length - 1;
        }

        static void Drive(AgesMotionMatcher matcher, int frame, float yaw)
        {
            var (_, speed, heading) = Stick[Segment(frame)];
            var facing = Quaternion.Euler(0, yaw + heading, 0);
            matcher.SetInput(facing * Vector3.forward * speed, facing);
        }

        static bool Finite(Transform[] bones)
        {
            foreach (var bone in bones)
            {
                if (bone == null) continue;
                var p = bone.position;
                var r = bone.rotation;
                float sum = p.x + p.y + p.z + r.x + r.y + r.z + r.w;
                if (float.IsNaN(sum) || float.IsInfinity(sum)) return false;
            }
            return true;
        }

        static void MotionMatching()
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);
            var database = Locomotion(scene, rig, skeleton);
            const int characters = 50, frames = 600, ahead = 60;
            var matchers = new AgesMotionMatcher[characters];
            for (int i = 0; i < characters; i++)
            {
                matchers[i] = Matcher(scene, rig, skeleton, database, "matcher " + i, new Vector3(i % 10 * 6f, 0, i / 10 * 6f));
            }

            var clips = new HashSet<ulong>[characters];
            var changes = new int[characters];
            var last = new ulong[characters];
            var predicted = new Vector3[characters, frames];
            var actual = new Vector3[characters, frames];
            bool finite = true;
            var trace = new List<string>();
            for (int f = 0; f < frames; f++)
            {
                for (int i = 0; i < characters; i++) Drive(matchers[i], f, i * 7.2f);
                scene.world.Step(Step);
                for (int i = 0; i < characters; i++)
                {
                    var m = matchers[i];
                    ulong clip = m.Result.clip;
                    (clips[i] ??= new HashSet<ulong>()).Add(clip);
                    if (f > 0 && clip != last[i]) changes[i]++;
                    last[i] = clip;
                    actual[i, f] = m.transform.position;
                    if (i == 0 && f % 6 == 0)
                    {
                        var future = m.Trajectory[m.Trajectory.Count - 1].position;
                        float wanted = Vector3.Distance(new Vector3(future.x, future.y, future.z), m.transform.position);
                        trace.Add($"{f * Step:F1}s {(m.TryGetDominantClip(out var c, out var at, out _, out var rate) ? c.name : "?")}" +
                                  $"@{at:F2} x{rate:F2} cost {m.Result.cost:F2} pred {wanted:F1}m");
                    }
                    float best = float.MaxValue;
                    foreach (var sample in m.Trajectory)
                    {
                        if (Mathf.Abs(sample.time - ahead * Step) >= best) continue;
                        best = Mathf.Abs(sample.time - ahead * Step);
                        predicted[i, f] = new Vector3(sample.position.x, sample.position.y, sample.position.z);
                    }
                    if (f % 10 == 0) finite &= Finite(m.Bones);
                }
            }

            Debug.Log("AGES-INFO matcher trace: " + string.Join(" | ", trace));
            // A prediction cannot know the stick is about to move: only windows with a steady stick count.
            var errors = new List<float>();
            var bySegment = new List<float>[Stick.Length];
            var speeds = new List<float>[Stick.Length];
            for (int f = 0; f + ahead < frames; f++)
            {
                if (Segment(f) != Segment(f + ahead)) continue;
                for (int i = 0; i < characters; i++)
                {
                    var d = predicted[i, f] - actual[i, f + ahead];
                    d.y = 0;
                    errors.Add(d.magnitude);
                    (bySegment[Segment(f)] ??= new List<float>()).Add(d.magnitude);
                    (speeds[Segment(f)] ??= new List<float>()).Add(Vector3.Distance(actual[i, f + ahead], actual[i, f]) / (ahead * Step));
                }
            }
            errors.Sort();
            float mean = errors.Count > 0 ? errors.Average() : float.NaN;
            float p95 = errors.Count > 0 ? errors[errors.Count * 95 / 100] : float.NaN;
            int fewest = clips.Min(c => c.Count);
            var segments = new List<string>();
            for (int s = 0; s < Stick.Length; s++)
                if (bySegment[s] != null)
                    segments.Add($"{Stick[s].speed:F1} m/s at {Stick[s].heading:F0}: error {bySegment[s].Average():F2} m, " +
                                 $"speed {speeds[s].Average():F2}");
            Debug.Log($"AGES-INFO motion matching, steering {matchers[0].steering:F0} deg/s: mean {mean:F3} m | {string.Join(" | ", segments)}");
            Report(finite && fewest >= 3 && mean <= 0.25f, "anim motion matching",
                $"{characters} characters, 10 s of scripted stick input, {database.PoseCount} poses: every character used at " +
                $"least {fewest} clips ({changes.Sum()} changes in all), no NaN: {finite}; +1 s trajectory error while the " +
                $"stick is held: mean {mean:F3} m, 95th percentile {p95:F3} m over {errors.Count} samples (target mean <= 0.25 m)");
        }

        static void Warp()
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);

            var source = scene.Keep(SampleContent.Vault(rig));

            var clip = scene.Asset<AgesClip>("Vault");
            clip.skeleton = skeleton;
            clip.source = source;
            clip.rootMotionBone = rig.roles.root;
            clip.windows.Add(SampleContent.VaultWindow());
            Cooked(clip);

            var goal = new Vector3(0.35f, 0.5f, 2.6f);
            var heading = Quaternion.Euler(0, 25f, 0);
            Transform Run(bool warp)
            {
                var go = scene.Instance(rig, warp ? "warped" : "unwarped");
                var animator = go.AddComponent<AgesAnimator>();
                animator.skeleton = skeleton;
                animator.Join(scene.world);
                if (warp)
                {
                    var warping = go.AddComponent<AgesMotionWarping>();
                    warping.SetTarget("Vault", goal, heading);
                    warping.Attach();
                }
                animator.Play(clip, blendTime: 0);
                for (int f = 0; f < 75; f++) scene.world.Step(Step);
                animator.Leave();
                return go.transform;
            }

            var plain = Run(false);
            var warped = Run(true);
            float miss = Vector3.Distance(warped.position, goal);
            float angle = Quaternion.Angle(warped.rotation, heading);
            float without = Vector3.Distance(plain.position, goal);
            Report(miss <= 0.01f && without > 0.5f, "anim warp",
                $"1 s vault with a warp window from 0.2 s: ends {miss * 100:F2} cm and {angle:F2} deg from the target " +
                $"(unwarped: {without * 100:F0} cm away)");
        }

        static string BuildMotionVariant()
        {
            var root = Directory.GetParent(Application.dataPath).FullName;
            const string script = "cmake -S native -B native/build-validation-b -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo " +
                                  "-DAGES_PRESET_NAME=validation-b -DAGES_BUILD_TESTS=OFF " +
                                  "'-DCMAKE_CXX_FLAGS=-DAGES_BUILD_ID=\\\"variant-b\\\"' >/dev/null && " +
                                  "nice -n 15 cmake --build native/build-validation-b --target ages_motion --parallel 4\n";
            var file = Path.Combine(root, "Temp/ages_anim_variant.sh");
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            // Owner's machine rule: no heavy build with less than 12 GB of memory free.
            const string waitForMemory = "while [ $(awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo) -lt 12 ]; do sleep 30; done\n";
            File.WriteAllText(file, "set -e\ncd \"$1\"\n" + waitForMemory + script);
            string log = BindingLayoutCheck.Run("distrobox", $"enter ages-build -- bash \"{file}\" \"{root}\"", root, out int code);
            var library = Path.Combine(root, "native/out/validation-b/libages_motion.so");
            if (code != 0 || !File.Exists(library)) throw new InvalidOperationException("variant build failed: " + log);
            return library;
        }

        /// <summary>Four matched characters for 150 frames; the pose of every bone after each of the last 30.</summary>
        static List<(Vector3 p, Quaternion r)> MatchedRun(string swapTo, out string swapped)
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);
            var database = Locomotion(scene, rig, skeleton);
            var matchers = new AgesMotionMatcher[4];
            for (int i = 0; i < matchers.Length; i++)
                matchers[i] = Matcher(scene, rig, skeleton, database, "swap " + i, new Vector3(i * 4f, 0, 0));
            const int frames = 150, swapAt = 120;
            var poses = new List<(Vector3, Quaternion)>();
            swapped = null;
            for (int f = 0; f < frames; f++)
            {
                if (f == swapAt && swapTo != null)
                {
                    var record = HotSwap.Swap("motion", swapTo);
                    swapped = record.Succeeded ? null : $"{AgesCore.ResultName(record.Report.result)} at stage {record.Report.stage}";
                }
                for (int i = 0; i < matchers.Length; i++) Drive(matchers[i], f, i * 31f);
                scene.world.Step(Step);
                if (f < swapAt) continue;
                foreach (var m in matchers)
                    foreach (var bone in m.Bones)
                        if (bone != null) poses.Add((bone.position, bone.rotation));
            }
            return poses;
        }

        static void HotSwapMidPlay()
        {
            string variant = BuildMotionVariant();
            var straight = MatchedRun(null, out _);
            var swapped = MatchedRun(variant, out string failure);
            float metres = 0, rotation = 0;
            for (int i = 0; i < straight.Count; i++)
            {
                metres = Mathf.Max(metres, Vector3.Distance(straight[i].p, swapped[i].p));
                var a = straight[i].r;
                var b = swapped[i].r;
                float sign = Quaternion.Dot(a, b) < 0 ? -1 : 1;
                rotation = Mathf.Max(rotation, Mathf.Abs(a.x - sign * b.x), Mathf.Abs(a.y - sign * b.y),
                    Mathf.Abs(a.z - sign * b.z), Mathf.Abs(a.w - sign * b.w));
            }
            Report(failure == null && metres <= 1e-5f && rotation <= 1e-5f && straight.Count == swapped.Count, "anim hot swap",
                failure ?? $"ages_motion swapped for another build during motion matching: the 30 frames from the swap on " +
                $"differ from an unswapped run by at most {metres:E1} m and {rotation:E1} per quaternion component");
        }

        static void CrowdPerf()
        {
            using var scene = new Scene();
            var rig = scene.Rig(ProceduralRig.RigA());
            var skeleton = scene.Skeleton(rig);
            var clip = scene.Clip(skeleton, GaitGenerator.Generate(rig, GaitSpec.Loop("Walk", GaitGenerator.Walk)));
            const int count = 300, warmup = 30, frames = 120;
            var crowd = new List<(AgesAnimator animator, AgesInertialization inertialization)>();
            for (int i = 0; i < count; i++)
            {
                var go = scene.Instance(rig, "crowd " + i, new Vector3(i % 20 * 2f, 0, i / 20 * 2f));
                var animator = go.AddComponent<AgesAnimator>();
                animator.skeleton = skeleton;
                animator.Join(scene.world);
                animator.Play(clip, blendTime: 0, startTime: i % 17 * 0.05f);
                var inertialization = go.AddComponent<AgesInertialization>();
                inertialization.Attach(scene.world);
                crowd.Add((animator, inertialization));
            }
            var total = new List<double>();
            var main = new List<double>();
            for (int f = 0; f < warmup + frames; f++)
            {
                // A third of the crowd is blending at any time.
                for (int i = f % 15; i < count; i += 45) crowd[i].inertialization.Request(0.25f);
                scene.world.Step(Step);
                if (f < warmup) continue;
                total.Add(scene.world.LastFrameMilliseconds);
                main.Add(scene.world.LastFrameMilliseconds - scene.world.LastWaitMilliseconds);
            }
            total.Sort();
            main.Sort();
            double mainMedian = main[frames / 2], totalMedian = total[frames / 2];
            Report(mainMedian <= 1.0, "anim crowd perf",
                $"{count} native players x {skeleton.BoneCount} bones with inertialization (editor, Burst): main thread " +
                $"{mainMedian:F3} ms, waiting on jobs {totalMedian - mainMedian:F3} ms, whole frame {totalMedian:F3} ms (target main <= 1.0 ms)");
        }

        static void EditorChecks()
        {
            foreach (var package in new[] { "com.twest.ages.anim", "com.twest.ages.motion", "com.twest.ages.retarget" })
                if (!AgesEditorAudit.Print(package)) s_Failed++;
            if (!AgesWindowCapture.OpenEachWindow()) s_Failed++;
        }
    }
}
