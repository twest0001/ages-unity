// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Anim.EditorTools
{
    /// <summary>
    /// Inspector base of every cooked animation asset: fields, then the cook status
    /// row, with "stale" and "failed" issues that cook on click.
    /// </summary>
    public abstract class CookedAssetEditor : AgesInspector
    {
        CookStatusView _status;

        protected abstract void BuildFields(VisualElement body);

        protected override void BuildBody(VisualElement body)
        {
            BuildFields(body);
            _status = new CookStatusView(CookSelected);
            body.Add(_status);
            UpdateStatus();
            // Cooking and undo change the asset without touching bound fields.
            _status.schedule.Execute(UpdateStatus).Every(500);
        }

        void CookSelected()
        {
            foreach (var t in targets)
                if (t is AgesCookedAsset asset)
                {
                    Undo.RecordObject(asset, "Cook " + asset.name);
                    AgesCooker.Cook(asset);
                }
            serializedObject.Update();
            UpdateStatus();
            Revalidate();
            OnCooked();
        }

        protected virtual void OnCooked() { }

        void UpdateStatus()
        {
            if (_status == null || target == null) return;
            var asset = (AgesCookedAsset)target;
            _status.Set(asset.Blob?.Length ?? 0, asset.ContentHash, asset.CookedUtc,
                asset.IsCooked && AgesCooker.IsStale(asset), asset.CookError);
        }

        protected override IEnumerable<AgesIssue> Validate(Object target)
        {
            var asset = (AgesCookedAsset)target;
            bool ready = true;
            foreach (var issue in Problems(asset))
            {
                if (issue.Severity == AgesSeverity.Error) ready = false;
                yield return issue;
            }
            if (!ready) yield break;
            if (!string.IsNullOrEmpty(asset.CookError))
                yield return AgesIssue.Error("Cook failed: " + asset.CookError, asset).WithFix("Cook again", CookSelected);
            else if (!asset.IsCooked)
                yield return AgesIssue.Warning($"{asset.name} is not cooked yet.", asset).WithFix("Cook", CookSelected);
            else if (AgesCooker.IsStale(asset))
                yield return AgesIssue.Warning($"{asset.name} changed since it was cooked.", asset).WithFix("Cook", CookSelected);
        }

        /// <summary>Authoring problems that must be fixed before cooking makes sense.</summary>
        protected virtual IEnumerable<AgesIssue> Problems(AgesCookedAsset asset) { yield break; }
    }
}
