// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Run with -releaseCodeOptimization: debug builds allocate an async state machine per cast.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using Ages.Ability;
using NUnit.Framework;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.TestTools;
using UnityEngine.TestTools.Constraints;
using Is = UnityEngine.TestTools.Constraints.Is;
using Object = UnityEngine.Object;

namespace Ages.Samples.AbilityArena.Tests
{
    [Serializable]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // cleared by the test
    public sealed class WaitProbe : AbilityBehaviour
    {
        public static readonly List<(string what, bool ok, double time)> Log = new List<(string, bool, double)>();

        public override async AbilityTask OnActivate(AbilityContext context)
        {
            var world = context.World;
            var delay = await context.WaitDelay(0.5f);
            Log.Add(("delay", delay.Ok, world.Time));
            if (!delay.Ok) return;
            var tag = await context.WaitTagAdded("Status.Probe");
            Log.Add(("tag", tag.Ok, world.Time));
            if (!tag.Ok) return;
            var e = await context.WaitGameplayEvent("Event.Probe");
            Log.Add(("event " + e.Event.f0, e.Ok, world.Time));
            if (!e.Ok) return;
            var cancelled = await context.WaitDelay(100);
            Log.Add(("cancelled", cancelled.Ok, world.Time));
        }
    }

    public sealed class ArenaPlayModeTests
    {
        const string Scene = "Assets/AgesSamples/AbilityArena/AbilityArena.unity";

        static IEnumerator Load()
        {
#if UNITY_EDITOR
            yield return UnityEditor.SceneManagement.EditorSceneManager.LoadSceneAsyncInPlayMode(
                Scene, new LoadSceneParameters(LoadSceneMode.Single));
#else
            yield return SceneManager.LoadSceneAsync("AbilityArena");
#endif
        }

        static IEnumerator Run(int frames, List<ulong> into)
        {
            yield return Load();
            var fight = Object.FindAnyObjectByType<ArenaFight>();
            while (fight.Frame < frames) yield return null;
            into.AddRange(fight.Checkpoints.Take(frames / 60));
        }

        [UnityTest]
        public IEnumerator TheFightIsTheSameInTwoRuns()
        {
            var first = new List<ulong>();
            var second = new List<ulong>();
            yield return Run(600, first);
            yield return Run(600, second);
            Assert.AreEqual(10, first.Count);
            CollectionAssert.AreEqual(first, second);
            Assert.Greater(first.Distinct().Count(), 5, "something happens");
        }

        [UnityTest]
        public IEnumerator WaitsResumeOnTimeAndEndWithTheActivation()
        {
            yield return Load();
            var fight = Object.FindAnyObjectByType<ArenaFight>();
            fight.autoRun = false;
            yield return null;

            var ability = ScriptableObject.CreateInstance<AbilityDefinition>();
            ability.Id = AssetIds.FromName("test.waits");
            ability.behaviour = new WaitProbe();
            var schema = ScriptableObject.CreateInstance<AttributeSchema>();
            schema.Id = AssetIds.FromName("test.waits.schema");
            schema.attributes.Add(new AttributeSchema.Attribute { name = "Health", defaultValue = new Scalable(1) });
            WaitProbe.Log.Clear();
            using (var world = AbilityWorld.Create(null, new AbilityWorldSettings { seed = 2 }))
            {
                var actor = world.CreateActor(schema);
                var grant = world.Grant(actor, ability);
                var activation = world.TryActivate(grant).activation;
                Assert.IsEmpty(WaitProbe.Log);
                for (int i = 0; i < 29; i++) world.Step(1f / 60);
                Assert.IsEmpty(WaitProbe.Log, "not before 0.5 s");
                for (int i = 0; i < 2; i++) world.Step(1f / 60);
                Assert.AreEqual("delay", WaitProbe.Log.Single().what);
                world.AddTag(actor, "Status.Probe");
                Assert.AreEqual("tag", WaitProbe.Log.Last().what);
                world.SendEvent(actor, "Event.Probe", 4);
                Assert.AreEqual("event 4", WaitProbe.Log.Last().what);
                world.End(activation, true);
                Assert.AreEqual(("cancelled", false), (WaitProbe.Log.Last().what, WaitProbe.Log.Last().ok));
                Assert.AreEqual(0, world.Waits.Pending);
            }
        }

        [UnityTest]
        public IEnumerator ASteadyFightAllocatesNothing()
        {
#if UNITY_EDITOR
            if (UnityEditor.Compilation.CompilationPipeline.codeOptimization != UnityEditor.Compilation.CodeOptimization.Release)
                Assert.Ignore("needs release code optimisation (-releaseCodeOptimization)");
#endif
            yield return Load();
            var fight = Object.FindAnyObjectByType<ArenaFight>();
            fight.autoRun = false;
            yield return null;
            fight.Begin();
            // Two loops of the script fill every pool.
            for (int i = 0; i < ArenaFight.LoopFrames * 2; i++) fight.Tick(ArenaFight.FixedDt);
            yield return null;
            int casts = fight.Casts;
            Assert.That(() =>
            {
                for (int i = 0; i < 600; i++) fight.Tick(ArenaFight.FixedDt);
            }, Is.Not.AllocatingGCMemory());
            Assert.Greater(fight.Casts, casts, "the fight is still going");
        }
    }
}
