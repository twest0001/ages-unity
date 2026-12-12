// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>A cooked face rig: the blob plus what the editor shows without loading the library.</summary>
    [CreateAssetMenu(menuName = "AGES/Face Rig/Rig Asset", fileName = "FaceRig")]
    [HelpURL("Packages/com.twest.ages.facerig/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.facerig/Editor/Icons/FaceRigAsset.png")]
    public sealed class FaceRigAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] blob = Array.Empty<byte>();
        [Tooltip("Number of levels of detail in the rig, and number of corrective shapes.")]
        public int lodCount, correctiveCount;
        [Tooltip("Names of the rig's GUI controls.")]
        public string[] guiNames = Array.Empty<string>();
        [Tooltip("Names of the rig's raw controls.")]
        public string[] rawNames = Array.Empty<string>();
        [Tooltip("Names of the bones the rig drives.")]
        public string[] jointNames = Array.Empty<string>();
        [Tooltip("Names of the blend shapes the rig drives.")]
        public string[] blendShapeNames = Array.Empty<string>();
        [Tooltip("Names of the animation maps the rig drives.")]
        public string[] animMapNames = Array.Empty<string>();

        [NonSerialized] ulong _id;

        public bool IsCooked => blob != null && blob.Length > 0;
        public int BlobBytes => blob?.Length ?? 0;

        /// <summary>Takes a cooked blob (FaceRigDescription.Cook) and reads its counts and names.</summary>
        public void SetBlob(byte[] cooked)
        {
            ulong id = AgesFacerigLibrary.Register(cooked);
            var info = AgesFacerigLibrary.Info(id);
            blob = cooked;
            _id = id;
            lodCount = (int)info.lod_count;
            correctiveCount = (int)info.corrective_count;
            guiNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_GUI_CONTROL, info.gui_count);
            rawNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_RAW_CONTROL, info.raw_count);
            jointNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_JOINT, info.joint_count);
            blendShapeNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_BLEND_SHAPE, info.blend_shape_count);
            animMapNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_ANIM_MAP, info.anim_map_count);
        }

        /// <summary>Registers the rig if needed and returns its library id.</summary>
        public ulong Register()
        {
            // Hashing the blob is too slow to repeat every frame, so the id is kept.
            if (_id == 0 || !AgesFacerigLibrary.IsRegistered(_id)) _id = AgesFacerigLibrary.Register(blob);
            return _id;
        }

        // The serialized bytes may have been replaced (undo, reimport).
        void OnValidate() => _id = 0;
    }
}
