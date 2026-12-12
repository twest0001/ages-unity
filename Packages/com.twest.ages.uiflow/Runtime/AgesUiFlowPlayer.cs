// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.UiFlow
{
    /// <summary>One entry of the action bar.</summary>
    public struct UiBarEntry
    {
        public ulong Binding;
        public uint ActionId, GlyphId, Flags;
        public string DisplayName;
        public Sprite Glyph;
        public float HoldProgress;
    }

    /// <summary>
    /// One user's UI flow: owns the native player, shows its screens in a UIDocument
    /// and runs the event pump at the start of the frame.
    /// </summary>
    [DefaultExecutionOrder(-500)]
    [AddComponentMenu("AGES/UI Flow/Player")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowComponent.png")]
    public unsafe class AgesUiFlowPlayer : MonoBehaviour
    {
        [Tooltip("UI Toolkit document whose root holds the layers and screens.")]
        public UIDocument document;
        [Tooltip("Action set that lists the actions screens can bind and their keys.")]
        public UiActionSet actions;
        [Tooltip("Glyph set that supplies the button images for the action bar.")]
        public UiGlyphSet glyphs;
        [Tooltip("Layer setup that defines the layers screens are pushed onto.")]
        public UiLayerSetup layerSetup;
        [Tooltip("Action bound by every screen that handles back.")]
        public string backAction = "Back";
        [Tooltip("Input mode used when no screen sets its own: menu, game, or all.")]
        public UiInputMode defaultInputMode = UiInputMode.Game;
        [Tooltip("Apply the input config to the cursor.")]
        public bool controlCursor = true;
        [Tooltip("Read keyboard, mouse, gamepad and touch from the Input System.")]
        public bool readDevices = true;

        /// <summary>True while the UI takes input: the game should ignore it.</summary>
        public bool GameInputBlocked { get; private set; }
        public UiInputType InputType { get; private set; }

        public event Action<UiInputType> InputTypeChanged;
        public event Action ActionBarChanged;

        class Layer
        {
            public AgesUiflowLayer Id;
            public VisualElement Root, Guard;
        }

        AgesUiflowPlayer m_Player;
        ulong m_Catalog;
        readonly Dictionary<string, Layer> m_Layers = new Dictionary<string, Layer>();
        readonly List<Layer> m_Ordered = new List<Layer>(); // back to front
        VisualElement m_Attached;
        readonly Dictionary<ulong, UiScreen> m_Screens = new Dictionary<ulong, UiScreen>();
        readonly Dictionary<ulong, Action> m_Bindings = new Dictionary<ulong, Action>();
        readonly AgesUiflowEvent[] m_Events = new AgesUiflowEvent[64];
        UiScreen m_Leaf;
        bool m_Pumping;
        UiInputDevices m_Devices;

        static int s_TickFrame = -1;

        static SystemHandle<AgesUiflowApi> H => UiFlowSystem.Handle;

        public bool IsReady => m_Player.id != 0 && H.IsAttached;

        static void* Ctx
        {
            get
            {
                H.Complete();
                return H.Context;
            }
        }

        void OnEnable()
        {
            if (document == null) document = GetComponent<UIDocument>();
            H.Open();
            m_Catalog = AgesCore.NameId("uiflow/" + (actions != null ? actions.name : "") + "/" + (glyphs != null ? glyphs.name : ""));
            UiFlowSystem.RegisterCatalog(m_Catalog, UiCatalog.Cook(actions, glyphs));

            var desc = new AgesUiflowPlayerDesc
            {
                size = (uint)Marshal.SizeOf<AgesUiflowPlayerDesc>(),
                version = AgesUiflowH.AGES_UIFLOW_PLAYER_DESC_VERSION,
                catalog_id = m_Catalog,
                default_config = new AgesUiflowInputConfig { mode = (int)defaultInputMode },
                back_action_id = UiKeys.Id(backAction),
                supported_inputs = 7u,
                initial_input = (int)UiInputType.KeyboardAndMouse,
            };
            AgesUiflowPlayer player;
            AgesCore.Check(H.Api.player_create(Ctx, &desc, &player), "player_create");
            m_Player = player;

            var setup = layerSetup != null ? layerSetup.layers : UiLayerSetup.Default();
            var ordered = new List<UiLayer>(setup);
            ordered.Sort((a, b) => a.z.CompareTo(b.z)); // later siblings draw in front
            foreach (var l in ordered) AddLayer(l);
            if (readDevices) m_Devices = new UiInputDevices(this);
        }

        void AddLayer(UiLayer l)
        {
            if (string.IsNullOrEmpty(l.name) || m_Layers.ContainsKey(l.name)) return;
            var desc = new AgesUiflowLayerDesc
            {
                size = (uint)Marshal.SizeOf<AgesUiflowLayerDesc>(),
                version = AgesUiflowH.AGES_UIFLOW_LAYER_DESC_VERSION,
                id = UiKeys.Id(l.name),
                z = l.z,
                kind = (int)l.kind,
                transition_duration = l.transitionDuration,
            };
            AgesUiflowLayer id;
            AgesCore.Check(H.Api.layer_create(Ctx, m_Player, &desc, &id), "layer_create");

            var root = new VisualElement { name = "uiflow-layer-" + l.name, pickingMode = PickingMode.Ignore };
            root.StretchToParentSize();
            var guard = new VisualElement { name = "uiflow-guard", pickingMode = PickingMode.Position };
            guard.StretchToParentSize();
            guard.style.display = DisplayStyle.None;
            root.Add(guard);
            var layer = new Layer { Id = id, Root = root, Guard = guard };
            m_Layers[l.name] = layer;
            m_Ordered.Add(layer);
        }

        // UIDocument enables after this component and makes a new root when it is
        // enabled again, so the layers follow whatever root it has now.
        void AttachLayers()
        {
            var root = document != null ? document.rootVisualElement : null;
            if (root == null || root == m_Attached) return;
            foreach (var layer in m_Ordered) root.Add(layer.Root);
            m_Attached = root;
        }

        void OnDisable()
        {
            m_Devices = null;
            if (m_Player.id != 0 && H.IsAttached) H.Api.player_destroy(Ctx, m_Player);
            m_Player = default;
            foreach (var l in m_Layers.Values) l.Root.RemoveFromHierarchy();
            m_Layers.Clear();
            m_Ordered.Clear();
            m_Attached = null;
            m_Screens.Clear();
            m_Bindings.Clear();
            m_Leaf = null;
            GameInputBlocked = false;
        }

        void Update()
        {
            if (!IsReady) return;
            AttachLayers();
            m_Devices?.Poll();
            // tick advances every player, so only the first one of a frame calls it.
            if (s_TickFrame != Time.frameCount)
            {
                s_TickFrame = Time.frameCount;
                H.Api.tick(Ctx, Time.captureFramerate > 0 ? 1f / Time.captureFramerate : Time.unscaledDeltaTime); // offline renders step a fixed frame time
            }
            Pump();
        }

        // ---- screens ---------------------------------------------------------

        /// <summary>Make a detached screen showing the asset's template.</summary>
        public UiScreen CreateScreen(UiScreenAsset asset)
        {
            var desc = asset.Desc();
            AgesUiflowScreen id;
            AgesCore.Check(H.Api.screen_create(Ctx, m_Player, &desc, &id), "screen_create");
            var root = new VisualElement { name = asset.name, pickingMode = PickingMode.Ignore };
            root.StretchToParentSize();
            if (asset.template != null) asset.template.CloneTree(root);
            root.style.display = DisplayStyle.None;
            // Back is routed by the library; UI Toolkit's own Cancel would fire it twice.
            root.RegisterCallback<NavigationCancelEvent>(e => e.StopPropagation(), TrickleDown.TrickleDown);
            var screen = new UiScreen { Id = id.id, Asset = asset, Root = root };
            m_Screens[id.id] = screen;
            return screen;
        }

        public UiScreen Push(string layer, UiScreenAsset asset)
        {
            var screen = CreateScreen(asset);
            Push(layer, screen);
            return screen;
        }

        public void Push(string layer, UiScreen screen)
        {
            var l = m_Layers[layer];
            l.Root.Insert(l.Root.childCount - 1, screen.Root); // below the guard
            Check(H.Api.layer_push(Ctx, l.Id, new AgesUiflowScreen { id = screen.Id }), "layer_push");
        }

        public void Remove(string layer, UiScreen screen) =>
            Check(H.Api.layer_remove(Ctx, m_Layers[layer].Id, new AgesUiflowScreen { id = screen.Id }), "layer_remove");

        /// <summary>Nest a screen (a tab, a panel) under another; its element goes into `into`.</summary>
        public void Attach(UiScreen parent, UiScreen child, VisualElement into = null)
        {
            (into ?? parent.Root).Add(child.Root);
            Check(H.Api.screen_attach(Ctx, new AgesUiflowScreen { id = parent.Id }, new AgesUiflowScreen { id = child.Id }), "screen_attach");
        }

        public void Activate(UiScreen screen) => Check(H.Api.screen_activate(Ctx, new AgesUiflowScreen { id = screen.Id }), "screen_activate");
        public void Deactivate(UiScreen screen) => Check(H.Api.screen_deactivate(Ctx, new AgesUiflowScreen { id = screen.Id }), "screen_deactivate");
        public void Back(UiScreen screen) => Check(H.Api.screen_back(Ctx, new AgesUiflowScreen { id = screen.Id }), "screen_back");

        public void DestroyScreen(UiScreen screen)
        {
            Check(H.Api.screen_destroy(Ctx, new AgesUiflowScreen { id = screen.Id }), "screen_destroy");
            Forget(screen);
        }

        void Forget(UiScreen screen)
        {
            foreach (var b in screen.Bindings) m_Bindings.Remove(b);
            screen.Root.RemoveFromHierarchy();
            m_Screens.Remove(screen.Id);
            if (m_Leaf == screen) m_Leaf = null;
        }

        // ---- actions ---------------------------------------------------------

        /// <summary>Run `handler` when the action's key reaches the screen (null = always).</summary>
        public ulong Bind(UiScreen screen, string action, Action handler, bool showInBar = true, bool hold = false,
            bool consume = true, UiInputMode mode = UiInputMode.Menu, int priority = 0)
        {
            uint flags = 0;
            if (consume) flags |= AgesUiflowH.AGES_UIFLOW_BIND_CONSUME;
            if (showInBar) flags |= AgesUiflowH.AGES_UIFLOW_BIND_SHOW_IN_BAR;
            if (hold) flags |= AgesUiflowH.AGES_UIFLOW_BIND_FORCE_HOLD;
            if (screen == null) flags |= AgesUiflowH.AGES_UIFLOW_BIND_PERSISTENT;
            var desc = new AgesUiflowBindingDesc
            {
                size = (uint)Marshal.SizeOf<AgesUiflowBindingDesc>(),
                version = AgesUiflowH.AGES_UIFLOW_BINDING_DESC_VERSION,
                screen = new AgesUiflowScreen { id = screen?.Id ?? 0 },
                action_id = UiKeys.Id(action),
                flags = flags,
                priority = priority,
                input_mode = (int)mode,
                key_event = AgesUiflowH.AGES_UIFLOW_KEY_PRESSED,
            };
            AgesUiflowBinding binding;
            AgesCore.Check(H.Api.binding_add(Ctx, m_Player, &desc, &binding), "binding_add");
            m_Bindings[binding.id] = handler;
            screen?.Bindings.Add(binding.id);
            Pump();
            return binding.id;
        }

        public void Unbind(ulong binding)
        {
            if (!m_Bindings.Remove(binding) || !IsReady) return;
            Check(H.Api.binding_remove(Ctx, new AgesUiflowBinding { id = binding }), "binding_remove");
        }

        public List<UiBarEntry> ActionBarEntries()
        {
            var result = new List<UiBarEntry>();
            if (!IsReady) return result;
            AgesUiflowBarEntry* entries = stackalloc AgesUiflowBarEntry[32];
            uint count;
            int r = H.Api.action_bar(Ctx, m_Player, entries, 32, &count);
            if (r < 0 && count <= 32) return result;
            for (int i = 0; i < Math.Min(count, 32u); i++)
            {
                var e = entries[i];
                result.Add(new UiBarEntry
                {
                    Binding = e.binding.id,
                    ActionId = e.action_id,
                    GlyphId = e.glyph_id,
                    Flags = e.flags,
                    DisplayName = DisplayName(e.action_id),
                    Glyph = glyphs != null ? glyphs.Find(e.glyph_id) : null,
                    HoldProgress = e.hold_progress,
                });
            }
            return result;
        }

        public Sprite Glyph(string action)
        {
            if (!IsReady || glyphs == null) return null;
            uint key, glyph;
            return H.Api.glyph(Ctx, m_Player, UiKeys.Id(action), &key, &glyph) < 0 ? null : glyphs.Find(glyph);
        }

        string DisplayName(uint actionId)
        {
            if (actions != null)
                foreach (var a in actions.actions)
                    if (UiKeys.Id(a.name) == actionId) return string.IsNullOrEmpty(a.displayName) ? a.name : a.displayName;
            return "";
        }

        /// <summary>One line per layer and screen, for the debugger.</summary>
        public List<string> Describe()
        {
            var lines = new List<string>();
            foreach (var pair in m_Layers) lines.Add("layer " + pair.Key);
            foreach (var screen in m_Screens.Values)
                lines.Add($"screen {screen.Asset.name}{(screen.IsActive ? " [active]" : "")}{(screen == m_Leaf ? " [leaf]" : "")}, {screen.Bindings.Count} binding(s)");
            return lines;
        }

        // ---- input -----------------------------------------------------------

        /// <summary>Route one key; returns AGES_UIFLOW_ROUTE_*.</summary>
        public int SendKey(string key, UiInputType type, bool pressed, bool repeat = false)
        {
            if (!IsReady) return 0;
            var e = new AgesUiflowKeyEvent
            {
                key_id = UiKeys.Id(key),
                input_type = (int)type,
                @event = repeat ? AgesUiflowH.AGES_UIFLOW_KEY_REPEAT
                    : pressed ? AgesUiflowH.AGES_UIFLOW_KEY_PRESSED : AgesUiflowH.AGES_UIFLOW_KEY_RELEASED,
            };
            int route;
            Check(H.Api.input_key(Ctx, m_Player, &e, &route), "input_key");
            Pump();
            return route;
        }

        public void SendPointer(UiInputType type, float magnitude)
        {
            if (!IsReady) return;
            int blocked;
            H.Api.input_pointer(Ctx, m_Player, (int)type, magnitude, &blocked);
        }

        public void SendHardware(string name)
        {
            if (IsReady) H.Api.input_hardware(Ctx, m_Player, UiKeys.Id(name));
        }

        // ---- events ----------------------------------------------------------

        static void Check(int result, string what)
        {
            if (result < 0) Debug.LogWarning($"[ages] uiflow {what}: {AgesCore.ResultName(result)}");
        }

        void Pump()
        {
            if (m_Pumping) return; // a handler called back in; the outer loop drains the rest
            m_Pumping = true;
            try
            {
                uint remaining = 1;
                while (remaining > 0 && IsReady)
                {
                    uint count, left;
                    fixed (AgesUiflowEvent* p = m_Events)
                        if (H.Api.events_drain(Ctx, m_Player, p, (uint)m_Events.Length, &count, &left) < 0) break;
                    for (int i = 0; i < count; i++) Dispatch(m_Events[i]);
                    // Handlers may have queued more.
                    remaining = Info().pending_events;
                }
            }
            finally { m_Pumping = false; }
        }

        AgesUiflowPlayerInfo Info()
        {
            var info = new AgesUiflowPlayerInfo
            {
                size = (uint)Marshal.SizeOf<AgesUiflowPlayerInfo>(),
                version = AgesUiflowH.AGES_UIFLOW_PLAYER_INFO_VERSION,
            };
            if (IsReady) H.Api.player_info(Ctx, m_Player, &info);
            return info;
        }

        Layer FindLayer(ulong id)
        {
            foreach (var l in m_Layers.Values)
                if (l.Id.id == id) return l;
            return null;
        }

        void Dispatch(in AgesUiflowEvent e)
        {
            m_Screens.TryGetValue(e.screen.id, out var screen);
            switch (e.type)
            {
                case AgesUiflowH.AGES_UIFLOW_EV_SCREEN_ACTIVATED:
                    if (screen == null) break;
                    screen.IsActive = true;
                    screen.Root.style.display = DisplayStyle.Flex;
                    screen.RaiseActivated();
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_SCREEN_DEACTIVATED:
                    if (screen == null) break;
                    screen.IsActive = false;
                    screen.Root.style.display = DisplayStyle.None;
                    screen.RaiseDeactivated();
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_SCREEN_RELEASED:
                    if (screen == null) break;
                    screen.RaiseReleased();
                    DestroyScreen(screen);
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_TRANSITION_BEGIN:
                case AgesUiflowH.AGES_UIFLOW_EV_TRANSITION_END:
                    var layer = FindLayer(e.layer.id);
                    if (layer != null)
                        layer.Guard.style.display = e.type == AgesUiflowH.AGES_UIFLOW_EV_TRANSITION_BEGIN
                            ? DisplayStyle.Flex : DisplayStyle.None;
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_LEAF_CHANGED:
                    ChangeLeaf(screen);
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_BACK_REQUESTED:
                    screen?.RaiseBackRequested();
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_ACTION_FIRED:
                    if (m_Bindings.TryGetValue(e.binding.id, out var handler)) handler?.Invoke();
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_HOLD_PRESSED:
                case AgesUiflowH.AGES_UIFLOW_EV_HOLD_PROGRESS:
                case AgesUiflowH.AGES_UIFLOW_EV_HOLD_RELEASED:
                case AgesUiflowH.AGES_UIFLOW_EV_ACTION_BAR_CHANGED:
                case AgesUiflowH.AGES_UIFLOW_EV_FAMILY_CHANGED:
                    ActionBarChanged?.Invoke();
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_INPUT_CONFIG_CHANGED:
                    Apply(Info().config);
                    break;
                case AgesUiflowH.AGES_UIFLOW_EV_INPUT_METHOD_CHANGED:
                    InputType = (UiInputType)e.arg;
                    InputTypeChanged?.Invoke(InputType);
                    ActionBarChanged?.Invoke();
                    break;
            }
        }

        void ChangeLeaf(UiScreen next)
        {
            var panel = document != null ? document.rootVisualElement?.panel : null;
            if (m_Leaf != null && panel != null) m_Leaf.LastFocus = panel.focusController.focusedElement;
            m_Leaf = next;
            if (next == null) return;
            var target = next.LastFocus;
            if (!(target is VisualElement v && v.panel != null) && !string.IsNullOrEmpty(next.Asset.defaultFocus))
                target = next.Root.Q(next.Asset.defaultFocus);
            target = target ?? next.Root.Query<VisualElement>().Where(x => x.focusable).First();
            // Focus after layout: the screen was shown this frame.
            if (target != null) next.Root.schedule.Execute(() => target.Focus());
        }

        void Apply(in AgesUiflowInputConfig config)
        {
            GameInputBlocked = config.mode == AgesUiflowH.AGES_UIFLOW_MODE_MENU;
            if (!controlCursor) return;
            bool locked = config.mouse_lock == AgesUiflowH.AGES_UIFLOW_LOCK_ALWAYS
                || config.mouse_capture == AgesUiflowH.AGES_UIFLOW_CAPTURE_PERMANENT;
            UnityEngine.Cursor.lockState = locked ? CursorLockMode.Locked : CursorLockMode.None;
            UnityEngine.Cursor.visible = !locked
                || (config.flags & AgesUiflowH.AGES_UIFLOW_CONFIG_HIDE_CURSOR_DURING_CAPTURE) == 0;
        }
    }
}
