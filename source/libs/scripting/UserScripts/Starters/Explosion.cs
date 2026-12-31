// Demonstrates sphere overlap queries and one-shot velocity changes: a key press or a timer blows bodies outward.
using System;
using System.Numerics;
using ScriptBridge;

public class Explosion : ScriptBase
{
    [ExposeToEditor("Key")]
    private string m_key = "E";

    [ExposeToEditor("Radius")]
    private float m_radius = 7.0f;

    // Meters per second at the center; it falls off linearly to zero at the edge.
    [ExposeToEditor("Strength")]
    private float m_strength = 3.6f;

    [ExposeToEditor("Upward Bias")]
    private float m_upwardBias = 0.3f;

    [ExposeToEditor("Cooldown")]
    private float m_cooldown = 1.5f;

    // Seconds between automatic blasts; 0 turns the timer off.
    [ExposeToEditor("Fire Every")]
    private float m_fireEvery = 0.0f;

    // A particle effect spawned at the center on each blast; empty spawns none.
    [ExposeToEditor("Effect")]
    [ParticleEffectReference]
    private string m_effect = "";

    private readonly KeyBinding m_keyBinding = new KeyBinding("Explosion Key");

    private float m_cooldownLeft = 0.0f;

    private float m_sinceFire = 0.0f;

    private bool m_warnedBadEffect = false;

    public override void fixedUpdate(float dt)
    {
        m_cooldownLeft = MathF.Max(0.0f, m_cooldownLeft - dt);

        Key? key = m_keyBinding.refresh(m_key);
        bool pressed = key != null && InputUtils.wasPressedThisTick(key.Value);

        bool timerDue = false;
        if (m_fireEvery > 0.0f)
        {
            m_sinceFire += dt;
            timerDue = m_sinceFire >= m_fireEvery;
        }

        if ((pressed || timerDue) && m_cooldownLeft <= 0.0f)
        {
            detonate();
            m_cooldownLeft = m_cooldown;
            m_sinceFire = 0.0f;
        }
    }

    private void detonate()
    {
        if (m_radius <= 0.0f)
        {
            return;
        }

        Vector3 center = transform.getWorldPosition();
        if (m_effect.Length > 0 && World.spawnEffect(m_effect, center).Length == 0 && !m_warnedBadEffect)
        {
            m_warnedBadEffect = true;
            Log.warn($"Explosion: effect '{m_effect}' could not be spawned; check the Effect uuid.");
        }

        int hit = 0;

        foreach (string other in overlapSphere(center, m_radius))
        {
            if (other == EntityId ||
                !World.tryGetRigidBody(other, out RigidBody body) ||
                !World.tryGetTransform(other, out Transform otherTransform))
            {
                continue;
            }

            Vector3 position = otherTransform.getWorldPosition();

            Vector3 offset = position - center;
            float distance = offset.Length();
            float magnitude = m_strength * MathF.Max(0.0f, 1.0f - distance / m_radius);
            if (magnitude <= 0.0f)
            {
                continue;
            }

            ++hit;
            // A center moved off the transform takes the push itself, so the blast does not spin the body.
            Vector3 at = body.getCenterOfMass() == Vector3.Zero ? position : body.getWorldCenterOfMass();
            body.applyForce(blastDirection(offset, distance) * magnitude, at, ForceMode.VelocityChange);
        }

        Log.info($"Explosion hit {hit} bodies");
    }

    private Vector3 blastDirection(Vector3 offset, float distance)
    {
        Vector3 away = distance < 1e-5f ? Vector3.UnitY : offset / distance;
        Vector3 tilted = away + Vector3.UnitY * m_upwardBias;

        return tilted.LengthSquared() < 1e-8f ? away : Vector3.Normalize(tilted);
    }
}
