// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Dialog.EditorTools
{
    /// <summary>
    /// Batch validator (-executeMethod Ages.Dialog.EditorTools.DialogueValidation.Run):
    /// prints AGES-PASS or AGES-FAIL per check and exits 0 or 1 in batch mode.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // editor-only batch state
    public static class DialogueValidation
    {
        // Nested, so the editor audit does not count it as an authoring type.
        sealed class CountingTask : DialogueTask
        {
            public int runs;
            public override void Execute(DialogueTaskContext context)
            {
                runs++;
                context.Complete();
            }
        }

        static bool s_Ok;

        static void Check(string name, Func<bool> test)
        {
            bool pass = false;
            try { pass = test(); }
            catch (Exception e) { Debug.LogException(e); }
            Debug.Log($"{(pass ? "AGES-PASS" : "AGES-FAIL")} {name}");
            s_Ok &= pass;
        }

        public static void Run()
        {
            bool ok = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The same checks without leaving the editor.</summary>
        public static bool RunChecks()
        {
            s_Ok = true;
            var task = ScriptableObject.CreateInstance<CountingTask>();
            task.name = "count";
            var asset = Build(task);
            var go = new GameObject("dialogue validation");
            var runner = go.AddComponent<DialogueRunner>();
            runner.asset = asset;
            var lines = new List<uint>();
            DialogueEndReason? ended = null;
            runner.LineShown += l => lines.Add(l.nodeId);
            runner.Ended += r => ended = r;

            try
            {
                Check("dialog.bindings", () =>
                {
                    foreach (var (cname, type, size) in AgesDialogH.Structs)
                        if (size != 0 && UnsafeUtility.SizeOf(type) != size)
                        {
                            Debug.LogError($"{cname}: C# size {UnsafeUtility.SizeOf(type)}, C size {size}");
                            return false;
                        }
                    return true;
                });
                Check("dialog.cook", () =>
                {
                    int length = asset.Cook().Length;
                    DialogueWorld.Register(asset);
                    return length > 0;
                });
                Check("dialog.conversation: first line and choices", () =>
                    runner.StartDialogue("start") && lines.Count == 1 && lines[0] == 1
                    && runner.Options.Count == 2 && runner.Options[0].available && !runner.Options[1].available);
                Check("dialog.conversation: a variable unlocks a choice", () =>
                {
                    runner.SetInt("gold", 20);
                    runner.RefreshChoices();
                    return runner.Options.Count == 2 && runner.Options[1].available;
                });
                Check("dialog.hotswap: the conversation keeps its place", () =>
                {
                    DialogueWorld.TryGetInfo(runner.Instance, out var before);
                    var record = HotSwap.Swap(DialogueWorld.Name);
                    return record != null && record.Succeeded
                        && DialogueWorld.TryGetInfo(runner.Instance, out var after)
                        && after.node_id == before.node_id && after.status == before.status;
                });
                Check("dialog.conversation: effects, task and the end", () =>
                {
                    if (!runner.Choose(1) || task.runs != 1) return false;
                    if (runner.GetInt("gold") != 10) return false;
                    if (!runner.Choose(0)) return false; // "continue" after the last line
                    return ended == DialogueEndReason.Completed && lines.Count == 2 && lines[1] == 3;
                });
            }
            finally
            {
                runner.Release();
                UnityEngine.Object.DestroyImmediate(go);
                UnityEngine.Object.DestroyImmediate(asset);
                UnityEngine.Object.DestroyImmediate(task);
            }

            Check("dialog.editor.undo", UndoRedo);
            Check("dialog.editor.audit", () => AgesEditorAudit.Print("com.twest.ages.dialog"));
            Check("dialog.editor.windows", () => AgesWindowCapture.OpenEachWindow());
            return s_Ok;
        }

        // The edit the asset inspector makes: add a node, undo it, redo it.
        static bool UndoRedo()
        {
            var asset = ScriptableObject.CreateInstance<DialogueAsset>();
            try
            {
                Undo.IncrementCurrentGroup();
                AgesUndo.Modify(asset, "Add Dialogue Node", () => asset.AddNode(DialogueNodeKind.Line));
                Undo.IncrementCurrentGroup();
                if (asset.nodes.Count != 1) return false;
                Undo.PerformUndo();
                if (asset.nodes.Count != 0) return false;
                Undo.PerformRedo();
                return asset.nodes.Count == 1;
            }
            finally
            {
                Undo.ClearUndo(asset);
                UnityEngine.Object.DestroyImmediate(asset);
            }
        }

        // A guard: "Just passing" or (10 gold) "Pay the toll", which runs a task.
        static DialogueAsset Build(DialogueTask task)
        {
            var asset = ScriptableObject.CreateInstance<DialogueAsset>();
            asset.name = "validation";
            asset.Id = 0x4167657344696c31UL;
            asset.variables.Add(new DialogueAsset.Variable { name = "gold", type = DialogueVariableType.Int });

            var ask = asset.AddNode(DialogueNodeKind.Line);     // 1
            var pass = asset.AddNode(DialogueNodeKind.Line);    // 2
            var paid = asset.AddNode(DialogueNodeKind.Line);    // 3
            var work = asset.AddNode(DialogueNodeKind.Action);  // 4
            ask.speaker = pass.speaker = paid.speaker = "Guard";
            ask.text = "Halt.";
            pass.text = "Move along, then.";
            paid.text = "Thank you kindly.";
            ask.branchOrder = DialogueBranchOrder.First;
            ask.links.AddRange(new[] { pass.id, work.id });
            pass.choices.Add(new DialogueAsset.Choice { text = "Just passing." });
            work.task = task;
            work.choices.Add(new DialogueAsset.Choice { text = "Pay the toll." });
            work.requirements.Add(new DialogueAsset.Requirement
            {
                variable = "gold", op = DialogueCompare.GreaterOrEqual, value = 10,
                onFail = DialogueFailMode.ShowUnavailable,
            });
            work.effects.Add(new DialogueAsset.Effect { kind = DialogueEffectKind.Add, variable = "gold", value = -10 });
            work.links.Add(paid.id);

            var entry = new DialogueAsset.Entry { name = "start" };
            entry.links.Add(ask.id);
            asset.entries.Add(entry);
            asset.Invalidate();
            return asset;
        }
    }
}
