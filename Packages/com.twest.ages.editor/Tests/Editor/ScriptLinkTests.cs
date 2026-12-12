// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using NUnit.Framework;

namespace Ages.EditorKit.Tests
{
    public sealed class ScriptLinkTests
    {
        [Test]
        public void EveryAgesScriptIsLinkedToItsClass()
        {
            var unlinked = AgesScriptLinkCheck.UnlinkedScripts();
            Assert.IsEmpty(unlinked, "scripts without a class (a clean compile repairs it): " + string.Join(", ", unlinked));
        }
    }
}
