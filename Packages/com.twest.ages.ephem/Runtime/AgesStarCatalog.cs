// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using UnityEngine;

namespace Ages.Ephem
{
    /// <summary>
    /// Stars from a CSV the project supplies. The header row names the columns:
    /// ra_deg, dec_deg (J2000, degrees), mag, and optionally bv. No catalogue
    /// ships with the package.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Ephem/Star Catalog", fileName = "StarCatalog", order = 211)]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemAsset.png")]
    public sealed class AgesStarCatalog : ScriptableObject
    {
        [Tooltip("Text file of stars with columns for right ascension, declination, magnitude and optionally color.")]
        public TextAsset csv;
        [Tooltip("Fainter stars are skipped.")] public float maxMagnitude = 6.5f;

        public AgesEphemStarIn[] Parse(out string error)
        {
            error = null;
            var stars = new List<AgesEphemStarIn>();
            if (csv == null)
            {
                error = "No CSV assigned.";
                return stars.ToArray();
            }
            string[] lines = csv.text.Split('\n');
            string[] header = lines[0].Trim().Split(',');
            int Column(string name) => Array.FindIndex(header, h => h.Trim().Trim('"') == name);
            int ra = Column("ra_deg"), dec = Column("dec_deg"), mag = Column("mag"), bv = Column("bv");
            if (ra < 0 || dec < 0 || mag < 0)
            {
                error = "The header row needs the columns ra_deg, dec_deg and mag.";
                return stars.ToArray();
            }
            for (int i = 1; i < lines.Length; i++)
            {
                string[] cells = lines[i].Trim().Split(',');
                if (!Read(cells, ra, out float r) || !Read(cells, dec, out float d) || !Read(cells, mag, out float m))
                    continue;
                if (m > maxMagnitude) continue;
                if (!Read(cells, bv, out float colour)) colour = 0.65f; // sun-like
                stars.Add(new AgesEphemStarIn
                    { ra_rad = r * Mathf.Deg2Rad, dec_rad = d * Mathf.Deg2Rad, magnitude = m, color_bv = colour });
            }
            return stars.ToArray();
        }

        static bool Read(string[] cells, int column, out float value)
        {
            value = 0;
            return column >= 0 && column < cells.Length &&
                   float.TryParse(cells[column], NumberStyles.Float, CultureInfo.InvariantCulture, out value);
        }
    }
}
