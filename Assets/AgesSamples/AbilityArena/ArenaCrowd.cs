// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Ability;
using Unity.Collections;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>Thousands of data-only actors with running effects, drawn as instanced health bars.</summary>
    public sealed class ArenaCrowd : MonoBehaviour
    {
        const int Batch = 1023;

        public Mesh barMesh;
        public Material barMaterial;
        public int columns = 100;
        public Vector2 spacing = new Vector2(0.55f, 0.4f);

        AbilityWorld _world;
        NativeArray<AgesAbActor> _actors;
        NativeArray<float> _health;
        NativeArray<Matrix4x4> _matrices;
        Material _burning;

        public int Count => _actors.IsCreated ? _actors.Length : 0;

        public void Begin(AbilityWorld world, AttributeSchema schema, EffectDefinition regen, EffectDefinition burning, int count)
        {
            Clear();
            _world = world;
            _actors = new NativeArray<AgesAbActor>(count, Allocator.Persistent);
            _health = new NativeArray<float>(count, Allocator.Persistent);
            _matrices = new NativeArray<Matrix4x4>(count, Allocator.Persistent);
            world.CreateActors(schema, _actors);

            var specs = new NativeArray<AgesAbEffectSpec>(count + count / 4, Allocator.Temp);
            var regenSpec = world.Spec(regen, _actors[0]);
            var burnSpec = world.Spec(burning, _actors[0]);
            for (int i = 0; i < count; i++)
            {
                regenSpec.target = regenSpec.source = _actors[i];
                specs[i] = regenSpec;
            }
            for (int i = 0; i < count / 4; i++)
            {
                burnSpec.target = burnSpec.source = _actors[i * 4];
                specs[count + i] = burnSpec;
            }
            world.ApplyBatch(specs);
            specs.Dispose();
            if (_burning == null && barMaterial != null)
                _burning = new Material(barMaterial) { color = new Color(1f, 0.5f, 0.12f) };
        }

        void LateUpdate()
        {
            if (_world == null || !_world.IsCreated || Count == 0 || barMesh == null || barMaterial == null) return;
            _world.ReadColumn(AgesName.Id("Health"), _actors, _health);
            // Every fourth actor burns; their bars come first so each colour is one run of instances.
            int burning = Count / 4, rest = burning;
            var origin = transform.position;
            for (int i = 0; i < Count; i++)
            {
                var at = origin + new Vector3(i % columns * spacing.x, 0, i / columns * spacing.y);
                float width = Mathf.Max(0.02f, _health[i] / 200f) * 0.45f;
                int slot = i % 4 == 0 && i / 4 < burning ? i / 4 : rest++;
                _matrices[slot] = Matrix4x4.TRS(at, Quaternion.identity, new Vector3(width, 0.08f, 0.12f));
            }
            Draw(_burning, 0, burning);
            Draw(barMaterial, burning, Count);
        }

        void Draw(Material material, int from, int to)
        {
            var parameters = new RenderParams(material);
            for (int start = from; start < to; start += Batch)
                Graphics.RenderMeshInstanced(parameters, barMesh, 0, _matrices, Mathf.Min(Batch, to - start), start);
        }

        public void Clear()
        {
            if (_actors.IsCreated)
            {
                if (_world != null && _world.IsCreated) _world.DestroyActors(_actors);
                _actors.Dispose();
                _health.Dispose();
                _matrices.Dispose();
            }
            _world = null;
        }

        void OnDestroy()
        {
            _world = null; // the world is going away with the scene
            Clear();
            if (_burning != null) Destroy(_burning);
        }
    }
}
