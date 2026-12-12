// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace Ages.Stream.Tests
{
    /// <summary>
    /// Writes the committed test cell scenes. Run once when their contents change:
    /// -executeMethod Ages.Stream.Tests.TestCellBuilder.Build
    /// </summary>
    public static class TestCellBuilder
    {
        public static void Build()
        {
            for (int i = 0; i < TestWorld.Cells; i++)
            {
                var root = NewRoot();
                new GameObject("Content " + i).transform.parent = root.transform;
                Save(root, TestWorld.CellScene(i));
            }
            var proxies = NewRoot();
            for (int i = 0; i < TestWorld.Cells; i++)
            {
                var proxy = new GameObject("Proxy " + i, typeof(MeshRenderer));
                proxy.AddComponent<StreamProxy>().proxyIndex = i;
                proxy.transform.parent = proxies.transform;
                proxy.SetActive(false);
            }
            Save(proxies, TestWorld.ProxyScene);
            AssetDatabase.SaveAssets();
        }

        static GameObject NewRoot()
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            return new GameObject(CellLoaderBase.RootName);
        }

        static void Save(GameObject root, string path)
        {
            root.SetActive(false);
            EditorSceneManager.SaveScene(root.scene, path);
        }
    }
}
