// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Neighborhood.Editor
{
    public static class NeighborhoodMenus
    {
        const string Package = NeighborhoodActions.Package;

        [MenuItem("GameObject/AGES/Neighborhood/Neighborhood", false, 10)]
        static void Neighborhood(MenuCommand c) => NeighborhoodActions.CreateGenerator((c.context as GameObject)?.transform, false);

        [MenuItem("GameObject/AGES/Neighborhood/House", false, 11)]
        static void House(MenuCommand c) => NeighborhoodActions.CreateHouse((c.context as GameObject)?.transform);

        [MenuItem("GameObject/AGES/Neighborhood/Small Street", false, 40)]
        [AgesPreset(Package, "Neighborhood", "Small Street", Order = 0, Description = "One street with four lots on each side, fences, trees and power poles.")]
        public static void SmallStreet()
        {
            var gen = NeighborhoodActions.CreateGenerator(null, false);
            gen.settings.seed = 7; gen.settings.streets = 1; gen.settings.lotsPerSide = 4;
            NeighborhoodActions.Generate(gen);
        }

        [MenuItem("GameObject/AGES/Neighborhood/Two Streets", false, 41)]
        [AgesPreset(Package, "Neighborhood", "Two Streets", Order = 1, Description = "Two parallel streets with six lots on each side.")]
        public static void TwoStreets()
        {
            var gen = NeighborhoodActions.CreateGenerator(null, false);
            gen.name = "Neighborhood (two streets)";
            gen.settings.seed = 21; gen.settings.streets = 2; gen.settings.lotsPerSide = 6;
            NeighborhoodActions.Generate(gen);
        }

        [MenuItem("GameObject/AGES/Neighborhood/Single House", false, 42)]
        [AgesPreset(Package, "Neighborhood", "Single House", Order = 2, Description = "One two-floor house with a garage and all its attach sockets.")]
        public static void SingleHouse() => NeighborhoodActions.CreateHouse();

        [MenuItem("CONTEXT/HouseAuthoring/AGES/Rebuild House")]
        static void RebuildHouse(MenuCommand c) => NeighborhoodActions.Rebuild((HouseAuthoring)c.context);

        [MenuItem("CONTEXT/NeighborhoodGenerator/AGES/Generate Neighborhood")]
        static void GenerateNeighborhood(MenuCommand c) => NeighborhoodActions.Generate((NeighborhoodGenerator)c.context);
    }
}
