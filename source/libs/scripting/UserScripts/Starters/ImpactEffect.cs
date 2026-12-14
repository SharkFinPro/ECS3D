// Goes on a static floor: plays a particle effect where a body lands on it, such as a dust puff.
// Bodies are limited by a per-body cooldown and a global rate cap so a pile of them cannot flood the server.
using System;
using System.Collections.Generic;
using System.Numerics;
using ScriptBridge;

public class ImpactEffect : ScriptBase
{
    // A particle effect spawned where a body lands; empty does nothing.
    [ExposeToEditor("Effect")]
    [ParticleEffectReference]
    private string m_effect = "";

    // Seconds after which the spawned effect is destroyed; a looping effect needs it.
    // 0 leaves a one-shot to finish by itself.
    [ExposeToEditor("Play Seconds")]
    private float m_playSeconds = 0.0f;

    // Seconds of fixed time before the same body can raise another effect; a bouncing body re-enters contact.
    [ExposeToEditor("Body Cooldown")]
    private float m_bodyCooldown = 1.0f;

    // Effects per second over all bodies on this floor; 0 or less turns the script off.
    [ExposeToEditor("Max Per Second")]
    private float m_maxPerSecond = 6.0f;

    private double m_time = 0.0;
    private float m_tokens = 0.0f;
    private bool m_bucketReady = false;
    private bool m_warnedBadEffect = false;
    private readonly Dictionary<string, double> m_readyAt = new();

    public override void fixedUpdate(float dt)
    {
        m_time += dt;

        ensureBucket();
        m_tokens = MathF.Max(0.0f, MathF.Min(capacity(), m_tokens + dt * m_maxPerSecond));
    }

    public override void onCollisionEnter(string otherUuid)
    {
        if (m_effect.Length == 0 || m_maxPerSecond <= 0.0f || !World.tryGetRigidBody(otherUuid, out RigidBody _))
        {
            return;
        }

        if (m_readyAt.TryGetValue(otherUuid, out double readyAt) && m_time < readyAt)
        {
            return;
        }

        ensureBucket();
        if (m_tokens < 1.0f || !World.tryGetTransform(otherUuid, out Transform other))
        {
            return;
        }

        pruneExpired();
        m_tokens -= 1.0f;
        m_readyAt[otherUuid] = m_time + m_bodyCooldown;

        Vector3 position = other.getPosition();
        Vector3 point = World.raycast(position, -Vector3.UnitY, 20.0f, out RaycastHit hit, 0xFFFFFFFFu, otherUuid) &&
                        hit.objectUuid == EntityId
            ? hit.point
            : position;

        string id = World.spawnEffect(m_effect, point);
        if (id.Length == 0)
        {
            if (!m_warnedBadEffect)
            {
                m_warnedBadEffect = true;
                Log.warn($"ImpactEffect: effect '{m_effect}' could not be spawned; check the Effect uuid.");
            }

            return;
        }

        if (m_playSeconds > 0.0f)
        {
            after(m_playSeconds, () => World.destroy(id));
        }
    }

    private float capacity() => MathF.Max(1.0f, m_maxPerSecond);

    // Lazy so a fresh script allows an immediate first effect whatever Max Per Second is set to.
    private void ensureBucket()
    {
        if (m_bucketReady)
        {
            return;
        }

        m_bucketReady = true;
        m_tokens = capacity();
    }

    private void pruneExpired()
    {
        List<string>? expired = null;
        foreach (KeyValuePair<string, double> entry in m_readyAt)
        {
            if (entry.Value <= m_time)
            {
                (expired ??= new List<string>()).Add(entry.Key);
            }
        }

        if (expired == null)
        {
            return;
        }

        foreach (string uuid in expired)
        {
            m_readyAt.Remove(uuid);
        }
    }
}
