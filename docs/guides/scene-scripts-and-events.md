# Scene Scripts and Events

An object script (`ScriptBase`) belongs to one object. A scene script (`SceneScript`) belongs to the whole
scene, for logic that has no single owner: a score, a round timer, a spawner. Scripts can also send each
other named events. This guide covers both and ends with a small score keeper.

It assumes you have read [Your first script](your-first-script.md).

## Scene script or object script

Both derive from a shared base that gives them `start()`, `fixedUpdate(float dt)`, `variableUpdate()`,
`stop()`, the `after` and `every` timers, and events. They differ in what else they have.

| Feature | `ScriptBase` | `SceneScript` |
|---------|--------------|---------------|
| Owner | One object | The current scene |
| `transform`, `rigidBody`, `input`, `camera` | Yes | No |
| Collision callbacks | Yes | No |
| Scene-wide callbacks | No | Yes |
| Where you add it | Drag onto an object's Inspector | The Scene Scripts panel |

A scene script has no object, so to change an object it looks one up through `World`, for example
`World.findObjectByName("Door")` and then `World.tryGetTransform`.

A class is one kind or the other. A `SceneScript` class cannot be put on an object, and a `ScriptBase` class
cannot be put on a scene. If you do, the server logs one warning and leaves it unattached.

## Adding a scene script

1. Create the script with Assets, then New Script. The template derives from `ScriptBase`, so edit the file
   and change the base class to `SceneScript`. Then press Play, wait for "Reload successful." in the
   Console, and press Stop. A new script is only compiled while the scene runs, and a reload restarts
   scripts, so `onSceneLoaded` does not run on that first Play.
2. Open Window, then Scene Scripts. The panel docks next to the Inspector under a tab labeled Scripts.
3. Press Add Scene Script and pick the class. You can also drag a script asset onto the panel.
4. Each script shows its exposed fields (`[ExposeToEditor]`, as for object scripts). Up and down arrows
   reorder the list and Remove deletes an entry.

A scene holds at most one scene script of each class. The list is saved with the scene, and the panel's
changes can be undone.

## Order of execution

Scene scripts start before object scripts, run `variableUpdate` and `fixedUpdate` before them every tick in
list order, and stop after them. Reorder the list when one scene script depends on another.

## Scene-wide callbacks

Override any of these on a `SceneScript`. They are `public override void`.

| Method | When |
|--------|------|
| `onSceneLoaded()` | Once, after every script has started, when the scene runs |
| `onSceneUnloading()` | When the scene stops or a script changes scenes, before any script's `stop()` |
| `onObjectSpawned(string uuid)` | An object appeared, once per object in a spawned subtree |
| `onObjectDestroyed(string uuid)` | An object was removed; runs once for each object in a destroyed subtree |
| `onPlayerJoined(int slot)` | A player took a slot. Players already connected get it after loaded |
| `onPlayerLeft(int slot)` | A player left |

They are delivered only while the scene is not stopped. A scene script added while the scene is already
running, or created again by a script reload, misses `onSceneLoaded` and the joins that happened at start.

`World.getPlayerSlots()` returns the slots of the players connected right now, lowest first. Inside
`onPlayerJoined(slot)` it contains `slot`, and inside `onPlayerLeft(slot)` it does not. Call it from `start()` to
catch up after a reload:

```csharp
    private readonly Dictionary<int, int> m_scores = new Dictionary<int, int>();

    public override void start()
    {
        foreach (int slot in World.getPlayerSlots())
        {
            m_scores.TryAdd(slot, 0);
        }
    }
```

The joins are not sent again, because a script such as `PlayerSpawnManager` would give a player a second body.
At the first start of a scene, players already connected get `onPlayerJoined` as well as being in the list, so
make both paths safe to run for the same slot.

## Changing scenes

`World.loadScene(name)` moves the running game to another scene of the project, for example from a lobby to a
level. The change happens at the end of the tick. Every view switches, and players stay connected in their slots.
It returns `false`, and logs an error, when the project has no scene of that name. Loading the current scene
restarts it.

Nothing comes along unless you list it, and that includes the players' bodies. Pass the uuid of each object to
carry. It arrives with its children, where it was in the world, as the same live object: component values, script
fields, timers and event subscriptions are kept, and `start()` does not run again. It replaces an object of the
new scene that has the same uuid, along with that object's children. Preloaded sounds are dropped, so preload again
any a carried script needs.

Collisions and joints start over. A carried script gets no `onCollisionExit` for what it was touching, and gets a new
`onCollisionEnter` for what it touches in the new scene. A carried hinge joint counts its angle, and so its limits,
from where it is at the change.

Terrain dug during a run stays dug on a play server, so restarting a scene does not refill it. An edit server, which
is what the editor plays on, puts it back at each scene change.

The old scene's scripts get `onSceneUnloading`, and the new scene's get `onSceneLoaded` followed by
`onPlayerJoined` for every player, so place carried objects in the new scene's `onSceneLoaded`:

```csharp
using System.Numerics;
using ScriptBridge;

public class LobbyExit : SceneScript
{
    public override void start()
    {
        after(10.0f, () => World.loadScene("Level", World.findObjectByName("Player 1")));
    }
}

public class LevelEntrance : SceneScript
{
    public override void onSceneLoaded()
    {
        string player = World.findObjectByName("Player 1");

        if (World.tryGetTransform(player, out Transform transform))
        {
            transform.setLocalPosition(new Vector3(0, 2, 0));
        }
    }
}
```

In the editor, pressing Stop returns to the scene you pressed Play in.

## Preview members

A `SceneScript` can also override two members that describe how it looks while the scene is stopped. A script that
overrides `preview` gets a Preview box and a Time slider in the editor's [Scripts panel](editor-basics.md#the-viewport).

| Member | What it is |
|--------|------------|
| `preview(float time)` | Sets the scene up for a time from 0 to 1, whose meaning is the script's. It runs on a temporary instance, without `start()`, against a copy of the scene, and the changes are thrown away afterwards |
| `previewStart` | The time to show first |

In a preview, spawns and sounds are ignored and raycasts, casts and overlaps do not find terrain. Changes to static fields and
published events are not undone. A preview gets its own copy of an exposed struct or class, but a list or other
reference the Inspector does not show inside it is the same one the attached script has, so do not change it there.

`DayNightCycle` overrides both: `time` is the time of day, as its Start Time field counts it.

## Events

Scripts of either kind can publish and subscribe to named events. These are protected members, so call them
from inside your class.

- `publish(string eventName, object? payload = null)` runs every subscriber and returns how many ran.
- `subscribe<T>(string eventName, Action<T> handler)` runs the handler when a payload of type `T` arrives.
  A payload of another type is skipped with one warning. There is also an untyped
  `subscribe(string, Action<object?>)`.
- `subscribe` returns a `Subscription`. Keep it and call `unsubscribe()` to stop early.

The rules:

- Names match exactly, and an empty name is refused with a warning.
- Delivery is synchronous. The handlers have all run by the time `publish` returns.
- Subscribe from `start()`. A subscription made from the constructor, or by a script that is not attached,
  is refused with a warning.
- A subscription ends when its script stops or is removed, and all of them end on a script reload. The
  restarted scripts subscribe again in `start()`.
- Each handler runs under its own script's safety net. If one throws, only that script is marked as failed, or
  keeps running if its class has [`[ContinueAfterException]`](your-first-script.md#keeping-a-script-running-after-an-error).
  The publisher and the other subscribers are not affected.
- Handlers may publish further events, but only 16 levels deep. Past that, the publish is refused with a
  warning, which stops loops between scripts.

To call into a scene script directly instead, use `getSceneScript<T>()`, which returns `null` when the scene
has none. `requireSceneScript<T>()` does the same and logs an error once while the script is missing. From
`World`, `World.tryGetSceneScript<T>(out script)` also works. A direct call is not protected by the safety
net, so a throw inside it faults the caller. Events are the safer default.

## Worked example: a score keeper

First, the scene script. Save it as `CoinScoreKeeper.cs`.

```csharp
using System.Collections.Generic;
using ScriptBridge;

public class CoinScoreKeeper : SceneScript
{
    public const string CoinCollected = "coinCollected";

    [ExposeToEditor("Target")]
    private int Target = 5;

    private readonly Dictionary<int, int> m_scores = new Dictionary<int, int>();

    public override void start()
    {
        subscribe<int>(CoinCollected, onCoinCollected);
    }

    public override void onSceneLoaded()
    {
        m_scores.Clear();
        Log.info($"Collect {Target} coins to win.");
    }

    public override void onPlayerLeft(int slot)
    {
        m_scores.Remove(slot);
    }

    private void onCoinCollected(int slot)
    {
        m_scores.TryGetValue(slot, out int score);
        score++;
        m_scores[slot] = score;

        int total = 0;
        foreach (int value in m_scores.Values)
        {
            total += value;
        }

        Log.info($"Player {slot} has {score} coin(s). Total collected: {total}.");

        if (score >= Target)
        {
            Log.info($"Player {slot} wins!");
        }
    }
}
```

Next, change the coin from the previous guide so it publishes instead of only logging. Replace
`onCollisionEnter` in `BobbingCoin.cs` with:

```csharp
    public override void onCollisionEnter(string otherUuid)
    {
        if (m_collected || !World.tryGetPlayerController(otherUuid, out PlayerController player))
        {
            return;
        }

        m_collected = true;

        if (publish(CoinScoreKeeper.CoinCollected, player.getPlayerSlot()) == 0)
        {
            Log.warn("Nobody is listening for coin pickups. Add CoinScoreKeeper in the Scene Scripts panel.");
        }

        World.destroy(EntityId);
    }
```

Add `CoinScoreKeeper` in the Scene Scripts panel. If it is new, run the compile cycle described above
first. Then press Play, and walk through coins. The Console prints a
running total each time. Because the keeper starts before any object script, it is already subscribed when
the first coin is touched. The payload is a plain `int`, so `subscribe<int>` matches it. For richer data,
define a small class and publish an instance of it, then subscribe with that class as `T`.

## Tips

- Keep event names in one place, such as a `const string` on the receiving class, so a typo is a compile
  error instead of a silent miss.
- A publish that returns 0 means no live subscriber ran. Logging it, as above, finds missing wiring fast.
