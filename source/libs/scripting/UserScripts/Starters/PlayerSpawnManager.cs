// Scene script: gives every joining player a body, adopting a placed one or spawning the player prefab.
// A spawned body is destroyed when its player leaves, so a slot switch (leave, then join) respawns it.
// A spawned body is named "Player <slot>"; an adopted placed body keeps its own name.
// Saved Players carries what is tracked across a script reload, which creates the script again.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Numerics;
using ScriptBridge;

public class PlayerSpawnManager : SceneScript
{
    [ExposeToEditor("Player Prefab")]
    [PrefabReference]
    private string m_playerPrefab = "9c7f0e83-4d16-4b52-a09e-27f5b3d81c6a";

    [ExposeToEditor("Spawn Point Prefix")]
    private string m_spawnPointPrefix = "SpawnPoint";

    [ExposeToEditor("Spawn Height")]
    private float m_spawnHeight = 1.0f;

    [ExposeToEditor("Respawn Below Y")]
    private float m_respawnBelowY = -20.0f;

    [ExposeToEditor("Tint Players")]
    private bool m_tintPlayers = false;

    // Written by the script: "slot,uuid,spawned,point,x,y,z" per player, joined by ';'.
    [ExposeToEditor("Saved Players")]
    private string m_savedPlayers = "";

    // Slot colors, cycling for slot 4 and up: palette_red, palette_blue, palette_green, palette_orange.
    private static readonly string[] SlotTextures =
    {
        "7c8c01db-771f-4048-94c2-004b8d19e7aa",
        "66a8a6fc-d151-4567-9ce5-2e17cc675fe0",
        "c5eee5e6-9bd0-4f9b-977f-b9220a21a630",
        "ea184ad8-ca64-48cd-b69e-92bcb4649158"
    };

    private const float RespawnDelaySeconds = 2.0f;
    private const float LapHeight = 3.0f;

    private sealed class Tracked
    {
        public string Uuid = "";
        public bool Spawned;
        public Vector3 Home;
        public int Point = -1;
        public bool RespawnPending;
    }

    private readonly Dictionary<int, Tracked> m_players = new();
    private bool m_warnedNoSpawnPoints;
    private int m_ticksUntilAdopt = -1;

    // At the first scene start nothing is saved and no one has joined yet, so both steps find nothing to do.
    public override void start()
    {
        restorePlayers();
        m_ticksUntilAdopt = 1;
    }

    // Whatever an earlier run saved names bodies this run does not have.
    public override void onSceneLoaded()
    {
        m_players.Clear();
        savePlayers();
    }

    // A join takes the spawn point with the fewest live players on it, so churn does not raise the spawn height.
    public override void onPlayerJoined(int slot)
    {
        if (m_players.TryGetValue(slot, out var known) && World.objectExists(known.Uuid))
        {
            return;
        }

        var points = findSpawnPoints();
        string placed = StarterUtils.findPlayerBody(slot);
        if (placed.Length > 0)
        {
            Vector3 home = World.tryGetTransform(placed, out Transform transform)
                ? transform.getPosition()
                : Vector3.Zero;
            m_players[slot] = new Tracked { Uuid = placed, Spawned = false, Home = home, Point = nearestPoint(points, home) };
            savePlayers();
            publish(StarterEvents.PlayerSpawned, new PlayerSpawnedEvent { Slot = slot, Uuid = placed });
            return;
        }

        var entry = new Tracked();
        chooseHome(points, entry);
        m_players[slot] = entry;
        spawnBody(slot, entry);
    }

    public override void onPlayerLeft(int slot)
    {
        if (!m_players.Remove(slot, out var entry))
        {
            return;
        }

        savePlayers();
        if (entry.Spawned && entry.Uuid.Length > 0)
        {
            World.destroy(entry.Uuid);
        }
    }

    public override void fixedUpdate(float dt)
    {
        // Waits a tick after start(), so scripts listed after this one have subscribed to playerSpawned.
        if (m_ticksUntilAdopt >= 0 && m_ticksUntilAdopt-- == 0)
        {
            adoptConnectedPlayers();
        }

        foreach (var pair in m_players)
        {
            Tracked entry = pair.Value;
            if (entry.RespawnPending)
            {
                continue;
            }

            if (!World.objectExists(entry.Uuid))
            {
                scheduleRespawn(pair.Key, entry);
            }
            else if (World.tryGetTransform(entry.Uuid, out Transform transform) &&
                     transform.getPosition().Y < m_respawnBelowY)
            {
                returnHome(entry, transform);
            }
        }
    }

    private void adoptConnectedPlayers()
    {
        foreach (int slot in World.getPlayerSlots())
        {
            if (!m_players.ContainsKey(slot))
            {
                onPlayerJoined(slot);
            }
        }
    }

    // A player who left while no instance was listening takes the body spawned for them along.
    private void restorePlayers()
    {
        var held = new HashSet<int>(World.getPlayerSlots());
        foreach (string record in m_savedPlayers.Split(';', StringSplitOptions.RemoveEmptyEntries))
        {
            if (!tryParse(record, out int slot, out Tracked entry))
            {
                continue;
            }

            bool exists = World.objectExists(entry.Uuid);
            if (exists && holdsAnotherSlot(entry.Uuid, slot))
            {
                continue;
            }

            if (held.Contains(slot))
            {
                m_players[slot] = entry;
            }
            else if (exists && entry.Spawned)
            {
                World.destroy(entry.Uuid);
            }
        }

        savePlayers();
    }

    // A prefab without a PlayerController is still the body it was spawned as.
    private static bool holdsAnotherSlot(string uuid, int slot)
    {
        return World.tryGetPlayerController(uuid, out PlayerController controller) &&
               controller.getPlayerSlot() != slot;
    }

    private void savePlayers()
    {
        var records = new List<string>(m_players.Count);
        foreach (var (slot, entry) in m_players)
        {
            records.Add(string.Create(CultureInfo.InvariantCulture,
                $"{slot},{entry.Uuid},{(entry.Spawned ? 1 : 0)},{entry.Point},{entry.Home.X},{entry.Home.Y},{entry.Home.Z}"));
        }

        m_savedPlayers = string.Join(';', records);
    }

    private static bool tryParse(string record, out int slot, out Tracked entry)
    {
        entry = new Tracked();
        slot = -1;
        string[] parts = record.Split(',');
        var culture = CultureInfo.InvariantCulture;
        if (parts.Length != 7 ||
            !int.TryParse(parts[0], NumberStyles.Integer, culture, out slot) ||
            !int.TryParse(parts[3], NumberStyles.Integer, culture, out int point) ||
            !float.TryParse(parts[4], NumberStyles.Float, culture, out float x) ||
            !float.TryParse(parts[5], NumberStyles.Float, culture, out float y) ||
            !float.TryParse(parts[6], NumberStyles.Float, culture, out float z))
        {
            return false;
        }

        entry = new Tracked
        {
            Uuid = parts[1], Spawned = parts[2] == "1", Point = point, Home = new Vector3(x, y, z)
        };
        return true;
    }

    private void scheduleRespawn(int slot, Tracked entry)
    {
        entry.RespawnPending = true;
        after(RespawnDelaySeconds, () =>
        {
            entry.RespawnPending = false;
            if (m_players.TryGetValue(slot, out var current) && ReferenceEquals(current, entry))
            {
                spawnBody(slot, entry);
            }
        });
    }

    private void returnHome(Tracked entry, Transform transform)
    {
        transform.setPosition(entry.Home);
        if (World.tryGetRigidBody(entry.Uuid, out RigidBody body))
        {
            body.setVelocity(Vector3.Zero);
            body.setAngularVelocity(Vector3.Zero);
        }
    }

    // A failed spawn drops the player so it is not retried every two seconds.
    private void spawnBody(int slot, Tracked entry)
    {
        string uuid = World.spawnPrefab(m_playerPrefab, entry.Home);
        if (uuid.Length == 0)
        {
            Log.warn($"PlayerSpawnManager: could not spawn prefab '{m_playerPrefab}' for player {slot}.");
            m_players.Remove(slot);
            savePlayers();
            return;
        }

        entry.Uuid = uuid;
        entry.Spawned = true;
        savePlayers();
        World.setObjectName(uuid, $"Player {slot}");
        if (World.tryGetPlayerController(uuid, out PlayerController controller))
        {
            controller.setPlayerSlot(slot);
        }

        if (m_tintPlayers && World.tryGetModelRenderer(uuid, out ModelRenderer renderer))
        {
            renderer.setTexture(SlotTextures[slot % SlotTextures.Length]);
        }

        publish(StarterEvents.PlayerSpawned, new PlayerSpawnedEvent { Slot = slot, Uuid = uuid });
    }

    // Ties go to the lowest index; each live player already on the point lifts the newcomer LapHeight.
    private void chooseHome(List<Vector3> points, Tracked entry)
    {
        if (points.Count == 0)
        {
            if (!m_warnedNoSpawnPoints)
            {
                m_warnedNoSpawnPoints = true;
                Log.warn($"PlayerSpawnManager: no objects named '{m_spawnPointPrefix}...' were found; " +
                         "spawning players at the origin.");
            }

            entry.Home = new Vector3(0.0f, m_spawnHeight, 0.0f);
            return;
        }

        int best = 0;
        int bestCount = int.MaxValue;
        for (int i = 0; i < points.Count; i++)
        {
            int count = livePlayersOn(i);
            if (count < bestCount)
            {
                best = i;
                bestCount = count;
            }
        }

        entry.Point = best;
        entry.Home = points[best] + new Vector3(0.0f, m_spawnHeight + LapHeight * bestCount, 0.0f);
    }

    private int livePlayersOn(int point)
    {
        int count = 0;
        foreach (var other in m_players.Values)
        {
            if (other.Point == point && other.Uuid.Length > 0 && World.objectExists(other.Uuid))
            {
                count++;
            }
        }

        return count;
    }

    // A placed player counts toward the spawn point it stands on, if any is within a unit horizontally.
    private static int nearestPoint(List<Vector3> points, Vector3 position)
    {
        int best = -1;
        float bestDistance = 1.0f;
        for (int i = 0; i < points.Count; i++)
        {
            float distance = Vector2.Distance(new Vector2(points[i].X, points[i].Z), new Vector2(position.X, position.Z));
            if (distance <= bestDistance)
            {
                best = i;
                bestDistance = distance;
            }
        }

        return best;
    }

    private List<Vector3> findSpawnPoints()
    {
        var named = new List<(string Name, Vector3 Position)>();
        if (m_spawnPointPrefix.Length > 0)
        {
            foreach (string uuid in World.getAllObjects())
            {
                string name = World.getObjectName(uuid);
                if (name.StartsWith(m_spawnPointPrefix, StringComparison.Ordinal) &&
                    World.tryGetTransform(uuid, out Transform transform))
                {
                    named.Add((name, transform.getPosition()));
                }
            }
        }

        named.Sort((a, b) => string.CompareOrdinal(a.Name, b.Name));
        var positions = new List<Vector3>(named.Count);
        foreach (var item in named)
        {
            positions.Add(item.Position);
        }

        return positions;
    }
}
