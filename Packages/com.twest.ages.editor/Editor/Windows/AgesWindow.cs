// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Base class of every AGES editor window (docs/EDITOR-UX.md section 2): header with
    /// title, the system library's status chip, a toolbar slot, docs (F1) and a menu; the
    /// content; an issue list; a status bar. F5 refreshes, Ctrl+F focuses the search field.
    /// A refresh timer runs while the window is shown (faster when focused).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public abstract class AgesWindow : EditorWindow, IHasCustomMenu
    {
        /// <summary>Tab and header title; by default the class name in words, without "Ages" and "Window".</summary>
        protected virtual string Title
        {
            get
            {
                string n = GetType().Name;
                if (n.StartsWith("Ages", StringComparison.Ordinal)) n = n.Substring(4);
                if (n.EndsWith("Window", StringComparison.Ordinal)) n = n.Substring(0, n.Length - 6);
                return ObjectNames.NicifyVariableName(n);
            }
        }

        /// <summary>Replaces the type name Unity titles a window with; a title set by the window stays.</summary>
        void EnsureTitle()
        {
            string t = titleContent?.text;
            if (string.IsNullOrEmpty(t) || t == GetType().FullName || t == GetType().Name)
                titleContent = new GUIContent(Title, titleContent?.image);
        }

        /// <summary>Native library shown in the header ("hsm"), or null.</summary>
        protected virtual string SystemName => null;
        /// <summary>Package that ships <see cref="SystemName"/> (finds the binary before first use).</summary>
        protected virtual string SystemPackage => null;
        /// <summary>URL or project-relative path opened by "?" and F1.</summary>
        protected virtual string DocsUrl => null;
        /// <summary>Refresh period while focused; 0 = no timer. Unfocused windows refresh at 2.5×.</summary>
        protected virtual int RefreshMs => 0;

        protected VisualElement Header { get; private set; }
        protected VisualElement Toolbar { get; private set; }
        protected VisualElement Content { get; private set; }
        protected IssueList Issues { get; private set; }

        Label _status;
        NativeLibraryStatus _library;
        ToolbarSearchField _search;
        double _lastRefresh;

        /// <summary>Forces a skin (batch screenshots); null = the editor's.</summary>
        internal static bool? s_ThemeOverride;

        public void CreateGUI() => BuildInto(rootVisualElement);

        /// <summary>Builds the whole window UI into <paramref name="root"/> (also used for offscreen capture).</summary>
        public void BuildInto(VisualElement root)
        {
            EnsureTitle();
            root.Clear();
            AgesStyles.Apply(root, s_ThemeOverride);
            root.focusable = true;

            Header = new VisualElement();
            Header.AddToClassList("ages-header");
            var title = new Label(titleContent.text);
            title.AddToClassList("ages-header__title");
            if (titleContent?.image != null)
            {
                var icon = new Image { image = titleContent.image };
                icon.AddToClassList("ages-header__icon");
                Header.Add(icon);
            }
            Header.Add(title);
            if (!string.IsNullOrEmpty(SystemName))
            {
                _library = new NativeLibraryStatus(SystemName, SystemPackage, compact: true);
                Header.Add(_library);
            }
            Toolbar = new VisualElement();
            Toolbar.AddToClassList("ages-toolbar");
            Header.Add(Toolbar);
            var docs = new Button(OpenDocs) { text = "?", tooltip = "Documentation (F1)" };
            docs.AddToClassList("ages-icon-button");
            Header.Add(docs);
            root.Add(Header);

            // Fork disclosure (Unreal Engine EULA section 7): always visible, in every AGES window.
            var disclosure = new Label(Ages.AgesCore.ForkDisclosure) { name = "ages-disclosure", tooltip = "Tools > AGES > About" };
            disclosure.AddToClassList("ages-header__disclosure");
            root.Add(disclosure);

            Content = new VisualElement();
            Content.AddToClassList("ages-content");
            root.Add(Content);

            Issues = new IssueList();
            Issues.Fixed += Refresh;
            root.Add(Issues);

            var bar = new VisualElement();
            bar.AddToClassList("ages-statusbar");
            _status = new Label();
            bar.Add(_status);
            root.Add(bar);

            BuildContent(Content);

            root.RegisterCallback<KeyDownEvent>(OnKey, TrickleDown.TrickleDown);
            if (RefreshMs > 0) root.schedule.Execute(Tick).Every(Math.Max(16, RefreshMs));
            Refresh();
        }

        /// <summary>Build the window's content. Called once per CreateGUI (also after domain reloads).</summary>
        protected abstract void BuildContent(VisualElement content);

        /// <summary>Update live values. Called by the timer, F5 and after fixes.</summary>
        protected virtual void OnRefresh() { }

        /// <summary>Text for the status bar; default shows the mode and the library.</summary>
        protected virtual string StatusText()
        {
            string mode = EditorApplication.isPlaying ? (EditorApplication.isPaused ? "Paused" : "Play mode") : "Edit mode";
            if (string.IsNullOrEmpty(SystemName)) return mode;
            var h = Ages.SystemHandle.Find(SystemName);
            return h != null && h.IsAttached
                ? $"{mode} · {Ages.SystemPaths.FileName(SystemName)} gen {h.Generation} · build {h.BuildId}"
                : $"{mode} · {Ages.SystemPaths.FileName(SystemName)} not loaded";
        }

        /// <summary>Registers the window's search field so Ctrl+F focuses it.</summary>
        protected ToolbarSearchField AddSearch(VisualElement parent, Action<string> changed)
        {
            _search = new ToolbarSearchField();
            _search.RegisterValueChangedCallback(e => changed(e.newValue));
            parent.Add(_search);
            return _search;
        }

        void Tick()
        {
            double now = EditorApplication.timeSinceStartup;
            double period = RefreshMs / 1000.0 * (hasFocus ? 1 : 2.5);
            if (now - _lastRefresh < period * 0.95) return;
            Refresh();
        }

        public void Refresh()
        {
            _lastRefresh = EditorApplication.timeSinceStartup;
            _library?.Refresh();
            try { OnRefresh(); }
            catch (Exception e) { Debug.LogException(e); }
            if (_status != null) _status.text = StatusText();
        }

        void OnKey(KeyDownEvent e)
        {
            if (e.keyCode == KeyCode.F1) { OpenDocs(); e.StopPropagation(); }
            else if (e.keyCode == KeyCode.F5) { Refresh(); e.StopPropagation(); }
            else if (e.keyCode == KeyCode.F && e.actionKey && _search != null) { _search.Focus(); e.StopPropagation(); }
        }

        protected void OpenDocs() => AgesDocs.Open(DocsUrl);

        public virtual void AddItemsToMenu(GenericMenu menu)
        {
            menu.AddItem(new GUIContent("Documentation"), false, OpenDocs);
            menu.AddItem(new GUIContent("Refresh"), false, Refresh);
            menu.AddItem(new GUIContent("Open AGES Hub"), false, () => AgesHubWindow.Open());
        }
    }
}
