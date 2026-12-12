// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Retarget.EditorTools
{
    /// <summary>
    /// Everything for one retargeter in one place: chain mapping, retarget poses,
    /// the op stack, a scrubbable side-by-side preview and baking.
    /// </summary>
    [AgesCapture(1100, 700, Name = "retarget")]
    public sealed class AgesRetargetWindow : AgesWindow
    {
        protected override string SystemName => "retarget";
        protected override string SystemPackage => "com.twest.ages.retarget";
        protected override string DocsUrl => "Packages/com.twest.ages.retarget/README.md";
        protected override int RefreshMs => 33;

        [SerializeField] AgesRetargeter m_Retargeter;
        [SerializeField] AnimationClip m_Clip;
        [SerializeField] string m_RootMotionBone = "";

        ObjectField _picker;
        VisualElement _left;
        SerializedObject _serialized;
        Slider _scrub;
        Toggle _play;
        Label _previewNote;

        PreviewRenderUtility _preview;
        GameObject _source, _target;
        AnimationClip _baked;
        bool _dirty = true;
        double _lastTick;
        Vector2 _orbit = new Vector2(180f, 10f);
        float _distance = 5f;

        [MenuItem("Window/AGES/Retargeting and IK/Retarget", priority = 2202)]
        [AgesTool("com.twest.ages.retarget", "Retarget", Description = "Map chains, edit poses and ops, preview and bake.", Order = 52)]
        public static void Open() => GetWindow<AgesRetargetWindow>("Retarget");

        public static void Open(AgesRetargeter retargeter)
        {
            var window = GetWindow<AgesRetargetWindow>("Retarget");
            window.Show(retargeter);
        }

        protected override void BuildContent(VisualElement content)
        {
            _picker = new ObjectField { objectType = typeof(AgesRetargeter), allowSceneObjects = false, value = m_Retargeter };
            _picker.style.minWidth = 220;
            _picker.RegisterValueChangedCallback(e => Show((AgesRetargeter)e.newValue));
            Toolbar.Add(_picker);
            Toolbar.Add(new ToolbarButton(() => Edit("Map Chains", AutoMap))
                { text = "Map Chains", tooltip = "Pair target and source chains by name." });
            Toolbar.Add(new ToolbarButton(() => Edit("Auto-Align Pose", AutoAlign))
                { text = "Auto-Align Pose", tooltip = "Turn the target retarget pose so its chains point like the source's." });
            Toolbar.Add(new ToolbarButton(() => Edit("Add Default Ops", r => r.AddDefaultOps())) { text = "Default Ops" });
            Toolbar.Add(new ToolbarButton(() => Cook()) { text = "Cook" });

            var split = new TwoPaneSplitView(0, 400, TwoPaneSplitViewOrientation.Horizontal);
            split.style.flexGrow = 1;
            _left = new ScrollView();
            split.Add(_left);

            var right = new VisualElement();
            var view = new IMGUIContainer(DrawPreview);
            view.style.flexGrow = 1;
            right.Add(view);
            var transport = new VisualElement();
            transport.AddToClassList("ages-row");
            _play = new Toggle("Play");
            _scrub = new Slider(0, 1) { showInputField = true };
            _scrub.style.flexGrow = 1;
            transport.Add(_play);
            transport.Add(_scrub);
            right.Add(transport);
            _previewNote = new Label();
            _previewNote.AddToClassList("ages-muted");
            right.Add(_previewNote);
            split.Add(right);
            content.Add(split);

            if (m_Retargeter == null && Selection.activeObject is AgesRetargeter selected) m_Retargeter = selected;
            Show(m_Retargeter);
        }

        void Show(AgesRetargeter retargeter)
        {
            m_Retargeter = retargeter;
            DestroyPreview();
            if (_left == null) return;
            _picker.SetValueWithoutNotify(retargeter);
            _left.Clear();
            _serialized = null;
            if (retargeter == null)
            {
                _left.Add(new HelpBox("Pick a retargeter, or create one with Assets > Create > AGES > Animation > Retargeter.",
                    HelpBoxMessageType.Info));
                return;
            }
            _serialized = new SerializedObject(retargeter);

            Property("sourceRig");
            Property("targetRig");
            Property("chainMap");
            Property("targetPose");
            Property("targetPoses");
            Property("sourcePose");
            Property("sourcePoses");
            _left.Add(new ManagedReferenceList(_serialized.FindProperty("ops"), typeof(AgesRetargetOp), "Ops"));

            var clip = new ObjectField("Preview Clip") { objectType = typeof(AnimationClip), allowSceneObjects = false, value = m_Clip };
            clip.RegisterValueChangedCallback(e =>
            {
                m_Clip = (AnimationClip)e.newValue;
                _dirty = true;
            });
            _left.Add(clip);
            var rootBone = new TextField("Root Motion Bone")
            {
                value = m_RootMotionBone,
                tooltip = "Empty = Unity's root motion. Name the source bone when the clips move a bone instead.",
                isDelayed = true,
            };
            rootBone.RegisterValueChangedCallback(e =>
            {
                m_RootMotionBone = e.newValue;
                _dirty = true;
            });
            _left.Add(rootBone);
            var bake = new VisualElement();
            bake.AddToClassList("ages-row");
            bake.Add(new Button(() => Bake(new[] { m_Clip }, false)) { text = "Bake .anim" });
            bake.Add(new Button(() => Bake(new[] { m_Clip }, true)) { text = "Bake AGES Clip" });
            bake.Add(new Button(() => Bake(Selection.GetFiltered<AnimationClip>(SelectionMode.Assets), false))
                { text = "Bake Selected", tooltip = "Batch: every AnimationClip selected in the Project window." });
            _left.Add(bake);

            _left.Bind(_serialized);
            _left.TrackSerializedObjectValue(_serialized, _ => _dirty = true);
            _dirty = true;
        }

        void Property(string name) => _left.Add(new PropertyField(_serialized.FindProperty(name)));

        void Edit(string action, Action<AgesRetargeter> change)
        {
            var r = m_Retargeter;
            if (r == null || r.sourceRig == null || r.targetRig == null) return;
            AgesUndo.Record(r, action);
            change(r);
            AgesUndo.Changed(r);
            Show(r);
        }

        bool Cook()
        {
            if (m_Retargeter == null) return false;
            bool ok = AgesCooker.Cook(m_Retargeter);
            Refresh();
            return ok;
        }

        void Bake(IEnumerable<AnimationClip> clips, bool agesClip)
        {
            var list = clips.Where(c => c != null).ToList();
            if (list.Count == 0 || !Cook()) return;
            int progress = Progress.Start("Retargeting");
            try
            {
                for (int i = 0; i < list.Count; i++)
                {
                    Progress.Report(progress, (float)i / list.Count, list[i].name);
                    var baked = AgesRetargetBaker.BakeAnimationClip(m_Retargeter, list[i], 0, m_RootMotionBone);
                    baked.name = list[i].name + "_" + m_Retargeter.targetRig.name;
                    string folder = Path.GetDirectoryName(AssetDatabase.GetAssetPath(m_Retargeter));
                    string path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{baked.name}.anim");
                    AssetDatabase.CreateAsset(baked, path);
                    if (agesClip)
                    {
                        var clip = CreateInstance<AgesClip>();
                        clip.skeleton = m_Retargeter.targetRig.skeleton;
                        clip.source = baked;
                        if (!string.IsNullOrEmpty(m_RootMotionBone))
                            clip.rootMotionBone = clip.skeleton.boneNames[Array.IndexOf(clip.skeleton.parents, 0)];
                        AssetDatabase.CreateAsset(clip, AssetDatabase.GenerateUniqueAssetPath($"{folder}/{baked.name} clip.asset"));
                        if (!AgesCooker.Cook(clip)) Debug.LogError($"[ages] {clip.name}: {clip.CookError}", clip);
                    }
                    EditorGUIUtility.PingObject(baked);
                }
                AssetDatabase.SaveAssets();
                Progress.Finish(progress);
            }
            catch (Exception e)
            {
                Progress.Finish(progress, Progress.Status.Failed);
                Debug.LogException(e, m_Retargeter);
            }
        }

        /// <summary>Pairs the target rig's chains with the source's by (fuzzy) name.</summary>
        public static unsafe void AutoMap(AgesRetargeter r)
        {
            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, r.sourceRig);
            AgesAssets.Register(library, r.targetRig);
            var pairs = new AgesChainPair[r.targetRig.chains.Count];
            uint count;
            fixed (AgesChainPair* p = pairs)
                AgesCore.Check(library.Api.chain_auto_map(library.Context, r.sourceRig.Id, r.targetRig.Id,
                    AgesRetargetH.AGES_CHAIN_MAP_FUZZY, p, (uint)pairs.Length, &count), "chain_auto_map");
            r.chainMap.Clear();
            for (int i = 0; i < count; i++)
                r.chainMap.Add(new AgesChainMapping
                {
                    targetChain = ChainName(r.targetRig, pairs[i].target_chain),
                    sourceChain = ChainName(r.sourceRig, pairs[i].source_chain),
                });
        }

        static unsafe string ChainName(AgesRig rig, int index)
        {
            if (index < 0) return null;
            var library = AgesRetargetLibrary.Handle;
            byte* buffer = stackalloc byte[128];
            AgesCore.Check(library.Api.rig_name(library.Context, rig.Id, 1, (uint)index, buffer, 128), "rig_name");
            return AgesCore.FromUtf8(buffer, 128);
        }

        /// <summary>Writes the target retarget pose that makes mapped chains point the way the source's do.</summary>
        public static unsafe void AutoAlign(AgesRetargeter r)
        {
            if (!AgesCooker.Cook(r)) throw new InvalidOperationException(r.CookError);
            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, r);
            var skeleton = r.targetRig.skeleton;
            var offsets = new AgesQuat[skeleton.BoneCount];
            AgesVec3 root;
            library.Complete();
            fixed (AgesQuat* o = offsets)
                AgesCore.Check(library.Api.pose_auto_align(library.Context, r.Id, AgesRetargetH.AGES_RT_TARGET,
                    AgesRetargetH.AGES_ALIGN_CHAIN_TO_CHAIN, 0u, o, (uint)offsets.Length, &root), "pose_auto_align");

            int index = Mathf.Max(0, r.targetPose);
            while (r.targetPoses.Count <= index) r.targetPoses.Add(new AgesRetargetPose { name = "Aligned" });
            r.targetPose = index;
            var pose = r.targetPoses[index];
            pose.rootTranslationOffset = new Vector3(root.x, root.y, root.z);
            pose.rotations.Clear();
            for (int i = 0; i < offsets.Length; i++)
            {
                var q = new Quaternion(offsets[i].x, offsets[i].y, offsets[i].z, offsets[i].w);
                if (Quaternion.Angle(q, Quaternion.identity) > 0.1f)
                    pose.rotations.Add(new AgesBoneRotation { bone = skeleton.boneNames[i], offset = q });
            }
        }

        static Quaternion[] Offsets(List<AgesRetargetPose> poses, int index, AgesSkeleton skeleton)
        {
            var offsets = new Quaternion[skeleton.BoneCount];
            for (int i = 0; i < offsets.Length; i++) offsets[i] = Quaternion.identity;
            if (index >= 0 && index < poses.Count)
                foreach (var rotation in poses[index].rotations)
                {
                    int bone = skeleton.FindBone(rotation.bone);
                    if (bone >= 0) offsets[bone] = rotation.offset;
                }
            return offsets;
        }

        // ---- preview ------------------------------------------------------------------------

        protected override void OnRefresh()
        {
            double now = EditorApplication.timeSinceStartup;
            float dt = (float)Math.Min(0.1, now - _lastTick);
            _lastTick = now;
            if (_scrub == null) return;
            if (_play.value && m_Clip != null) _scrub.value = Mathf.Repeat(_scrub.value + dt, Mathf.Max(0.01f, m_Clip.length));
            Repaint();
        }

        void OnDisable() => DestroyPreview();

        void DestroyPreview()
        {
            if (_baked != null) DestroyImmediate(_baked);
            _preview?.Cleanup(); // destroys the added objects
            _preview = null;
            _source = _target = null;
            _baked = null;
            _dirty = true;
        }

        void DrawPreview()
        {
            var area = GUILayoutUtility.GetRect(100, 100, GUILayout.ExpandWidth(true), GUILayout.ExpandHeight(true));
            var r = m_Retargeter;
            var e = Event.current;
            if (area.Contains(e.mousePosition))
            {
                if (e.type == EventType.MouseDrag) { _orbit += new Vector2(e.delta.x, e.delta.y) * 0.5f; e.Use(); }
                if (e.type == EventType.ScrollWheel) { _distance = Mathf.Clamp(_distance + e.delta.y * 0.15f, 2f, 20f); e.Use(); }
            }
            if (e.type != EventType.Repaint) return;
            if (r == null || r.sourceRig == null || r.targetRig == null
                || r.sourceRig.skeleton == null || r.targetRig.skeleton == null
                || r.sourceRig.skeleton.source == null || r.targetRig.skeleton.source == null)
            {
                _previewNote.text = "Set both rigs to see the preview.";
                return;
            }
            if (_preview == null) CreatePreview(r);
            if (_dirty) Rebake(r);

            float time = _scrub.value;
            if (m_Clip != null)
            {
                _scrub.highValue = m_Clip.length;
                m_Clip.SampleAnimation(_source, time);
                _source.transform.position = new Vector3(0.8f, 0, 0);
            }
            else Apply(_source, r.sourceRig.skeleton, Offsets(r.sourcePoses, r.sourcePose, r.sourceRig.skeleton));
            if (_baked != null)
            {
                _baked.SampleAnimation(_target, time);
                _target.transform.position = new Vector3(-0.8f, 0, 0);
            }
            else Apply(_target, r.targetRig.skeleton, Offsets(r.targetPoses, r.targetPose, r.targetRig.skeleton));

            _preview.BeginPreview(area, GUIStyle.none);
            var rotation = Quaternion.Euler(_orbit.y, _orbit.x, 0);
            _preview.camera.transform.SetPositionAndRotation(new Vector3(0, 1f, 0) - rotation * Vector3.forward * _distance, rotation);
            _preview.lights[0].transform.rotation = Quaternion.Euler(40f, _orbit.x + 20f, 0);
            _preview.lights[0].intensity = 1.2f;
            _preview.Render(true);
            GUI.DrawTexture(area, _preview.EndPreview());
        }

        void CreatePreview(AgesRetargeter r)
        {
            _preview = new PreviewRenderUtility();
            _preview.camera.fieldOfView = 30f;
            _preview.camera.nearClipPlane = 0.1f;
            _preview.camera.farClipPlane = 100f;
            GameObject Add(AgesSkeleton skeleton, float x)
            {
                var go = Instantiate(skeleton.source);
                go.hideFlags = HideFlags.HideAndDontSave;
                go.transform.position = new Vector3(x, 0, 0);
                foreach (var skinned in go.GetComponentsInChildren<SkinnedMeshRenderer>())
                    skinned.forceMatrixRecalculationPerRender = true;
                _preview.AddSingleGO(go);
                return go;
            }
            // The camera looks back along -Z, so +X is on the left: source left, target right.
            _source = Add(r.sourceRig.skeleton, 0.8f);
            _target = Add(r.targetRig.skeleton, -0.8f);
        }

        void Rebake(AgesRetargeter r)
        {
            _dirty = false;
            if (_baked != null) DestroyImmediate(_baked);
            _baked = null;
            if (m_Clip == null)
            {
                _previewNote.text = "Showing the retarget poses. Pick a preview clip to see motion.";
                return;
            }
            try
            {
                if (!AgesCooker.Cook(r)) throw new InvalidOperationException(r.CookError);
                _baked = AgesRetargetBaker.BakeAnimationClip(r, m_Clip, 0, m_RootMotionBone);
                _previewNote.text = "Left: source. Right: retargeted. Drag to orbit, scroll to zoom.";
            }
            catch (Exception e)
            {
                _previewNote.text = "Cannot retarget: " + e.Message;
            }
        }

        static void Apply(GameObject instance, AgesSkeleton skeleton, Quaternion[] offsets)
        {
            var bones = skeleton.Bind(instance.transform);
            for (int i = 1; i < bones.Length; i++)
            {
                if (bones[i] == null) continue;
                bones[i].localPosition = skeleton.restPose[i].position;
                bones[i].localRotation = skeleton.restPose[i].rotation * offsets[i];
            }
        }
    }
}
