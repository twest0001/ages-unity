// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Props
{
    /// <summary>One display name and the words in an object's name that make it a good match.</summary>
    [Serializable]
    public struct PropNameEntry
    {
        [Tooltip("The name players see.")] public string name;
        [Tooltip("Comma-separated words; when an object's name contains one, this entry is preferred. Empty: a name for any prop.")] public string keywords;

        public PropNameEntry(string name, string keywords) { this.name = name; this.keywords = keywords; }
    }

    /// <summary>A list of funny display names, with keywords so a hot tub gets a hot-tub name. Edit the list or make your own.</summary>
    [CreateAssetMenu(fileName = "PropNames", menuName = "AGES/Prop Tagger/Prop Name List")]
    [HelpURL("Packages/com.twest.ages.props/Documentation~/index.md")]
    [Ages.EditorKit.AgesDefaultAsset("Props")]
    [Icon("Packages/com.twest.ages.props/Editor/Icons/PropNameList.png")]
    public sealed class PropNameList : ScriptableObject
    {
        [Tooltip("The names. Entries with keywords match objects by name; entries without are used for anything left.")]
        public List<PropNameEntry> entries = Defaults();

        /// <summary>The built-in list, used when no asset is chosen.</summary>
        public static List<PropNameEntry> Defaults() => new List<PropNameEntry>
        {
            new PropNameEntry("the Hendersons' hot tub", "tub,spa,jacuzzi"),
            new PropNameEntry("Gary's trampoline (shared reluctantly)", "trampoline"),
            new PropNameEntry("Sir Reginald the garden gnome", "gnome"),
            new PropNameEntry("Fiona the pink flamingo", "flamingo"),
            new PropNameEntry("the bin that never gets collected", "bin,trash,garbage,dumpster"),
            new PropNameEntry("the good lawn chair", "chair,seat"),
            new PropNameEntry("grandma's patio table", "table,desk"),
            new PropNameEntry("the ladder nobody returned", "ladder"),
            new PropNameEntry("Dave's pride-and-joy grill", "grill,bbq,barbecue"),
            new PropNameEntry("the fence the neighbors argue about", "fence,railing"),
            new PropNameEntry("a very optimistic plank", "plank,board,lumber"),
            new PropNameEntry("the kid's bike, abandoned mid-adventure", "bike,bicycle"),
            new PropNameEntry("the cooler of mystery sandwiches", "cooler,icebox"),
            new PropNameEntry("the patio umbrella of false hope", "umbrella,parasol"),
            new PropNameEntry("the tarp that has seen things", "tarp,tarpaulin,cover"),
            new PropNameEntry("a sign nobody read", "sign,billboard"),
            new PropNameEntry("the mailbox with opinions", "mailbox,letterbox"),
            new PropNameEntry("the inflatable pool nobody finished filling", "pool,paddling"),
            new PropNameEntry("the world's second-best garden shed", "shed"),
            new PropNameEntry("the wheelie bin with a lid problem", "wheelie"),
            new PropNameEntry("an exceptionally heavy flowerpot", "pot,planter,vase"),
            new PropNameEntry("the swing set of questionable safety", "swing"),
            new PropNameEntry("the lawnmower that starts on the fifth pull", "mower,lawnmower"),
            new PropNameEntry("the garden hose, tangled out of spite", "hose"),
            new PropNameEntry("the satellite dish pointed at nothing", "dish,antenna"),
            new PropNameEntry("the weather vane that was always wrong", "vane,weathervane"),
            new PropNameEntry("the traffic cone with a proud history", "cone"),
            new PropNameEntry("a barrel of unknown contents", "barrel,drum"),
            new PropNameEntry("the crate marked 'fragile (ish)'", "crate,box"),
            new PropNameEntry("the beloved garden bench", "bench"),
            new PropNameEntry("Uncle Pete's sailboat, nowhere near water", "boat,kayak,canoe"),
            new PropNameEntry("the stack of firewood that is mostly spiders", "firewood,log"),
            new PropNameEntry("the string lights that looked great in July", "lights,lantern"),
            new PropNameEntry("the scarecrow who gave up", "scarecrow"),
            new PropNameEntry("a mystery object under a blanket", ""),
            new PropNameEntry("the thing Dave swore he would fix", ""),
            new PropNameEntry("something from the last garage sale", ""),
            new PropNameEntry("a gift from the in-laws", ""),
            new PropNameEntry("the item everyone walks around", ""),
            new PropNameEntry("an heirloom (of sorts)", ""),
            new PropNameEntry("the neighbor's borrowed thing", ""),
            new PropNameEntry("a stylish hazard", ""),
        };

        static PropNameList s_Builtin;

        /// <summary>A list holding <see cref="Defaults"/>, for when no asset is assigned.</summary>
        public static PropNameList Builtin
        {
            get
            {
                if (s_Builtin == null)
                {
                    s_Builtin = CreateInstance<PropNameList>();
                    s_Builtin.hideFlags = HideFlags.HideAndDontSave;
                }
                return s_Builtin;
            }
        }

        /// <summary>
        /// A name for an object called <paramref name="objectName"/>. Keyword matches come first, then unkeyed names; the seed
        /// picks among them, and names in <paramref name="used"/> are skipped while others remain. Returns null for an empty list.
        /// </summary>
        public string Pick(string objectName, int seed, ISet<string> used = null)
        {
            if (entries == null || entries.Count == 0) return null;
            string lower = (objectName ?? "").ToLowerInvariant();
            var matched = new List<string>();
            var generic = new List<string>();
            foreach (var e in entries)
            {
                if (string.IsNullOrWhiteSpace(e.name)) continue;
                if (string.IsNullOrWhiteSpace(e.keywords)) { generic.Add(e.name); continue; }
                foreach (var k in e.keywords.Split(','))
                {
                    var key = k.Trim().ToLowerInvariant();
                    if (key.Length > 0 && lower.Contains(key)) { matched.Add(e.name); break; }
                }
            }
            string chosen = Choose(matched, seed, used) ?? Choose(generic, seed, used);
            if (chosen == null) chosen = Choose(matched, seed, null) ?? Choose(generic, seed, null);
            if (chosen != null) used?.Add(chosen);
            return chosen;
        }

        static string Choose(List<string> pool, int seed, ISet<string> used)
        {
            var open = new List<string>();
            foreach (var n in pool) if (used == null || !used.Contains(n)) open.Add(n);
            if (open.Count == 0) return null;
            int i = (int)((uint)new System.Random(seed).Next() % (uint)open.Count);
            return open[i];
        }
    }
}
