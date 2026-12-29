// Demonstrates parenting: a key picks up the nearest rigid body, carries it with this object and drops it again.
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
            m_held = "";
        }

        if (m_held.Length == 0)
        {
            if (pressed)
            {
                pickUp();
            }
        }
        else if (pressed)
        {
            drop();
        }
        else
        {
            hold();
        }
    }

    private void pickUp()
    {
        string target = nearestBody();
        if (target.Length == 0 || !World.setParent(target, EntityId) ||
            !World.tryGetRigidBody(target, out RigidBody body))
        {
            return;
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
    }

    // The nearest object in reach that has a rigid body of its own and is not already someone's child.
    private string nearestBody()
    {
        Vector3 position = transform.getPosition();
        string nearest = "";
        float nearestDistance = float.MaxValue;

        foreach (string uuid in overlapSphere(position, m_reach))
        {
            // Another player's body is never carried off.
            if (World.getParent(uuid).Length > 0 || World.hasComponent(uuid, "PlayerController") ||
                !World.hasComponent(uuid, "RigidBody") ||
                !World.tryGetTransform(uuid, out Transform other))
            {
                continue;
            }

            float distance = Vector3.DistanceSquared(position, other.getPosition());
            if (distance < nearestDistance)
            {
                nearest = uuid;
                nearestDistance = distance;
            }
        }

        return nearest;
    }

    // Physics keeps moving a parented body, so it is put back and stopped every tick.
    private void hold()
    {
        if (World.tryGetTransform(m_held, out Transform heldTransform))
        {
            heldTransform.setPosition(m_holdOffset);
        }

        if (World.tryGetRigidBody(m_held, out RigidBody body))
        {
            body.setVelocity(Vector3.Zero);
            body.setAngularVelocity(Vector3.Zero);
        }
    }

    private void drop()
    {
        if (World.tryGetRigidBody(m_held, out RigidBody body))
        {
            body.setDoGravity(m_heldGravity);
        }

        if (World.tryGetCollider(m_held, out Collider collider))
        {
            collider.setIsTrigger(m_heldTrigger);
        }

        World.setParent(m_held, "");
        m_held = "";
    }
}
