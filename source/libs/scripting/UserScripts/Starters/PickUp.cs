// Demonstrates parenting: a key picks up the nearest rigid body, carries it with this object and drops it again.
using System;
using System.Collections.Generic;
using System.Numerics;
using ScriptBridge;

public class PickUp : ScriptBase
{
    [ExposeToEditor("Pick Up Key")]
    private string m_key = "E";

    [ExposeToEditor("Reach")]
    private float m_reach = 4.0f;

    // Where the carried object sits, in this object's frame.
    [ExposeToEditor("Hold Offset")]
    private Vector3 m_holdOffset = new Vector3(0.0f, 0.5f, -2.0f);

    private readonly KeyBinding m_binding = new KeyBinding("PickUp Pick Up Key");

    // The carried object's uuid, "" while empty-handed.
    private string m_held = "";

    private bool m_heldGravity;
    private bool m_heldTrigger;

    public override void fixedUpdate(float dt)
    {
        Key? key = m_binding.refresh(m_key);
        bool pressed = key != null && input.wasPressedThisTick(key.Value);

        // Destroyed, or moved away by something else.
        if (m_held.Length > 0 && World.getParent(m_held) != EntityId)
        {
            release();
        }

        if (m_held.Length > 0)
        {
            // Placed first, so a drop uses this tick's view.
            hold();
            if (pressed)
            {
                release();
            }
        }
        else if (pressed)
        {
            pickUp();
        }
    }

    // Also runs when the script is removed or reloaded and when the scene stops.
    public override void stop() => release();

    private void pickUp()
    {
        foreach (string target in candidates())
        {
            // A refused move leaves the next nearest to try.
            if (!World.tryGetRigidBody(target, out RigidBody body) || !World.setParent(target, EntityId))
            {
                continue;
            }

            m_held = target;
            m_heldGravity = body.getDoGravity();
            body.setDoGravity(false);

            // A trigger, so the carried object does not push whoever carries it.
            if (World.tryGetCollider(target, out Collider collider))
            {
                m_heldTrigger = collider.getIsTrigger();
                collider.setIsTrigger(true);
            }

            hold();
            return;
        }
    }

    // The objects in reach that can be carried, nearest first.
    private List<string> candidates()
    {
        Vector3 position = transform.getWorldPosition();
        var found = new List<(float distance, string uuid)>();

        foreach (string uuid in overlapSphere(position, m_reach))
        {
            if (canCarry(uuid) && World.tryGetTransform(uuid, out Transform other))
            {
                found.Add((Vector3.DistanceSquared(position, other.getWorldPosition()), uuid));
            }
        }

        found.Sort((first, second) => first.distance.CompareTo(second.distance));
        return found.ConvertAll(candidate => candidate.uuid);
    }

    // A free body without children or joints of its own. Another player's body is never carried off.
    private static bool canCarry(string uuid) =>
        World.getParent(uuid).Length == 0 && World.getChildren(uuid).Length == 0 &&
        World.hasComponent(uuid, "RigidBody") && !World.hasComponent(uuid, "PlayerController") &&
        !World.hasComponent(uuid, "HingeJoint") && !World.hasComponent(uuid, "FixedJoint");

    // Physics keeps moving a parented body, so it is put back and stopped every tick.
    private void hold()
    {
        if (World.tryGetTransform(m_held, out Transform heldTransform))
        {
            heldTransform.setLocalPosition(m_holdOffset);
            stopShort(heldTransform);
        }

        if (World.tryGetRigidBody(m_held, out RigidBody body))
        {
            body.setVelocity(Vector3.Zero);
            body.setAngularVelocity(Vector3.Zero);
        }
    }

    // Pulls the body toward this object, short of a floor or wall in the way by the body's scale, so a drop does
    // not start inside or beyond it.
    private void stopShort(Transform heldTransform)
    {
        Vector3 origin = transform.getWorldPosition();
        Vector3 toHeld = heldTransform.getWorldPosition() - origin;
        float distance = toHeld.Length();

        Vector3 scale = Vector3.Abs(heldTransform.getWorldScale());
        float clearance = MathF.Max(scale.X, MathF.Max(scale.Y, scale.Z));

        // The carried body is a trigger, which the ray passes through.
        if (distance > 0.0f && raycast(origin, toHeld, distance + clearance, out RaycastHit hit))
        {
            heldTransform.setLocalPosition(m_holdOffset * (MathF.Max(hit.distance - clearance, 0.0f) / distance));
        }
    }

    // Gives the carried body back as it was, and moves it to the scene root if it is still carried.
    private void release()
    {
        if (m_held.Length > 0 && World.objectExists(m_held))
        {
            if (World.tryGetRigidBody(m_held, out RigidBody body))
            {
                body.setDoGravity(m_heldGravity);
            }

            if (World.tryGetCollider(m_held, out Collider collider))
            {
                collider.setIsTrigger(m_heldTrigger);
            }

            // A carrier destroyed with its children kept has already handed the body to its own parent.
            if (World.getParent(m_held) == EntityId || !World.objectExists(EntityId))
            {
                World.setParent(m_held, "");
            }
        }

        m_held = "";
    }
}
