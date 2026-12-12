// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// The approval demo's scene: two dialogue assets, a gate with a guard and a
// traveller, and an overlay that shows the graph, the line, the choices and the
// library's state. Everything shown is read from the running conversation.
using System.Collections.Generic;
using Ages;
using Ages.Dialog;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;
using UnityEngine.UI;

namespace Ages.Dialog.Demo
{
    /// <summary>Raises the gate; the conversation waits until the demo says it is up.</summary>
    public sealed class OpenGateTask : DialogueTask
    {
        public DialogueTaskContext pending;
        public override void Execute(DialogueTaskContext context) => pending = context;
    }

    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // editor-only batch state
    sealed class DialogDemoScene
    {
        public const int Width = 1920, Height = 1080;
        const ulong GateId = 0x41676573476174ffUL, GossipId = 0x41676573476f73ffUL;

        public DialogueAsset gate, gossip;
        public OpenGateTask openGate;
        public DialogueRunner runner;
        public Camera camera;
        public DialogueEndReason? ended;
        public float highlightAt = -100, swapAt = -100;
        public int highlight = -1, swaps;
        public float gateOpen;

        readonly List<Object> _owned = new List<Object>();
        Transform _guard, _traveller, _bars, _marker;
        readonly List<GameObject> _apples = new List<GameObject>(), _coins = new List<GameObject>();
        string _speaking = "guard";
        float _lineAt;

        // overlay
        sealed class Box { public Image frame, fill; public Text label; }
        readonly Dictionary<(ulong, uint), Box> _boxes = new Dictionary<(ulong, uint), Box>();
        readonly HashSet<(ulong, uint)> _visited = new HashSet<(ulong, uint)>();
        Font _font;
        RectTransform _root;
        Text _speaker, _line, _state, _gold, _appleText, _log, _banner, _bannerSub;
        Image _bannerBack;
        readonly List<(Image back, Text text, Text note)> _rows = new List<(Image, Text, Text)>();
        int _logSeen;
        readonly List<string> _logLines = new List<string>();
        float _now;

        // ---- conversation ----------------------------------------------------

        DialogueAsset NewAsset(string name, ulong id)
        {
            var a = ScriptableObject.CreateInstance<DialogueAsset>();
            a.name = name;
            a.Id = id;
            _owned.Add(a);
            return a;
        }

        static DialogueAsset.Node Node(DialogueAsset a, DialogueNodeKind kind, string text, string choice = null)
        {
            var n = a.AddNode(kind);
            n.speaker = "guard";
            n.text = text;
            n.branchOrder = DialogueBranchOrder.First;
            if (choice != null) n.choices.Add(new DialogueAsset.Choice { text = choice });
            return n;
        }

        static DialogueAsset.Requirement AtLeast(string variable, int value, DialogueFailMode fail) =>
            new DialogueAsset.Requirement { variable = variable, op = DialogueCompare.GreaterOrEqual, value = value, onFail = fail };

        static DialogueAsset.Effect Add(string variable, int value) =>
            new DialogueAsset.Effect { kind = DialogueEffectKind.Add, variable = variable, value = value };

        // Node ids follow creation order; the graph panel below relies on them.
        public void BuildAssets()
        {
            openGate = ScriptableObject.CreateInstance<OpenGateTask>();
            openGate.name = "Open gate";
            _owned.Add(openGate);

            gossip = NewAsset("Road gossip", GossipId);
            var news = Node(gossip, DialogueNodeKind.Line,
                "Wolves by the old mill, since you ask. Keep to the high road after dark.", "Any news from the road?");
            var rumours = new DialogueAsset.Entry { name = "rumours" };
            rumours.links.Add(news.id);
            gossip.entries.Add(rumours);
            gossip.Invalidate();

            gate = NewAsset("At the gate", GateId);
            gate.variables.Add(new DialogueAsset.Variable { name = "gold", type = DialogueVariableType.Int, value = 4 });
            gate.variables.Add(new DialogueAsset.Variable { name = "apples", type = DialogueVariableType.Int, value = 3 });
            gate.linkedAssets.Add(gossip);
            var halt = Node(gate, DialogueNodeKind.Line, "Halt. The gate is shut at dusk. What brings you here?"); // 1
            var link = Node(gate, DialogueNodeKind.Link, "");                                                       // 2
            link.linkEntry = "rumours";
            var menu = Node(gate, DialogueNodeKind.Line, "Enough chatter. Anything else?");                          // 3
            var trade = Node(gate, DialogueNodeKind.Line, "Market, is it? The night toll is ten gold.",             // 4
                             "I have apples for the market.");
            var sell = Node(gate, DialogueNodeKind.Line, "Hm. Crisp. Three gold for that one.",                     // 5
                            "Sell the guard an apple. (+3 gold)");
            sell.requirements.Add(AtLeast("apples", 1, DialogueFailMode.Hide));
            sell.effects.Add(Add("gold", 3));
            sell.effects.Add(Add("apples", -1));
            var pay = Node(gate, DialogueNodeKind.Pass, "", "Here are ten gold. Open the gate.");                   // 6
            pay.requirements.Add(AtLeast("gold", 10, DialogueFailMode.ShowUnavailable));
            pay.effects.Add(Add("gold", -10));
            var open = Node(gate, DialogueNodeKind.Action, "");                                                      // 7
            open.task = openGate;
            var thanks = Node(gate, DialogueNodeKind.Line, "There. Through you go, and mind the cart ruts.");        // 8
            var leave = Node(gate, DialogueNodeKind.Line, "Safe travels, then.", "Never mind. I'll camp outside.");  // 9

            halt.links.AddRange(new[] { link.id, trade.id, leave.id });
            link.links.Add(menu.id);
            menu.links.AddRange(new[] { trade.id, leave.id });
            trade.links.AddRange(new[] { pay.id, sell.id, leave.id });
            sell.links.AddRange(new[] { pay.id, sell.id, leave.id });
            pay.links.Add(open.id);
            open.links.Add(thanks.id);
            var start = new DialogueAsset.Entry { name = "start" };
            start.links.Add(halt.id);
            gate.entries.Add(start);
            gate.Invalidate();
        }

        // ---- scene -------------------------------------------------------------

        Material Mat(Color color, float smoothness = 0.15f)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", color);
            m.SetFloat("_Smoothness", smoothness);
            _owned.Add(m);
            return m;
        }

        static GameObject Prim(PrimitiveType type, Transform parent, Vector3 position, Vector3 scale, Material mat)
        {
            var go = GameObject.CreatePrimitive(type);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = position;
            go.transform.localScale = scale;
            go.GetComponent<Renderer>().sharedMaterial = mat;
            return go;
        }

        Transform Person(string id, string display, Color color, Vector3 position)
        {
            var go = new GameObject(display);
            go.transform.position = position;
            var participant = go.AddComponent<DialogueParticipant>();
            participant.participantId = id;
            participant.displayName = display;
            participant.LineSpoken += (_, __) => { _speaking = id; _lineAt = _now; };
            Prim(PrimitiveType.Capsule, go.transform, new Vector3(0, 0.75f, 0), new Vector3(0.7f, 0.75f, 0.7f), Mat(color));
            Prim(PrimitiveType.Sphere, go.transform, new Vector3(0, 1.75f, 0), Vector3.one * 0.5f, Mat(new Color(0.8f, 0.6f, 0.45f)));
            return go.transform;
        }

        public void BuildScene()
        {
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.32f, 0.35f, 0.45f);
            RenderSettings.skybox = null;

            var sun = new GameObject("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.color = new Color(1f, 0.86f, 0.66f);
            sun.intensity = 1.6f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(38f, -35f, 0f);

            var root = new GameObject("Gate").transform;
            var grass = Mat(new Color(0.22f, 0.32f, 0.16f));
            var road = Mat(new Color(0.42f, 0.33f, 0.23f));
            var stone = Mat(new Color(0.52f, 0.5f, 0.47f));
            var iron = Mat(new Color(0.12f, 0.12f, 0.13f), 0.45f);
            var wood = Mat(new Color(0.36f, 0.22f, 0.11f));
            Prim(PrimitiveType.Cube, root, new Vector3(0, -0.5f, 4), new Vector3(60, 1, 40), grass);
            Prim(PrimitiveType.Cube, root, new Vector3(0, 0.005f, 3), new Vector3(2.4f, 0.01f, 26), road);
            foreach (float side in new[] { -1f, 1f })
            {
                Prim(PrimitiveType.Cube, root, new Vector3(side * 1.65f, 1.7f, 2), new Vector3(0.8f, 3.4f, 1f), stone);
                Prim(PrimitiveType.Cube, root, new Vector3(side * 7f, 1.2f, 2.1f), new Vector3(10f, 2.4f, 0.6f), stone);
                for (int i = 0; i < 6; i++)
                    Prim(PrimitiveType.Cube, root, new Vector3(side * (2.6f + i * 1.6f), 2.6f, 2.1f), new Vector3(0.7f, 0.4f, 0.6f), stone);
            }
            Prim(PrimitiveType.Cube, root, new Vector3(0, 3.65f, 2), new Vector3(4.1f, 0.5f, 1f), stone);
            _bars = new GameObject("Portcullis").transform;
            _bars.SetParent(root, false);
            for (int i = 0; i < 6; i++)
                Prim(PrimitiveType.Cube, _bars, new Vector3(-1.05f + i * 0.42f, 1.7f, 2), new Vector3(0.09f, 3.4f, 0.09f), iron);
            for (int i = 0; i < 4; i++)
                Prim(PrimitiveType.Cube, _bars, new Vector3(0, 0.4f + i * 0.85f, 2), new Vector3(2.5f, 0.09f, 0.09f), iron);

            _guard = Person("guard", "Guard", new Color(0.55f, 0.12f, 0.1f), new Vector3(1.85f, 0, 0.6f));
            Prim(PrimitiveType.Cylinder, _guard, new Vector3(0, 2.02f, 0), new Vector3(0.56f, 0.09f, 0.56f), iron);
            Prim(PrimitiveType.Cylinder, _guard, new Vector3(0.52f, 1.25f, 0), new Vector3(0.07f, 1.25f, 0.07f), wood);
            Prim(PrimitiveType.Cube, _guard, new Vector3(0.52f, 2.6f, 0), new Vector3(0.14f, 0.3f, 0.05f), iron);

            _traveller = Person("traveller", "Traveller", new Color(0.12f, 0.3f, 0.5f), new Vector3(-1.2f, 0, 0));
            Prim(PrimitiveType.Cylinder, _traveller, new Vector3(0, 1.99f, 0), new Vector3(0.75f, 0.03f, 0.75f), wood);
            Prim(PrimitiveType.Cube, _traveller, new Vector3(-0.55f, 0.55f, -0.15f), new Vector3(0.55f, 0.3f, 0.45f), wood);
            var red = Mat(new Color(0.75f, 0.1f, 0.06f), 0.5f);
            for (int i = 0; i < 3; i++)
                _apples.Add(Prim(PrimitiveType.Sphere, _traveller, new Vector3(-0.7f + i * 0.16f, 0.78f, -0.15f), Vector3.one * 0.18f, red));
            var gold = Mat(new Color(0.95f, 0.72f, 0.15f), 0.6f);
            var purse = new GameObject("Purse").transform;
            purse.SetParent(root, false);
            for (int i = 0; i < 16; i++)
                _coins.Add(Prim(PrimitiveType.Cylinder, purse,
                    new Vector3(-2.55f + (i / 8) * 0.3f, 0.04f + (i % 8) * 0.07f, -0.7f), new Vector3(0.24f, 0.025f, 0.24f), gold));

            _marker = Prim(PrimitiveType.Cube, root, Vector3.zero, Vector3.one * 0.22f, Mat(new Color(1f, 0.8f, 0.2f), 0.6f)).transform;

            camera = new GameObject("Camera").AddComponent<Camera>();
            camera.transform.position = new Vector3(-0.55f, 4.3f, -12.5f);
            camera.transform.LookAt(new Vector3(-0.55f, 0.35f, 0.5f));
            camera.fieldOfView = 34f;
            camera.nearClipPlane = 0.3f;
            camera.farClipPlane = 80f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(0.2f, 0.27f, 0.42f);
            var data = camera.GetUniversalAdditionalCameraData();
            data.antialiasing = AntialiasingMode.SubpixelMorphologicalAntiAliasing;
            data.antialiasingQuality = AntialiasingQuality.High;
            data.renderShadows = true;
            data.renderPostProcessing = true;

            var runnerObject = new GameObject("Gate conversation");
            runner = runnerObject.AddComponent<DialogueRunner>();
            runner.asset = gate;
            runner.Ended += r => ended = r;
            BuildOverlay();
        }

        // ---- overlay -------------------------------------------------------------

        static readonly Color Panel = new Color(0.05f, 0.06f, 0.09f, 0.9f), Dim = new Color(0.55f, 0.6f, 0.68f),
                              Gold = new Color(1f, 0.82f, 0.35f), Edge = new Color(0.45f, 0.5f, 0.6f),
                              Linked = new Color(0.45f, 0.75f, 1f);

        RectTransform Rect(Transform parent, float x, float y, float w, float h)
        {
            var go = new GameObject("ui", typeof(RectTransform));
            var r = (RectTransform)go.transform;
            r.SetParent(parent, false);
            r.anchorMin = r.anchorMax = r.pivot = new Vector2(0, 1);
            r.anchoredPosition = new Vector2(x, -y);
            r.sizeDelta = new Vector2(w, h);
            return r;
        }

        Image Fill(Transform parent, float x, float y, float w, float h, Color color)
        {
            var image = Rect(parent, x, y, w, h).gameObject.AddComponent<Image>();
            image.color = color;
            return image;
        }

        Text Label(Transform parent, float x, float y, float w, float h, string text, int size, Color color,
                   TextAnchor anchor = TextAnchor.UpperLeft, bool bold = false)
        {
            var t = Rect(parent, x, y, w, h).gameObject.AddComponent<Text>();
            t.font = _font;
            t.text = text;
            t.fontSize = size;
            t.color = color;
            t.alignment = anchor;
            t.fontStyle = bold ? FontStyle.Bold : FontStyle.Normal;
            t.horizontalOverflow = HorizontalWrapMode.Wrap;
            t.verticalOverflow = VerticalWrapMode.Overflow;
            return t;
        }

        void Stroke(Transform parent, Color color, params Vector2[] points)
        {
            for (int i = 0; i + 1 < points.Length; i++)
            {
                Vector2 a = points[i], d = points[i + 1] - a;
                var r = Fill(parent, 0, 0, d.magnitude, 3, color).rectTransform;
                r.pivot = new Vector2(0, 0.5f);
                r.anchoredPosition = new Vector2(a.x, -a.y);
                r.localRotation = Quaternion.Euler(0, 0, -Mathf.Atan2(d.y, d.x) * Mathf.Rad2Deg);
            }
            var tip = Fill(parent, 0, 0, 10, 10, color).rectTransform;
            tip.pivot = new Vector2(0.5f, 0.5f);
            tip.anchoredPosition = new Vector2(points[points.Length - 1].x, -points[points.Length - 1].y);
            tip.localRotation = Quaternion.Euler(0, 0, 45);
        }

        void GraphNode(Transform parent, ulong asset, uint id, float x, float y, string text)
        {
            var box = new Box { frame = Fill(parent, x - 3, y - 3, 168, 60, Edge) };
            box.fill = Fill(parent, x, y, 162, 54, Panel);
            box.label = Label(parent, x + 4, y + 2, 154, 50, text, 17, Color.white, TextAnchor.MiddleCenter);
            _boxes[(asset, id)] = box;
        }

        void BuildOverlay()
        {
            _font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            var canvas = new GameObject("Overlay", typeof(Canvas)).GetComponent<Canvas>();
            canvas.renderMode = RenderMode.ScreenSpaceCamera;
            canvas.worldCamera = camera;
            canvas.planeDistance = 1f;
            _root = (RectTransform)canvas.transform;

            // graph
            var g = Fill(_root, 20, 20, 560, 760, Panel).rectTransform;
            Label(g, 18, 12, 520, 30, "Asset: At the gate", 22, Gold, bold: true);
            Fill(g, 12, 626, 536, 122, new Color(0.1f, 0.18f, 0.28f, 0.9f));
            Label(g, 220, 636, 320, 30, "Asset: Road gossip", 22, Linked, bold: true);
            Label(g, 220, 668, 320, 70, "A second dialogue asset, entered\nthrough a link node and returned from.", 16, Dim);
            Vector2 V(float x, float y) => new Vector2(x, y);
            Stroke(g, Edge, V(230, 104), V(110, 156));                                  // halt > link
            Stroke(g, Edge, V(281, 104), V(281, 186));                                  // halt > trade
            Stroke(g, Edge, V(340, 104), V(465, 156));                                  // halt > leave
            Stroke(g, Edge, V(100, 210), V(100, 256));                                  // link > menu
            Stroke(g, Edge, V(181, 270), V(220, 232));                                  // menu > trade
            Stroke(g, Edge, V(181, 283), V(430, 210));                                  // menu > leave
            Stroke(g, Edge, V(362, 213), V(440, 213), V(476, 210));                     // trade > leave
            Stroke(g, Edge, V(262, 240), V(262, 336));                                  // trade > pay
            Stroke(g, Edge, V(340, 240), V(450, 336));                                  // trade > sell
            Stroke(g, Edge, V(388, 366), V(366, 366));                                  // sell > pay
            Stroke(g, Edge, V(440, 394), V(440, 420), V(500, 420), V(500, 396));        // sell > sell
            Stroke(g, Edge, V(484, 336), V(530, 300), V(530, 213), V(556 - 6, 190));    // sell > leave
            Stroke(g, Edge, V(281, 390), V(281, 436));                                  // pay > open
            Stroke(g, Edge, V(281, 494), V(281, 536));                                  // open > thanks
            Stroke(g, Linked, V(19, 183), V(8, 183), V(8, 668), V(22, 668));            // link > gossip asset
            Stroke(g, Linked, V(160, 626), V(160, 272));                                // return

            GraphNode(g, GateId, 1, 200, 50, "Line\n\"Halt...\"");
            GraphNode(g, GateId, 2, 19, 156, "Link\n> rumours");
            GraphNode(g, GateId, 3, 19, 256, "Line\n\"Anything else?\"");
            GraphNode(g, GateId, 4, 200, 186, "Line\ntoll: 10 gold");
            GraphNode(g, GateId, 9, 384, 156, "Line\ngoodbye");
            GraphNode(g, GateId, 6, 200, 336, "Pay\nneeds gold >= 10");
            GraphNode(g, GateId, 5, 384, 336, "Sell apple\n+3 gold");
            GraphNode(g, GateId, 7, 200, 436, "Action\nopen gate (task)");
            GraphNode(g, GateId, 8, 200, 536, "Line\n\"Through you go\"");
            GraphNode(g, GossipId, 1, 25, 645, "Line\nwolves rumour");

            // line and choices
            var d = Fill(_root, 600, 716, 900, 344, Panel).rectTransform;
            _speaker = Label(d, 26, 14, 400, 32, "", 26, Gold, bold: true);
            _line = Label(d, 26, 50, 848, 66, "", 26, Color.white);
            for (int i = 0; i < 4; i++)
            {
                var back = Fill(d, 26, 124 + i * 52, 848, 46, Panel);
                var text = Label(back.transform, 18, 0, 620, 46, "", 23, Color.white, TextAnchor.MiddleLeft);
                var note = Label(back.transform, 560, 0, 270, 46, "", 19, Dim, TextAnchor.MiddleRight);
                _rows.Add((back, text, note));
            }

            // state
            var s = Fill(_root, 1520, 20, 380, 1040, Panel).rectTransform;
            Label(s, 18, 12, 340, 30, "Native library: ages_dialog", 22, Gold, bold: true);
            _state = Label(s, 18, 52, 346, 120, "", 21, Color.white);
            Label(s, 18, 188, 200, 28, "Variables", 19, Dim);
            _gold = Label(s, 18, 218, 170, 50, "", 36, Gold, bold: true);
            _appleText = Label(s, 196, 218, 170, 50, "", 36, new Color(1f, 0.45f, 0.35f), bold: true);
            Label(s, 18, 296, 340, 28, "Commands from the library", 19, Dim);
            _log = Label(s, 18, 328, 350, 700, "", 18, new Color(0.75f, 0.9f, 0.8f));

            _bannerBack = Fill(_root, 640, 30, 820, 112, new Color(0.1f, 0.42f, 0.24f, 0.95f));
            _banner = Label(_bannerBack.transform, 0, 10, 820, 50, "", 34, Color.white, TextAnchor.MiddleCenter, true);
            _bannerSub = Label(_bannerBack.transform, 0, 62, 820, 36, "", 22, Color.white, TextAnchor.MiddleCenter);
        }

        public void ShowBanner(string title, string sub)
        {
            swapAt = _now;
            _banner.text = title;
            _bannerSub.text = sub;
        }

        /// <summary>Moves the scene and redraws the overlay for time t (seconds).</summary>
        public void Tick(float t)
        {
            _now = t;
            float walkIn = Mathf.SmoothStep(0, 1, t / 1.8f);
            Vector3 stand = new Vector3(-1.2f, 0, 0);
            Vector3 position = Vector3.Lerp(new Vector3(-3.4f, 0, -0.4f), stand, walkIn);
            if (t > 33.2f)
            {
                position = Vector3.Lerp(stand, new Vector3(0, 0, 0.6f), Mathf.SmoothStep(0, 1, (t - 33.2f) / 1.2f));
                if (t > 34.4f) position = Vector3.Lerp(position, new Vector3(0, 0, 7f), Mathf.Clamp01((t - 34.4f) / 3.2f));
            }
            if (t < 1.8f || (t > 33.2f && t < 37.6f)) position.y = Mathf.Abs(Mathf.Sin(t * 9f)) * 0.07f;
            _traveller.position = position;
            _bars.localPosition = new Vector3(0, gateOpen * 2.7f, 0);

            bool picking = highlight >= 0 && t >= highlightAt;
            var speaker = picking || _speaking != "guard" ? _traveller : _guard;
            _marker.position = speaker.position + new Vector3(0, 2.95f + Mathf.Sin(t * 4f) * 0.08f, 0);
            _marker.rotation = Quaternion.Euler(45, t * 120f, 45);
            _marker.gameObject.SetActive(runner.IsRunning);

            int apples = runner.GetInt("apples"), gold = runner.GetInt("gold");
            for (int i = 0; i < _apples.Count; i++) _apples[i].SetActive(i < apples);
            for (int i = 0; i < _coins.Count; i++) _coins[i].SetActive(i < gold);
            _gold.text = $"gold {gold}";
            _appleText.text = $"apples {apples}";

            DrawGraph();
            DrawDialogue();
            DrawState();

            float age = t - swapAt;
            _bannerBack.gameObject.SetActive(age >= 0 && age < 3.2f);
        }

        void DrawGraph()
        {
            DialogueWorld.TryGetInfo(runner.Instance, out var info);
            for (; _logSeen < DialogueWorld.Log.Count; _logSeen++)
            {
                var c = DialogueWorld.Log[_logSeen].command;
                if (c.inst.id != runner.Instance.id) continue;
                if (c.kind == AgesDialogH.AGES_DIALOG_CMD_NODE_ENTER) _visited.Add((c.asset_id, c.node_id));
                _logLines.Add(c.kind == AgesDialogH.AGES_DIALOG_CMD_NODE_ENTER ? $"NODE_ENTER  node {c.node_id}" + (c.asset_id == GossipId ? "  (gossip)" : "")
                    : c.kind == AgesDialogH.AGES_DIALOG_CMD_EXEC ? $"EXEC  task on node {c.node_id}"
                    : c.kind == AgesDialogH.AGES_DIALOG_CMD_EFFECT ? "EFFECT"
                    : c.kind == AgesDialogH.AGES_DIALOG_CMD_LINE ? "LINE"
                    : c.kind == AgesDialogH.AGES_DIALOG_CMD_CHOICES ? "CHOICES"
                    : $"ENDED  {(DialogueEndReason)c.end_reason}");
            }
            bool running = runner.IsRunning;
            foreach (var pair in _boxes)
            {
                bool current = running && pair.Key == (info.node_asset_id, info.node_id);
                bool seen = _visited.Contains(pair.Key);
                pair.Value.frame.color = current ? Gold : seen ? new Color(0.35f, 0.75f, 0.5f) : Edge;
                pair.Value.fill.color = current ? new Color(0.42f, 0.3f, 0.04f, 1) : seen ? new Color(0.09f, 0.22f, 0.16f, 1) : new Color(0.1f, 0.11f, 0.15f, 1);
            }
        }

        void DrawDialogue()
        {
            var status = runner.Status;
            var line = runner.CurrentLine;
            _speaker.text = status == DialogueStatus.WaitingForTask ? "(host task running)"
                : status == DialogueStatus.Ended ? "(conversation over)" : line.speaker;
            string text = status == DialogueStatus.WaitingForTask ? "The gate is being raised. The conversation waits."
                : status == DialogueStatus.Ended ? "" : line.text ?? "";
            int shown = status == DialogueStatus.WaitingForChoice ? Mathf.Clamp((int)((_now - _lineAt) * 55f), 0, text.Length) : text.Length;
            _line.text = text.Substring(0, shown) + "<color=#00000000>" + text.Substring(shown) + "</color>";

            var options = runner.Options;
            for (int i = 0; i < _rows.Count; i++)
            {
                var (back, label, note) = _rows[i];
                bool on = status == DialogueStatus.WaitingForChoice && i < options.Count;
                back.gameObject.SetActive(on);
                if (!on) continue;
                var option = options[i];
                bool picked = i == highlight && _now >= highlightAt;
                label.text = option.isContinue ? "Continue" : option.text;
                label.color = option.available ? Color.white : new Color(0.45f, 0.45f, 0.5f);
                var need = option.available ? null : gate.FindNode(option.nodeId);
                note.text = option.available ? "" : need != null && need.requirements.Count > 0
                    ? $"needs {need.requirements[0].variable} >= {need.requirements[0].value}" : "unavailable";
                note.color = new Color(1f, 0.45f, 0.4f);
                back.color = picked ? new Color(0.55f, 0.4f, 0.05f, 1)
                    : option.available ? new Color(0.17f, 0.2f, 0.28f, 1) : new Color(0.11f, 0.11f, 0.13f, 1);
            }
        }

        void DrawState()
        {
            DialogueWorld.TryGetInfo(runner.Instance, out var info);
            var handle = SystemHandle.Find(DialogueWorld.Name);
            _state.text = $"status: {runner.Status}\nnode {info.node_id}   linked depth {info.scope_depth}\n" +
                          $"checkpoints {info.checkpoint_count}\nlibrary generation {handle?.Generation}";
            int first = Mathf.Max(0, _logLines.Count - 26);
            _log.text = string.Join("\n", _logLines.GetRange(first, _logLines.Count - first));
        }

        public void Dispose()
        {
            if (runner != null) runner.Release();
            foreach (var o in _owned)
                if (o != null) Object.DestroyImmediate(o);
        }
    }
}
