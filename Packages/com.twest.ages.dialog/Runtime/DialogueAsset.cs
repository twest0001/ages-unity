// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Dialog
{
    public enum DialogueNodeKind
    {
        Line = 1, Action = 2, Pass = 3, Link = 4,
        ReturnToLastChoice = 5, ReturnToCurrentChoice = 6, ReturnToStart = 7, End = 8,
    }

    /// <summary>Which destination is taken when the conversation advances by itself.</summary>
    public enum DialogueBranchOrder { Random = 0, First = 1, Last = 2 }

    public enum DialogueVariableType { Bool, Int, Float }
    public enum DialogueCompare { Less = 1, LessOrEqual = 2, Equal = 3, NotEqual = 4, GreaterOrEqual = 5, Greater = 6 }

    /// <summary>What a failed requirement does to the choice that leads to the node.</summary>
    public enum DialogueFailMode { ShowUnavailable = 1, Hide = 2 }

    public enum DialogueEffectKind { Set = 1, Add = 2, Task = 3 }

    public enum DialogueProblemKind
    {
        NoEntry, UnnamedEntry, DuplicateEntry, DanglingLink, UnnamedVariable, DuplicateVariable, UnknownVariable,
        RepeatNeedsInt, LinkWithoutEntry, EntryNotInAsset, EffectsOnEnd, TooManyEffects, TooMany,
        MissingTask, Unreachable,
    }

    /// <summary>One thing wrong with a <see cref="DialogueAsset"/>. Errors stop it cooking.</summary>
    public struct DialogueProblem
    {
        public DialogueProblemKind kind;
        public bool error;
        public string message;
        public int node;      // index in nodes, -1 if not about a node
        public int entry;     // index in entries, -1
        public string name;   // the variable or entry name concerned
        public uint link;     // the missing node id of a dangling link
    }

    /// <summary>
    /// A branching conversation: nodes joined by left-to-right ordered links, entered
    /// at named entry points. Cook() turns it into the asset blob of ages_dialog.h.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Dialogue/Dialogue", fileName = "Dialogue")]
    [Icon("Packages/com.twest.ages.dialog/Editor/Icons/DialogueAsset.png")]
    [HelpURL("Packages/com.twest.ages.dialog/README.md")]
    public sealed unsafe class DialogueAsset : ScriptableObject
    {
        [Serializable]
        public struct Variable
        {
            [Tooltip("Variable name that requirements and effects refer to.")]
            public string name;
            [Tooltip("Variable type: Bool, Int or Float.")]
            public DialogueVariableType type;
            [Tooltip("Default. For a bool, 0 is false.")] public float value;
        }

        [Serializable]
        public struct Requirement
        {
            [Tooltip("Name of the variable to test.")]
            public string variable;
            [Tooltip("How the variable is compared with the value below.")]
            public DialogueCompare op;
            [Tooltip("Value the variable is compared against; for a bool, 0 is false.")]
            public float value;
            [Tooltip("What the player sees when this fails.")] public DialogueFailMode onFail;
        }

        [Serializable]
        public struct Effect
        {
            [Tooltip("What the effect does: set a variable, add to it, or run a host task.")]
            public DialogueEffectKind kind;
            [Tooltip("Set and Add only.")] public string variable;
            [Tooltip("Value to set or add; for a bool, 0 is false.")]
            public float value;
            [Tooltip("Task only: the host code to run.")] public DialogueTask task;
            [Tooltip("Task only: passed to the task.")] public int data;
        }

        [Serializable]
        public struct Choice
        {
            [Tooltip("What the player picks.")] public string text;
            [Tooltip("Optional localisation key; the text is the fallback.")] public string textKey;
            [Tooltip("Optional label on the choice for the game to read, for example to style it.")]
            public string tag;
            [Tooltip("Int variable: the number of times this choice is listed (0 hides it).")]
            public string repeatVariable;
            [Tooltip("Number the game can read back for this choice.")]
            public int userData;
        }

        [Serializable]
        public sealed class Node
        {
            [Tooltip("Stable id; saved games and links refer to it. Never reused.")] public uint id;
            [Tooltip("What the node does, such as showing a line, offering choices, branching or running an action.")]
            public DialogueNodeKind kind = DialogueNodeKind.Line;
            [Tooltip("Name of the speaker shown with the line.")]
            public string speaker = "";
            [Tooltip("Text of the line shown to the player.")]
            [TextArea(2, 6)] public string text = "";
            [Tooltip("Optional localisation key; the text is the fallback.")] public string textKey = "";
            [Tooltip("Action nodes: the host code to run.")] public DialogueTask task;
            [Tooltip("Link nodes: the entry point to run, in any registered dialogue.")] public string linkEntry = "";
            [Tooltip("How a branch node picks among its passing links: at random, the first, or the last.")]
            public DialogueBranchOrder branchOrder;
            [Tooltip("When advancing from this node, skip the requirement checks on the next one.")]
            public bool ignoreRequirementsOnAdvance;
            [Tooltip("Destination node ids, left to right.")] public List<uint> links = new List<uint>();
            [Tooltip("Conditions on variables that must hold for this node to be available.")]
            public List<Requirement> requirements = new List<Requirement>();
            [Tooltip("Changes to variables or host tasks run when this node is reached.")]
            public List<Effect> effects = new List<Effect>();
            [Tooltip("The player choices that lead to this node.")] public List<Choice> choices = new List<Choice>();
            [Tooltip("Number the game can read back for this node.")]
            public int userData;
        }

        [Serializable]
        public sealed class Entry
        {
            [Tooltip("Entry point name that you start the dialogue with.")]
            public string name = "start";
            [Tooltip("Tells several entry points of one name apart. Usually empty.")] public string identifier = "";
            [Tooltip("First nodes; one that is not hidden is picked at random.")] public List<uint> links = new List<uint>();
        }

        [Tooltip("Variables the dialogue can test and change, with their starting values.")]
        public List<Variable> variables = new List<Variable>();
        [Tooltip("Every node of the dialogue.")]
        public List<Node> nodes = new List<Node>();
        [Tooltip("Named places where a conversation can begin.")]
        public List<Entry> entries = new List<Entry>();
        [Tooltip("Dialogues this one links into. They are registered together with it.")]
        public List<DialogueAsset> linkedAssets = new List<DialogueAsset>();

        [SerializeField, HideInInspector] ulong id;
        [SerializeField, HideInInspector] uint nextNodeId = 1;
        [SerializeField, HideInInspector] byte[] cooked;
        [NonSerialized] string _cookError;

        public ulong Id
        {
            get
            {
                if (id == 0) id = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
            // Set one for content built in code: the id is part of the library's saved state.
            set => id = value;
        }

        /// <summary>The cooked blob. Cooked on first use; edits recook it through OnValidate or Cook().</summary>
        public byte[] Blob
        {
            get
            {
                if (cooked == null || cooked.Length == 0) Cook();
                return cooked;
            }
        }

        public int CookedSize => cooked?.Length ?? 0;
        public string CookError => _cookError;

        // ---- lookup ----------------------------------------------------------------

        public Node FindNode(uint nodeId)
        {
            foreach (var n in nodes)
                if (n.id == nodeId) return n;
            return null;
        }

        public int VariableIndex(string variableName)
        {
            for (int i = 0; i < variables.Count; i++)
                if (variables[i].name == variableName) return i;
            return -1;
        }

        public bool HasEntry(string entryName)
        {
            foreach (var e in entries)
                if (e.name == entryName) return true;
            return false;
        }

        /// <summary>The key the library carries for a line or choice; 0 when there is no text.</summary>
        public static uint TextId(string text, string key)
        {
            string s = string.IsNullOrEmpty(key) ? text : key;
            return string.IsNullOrEmpty(s) ? 0 : AgesCore.NameId(s);
        }

        public static uint NameIdOrZero(string s) => string.IsNullOrEmpty(s) ? 0 : AgesCore.NameId(s);

        // ---- authoring -------------------------------------------------------------

        /// <summary>Drops the cooked blob after a change made from code; the next use cooks again.</summary>
        public void Invalidate()
        {
            cooked = null;
            _cookError = null;
        }

        public Node AddNode(DialogueNodeKind kind)
        {
            EnsureIds();
            var node = new Node { id = nextNodeId++, kind = kind };
            nodes.Add(node);
            Invalidate();
            return node;
        }

        /// <summary>Gives every node a unique nonzero id; a duplicated list element gets a new one.</summary>
        public bool EnsureIds()
        {
            uint max = 0;
            foreach (var n in nodes) max = Math.Max(max, n.id);
            if (nextNodeId <= max) nextNodeId = max + 1;
            var seen = new HashSet<uint>();
            bool changed = false;
            foreach (var n in nodes)
            {
                if (n.id != 0 && seen.Add(n.id)) continue;
                n.id = nextNodeId++;
                seen.Add(n.id);
                changed = true;
            }
            return changed;
        }

        /// <summary>The nodes some entry point can lead to, following links within this asset.</summary>
        public HashSet<uint> Reachable()
        {
            var byId = new Dictionary<uint, Node>();
            foreach (var n in nodes) byId[n.id] = n;
            var seen = new HashSet<uint>();
            var queue = new Queue<uint>();
            void Visit(List<uint> links)
            {
                foreach (uint link in links)
                    if (byId.ContainsKey(link) && seen.Add(link)) queue.Enqueue(link);
            }
            foreach (var e in entries) Visit(e.links);
            while (queue.Count > 0) Visit(byId[queue.Dequeue()].links);
            return seen;
        }

        // ---- validation ------------------------------------------------------------

        public List<DialogueProblem> Problems()
        {
            var list = new List<DialogueProblem>();
            void Add(DialogueProblemKind kind, bool error, string message, int node = -1, int entry = -1,
                     string subject = null, uint link = 0) =>
                list.Add(new DialogueProblem
                {
                    kind = kind, error = error, message = message, node = node, entry = entry, name = subject, link = link,
                });

            if (nodes.Count == 0 || entries.Count == 0)
                Add(DialogueProblemKind.NoEntry, true, "A dialogue needs at least one node and one entry point.");
            if (variables.Count > AgesDialogH.AGES_DIALOG_MAX_VARS)
                Add(DialogueProblemKind.TooMany, true, $"More than {AgesDialogH.AGES_DIALOG_MAX_VARS} variables.");
            if (nodes.Count > AgesDialogH.AGES_DIALOG_MAX_NODES)
                Add(DialogueProblemKind.TooMany, true, $"More than {AgesDialogH.AGES_DIALOG_MAX_NODES} nodes.");
            if (entries.Count > AgesDialogH.AGES_DIALOG_MAX_ENTRIES)
                Add(DialogueProblemKind.TooMany, true, $"More than {AgesDialogH.AGES_DIALOG_MAX_ENTRIES} entry points.");

            var variableIds = new HashSet<uint>();
            foreach (var v in variables)
            {
                if (string.IsNullOrEmpty(v.name))
                    Add(DialogueProblemKind.UnnamedVariable, true, "A variable has no name.");
                else if (!variableIds.Add(AgesCore.NameId(v.name)))
                    Add(DialogueProblemKind.DuplicateVariable, true, $"Two variables are called '{v.name}'.", subject: v.name);
            }

            var ids = new HashSet<uint>();
            foreach (var n in nodes) ids.Add(n.id);

            var entryKeys = new HashSet<ulong>();
            for (int i = 0; i < entries.Count; i++)
            {
                var e = entries[i];
                if (string.IsNullOrEmpty(e.name))
                    Add(DialogueProblemKind.UnnamedEntry, true, "An entry point has no name.", entry: i);
                else if (!entryKeys.Add(AgesCore.NameId(e.name) | (ulong)NameIdOrZero(e.identifier) << 32))
                    Add(DialogueProblemKind.DuplicateEntry, true, $"Two entry points are called '{e.name}' with the same identifier.", entry: i);
                foreach (uint link in e.links)
                    if (!ids.Contains(link))
                        Add(DialogueProblemKind.DanglingLink, true, $"Entry '{e.name}' links to node {link}, which does not exist.",
                            entry: i, link: link);
            }

            var reachable = Reachable();
            for (int i = 0; i < nodes.Count; i++)
            {
                var n = nodes[i];
                string who = $"Node {n.id} ({n.kind})";
                void NeedVariable(string variable)
                {
                    if (VariableIndex(variable) < 0)
                        Add(DialogueProblemKind.UnknownVariable, true, $"{who} uses the undeclared variable '{variable}'.",
                            node: i, subject: variable);
                }

                foreach (uint link in n.links)
                    if (!ids.Contains(link))
                        Add(DialogueProblemKind.DanglingLink, true, $"{who} links to node {link}, which does not exist.",
                            node: i, link: link);
                foreach (var r in n.requirements) NeedVariable(r.variable);
                foreach (var f in n.effects)
                {
                    if (f.kind != DialogueEffectKind.Task) NeedVariable(f.variable);
                    else if (f.task == null)
                        Add(DialogueProblemKind.MissingTask, false, $"{who} has a task effect without a task.", node: i);
                }
                foreach (var c in n.choices)
                {
                    if (string.IsNullOrEmpty(c.repeatVariable)) continue;
                    int v = VariableIndex(c.repeatVariable);
                    if (v < 0) NeedVariable(c.repeatVariable);
                    else if (variables[v].type != DialogueVariableType.Int)
                        Add(DialogueProblemKind.RepeatNeedsInt, true, $"{who} repeats over '{c.repeatVariable}', which is not an int.",
                            node: i, subject: c.repeatVariable);
                }
                if (n.effects.Count > AgesDialogH.AGES_DIALOG_MAX_NODE_EFFECTS)
                    Add(DialogueProblemKind.TooManyEffects, true,
                        $"{who} has more than {AgesDialogH.AGES_DIALOG_MAX_NODE_EFFECTS} effects.", node: i);
                if (n.kind == DialogueNodeKind.End && n.effects.Count > 0)
                    Add(DialogueProblemKind.EffectsOnEnd, true, $"{who}: an end node cannot have effects.", node: i);
                if (n.kind == DialogueNodeKind.Action && n.task == null)
                    Add(DialogueProblemKind.MissingTask, false, $"{who} has no task; it will just advance.", node: i);
                if (n.kind == DialogueNodeKind.Link)
                {
                    if (string.IsNullOrEmpty(n.linkEntry))
                        Add(DialogueProblemKind.LinkWithoutEntry, true, $"{who} names no entry point.", node: i);
                    else if (!HasEntry(n.linkEntry) && !linkedAssets.Exists(a => a != null && a.HasEntry(n.linkEntry)))
                        Add(DialogueProblemKind.EntryNotInAsset, false,
                            $"{who} links to '{n.linkEntry}', which neither this dialogue nor its linked assets have.",
                            node: i, subject: n.linkEntry);
                }
                if (!reachable.Contains(n.id))
                    Add(DialogueProblemKind.Unreachable, false, $"{who} cannot be reached from an entry point; it is not cooked.", node: i);
            }
            return list;
        }

        // ---- cooking ---------------------------------------------------------------

        static uint FloatBits(float f) => *(uint*)&f;

        static uint Bits(DialogueVariableType type, float value) =>
            type == DialogueVariableType.Float ? FloatBits(value)
            : type == DialogueVariableType.Bool ? (value != 0 ? 1u : 0u)
            : unchecked((uint)(int)value);

        public byte[] Cook()
        {
            EnsureIds();
            cooked = null;
            foreach (var p in Problems())
                if (p.error)
                {
                    _cookError = p.message;
                    throw new InvalidOperationException($"{name}: {p.message}");
                }

            var reachable = Reachable();
            var order = nodes.FindAll(n => reachable.Contains(n.id));
            order.Sort((a, b) => a.id.CompareTo(b.id));
            if (order.Count == 0)
            {
                _cookError = "No node can be reached from an entry point.";
                throw new InvalidOperationException($"{name}: {_cookError}");
            }
            var index = new Dictionary<uint, uint>();
            for (int i = 0; i < order.Count; i++) index[order[i].id] = (uint)i;

            var nodeDefs = new AgesDialogNodeDef[order.Count];
            var links = new List<uint>();
            var requirements = new List<AgesDialogRequirementDef>();
            var effects = new List<AgesDialogEffectDef>();
            var choices = new List<AgesDialogChoiceDef>();

            for (int i = 0; i < order.Count; i++)
            {
                var n = order[i];
                var def = new AgesDialogNodeDef
                {
                    id = n.id,
                    kind = n.kind == 0 ? (int)DialogueNodeKind.Line : (int)n.kind, // as the field default
                    flags = n.ignoreRequirementsOnAdvance ? AgesDialogH.AGES_DIALOG_NODE_IGNORE_REQUIREMENTS_ON_ADVANCE : 0u,
                    branch_order = (int)n.branchOrder,
                    speaker_id = NameIdOrZero(n.speaker),
                    text_id = TextId(n.text, n.textKey),
                    task_kind = n.task != null ? NameIdOrZero(n.task.name) : 0,
                    link_entry_id = n.kind == DialogueNodeKind.Link ? NameIdOrZero(n.linkEntry) : 0,
                    user_data = unchecked((uint)n.userData),
                    link_begin = (uint)links.Count,
                    requirement_begin = (uint)requirements.Count,
                    effect_begin = (uint)effects.Count,
                    choice_begin = (uint)choices.Count,
                };
                foreach (uint link in n.links) links.Add(index[link]);
                foreach (var r in n.requirements)
                {
                    int v = VariableIndex(r.variable);
                    requirements.Add(new AgesDialogRequirementDef
                    {
                        var = (uint)v,
                        op = (int)r.op == 0 ? (int)DialogueCompare.Equal : (int)r.op,
                        constant_bits = Bits(variables[v].type, r.value),
                        // A list element added in the inspector starts at 0.
                        on_fail = r.onFail == 0 ? AgesDialogH.AGES_DIALOG_REQ_FAILED_VISIBLE : (int)r.onFail,
                    });
                }
                for (int k = 0; k < n.effects.Count; k++)
                {
                    var f = n.effects[k];
                    var kind = f.kind == 0 ? DialogueEffectKind.Set : f.kind;
                    var effect = new AgesDialogEffectDef { kind = (int)kind };
                    if (kind == DialogueEffectKind.Task)
                    {
                        // The runner finds the task again by this position in the node.
                        effect.target = (uint)k;
                        effect.bits = unchecked((uint)f.data);
                    }
                    else
                    {
                        int v = VariableIndex(f.variable);
                        effect.target = (uint)v;
                        effect.bits = Bits(variables[v].type, f.value);
                    }
                    effects.Add(effect);
                }
                foreach (var c in n.choices)
                    choices.Add(new AgesDialogChoiceDef
                    {
                        text_id = TextId(c.text, c.textKey),
                        tag_id = NameIdOrZero(c.tag),
                        repeat_var = string.IsNullOrEmpty(c.repeatVariable)
                            ? AgesDialogH.AGES_DIALOG_NONE : (uint)VariableIndex(c.repeatVariable),
                        user_data = unchecked((uint)c.userData),
                    });
                def.link_count = (uint)links.Count - def.link_begin;
                def.requirement_count = (uint)requirements.Count - def.requirement_begin;
                def.effect_count = (uint)effects.Count - def.effect_begin;
                def.choice_count = (uint)choices.Count - def.choice_begin;
                nodeDefs[i] = def;
            }

            var entryDefs = new AgesDialogEntryDef[entries.Count];
            for (int i = 0; i < entries.Count; i++)
            {
                var e = entries[i];
                entryDefs[i] = new AgesDialogEntryDef
                {
                    entry_id = AgesCore.NameId(e.name),
                    identifier_id = NameIdOrZero(e.identifier),
                    link_begin = (uint)links.Count,
                    link_count = (uint)e.links.Count,
                };
                foreach (uint link in e.links) links.Add(index[link]);
            }

            var varDefs = new AgesDialogVarDef[variables.Count];
            for (int i = 0; i < variables.Count; i++)
                varDefs[i] = new AgesDialogVarDef
                {
                    name_id = AgesCore.NameId(variables[i].name),
                    type = variables[i].type == DialogueVariableType.Float
                        ? AgesDialogH.AGES_DIALOG_TYPE_F32 : AgesDialogH.AGES_DIALOG_TYPE_I32,
                    default_bits = Bits(variables[i].type, variables[i].value),
                };

            var header = new AgesDialogAssetHeader
            {
                magic = AgesDialogH.AGES_DIALOG_ASSET_MAGIC,
                version = AgesDialogH.AGES_DIALOG_ASSET_VERSION,
                header_size = (uint)sizeof(AgesDialogAssetHeader),
                node_count = (uint)nodeDefs.Length,
                link_count = (uint)links.Count,
                requirement_count = (uint)requirements.Count,
                effect_count = (uint)effects.Count,
                choice_count = (uint)choices.Count,
                var_count = (uint)varDefs.Length,
                entry_count = (uint)entryDefs.Length,
            };
            header.total_size = (uint)(sizeof(AgesDialogAssetHeader)
                + nodeDefs.Length * sizeof(AgesDialogNodeDef) + links.Count * sizeof(uint)
                + requirements.Count * sizeof(AgesDialogRequirementDef) + effects.Count * sizeof(AgesDialogEffectDef)
                + choices.Count * sizeof(AgesDialogChoiceDef) + varDefs.Length * sizeof(AgesDialogVarDef)
                + entryDefs.Length * sizeof(AgesDialogEntryDef));

            var blob = new byte[header.total_size];
            int at = 0;
            void Append<T>(T[] items) where T : unmanaged
            {
                if (items.Length == 0) return;
                fixed (byte* dst = &blob[at])
                fixed (T* src = items)
                    UnsafeUtility.MemCpy(dst, src, items.Length * sizeof(T));
                at += items.Length * sizeof(T);
            }
            Append(new[] { header });
            Append(nodeDefs);
            Append(links.ToArray());
            Append(requirements.ToArray());
            Append(effects.ToArray());
            Append(choices.ToArray());
            Append(varDefs);
            Append(entryDefs);

            cooked = blob;
            _cookError = null;
            return blob;
        }

        /// <summary>Adds the text of every line and choice under the keys the library reports.</summary>
        public void CollectText(Dictionary<uint, string> text, Dictionary<uint, string> names)
        {
            foreach (var n in nodes)
            {
                if (!string.IsNullOrEmpty(n.speaker)) names[AgesCore.NameId(n.speaker)] = n.speaker;
                uint key = TextId(n.text, n.textKey);
                if (key != 0) text[key] = n.text;
                foreach (var c in n.choices)
                {
                    key = TextId(c.text, c.textKey);
                    if (key != 0) text[key] = c.text;
                    if (!string.IsNullOrEmpty(c.tag)) names[AgesCore.NameId(c.tag)] = c.tag;
                }
            }
        }

#if UNITY_EDITOR
        void OnValidate()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (!string.IsNullOrEmpty(path))
            {
                string hex = UnityEditor.AssetDatabase.AssetPathToGUID(path);
                if (hex.Length == 32)
                    id = (Convert.ToUInt64(hex.Substring(0, 16), 16) ^ Convert.ToUInt64(hex.Substring(16), 16)) | 1UL;
            }
            // The inspector shows the problems; a half-authored asset is normal, so no log.
            try { Cook(); }
            catch (InvalidOperationException) { cooked = null; }
        }
#endif
    }
}
