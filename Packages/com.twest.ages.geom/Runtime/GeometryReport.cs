// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Text;
using UnityEngine;

namespace Ages.Geometry
{
    [Flags]
    public enum GeometryWarnings : uint
    {
        None = 0,
        OpenResult = 1,
        InputNotClosed = 2,
        NonManifoldSplit = 4,
        DegenerateSkipped = 8,
        TargetNotReached = 16,
        HolesNotFilled = 32,
        Clamped = 64,
    }

    /// <summary>What an operation did: its result code, warnings and operation-specific counts.</summary>
    public struct GeometryReport
    {
        public string Operation;
        public int Result;
        public GeometryWarnings Warnings;
        /// <summary>Operation-specific; see the options struct of the operation in AgesGeom.g.cs.</summary>
        public long Count0, Count1, Count2, Count3;
        public double Value0, Value1;
        /// <summary>Extra detail from the binding (e.g. data the import could not keep).</summary>
        public string Note;

        public bool Succeeded => Result >= 0;
        public bool Cancelled => Result == AgesGeomH.AGES_GEOM_ERR_CANCELLED;

        public static string Describe(int result)
        {
            switch (result)
            {
                case AgesGeomH.AGES_GEOM_ERR_CANCELLED: return "cancelled";
                case AgesGeomH.AGES_GEOM_ERR_FAILED: return "no valid result for this input";
                case AgesGeomH.AGES_GEOM_ERR_TOO_LARGE: return "the result would be too large";
                case AgesGeomH.AGES_GEOM_PARTIAL: return "done with warnings";
                case AgesAbiH.AGES_ERR_STATE: return "the mesh is missing a layer this needs (normals or UVs), or a spatial index is out of date";
                case AgesAbiH.AGES_ERR_INVALID_ARG: return "an option or the input data is invalid";
                default: return result >= 0 ? "done" : AgesCore.ResultName(result);
            }
        }

        public static string Describe(GeometryWarnings w)
        {
            if (w == GeometryWarnings.None) return "";
            var text = new StringBuilder();
            void Add(GeometryWarnings bit, string words)
            {
                if ((w & bit) == 0) return;
                if (text.Length > 0) text.Append(", ");
                text.Append(words);
            }
            Add(GeometryWarnings.OpenResult, "the result has open edges");
            Add(GeometryWarnings.InputNotClosed, "an input is not closed");
            Add(GeometryWarnings.NonManifoldSplit, "non-manifold edges were split");
            Add(GeometryWarnings.DegenerateSkipped, "degenerate triangles were dropped");
            Add(GeometryWarnings.TargetNotReached, "the target was not reached");
            Add(GeometryWarnings.HolesNotFilled, "some holes were not filled");
            Add(GeometryWarnings.Clamped, "a resolution was clamped");
            return text.ToString();
        }

        public override string ToString()
        {
            var text = new StringBuilder(Operation ?? "Geometry").Append(": ").Append(Describe(Result));
            if (Warnings != GeometryWarnings.None) text.Append(" (").Append(Describe(Warnings)).Append(')');
            if (!string.IsNullOrEmpty(Note)) text.Append(". ").Append(Note);
            return text.ToString();
        }

        public GeometryReport ThrowIfFailed()
        {
            if (!Succeeded) throw new AgesException(ToString(), Result);
            return this;
        }

        /// <summary>Logs a failure or warnings to the console.</summary>
        public GeometryReport Log(UnityEngine.Object context = null)
        {
            if (!Succeeded && !Cancelled) Debug.LogError("[ages:geom] " + this, context);
            else if (Warnings != GeometryWarnings.None) Debug.LogWarning("[ages:geom] " + this, context);
            return this;
        }
    }
}
