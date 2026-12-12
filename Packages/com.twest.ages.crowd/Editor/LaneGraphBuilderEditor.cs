// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Crowd.EditorTools
{
    [CustomEditor(typeof(LaneGraphBuilder))]
    public sealed class LaneGraphBuilderEditor : AgesInspector
    {
        CookStatusView _cook;
        string _error;
        DateTime? _cookedUtc;

        protected override void BuildBody(VisualElement body)
        {
            base.BuildBody(body);
            _cook = new CookStatusView(Cook);
            body.Add(_cook);
            Show();
        }

        void Cook()
        {
            var builder = (LaneGraphBuilder)target;
            _error = null;
            try
            {
                if (builder.output == null) CreateOutput(builder);
                if (builder.output == null) return;
                builder.Cook();
                AssetDatabase.SaveAssetIfDirty(builder.output);
                _cookedUtc = DateTime.UtcNow;
            }
            catch (Exception e)
            {
                _error = e.Message;
                Debug.LogException(e, builder);
            }
            Show();
        }

        static void CreateOutput(LaneGraphBuilder builder)
        {
            string path = EditorUtility.SaveFilePanelInProject("Save lane graph", builder.name + " Lane Graph", "asset", "");
            if (string.IsNullOrEmpty(path)) return;
            var asset = CreateInstance<LaneGraphAsset>();
            AssetDatabase.CreateAsset(asset, path);
            Undo.RecordObject(builder, "Assign lane graph");
            builder.output = asset;
        }

        void Show()
        {
            var output = ((LaneGraphBuilder)target).output;
            var blob = output != null ? output.Blob : null;
            ulong hash = 14695981039346656037UL;
            if (blob != null) foreach (byte b in blob) hash = unchecked((hash ^ b) * 1099511628211UL);
            _cook.Set(blob?.Length ?? 0, hash, _cookedUtc, false, _error);
        }
    }
}
