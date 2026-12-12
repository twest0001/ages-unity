// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Diagnostics;
using System.Threading;
using NUnit.Framework;

namespace Ages.EditorKit.Tests
{
    public sealed class AgesWorkQueueTests
    {
        [Test]
        public void ADuplicateKeyIsQueuedOnce()
        {
            var queue = new AgesWorkQueue("test");
            int ran = 0;
            Assert.IsTrue(queue.Add("a", () => ran++));
            Assert.IsFalse(queue.Add("a", () => ran += 10));
            Assert.AreEqual(1, queue.Count);
            Assert.AreEqual(1, queue.RunAll());
            Assert.AreEqual(1, ran);
            Assert.AreEqual(0, queue.Count);
        }

        [Test]
        public void ASliceStopsAtTheBudgetAndTheRestWaits()
        {
            var queue = new AgesWorkQueue("test");
            int ran = 0;
            for (int i = 0; i < 20; i++) queue.Add("k" + i, () => { ran++; Thread.Sleep(3); });
            int first = queue.Step(5);
            Assert.GreaterOrEqual(first, 1);
            Assert.Less(first, 20, "a slice does not run everything");
            Assert.AreEqual(20 - first, queue.Count);
            queue.Cancel();
            Assert.AreEqual(0, queue.Count);
            Assert.AreEqual(first, ran);
        }

        [Test]
        public void ItemsAddedWhileRunningAreRunToo()
        {
            var queue = new AgesWorkQueue("test");
            int ran = 0;
            queue.Add("outer", () => { ran++; queue.Add("inner", () => ran++); });
            Assert.AreEqual(2, queue.RunAll());
            Assert.AreEqual(2, ran);
        }

        [Test]
        public void AFailingItemDoesNotStopTheOthers()
        {
            var queue = new AgesWorkQueue("test");
            int ran = 0;
            queue.Add("bad", () => throw new System.InvalidOperationException("expected in test"));
            queue.Add("good", () => ran++);
            UnityEngine.TestTools.LogAssert.Expect(UnityEngine.LogType.Exception, new System.Text.RegularExpressions.Regex("expected in test"));
            queue.RunAll();
            Assert.AreEqual(1, ran);
        }

        [Test]
        public void FinishedIsRaisedOnceWhenTheQueueEmpties()
        {
            var queue = new AgesWorkQueue("test");
            int finished = 0;
            queue.Finished += () => finished++;
            queue.Add("a", () => { });
            queue.Add("b", () => { });
            queue.Step(100);
            Assert.AreEqual(1, finished);
            Assert.IsFalse(queue.Busy);
        }

        [Test]
        public void TheSwitchIsStoredAndBuildNowRunsRegisteredBuilders()
        {
            bool old = AgesBackground.Enabled;
            try
            {
                AgesBackground.Enabled = false;
                Assert.IsFalse(AgesBackground.Enabled);
                int calls = 0;
                AgesBackground.RegisterBuilder("test builder", () => { calls++; return 3; });
                int built = AgesBackground.BuildNow();
                Assert.AreEqual(1, calls);
                Assert.GreaterOrEqual(built, 3);
            }
            finally
            {
                AgesBackground.RegisterBuilder("test builder", () => 0);
                AgesBackground.Enabled = old;
            }
        }
    }
}
