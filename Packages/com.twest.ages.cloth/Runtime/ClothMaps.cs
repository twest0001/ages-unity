// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.Cloth
{
    /// <summary>
    /// The paint-map ids of a cloth asset, reachable from any assembly that references Ages.Cloth. The generated
    /// AgesClothConfigH lives in the Ages.Cloth.EpicDerived assembly, which a project's own editor code usually
    /// does not reference; these constants carry the same values.
    /// </summary>
    public static class ClothMaps
    {
        public const int MaxDistance = AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE;
        public const int BackstopDistance = AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_DISTANCE;
        public const int BackstopRadius = AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_RADIUS;
        public const int AnimDriveStiffness = AgesClothConfigH.AGES_CLOTH_MAP_ANIM_DRIVE_STIFFNESS;
        public const int AnimDriveDamping = AgesClothConfigH.AGES_CLOTH_MAP_ANIM_DRIVE_DAMPING;
        public const int TetherStiffness = AgesClothConfigH.AGES_CLOTH_MAP_TETHER_STIFFNESS;
        public const int TetherScale = AgesClothConfigH.AGES_CLOTH_MAP_TETHER_SCALE;
        public const int Drag = AgesClothConfigH.AGES_CLOTH_MAP_DRAG;
        public const int Lift = AgesClothConfigH.AGES_CLOTH_MAP_LIFT;
        public const int EdgeStiffness = AgesClothConfigH.AGES_CLOTH_MAP_EDGE_STIFFNESS;
        public const int BendingStiffness = AgesClothConfigH.AGES_CLOTH_MAP_BENDING_STIFFNESS;
        public const int AreaStiffness = AgesClothConfigH.AGES_CLOTH_MAP_AREA_STIFFNESS;
        public const int BucklingStiffness = AgesClothConfigH.AGES_CLOTH_MAP_BUCKLING_STIFFNESS;
        public const int Pressure = AgesClothConfigH.AGES_CLOTH_MAP_PRESSURE;
        public const int FlatnessRatio = AgesClothConfigH.AGES_CLOTH_MAP_FLATNESS_RATIO;
        public const int OuterDrag = AgesClothConfigH.AGES_CLOTH_MAP_OUTER_DRAG;
        public const int OuterLift = AgesClothConfigH.AGES_CLOTH_MAP_OUTER_LIFT;
        public const int TetherEndsMask = AgesClothConfigH.AGES_CLOTH_MAP_TETHER_ENDS_MASK;
    }
}
