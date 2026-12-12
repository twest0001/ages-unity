// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using Ages.Ability.EditorTools;
using Ages.EditorTools;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;

namespace Ages.Ability.Tests
{
    static class Make
    {
        public static T Asset<T>(string name, Action<T> fill = null) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            asset.name = name;
            asset.hideFlags = HideFlags.HideAndDontSave;
            if (asset is AbilityAsset ability) ability.Id = AssetIds.FromName("test." + name);
            fill?.Invoke(asset);
            return asset;
        }

        public static AttributeSchema Schema(string name, params (string attribute, float value)[] attributes) =>
            Asset<AttributeSchema>(name, s => s.attributes = attributes
                .Select(a => new AttributeSchema.Attribute { name = a.attribute, defaultValue = new Scalable(a.value) }).ToList());

        public static ModifierDef Add(string attribute, float value) =>
            new ModifierDef { attribute = attribute, op = ModOp.AddBase, magnitude = new Magnitude(value) };
    }

    public sealed class BindingTests
    {
        [Test]
        public void GeneratedBindingsMatchTheHeaders()
        {
            var result = BindingLayoutCheck.Check();
            Assert.IsEmpty(result.Problems, string.Join("\n", result.Problems));
            Assert.Greater(result.Structs, 100);
        }

        [Test]
        public unsafe void TagIdsMatchTheLibraryOnRandomNames()
        {
            Abilities.Open();
            const string letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
            var random = new System.Random(1234);
            var names = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            while (names.Count < 10000)
            {
                var name = new StringBuilder();
                int parts = random.Next(1, 4);
                for (int p = 0; p < parts; p++)
                {
                    if (p > 0) name.Append('.');
                    for (int i = random.Next(1, 9); i > 0; i--) name.Append(letters[random.Next(letters.Length)]);
                }
                names[name.ToString()] = name.ToString();
            }
            var api = Abilities.TagTools.Api;
            var pins = new List<System.Runtime.InteropServices.GCHandle>();
            var sources = new AgesTagSource[names.Count];
            int at = 0;
            foreach (var n in names.Values)
            {
                var pin = System.Runtime.InteropServices.GCHandle.Alloc(AgesCore.Utf8(n), System.Runtime.InteropServices.GCHandleType.Pinned);
                pins.Add(pin);
                sources[at++] = new AgesTagSource { name = (byte*)pin.AddrOfPinnedObject() };
            }
            byte[] dictionary;
            fixed (AgesTagSource* p = sources)
            {
                var ptr = (IntPtr)p;
                dictionary = Abilities.Capture(w => Abilities.TagTools.Api.dict_build(Abilities.TagTools.Context,
                    (AgesTagSource*)ptr, (uint)sources.Length, 0, (AgesWriter*)w), "dict_build");
            }
            foreach (var pin in pins) pin.Free();
            fixed (byte* d = dictionary)
                AgesCore.Check(api.dict_load(Abilities.TagTools.Context, d, (ulong)dictionary.Length), "dict_load");

            int wrong = 0;
            foreach (var n in names.Values)
            {
                uint id = 0;
                fixed (byte* p = AgesCore.Utf8(n))
                    AgesCore.Check(api.dict_find(Abilities.TagTools.Context, p, &id), "dict_find " + n);
                if (id != AgesTagId.Of(n) || id != AgesTagId.Of(n.ToUpperInvariant())) wrong++;
            }
            Assert.AreEqual(0, wrong);
        }
    }

    public sealed class CookerTests
    {
        AbilityWorld _world;

        [TearDown]
        public void TearDown()
        {
            _world?.Dispose();
            _world = null;
        }

        [Test]
        public void EveryAssetKindCooksLinksAndRuns()
        {
            var curves = Make.Asset<CurveTable>("curves", t => t.rows.Add(new CurveTable.Row
                { name = "test.row", curve = AnimationCurve.Linear(1, 10, 5, 50) }));
            var formula = Make.Asset<CalcFormula>("formula", f => f.formula = "Snapshot(Source.Power) * 2 + Level" /* live would feed back into Power */);
            var schema = Make.Schema("schema", ("Health", 100), ("Power", 7));
            var effect = Make.Asset<EffectDefinition>("effect", e =>
            {
                e.duration = DurationPolicy.HasDuration;
                e.durationSeconds = new Magnitude(2);
                e.grantedTags = new TagContainer("Status.Test");
                var curve = Make.Add("Health", 1);
                curve.magnitude.value = new Scalable(1) { table = curves, row = "test.row" };
                var custom = Make.Add("Power", 0);
                custom.magnitude = new Magnitude { kind = MagnitudeKind.Custom, formula = formula };
                e.modifiers = new List<ModifierDef> { curve, custom };
                e.cues = new List<CueDef> { new CueDef { tags = new TagContainer("Cue.Test") } };
            });
            var cooldown = Make.Asset<EffectDefinition>("cooldown", e =>
            {
                e.duration = DurationPolicy.HasDuration;
                e.durationSeconds = new Magnitude(3);
                e.grantedTags = new TagContainer("Cooldown.Test");
            });
            var ability = Make.Asset<AbilityDefinition>("ability", a =>
            {
                a.cooldown = cooldown;
                a.autoCommit = a.autoEnd = true;
                a.abilityTags = new TagContainer("Ability.Test");
                a.onActivate = new List<ActivateEffectDef> { new ActivateEffectDef { effect = effect } };
            });
            var all = new AbilityAsset[] { curves, formula, schema, effect, cooldown, ability };
            var tags = ScriptableObject.CreateInstance<TagRegistry>();
            foreach (var name in new[] { "Status.Test", "Cooldown.Test", "Ability.Test", "Cue.Test" })
                tags.tags.Add(new TagRegistry.Tag { name = name });
            var problems = AbilityProject.Link(all, tags, null);
            Assert.IsEmpty(problems.Where(p => p.Error), string.Join("\n", problems.Select(p => p.Message)));
            foreach (var asset in all)
            {
                CollectionAssert.AreEqual(asset.Cook(), AssetStore.StoredBlob(asset.Id), asset.name);
                Assert.IsFalse(asset.IsStale, asset.name);
            }

            _world = AbilityWorld.Create(null, new AbilityWorldSettings { seed = 5 });
            var actor = _world.CreateActor(schema, 3);
            var grant = _world.Grant(actor, ability, 3); // effects take the ability's level
            Assert.AreEqual(AgesAbilityH.AGES_AB_ACT_OK, _world.TryActivate(grant).result);
            Assert.AreEqual(130, _world.Get(actor, "Health"), 1e-4f, "100 + curve(3)");
            Assert.AreEqual(24, _world.Get(actor, "Power"), 1e-4f, "7 + (7*2 + 3)");
            Assert.IsTrue(_world.HasTag(actor, "Status"));
            Assert.AreEqual(AgesAbilityH.AGES_AB_ACT_FAILED_COOLDOWN, _world.TryActivate(grant).result);
            string json = _world.DebugJson(actor);
            StringAssert.Contains("{", json);
            for (int i = 0; i < 130; i++) _world.Step(1f / 60);
            Assert.AreEqual(100, _world.Get(actor, "Health"), 1e-4f, "expired");
        }

        [Test]
        public void ABadAssetNamesTheProblemAndKeepsTheLastGoodOne()
        {
            var effect = Make.Asset<EffectDefinition>("fragile", e => e.modifiers = new List<ModifierDef> { Make.Add("Health", -1) });
            var all = new AbilityAsset[] { Make.Schema("fragileSchema", ("Health", 100)), effect };
            Assert.IsEmpty(AbilityProject.Link(all, null, null).Where(p => p.Error));
            var good = AssetStore.StoredBlob(effect.Id);
            effect.modifiers[0].attribute = "";
            var problems = AbilityProject.Link(all, null, null);
            Assert.IsTrue(problems.Any(p => p.Error && p.Asset == effect), "an error for the asset");
            StringAssert.StartsWith("modifiers[0].attribute:", problems.First(p => p.Asset == effect).Message);
            CollectionAssert.AreEqual(good, AssetStore.StoredBlob(effect.Id));
            Assert.IsTrue(AssetStore.IsLinked);

            // A name the library rejects is traced back to its field too.
            effect.modifiers[0].attribute = "Helth";
            UnityEngine.TestTools.LogAssert.Expect(LogType.Error, new Regex("attribute in no schema"));
            var linked = AbilityProject.Link(all, null, null).First(p => p.Error && p.Asset == effect);
            StringAssert.StartsWith("modifiers[0].attribute:", linked.Message);
            StringAssert.Contains("'Helth'", linked.Message);

            effect.modifiers[0].attribute = "Health";
            effect.onCompleteAlways = new List<EffectDefinition> { null };
            var nested = AbilityProject.Link(all, null, null).First(p => p.Error && p.Asset == effect);
            StringAssert.StartsWith("onCompleteAlways[0]:", nested.Message);
        }
    }

    public sealed class FormulaTests
    {
        static readonly string[] Names = { "A", "B", "C", "D" };

        static string Random(System.Random r, int depth)
        {
            if (depth <= 0 || r.Next(4) == 0)
                switch (r.Next(4))
                {
                    case 0: return (r.Next(-200, 200) / 8f).ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);
                    case 1: return "Source." + Names[r.Next(4)];
                    case 2: return "Target." + Names[r.Next(4)];
                    default: return r.Next(2) == 0 ? "Level" : "Stacks";
                }
            string a = Random(r, depth - 1), b = Random(r, depth - 1);
            switch (r.Next(20))
            {
                case 0: return $"({a} + {b})";
                case 1: return $"({a} - {b})";
                case 2: return $"({a} * {b})";
                case 3: return $"({a} / {b})";
                case 4: return $"min({a}, {b})";
                case 5: return $"max({a}, {b})";
                case 6: return $"(-{a})";
                case 7: return $"abs({a})";
                case 8: return $"floor({a})";
                case 9: return $"ceil({a})";
                case 10: return $"round({a})";
                case 11: return $"sqrt({a})";
                case 12: return $"pow({a}, {r.Next(-2, 4)})";
                case 13: return $"clamp({a}, -10, {b})";
                case 14: return $"lerp({a}, {b}, 0.375)";
                case 15: return $"if({a} > {b}, {a}, {b} * 0.5)";
                case 16: return $"({a} <= {b})";
                case 17: return $"({a} > 0 and {b} > 0)";
                case 18: return $"(not ({a} == {b}))";
                default: return $"({a} < {b} or {a} >= 3)";
            }
        }

        [Test]
        public void TheHostEvaluatorAgreesWithTheLibraryOnRandomFormulas()
        {
            Abilities.Open();
            var random = new System.Random(99);
            var schema = Make.Schema("corpus", ("Out", 0), ("A", 3.5f), ("B", -2), ("C", 0), ("D", 117.25f));
            var sourceSchema = Make.Schema("corpus.source", ("A", 12), ("B", 0.1f), ("C", -7.5f), ("D", 1));
            var cases = new List<(string text, CalcFormula calc, EffectDefinition effect)>();
            for (int i = 0; i < 1000; i++)
            {
                string text = Random(random, 4);
                var calc = Make.Asset<CalcFormula>("corpus.calc" + i, f => f.formula = text);
                var effect = Make.Asset<EffectDefinition>("corpus.effect" + i, e =>
                {
                    var m = Make.Add("Out", 0);
                    m.magnitude = new Magnitude { kind = MagnitudeKind.Custom, formula = calc };
                    e.modifiers = new List<ModifierDef> { m };
                });
                cases.Add((text, calc, effect));
            }
            AssetStore.Add(cases.Select(c => (AbilityAsset)c.effect).Concat(new AbilityAsset[] { schema, sourceSchema }));

            var wrong = new List<string>();
            using (var world = AbilityWorld.Create(null, new AbilityWorldSettings { seed = 1 }))
            {
                var target = world.CreateActor(schema, 1);
                var source = world.CreateActor(sourceSchema, 1);
                foreach (var (text, _, effect) in cases)
                {
                    float expected = Formula.Parse(text, 0).Evaluate(new Formula.Inputs
                    {
                        Capture = c => world.Get(c.FromSource ? source : target, c.Attribute),
                        Input = slot => 1,
                    });
                    // "Out" is both the result and never captured, so it can be reset.
                    world.SetBase(target, "Out", 0);
                    world.Apply(effect, target, source);
                    float actual = world.Get(target, "Out");
                    if (actual != expected) wrong.Add($"{text}: library {actual:R}, C# {expected:R}");
                }
            }
            Assert.IsEmpty(wrong, $"{wrong.Count} differ, first:\n" + string.Join("\n", wrong.Take(10)));
        }

        [Test]
        public void ErrorsCarryLineAndColumn()
        {
            var e = Assert.Throws<FormulaException>(() => Formula.Parse("Mod(Health, Add) = 1\nMod(Health, Nope) = 2", 1));
            StringAssert.StartsWith("line 2, column 13", e.Message);
        }
    }

    public sealed class ImporterTests
    {
        [Test]
        public void TagsComeFromListsIniAndCsv()
        {
            var tags = Importers.ParseTags(
                "; comment\n[/Script/Tags]\n+GameplayTagList=(Tag=\"A.B\",DevComment=\"hello\")\nPlain.Tag\n" +
                "Tag,DevComment\n\"C.D\",\"with, comma\"\nbad tag\nA.B\n");
            CollectionAssert.AreEqual(new[] { "A.B", "Plain.Tag", "C.D" }, tags.Select(t => t.name));
            Assert.AreEqual("hello", tags[0].comment);
            Assert.AreEqual("with, comma", tags[2].comment);
        }

        [Test]
        public void CurvesComeFromCsvAndJson()
        {
            var csv = Importers.ParseCurveCsv("Name,1,5,10\nHeal,20,60,\n");
            var json = Importers.ParseCurveJson("[{\"Name\":\"Heal\",\"5\":60,\"1\":20}]");
            foreach (var rows in new[] { csv, json })
            {
                Assert.AreEqual("Heal", rows[0].name);
                CollectionAssert.AreEqual(new[] { new Vector2(1, 20), new Vector2(5, 60) }, rows[0].keys);
            }
            var table = Make.Asset<CurveTable>("import");
            Importers.SetRows(table, csv);
            var keys = CurveKeys.Cook(table.rows[0].curve);
            Assert.AreEqual(40, CurveKeys.Evaluate(keys, 3), 1e-4f);
        }

        [Test]
        public void AttributeValuesComeFromCsv()
        {
            var schema = Make.Schema("imported", ("Health", 1));
            Importers.ApplyAttributeCsv(schema, "Attribute,Value\nHealth,250\nMana,40\n", null);
            Assert.AreEqual(250, schema.attributes[0].defaultValue.value);
            Assert.AreEqual("Mana", schema.attributes[1].name);
            var curves = Make.Asset<CurveTable>("imported.curves");
            Importers.ApplyAttributeCsv(schema, "Attribute,1,2\nHealth,100,200\n", curves);
            Assert.AreEqual("imported.Health", schema.attributes[0].defaultValue.row);
            Assert.IsTrue(curves.Has("imported.Health"));
        }
    }

    public sealed class AssetTests
    {
        const string Folder = "Assets/__AbilityTestTemp";

        [TearDown]
        public void TearDown() => AssetDatabase.DeleteAsset(Folder);

        [Test]
        public void IdsFollowTheGuidThroughRenamesAndDifferForCopies()
        {
            AssetDatabase.CreateFolder("Assets", "__AbilityTestTemp");
            var effect = ScriptableObject.CreateInstance<EffectDefinition>();
            AssetDatabase.CreateAsset(effect, Folder + "/One.asset");
            ulong id = effect.Id;
            string guid = AssetDatabase.AssetPathToGUID(Folder + "/One.asset");
            Assert.AreEqual(AssetIds.FromGuid(guid), id);
            Assert.IsEmpty(AssetDatabase.RenameAsset(Folder + "/One.asset", "Two"));
            Assert.AreEqual(id, effect.Id);
            Assert.IsTrue(AssetDatabase.CopyAsset(Folder + "/Two.asset", Folder + "/Copy.asset"));
            Assert.AreNotEqual(id, AssetDatabase.LoadAssetAtPath<EffectDefinition>(Folder + "/Copy.asset").Id);
        }

        [Test]
        public void XxHashMatchesKnownValues()
        {
            Assert.AreEqual(0xef46db3751d8e999UL, AssetIds.XxHash64(new byte[0]));
            Assert.AreEqual(0x44bc2cf5ad770999UL, AssetIds.XxHash64(Encoding.ASCII.GetBytes("abc")));
        }

        [Test]
        public void NoEngineProductNamesInNamesOrStrings()
        {
            var banned = new Regex(@"Unreal|Blueprint|Niagara|GameplayAbilit|GameplayEffect|GameplayCue|AbilitySystemComponent");
            var comments = new Regex(@"/\*.*?\*/|//[^\n]*", RegexOptions.Singleline);
            var found = new List<string>();
            foreach (var root in new[] { "Packages/com.twest.ages.ability", "Assets/AgesSamples/AbilityArena" })
            {
                if (!Directory.Exists(root)) continue; // a project without the repository sample assets
                foreach (var file in Directory.GetFiles(root, "*", SearchOption.AllDirectories))
                {
                    if (file.EndsWith(".meta") || file.Contains("LICENSE") || file.Contains("Tests")) continue;
                    if (banned.IsMatch(Path.GetFileName(file))) found.Add(file);
                    if (!file.EndsWith(".cs")) continue;
                    var m = banned.Match(comments.Replace(File.ReadAllText(file), ""));
                    if (m.Success) found.Add($"{file}: {m.Value}");
                }
            }
            Assert.IsEmpty(found, string.Join("\n", found));
        }
    }
}
