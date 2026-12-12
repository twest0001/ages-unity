// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Ages.EditorKit;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Ability.Tests
{
    /// <summary>The fix buttons added for empty and duplicate list entries.</summary>
    public sealed class AbilityFixButtonTests
    {
        static List<AgesIssue> Issues(Object target)
        {
            var editor = Editor.CreateEditor(target);
            try
            {
                var validate = editor.GetType().GetMethod("Validate", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public);
                return ((IEnumerable<AgesIssue>)validate.Invoke(editor, new object[] { target })).ToList();
            }
            finally { Object.DestroyImmediate(editor); }
        }

        [Test]
        public void CueLibraryEntriesWithoutATagOrWithADuplicateGetFixes()
        {
            var library = ScriptableObject.CreateInstance<CueLibrary>();
            try
            {
                library.handlers.Add(new CueLibrary.Entry { tag = "Cue.Hit" });
                library.handlers.Add(new CueLibrary.Entry { tag = "Cue.Hit" });
                library.handlers.Add(new CueLibrary.Entry { tag = "" });
                var fixable = Issues(library).Where(i => i.Fix != null && i.Severity == AgesSeverity.Error).ToList();
                Assert.AreEqual(2, fixable.Count, "the duplicate and the empty tag each have a fix");
                Assert.AreEqual(2, IssueList.RunFixes(fixable));
                Assert.AreEqual(1, library.handlers.Count);
                Assert.AreEqual("Cue.Hit", library.handlers[0].tag);
            }
            finally { Object.DestroyImmediate(library); }
        }

        [Test]
        public void DatabaseWithAnEmptyEntryGetsAFix()
        {
            var database = ScriptableObject.CreateInstance<AbilityDatabase>();
            try
            {
                database.assets.Add(null);
                var issue = Issues(database).First(i => i.Message.StartsWith("The list has an empty entry"));
                Assert.IsNotNull(issue.Fix);
                Assert.IsTrue(IssueList.RunFix(issue));
                Assert.AreEqual(0, database.assets.Count);
            }
            finally { Object.DestroyImmediate(database); }
        }
    }
}
