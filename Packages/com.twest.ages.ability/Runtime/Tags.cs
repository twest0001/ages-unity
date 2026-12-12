// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Restricts a Tag or TagContainer picker to tags under a root ("Ability").</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class TagFilterAttribute : PropertyAttribute
    {
        public readonly string Root;
        public TagFilterAttribute(string root = null) => Root = root;
    }

    /// <summary>A string field that names an attribute; the inspector offers the project's.</summary>
    [AttributeUsage(AttributeTargets.Field)]
    public sealed class AttributeNameAttribute : PropertyAttribute { }

    /// <summary>One tag by full dotted name.</summary>
    [Serializable]
    public struct Tag : IEquatable<Tag>
    {
        [Tooltip("Full dotted name of the gameplay tag, such as Status.Burning.")]
        public string name;
        public Tag(string name) => this.name = name;
        public uint Id => AgesTagId.Of(name);
        public bool IsNone => string.IsNullOrEmpty(name);
        public bool Equals(Tag other) => Id == other.Id;
        public override bool Equals(object obj) => obj is Tag t && Equals(t);
        public override int GetHashCode() => (int)Id;
        public override string ToString() => name ?? "";
        public static implicit operator Tag(string name) => new Tag(name);
    }

    /// <summary>A set of tags, authored as names.</summary>
    [Serializable]
    public sealed class TagContainer
    {
        [Tooltip("Gameplay tags in this container.")]
        public List<string> tags = new List<string>();

        public TagContainer() { }
        public TagContainer(params string[] names) => tags.AddRange(names);

        public int Count => tags?.Count ?? 0;

        /// <summary>Ids sorted ascending and unique, as the library requires.</summary>
        public uint[] Ids()
        {
            var ids = new SortedSet<uint>();
            if (tags != null)
                foreach (var t in tags)
                    if (!string.IsNullOrEmpty(t)) ids.Add(AgesTagId.Of(t));
            var result = new uint[ids.Count];
            ids.CopyTo(result);
            return result;
        }

        /// <summary>An inline ages_tag_set of at most 7 tags.</summary>
        public unsafe AgesTagSet ToSet()
        {
            var ids = Ids();
            if (ids.Length > AgesTagsH.AGES_TAG_SET_MAX)
                throw new InvalidOperationException($"{ids.Length} tags; an inline set holds {AgesTagsH.AGES_TAG_SET_MAX}");
            var set = new AgesTagSet { count = (uint)ids.Length };
            for (int i = 0; i < ids.Length; i++) set.ids[i] = ids[i];
            return set;
        }
    }
}
