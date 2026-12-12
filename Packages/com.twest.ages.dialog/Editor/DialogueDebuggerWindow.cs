// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Dialog.EditorTools
{
    /// <summary>
    /// Live conversations: instances on the left; the selected one's node, choices and
    /// variables on the right; the library's commands below. Choices and variables can
    /// be driven in Play mode for conversations that have a runner.
    /// </summary>
    [AgesCapture(900, 560, Name = "dialog-debugger")]
    public sealed class DialogueDebuggerWindow : AgesWindow
    {
        [SerializeField] bool followSelection = true;
        [SerializeField] string search = "";

        readonly List<AgesDialogInstance> _instances = new List<AgesDialogInstance>();
        readonly Dictionary<ulong, DialogueRunner> _runners = new Dictionary<ulong, DialogueRunner>();
        readonly List<AgesDialogChoice> _choices = new List<AgesDialogChoice>();
        readonly List<DialogueLogEntry> _log = new List<DialogueLogEntry>();
        readonly List<Action> _live = new List<Action>(); // updates of the variable fields
        ListView _list, _logView;
        VisualElement _split, _detail;
        Label _empty;
        ulong _selected;
        string _shown;

        protected override string SystemName => DialogueWorld.Name;
        protected override string SystemPackage => "com.twest.ages.dialog";
        protected override string DocsUrl => "Packages/com.twest.ages.dialog/README.md";
        protected override int RefreshMs => 150;

        [MenuItem("Window/AGES/Dialogue/Dialogue Debugger")]
        [AgesTool("com.twest.ages.dialog", "Dialogue Debugger",
                  Description = "Live conversations: node, choices, variables and command log")]
        public static DialogueDebuggerWindow Open() => GetWindow<DialogueDebuggerWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Dialogue Debugger", AssetDatabase.LoadAssetAtPath<Texture2D>(
                "Packages/com.twest.ages.dialog/Editor/Icons/DialogueRunner.png"));
            Selection.selectionChanged += Follow;
        }

        void OnDisable() => Selection.selectionChanged -= Follow;

        void Follow()
        {
            if (!followSelection || Selection.activeGameObject == null) return;
            if (Selection.activeGameObject.TryGetComponent(out DialogueRunner runner) && runner.Instance.id != 0)
            {
                _selected = runner.Instance.id;
                Refresh();
            }
        }

        protected override void BuildContent(VisualElement content)
        {
            _shown = null;
            AddSearch(Toolbar, s => { search = s ?? ""; Refresh(); }).SetValueWithoutNotify(search);
            var follow = new ToolbarToggleButton("Follow selection", followSelection,
                "Show the selected GameObject's conversation");
            follow.Changed += on => { followSelection = on; Follow(); };
            Toolbar.Add(follow);

            _empty = new Label(
                "No conversations. Add a runner (GameObject > AGES > Dialogue > Dialogue Runner), give it a dialogue, " +
                "then enter Play mode.");
            _empty.AddToClassList("ages-empty");
            content.Add(_empty);

            var split = new TwoPaneSplitView(0, 240, TwoPaneSplitViewOrientation.Horizontal);
            split.AddToClassList("ages-grow");
            _split = split;
            _list = new ListView
            {
                itemsSource = _instances,
                fixedItemHeight = 18,
                selectionType = SelectionType.Single,
                makeItem = () =>
                {
                    var label = new Label();
                    label.AddToClassList("ages-ellipsis");
                    return label;
                },
                bindItem = (e, i) => ((Label)e).text = i < _instances.Count ? TitleOf(_instances[i]) : "",
            };
            _list.selectionChanged += picked =>
            {
                if (_list.selectedIndex < 0 || _list.selectedIndex >= _instances.Count) return;
                _selected = _instances[_list.selectedIndex].id;
                if (_runners.TryGetValue(_selected, out var runner) && runner != null)
                    EditorGUIUtility.PingObject(runner.gameObject);
                ShowDetail();
            };
            split.Add(_list);

            var right = new ScrollView(ScrollViewMode.Vertical);
            _detail = new VisualElement();
            right.Add(_detail);
            split.Add(right);
            content.Add(split);

            var log = new AgesSection("Commands", "ages.dialog.debugger.commands");
            _logView = new ListView
            {
                itemsSource = _log,
                fixedItemHeight = 16,
                selectionType = SelectionType.None,
                makeItem = () =>
                {
                    var label = new Label();
                    label.AddToClassList("ages-mono");
                    label.AddToClassList("ages-ellipsis");
                    return label;
                },
                bindItem = (e, i) => ((Label)e).text = i < _log.Count ? Line(_log[i]) : "",
            };
            _logView.style.height = 140;
            log.Add(_logView);
            content.Add(log);

            var native = new AgesSection("Log", "ages.dialog.debugger.log", open: false);
            native.Add(new LogView(DialogueWorld.Name));
            content.Add(native);
        }

        // ---- text ----------------------------------------------------------------

        string TitleOf(AgesDialogInstance instance)
        {
            if (!DialogueWorld.TryGetInfo(instance, out var info)) return "(gone)";
            string owner = _runners.TryGetValue(instance.id, out var r) && r != null ? r.name : $"instance {instance.id:x}";
            return $"{owner}  [{(DialogueStatus)info.status}, node {info.node_id}]";
        }

        static string Line(DialogueLogEntry e)
        {
            var c = e.command;
            string kind =
                c.kind == AgesDialogH.AGES_DIALOG_CMD_NODE_ENTER ? "ENTER"
                : c.kind == AgesDialogH.AGES_DIALOG_CMD_EXEC ? "EXEC"
                : c.kind == AgesDialogH.AGES_DIALOG_CMD_EFFECT ? "EFFECT"
                : c.kind == AgesDialogH.AGES_DIALOG_CMD_LINE ? "LINE"
                : c.kind == AgesDialogH.AGES_DIALOG_CMD_CHOICES ? "CHOICES"
                : "ENDED " + (DialogueEndReason)c.end_reason;
            string text = c.kind == AgesDialogH.AGES_DIALOG_CMD_LINE ? " " + DialogueWorld.Text(c.text_id) : "";
            return $"{e.frame,7}  {c.inst.id:x}  {kind,-8} node {c.node_id}{text}";
        }

        // ---- refresh ---------------------------------------------------------------

        protected override void OnRefresh()
        {
            DialogueWorld.ListInstances(_instances);
            _runners.Clear();
            foreach (var runner in UnityEngine.Object.FindObjectsByType<DialogueRunner>(FindObjectsInactive.Include))
                if (runner.Instance.id != 0) _runners[runner.Instance.id] = runner;
            if (search.Length > 0)
                _instances.RemoveAll(i => TitleOf(i).IndexOf(search, StringComparison.OrdinalIgnoreCase) < 0);

            bool any = _instances.Count > 0;
            _empty.style.display = any ? DisplayStyle.None : DisplayStyle.Flex;
            _split.style.display = any ? DisplayStyle.Flex : DisplayStyle.None;
            if (any && !_instances.Any(i => i.id == _selected)) _selected = _instances[0].id;
            _list.RefreshItems();

            int count = DialogueWorld.Log.Count;
            _log.Clear();
            for (int i = 0; i < count; i++) _log.Add(DialogueWorld.Log[i]);
            _logView.RefreshItems();

            ShowDetail();
        }

        void ShowDetail()
        {
            var instance = new AgesDialogInstance { id = _selected };
            if (!DialogueWorld.TryGetInfo(instance, out var info))
            {
                _detail.Clear();
                _live.Clear();
                _shown = null;
                return;
            }
            // Rebuild only when something structural changed, so fields keep focus.
            string key = $"{_selected}/{info.serial}/{info.status}/{info.node_id}/{info.choice_count}/{EditorApplication.isPlaying}";
            if (key != _shown)
            {
                _shown = key;
                Rebuild(instance, info);
            }
            foreach (var update in _live) update();
        }

        void Rebuild(AgesDialogInstance instance, AgesDialogInstanceInfo info)
        {
            _detail.Clear();
            _live.Clear();
            _runners.TryGetValue(instance.id, out var runner);
            var asset = runner != null ? runner.asset : DialogueWorld.FindAsset(info.asset_id);

            var head = new Label($"{(DialogueStatus)info.status}" +
                (info.status == AgesDialogH.AGES_DIALOG_STATUS_ENDED ? $" ({(DialogueEndReason)info.end_reason})" : "") +
                $" · node {info.node_id} · linked depth {info.scope_depth} · {info.checkpoint_count} checkpoints");
            head.AddToClassList("ages-muted");
            _detail.Add(head);

            var node = (DialogueWorld.FindAsset(info.node_asset_id) ?? asset)?.FindNode(info.node_id);
            if (node != null)
            {
                var line = new Label($"{node.speaker}: {node.text}");
                line.AddToClassList("ages-wrap-text");
                _detail.Add(line);
            }

            var choices = new AgesCard("Choices");
            DialogueWorld.ReadChoices(instance, _choices);
            for (int i = 0; i < _choices.Count; i++)
            {
                int index = i;
                var c = _choices[i];
                string text = (c.flags & AgesDialogH.AGES_DIALOG_CHOICE_CONTINUE) != 0
                    ? "(continue)" : DialogueWorld.Text(c.text_id);
                var button = new Button(() => { if (runner != null) runner.Choose(index); })
                {
                    text = c.available != 0 ? $"{text}  → node {c.node_id}" : $"{text}  (unavailable)",
                };
                button.SetEnabled(EditorApplication.isPlaying && runner != null && c.available != 0);
                choices.Add(button);
            }
            if (_choices.Count == 0) choices.Add(new Label("None: not waiting for the player."));
            _detail.Add(choices);

            if (asset == null || asset.variables.Count == 0) return;
            var variables = new AgesCard("Variables");
            for (int i = 0; i < asset.variables.Count; i++)
                variables.Add(VariableField(instance, runner, asset.variables[i], i));
            _detail.Add(variables);
        }

        VisualElement VariableField(AgesDialogInstance instance, DialogueRunner runner,
                                    DialogueAsset.Variable variable, int index)
        {
            VisualElement field;
            string name = variable.name;
            if (variable.type == DialogueVariableType.Bool)
            {
                var toggle = new Toggle(name);
                toggle.RegisterValueChangedCallback(e =>
                {
                    if (runner != null && runner.SetBool(name, e.newValue)) runner.RefreshChoices();
                });
                _live.Add(() =>
                {
                    if (DialogueWorld.TryReadVariable(instance, index, out uint bits)) toggle.SetValueWithoutNotify(bits != 0);
                });
                field = toggle;
            }
            else if (variable.type == DialogueVariableType.Int)
            {
                var number = new IntegerField(name) { isDelayed = true };
                number.RegisterValueChangedCallback(e =>
                {
                    if (runner != null && runner.SetInt(name, e.newValue)) runner.RefreshChoices();
                });
                _live.Add(() =>
                {
                    if (!Focused(number) && DialogueWorld.TryReadVariable(instance, index, out uint bits))
                        number.SetValueWithoutNotify(unchecked((int)bits));
                });
                field = number;
            }
            else
            {
                var number = new FloatField(name) { isDelayed = true };
                number.RegisterValueChangedCallback(e =>
                {
                    if (runner != null && runner.SetFloat(name, e.newValue)) runner.RefreshChoices();
                });
                _live.Add(() =>
                {
                    if (!Focused(number) && DialogueWorld.TryReadVariable(instance, index, out uint bits))
                        number.SetValueWithoutNotify(BitConverter.Int32BitsToSingle(unchecked((int)bits)));
                });
                field = number;
            }
            field.SetEnabled(EditorApplication.isPlaying && runner != null);
            return field;
        }

        static bool Focused(VisualElement e) =>
            e.focusController?.focusedElement is VisualElement f && (f == e || e.Contains(f));
    }
}
