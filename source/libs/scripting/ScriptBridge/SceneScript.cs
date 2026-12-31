namespace ScriptBridge;

// A script attached to a scene rather than an object, for scene-wide logic such as a round timer or a
// score. It has no object, so none of ScriptBase's per-object components or collision callbacks. Scene
// scripts start before object scripts, run before them each tick, and stop after them.
public abstract class SceneScript : ScriptInstance
{
    public string SceneId => OwnerId;

    // Scene-wide events, delivered only while the scene runs. onSceneLoaded fires once after every script has
    // started, then onPlayerJoined for each player already connected. onSceneUnloading fires before any
    // script stops, on a stop or a World.loadScene. Spawn and destroy events name one object each, a spawned
    // subtree's descendants included.
    // A script started mid-run (added while running, or re-created by a hot reload) misses onSceneLoaded and
    // those start-time joins; World.getPlayerSlots() lists the players already in. A failed project load
    // that restarts the scene delivers unloading, then loaded again. An editor edit that fails part way
    // reports no spawn or destroy events. World.loadScene delivers unloading to the old scene's scripts, then loaded
    // and the joins to the new scene's.
    public virtual void onSceneLoaded() {}

    public virtual void onSceneUnloading() {}

    public virtual void onObjectSpawned(string uuid) {}

    public virtual void onObjectDestroyed(string uuid) {}

    public virtual void onPlayerJoined(int slot) {}

    public virtual void onPlayerLeft(int slot) {}

    // preview runs on a temporary instance against a copy of the stopped scene, without start(). World calls
    // reach the copy, and what it changes is shown and then thrown away. time is 0-1 and its meaning is the
    // script's, previewStart being the one the editor shows first. A class that does not override preview
    // has no preview. Spawns and sounds are ignored, terrain is not there for raycasts, and static fields and
    // published events are not undone.
    public virtual float previewStart => 0.0f;

    public virtual void preview(float time) {}
}
