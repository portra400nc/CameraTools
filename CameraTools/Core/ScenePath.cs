using UnityEngine;

namespace CameraTools
{
    // The game's objects by their path from a root, such as /Canvas/Pages/InLevelMainPage. GameObject.Find took 12 ms on the
    // Deck while the free camera ran, and the scans that look things up again every second or two stalled a frame each
    // time, so each root is found once and kept while it lives, and the rest of the path is followed from it.
    internal static class ScenePath
    {
        private static readonly Dictionary<string, Transform> roots = new();

        // The active object at path, or null.
        public static GameObject Find(string path)
        {
            int slash = path.IndexOf('/', 1);
            string rootPath = slash < 0 ? path : path[..slash];
            if (!roots.TryGetValue(rootPath, out var root) || !root)
            {
                root = GameObject.Find(rootPath)?.transform;
                if (!root)
                {
                    roots.Remove(rootPath);
                    return null;
                }
                roots[rootPath] = root;
            }
            var found = slash < 0 ? root : root.Find(path[(slash + 1)..]);
            return found && found.gameObject.activeInHierarchy ? found.gameObject : null;
        }
    }
}
