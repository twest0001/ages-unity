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
        [Tooltip("Names of the meshes the source file lists (imported .dna rigs).")]
        public string[] meshNames = Array.Empty<string>();
        [Tooltip("Rig flags (AGES_FACERIG_RIG_*): what the rig has and what of its source this build does not evaluate.")]
        public uint flags;
        [Tooltip("Source .dna file version (generation << 16 | version); 0 for a rig built in code.")]
        public uint sourceVersion;
        [Tooltip("Why the last import or cook failed; empty when it worked.")]
        public string importError = "";

        [NonSerialized] ulong _id;

        public bool IsCooked => blob != null && blob.Length > 0;
        public int BlobBytes => blob?.Length ?? 0;

        /// <summary>Data of the source this build does not evaluate (AGES_FACERIG_RIG_UNSUPPORTED_*).</summary>
        public uint UnsupportedFlags => flags & 0xF00u;

        /// <summary>Source version as "2.5", or null for a rig built in code.</summary>
        public string SourceVersionText => sourceVersion == 0 ? null : $"{sourceVersion >> 16}.{sourceVersion & 0xFFFF}";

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
            meshNames = AgesFacerigLibrary.Names(id, AgesFacerigH.AGES_FACERIG_KIND_MESH, info.mesh_count);
            flags = info.flags;
            sourceVersion = info.source_file_version;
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
