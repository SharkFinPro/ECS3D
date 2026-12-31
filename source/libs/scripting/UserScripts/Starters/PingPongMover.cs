// Moves between its start and start + Offset (both in its parent's frame), pausing at each end with `after`, and
// can carry bodies resting on top by how far it moves them in the world.
using System;
using System.Collections.Generic;
using System.Numerics;
using ScriptBridge;

public class PingPongMover : ScriptBase
{
    // Local: in the parent's frame, like the position it starts from.
    [ExposeToEditor("Offset")]
    private Vector3 m_offset = new Vector3(0.0f, 4.0f, 0.0f);

    // Units per second along the offset.
    [ExposeToEditor("Speed")]
    private float m_speed = 2.0f;

    [ExposeToEditor("Pause Seconds")]
    private float m_pauseSeconds = 1.0f;

    // Smoothstep on each leg's progress; the leg takes the same time either way.
    [ExposeToEditor("Ease")]
    private bool m_ease = true;

    // Moves the position of bodies resting on top by the platform's own displacement. Turn off for a platform
    // that should shove players instead.
    [ExposeToEditor("Carry Riders")]
    private bool m_carryRiders = true;

    private Vector3 m_start = Vector3.Zero;
    private Vector3 m_current = Vector3.Zero;
    private float m_progress;
    private float m_direction = 1.0f;
    private bool m_paused;
    private bool m_pausePending;

    // The touching colliders that belong to a RigidBody, their own or an ancestor's.
    private readonly List<string> m_riders = new List<string>();

    public override void start()
    {
        m_start = transform.getLocalPosition();
        m_current = m_start;
        m_progress = 0.0f;
        m_direction = 1.0f;
        m_paused = false;
        m_pausePending = false;
        m_riders.Clear();

        if (StarterUtils.hasDynamicBody(EntityId))
        {
            Log.warn("PingPongMover: this object has a RigidBody, so physics and the script will fight over " +
                     "its position. Use it on a kinematic body or an object without one.");
        }
    }

    public override void fixedUpdate(float dt)
    {
        // Timers tick before fixedUpdate, so scheduling on the tick after arrival makes the hold last the full
        // Pause Seconds instead of a tick less.
        if (m_pausePending)
        {
            m_pausePending = false;
            after(m_pauseSeconds, () => m_paused = false);
        }

        Vector3 displacement = Vector3.Zero;
        float length = m_offset.Length();
        if (!m_paused && length > 1e-4f && m_speed > 0.0f)
        {
            m_progress += m_direction * m_speed * dt / length;
            if (m_progress >= 1.0f || m_progress <= 0.0f)
            {
                m_progress = Math.Clamp(m_progress, 0.0f, 1.0f);
                m_direction = -m_direction;
                m_paused = m_pauseSeconds > 0.0f;
                m_pausePending = m_paused;
            }

            float shaped = m_ease ? m_progress * m_progress * (3.0f - 2.0f * m_progress) : m_progress;
            // Only the path step is measured: not a moving parent, nor the snap back from a move made by others.
            transform.setLocalPosition(m_current);
            Vector3 before = transform.getWorldPosition();
            m_current = m_start + m_offset * shaped;
            transform.setLocalPosition(m_current);
            displacement = transform.getWorldPosition() - before;
        }

        // Physics carries what rides this object's own kinematic body. An ancestor's body does not move with this
        // object's own path, so there the script carries.
        bool scriptCarries = m_carryRiders && !(World.hasComponent(EntityId, "RigidBody") &&
                                                World.tryGetRigidBody(EntityId, out RigidBody own) && own.getKinematic());
        if (scriptCarries && displacement != Vector3.Zero && m_riders.Count > 0)
        {
            carryRiders(displacement);
        }
    }

    public override void onCollisionEnter(string otherUuid)
    {
        if (!m_riders.Contains(otherUuid) && bodyOf(otherUuid).Length > 0)
        {
            m_riders.Add(otherUuid);
        }
    }

    public override void onCollisionExit(string otherUuid)
    {
        m_riders.Remove(otherUuid);
    }

    // The nearest of this object and its ancestors with a RigidBody of its own, "" for none.
    private static string bodyOf(string uuid)
    {
        while (uuid.Length > 0 && !World.hasComponent(uuid, "RigidBody"))
        {
            uuid = World.getParent(uuid);
        }

        return uuid;
    }

    // A Box collider gives the top exactly: its offset plus its size, both times the Y scale (an upright platform is
    // assumed). Any other shape falls back to the Y scale alone, which is a half-extent.
    private float topHeight()
    {
        float height = transform.getWorldPosition().Y;
        if (World.tryGetCollider(EntityId, out Collider collider) && collider.getShape() == ColliderShape.Box &&
            collider.tryGetBoxOffset(out Vector3 offset) && collider.tryGetBoxSize(out Vector3 size))
        {
            return height + (offset.Y + size.Y) * transform.getWorldScale().Y;
        }

        return height + transform.getWorldScale().Y;
    }

    private void carryRiders(Vector3 displacement)
    {
        Dictionary<string, Transform> onTop = bodiesOnTop();
        foreach ((string uuid, Transform rider) in onTop)
        {
            if (!movedWithAncestor(uuid, onTop))
            {
                rider.setWorldPosition(rider.getWorldPosition() + displacement);
            }
        }
    }

    // The bodies with a collider on top, read before any of them moves. Destroyed colliders are forgotten.
    private Dictionary<string, Transform> bodiesOnTop()
    {
        float top = topHeight();
        var onTop = new Dictionary<string, Transform>();
        for (int i = m_riders.Count - 1; i >= 0; i--)
        {
            if (!World.tryGetTransform(m_riders[i], out Transform touching))
            {
                m_riders.RemoveAt(i);
            }
            else if (touching.getWorldPosition().Y >= top)
            {
                string body = bodyOf(m_riders[i]);
                if (World.tryGetTransform(body, out Transform bodyTransform))
                {
                    onTop[body] = bodyTransform;
                }
            }
        }

        return onTop;
    }

    // A child moves with its parent, so under this platform or another carried rider it must not be moved again.
    // A Transform composes only with its immediate parent's, so the chain ends at an ancestor without one.
    private bool movedWithAncestor(string uuid, Dictionary<string, Transform> carried)
    {
        for (string parent = World.getParent(uuid); World.tryGetTransform(parent, out _);
             parent = World.getParent(parent))
        {
            if (parent == EntityId || carried.ContainsKey(parent))
            {
                return true;
            }
        }

        return false;
    }
}
