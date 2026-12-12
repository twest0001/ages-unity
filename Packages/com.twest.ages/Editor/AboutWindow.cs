// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.EditorTools
{
    /// <summary>Fork notice, terms, EULA text and acceptance. Opens on first import.</summary>
    public sealed class AboutWindow : EditorWindow
    {
        Label _status;

        [MenuItem("Window/AGES/About")]
        public static AboutWindow Open()
        {
            var w = GetWindow<AboutWindow>("About AGES");
            w.minSize = new Vector2(520, 480);
            return w;
        }

        static string Royalties =>
            "Royalties (EULA sections 21-22): a product you build with these packages is a Royalty Product. Epic is owed 5% of its " +
            "gross revenue, except the first $1,000,000 of lifetime gross revenue per product ($5,000,000 for Meta Horizon Store " +
            "products) and quarters in which the product grosses under $10,000. The EULA text below is what applies.";

        static string Credits =>
            "Credits (EULA section 9(a)): if your product has credits, include (with the current year for xxxx):\n" +
            "“[Product name] uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. " +
            "in the United States of America and elsewhere.”\n" +
            "“Unreal® Engine, Copyright 1998 – xxxx, Epic Games, Inc. All rights reserved.”";

        public void CreateGUI()
        {
            var root = rootVisualElement;
            root.Clear();
            root.style.paddingLeft = root.style.paddingRight = root.style.paddingTop = root.style.paddingBottom = 8;

            Label Text(string s, bool bold = false)
            {
                var l = new Label(s) { style = { whiteSpace = WhiteSpace.Normal, marginBottom = 6 } };
                if (bold) l.style.unityFontStyleAndWeight = FontStyle.Bold;
                return l;
            }

            root.Add(Text("AGES: Awesome Game Engine Systems", true));
            root.Add(Text(Ages.AgesCore.ForkDisclosure, true));
            root.Add(Text(AgesLicense.ForkNotice, true));
            root.Add(Text("Release 0.1.0-experimental. Native: " + Ages.AgesCore.About()));
            root.Add(Text("Not made, endorsed or supported by Epic Games. No representations or warranties are made about the Unreal Engine technology. Code derived from Unreal Engine 5.9+ lives only in epic/ " +
                          "and EpicDerived/ folders, under the Unreal Engine EULA only. AGES's own code is MIT."));
            root.Add(Text(Royalties));
            root.Add(Text(Credits));

            var eula = new ScrollView { style = { flexGrow = 1, borderTopWidth = 1, borderBottomWidth = 1,
                                                  borderTopColor = Color.gray, borderBottomColor = Color.gray, marginBottom = 6 } };
            string path = Path.GetFullPath(AgesLicense.EulaPath);
            // One label per paragraph: a single label this long exceeds UI Toolkit's vertex limit.
            string body = File.Exists(path) ? File.ReadAllText(path) : "EULA file missing: " + AgesLicense.EulaPath;
            foreach (string paragraph in body.Split(new[] { "\n\n" }, StringSplitOptions.RemoveEmptyEntries))
                eula.Add(Text(paragraph));
            root.Add(eula);

            var accept = new Button(() => OnAcceptClicked())
            { name = "accept", text = "I accept the Unreal Engine EULA for products I build with these packages" };
            root.Add(accept);
            var revoke = new Button(() => { AgesLicense.Revoke(); Refresh(); }) { name = "revoke", text = "Revoke acceptance" };
            root.Add(revoke);
            _accept = accept;
            _revoke = revoke;
            var gate = new Toggle("Block player builds until accepted") { value = AgesLicenseGate.blockBuildsUntilAccepted };
            gate.RegisterValueChangedCallback(e => AgesLicenseGate.blockBuildsUntilAccepted = e.newValue);
            root.Add(gate);
            _status = Text("");
            root.Add(_status);
            Refresh();
        }

        void OnAcceptClicked()
        {
            try { AgesLicense.Accept(); }
            catch (Exception e) { Debug.LogError("AGES: could not record the EULA acceptance: " + e.Message); Refresh(); return; }
            Refresh();
            // Close after the click finishes so the window does not stay up or reopen.
            SessionState.SetBool(ShownKey, true);
            EditorApplication.delayCall += () => { if (this != null) Close(); };
        }

        const string ShownKey = "Ages.AboutShown";
        /// <summary>Set by tools that run unattended (the Windows check) so the window does not open over them.</summary>
        public const string SuppressKey = "Ages.AboutSuppress";

        Button _accept, _revoke;

        void Refresh()
        {
            bool accepted = AgesLicense.Accepted;
            _status.text = accepted ? "Accepted for this project." : "Not accepted for this project.";
            _accept?.SetEnabled(!accepted);
            _revoke?.SetEnabled(accepted);
        }

        [InitializeOnLoadMethod]
        static void OpenOnFirstImport()
        {
            if (SessionState.GetBool(ShownKey, false)) return;
            SessionState.SetBool(ShownKey, true);
            if (Application.isBatchMode)
            {
                if (!AgesLicense.Accepted) Debug.Log("AGES: " + AgesLicense.ForkNotice + " Not yet accepted for this project (Tools/AGES/About).");
                return;
            }
            // Decide when the editor is idle: acceptance and the suppress flag are read then, never during import or a reload.
            EditorApplication.delayCall += () =>
            {
                if (SessionState.GetBool(SuppressKey, false) || EditorApplication.isCompiling || EditorApplication.isUpdating) return;
                bool accepted;
                try { accepted = AgesLicense.Accepted; } catch (Exception) { accepted = false; }
                if (!accepted) Open();
            };
        }
    }
}
