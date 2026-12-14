// Goes on a static floor, ramp or terrain: plays a particle effect where bodies land on it and leaves a trail of it
// behind bodies that slide or roll along it.
using System;
using System.Collections.Generic;
using System.Numerics;
using ScriptBridge;

public class ContactEffect : ScriptBase
{
    // A particle effect spawned where a body lands and along its trail; empty does nothing.
    [ExposeToEditor("Effect")]
    [ParticleEffectReference]
    private string m_effect = "";

    // A body that has not touched this object for at least this long raises the effect when it touches down.
    // Shorter separations (bounces, contact flicker of a resting body) raise nothing.
    [ExposeToEditor("Landing After")]
    private float m_landingAfter = 0.3f;

    // Meters a touching body travels per trail effect; 0 or less turns trails off.
    [ExposeToEditor("Trail Spacing")]
    private float m_trailSpacing = 0.2f;

    // Meters per second; slower bodies leave no trail and their distance does not accumulate.
    [ExposeToEditor("Min Trail Speed")]
    private float m_minTrailSpeed = 0.8f;

    // Effects per second over all bodies on this object; 0 or less turns the script off.
    [ExposeToEditor("Max Per Second")]
    private float m_maxPerSecond = 20.0f;

    // Seconds after which a spawned effect is destroyed if it still exists, so a looping effect cannot pile up.
    // 0 never destroys.
    [ExposeToEditor("Destroy After")]
    private float m_destroyAfter = 3.0f;

    private sealed class Contact
    {
        public double lastTouch;
        public float distance;
    }

    private const double ForgetAfter = 5.0;
    private const double PruneEvery = 1.0;

    private double m_time = 0.0;
    private double m_nextPrune = PruneEvery;
    private float m_lastDt = 1.0f / 60.0f;
    private float m_tokens = 0.0f;
    private bool m_bucketReady = false;
    private bool m_warnedBadEffect = false;
    private readonly Dictionary<string, Contact> m_contacts = new();

    public override void fixedUpdate(float dt)
    {
        m_time += dt;
        m_lastDt = dt;

        ensureBucket();
        m_tokens = MathF.Max(0.0f, MathF.Min(capacity(), m_tokens + dt * m_maxPerSecond));

        if (m_time >= m_nextPrune)
        {
            m_nextPrune = m_time + PruneEvery;
            pruneForgotten();
        }
    }

    public override void onCollisionEnter(string otherUuid)
    {
        if (!accepts(otherUuid, out _))
        {
            return;
        }

        bool landing = !m_contacts.TryGetValue(otherUuid, out Contact? contact) ||
                       m_time - contact.lastTouch >= m_landingAfter;
        if (landing)
        {
            spawnAt(otherUuid);
        }

        m_contacts[otherUuid] = new Contact { lastTouch = m_time };
    }

    public override void onCollisionStay(string otherUuid)
    {
        if (!accepts(otherUuid, out RigidBody body))
        {
            return;
        }

        if (!m_contacts.TryGetValue(otherUuid, out Contact? contact))
        {
            contact = new Contact();
            m_contacts[otherUuid] = contact;
        }

        contact.lastTouch = m_time;

        if (m_trailSpacing > 0.0f)
        {
            extendTrail(otherUuid, contact, body.getVelocity().Length());
        }
    }

    public override void onCollisionExit(string otherUuid)
    {
        if (m_contacts.TryGetValue(otherUuid, out Contact? contact))
        {
            contact.lastTouch = m_time;
        }
    }

    private bool accepts(string otherUuid, out RigidBody body)
    {
        body = null!;
        // A player is skipped: a first-person camera sits inside its own landing puff.
        return m_effect.Length > 0 && m_maxPerSecond > 0.0f && World.tryGetRigidBody(otherUuid, out body) &&
               !World.tryGetPlayerController(otherUuid, out _);
    }

    private void extendTrail(string otherUuid, Contact contact, float speed)
    {
        if (speed < m_minTrailSpeed)
        {
            return;
        }

        contact.distance += speed * m_lastDt;
        if (contact.distance < m_trailSpacing)
        {
            return;
        }

        // Without a token the distance waits at the spacing so the effect fires as soon as one is back.
        contact.distance = spawnAt(otherUuid) ? contact.distance % m_trailSpacing : m_trailSpacing;
    }

    // Returns false when no effect was attempted: the bucket is empty or the body has no Transform.
    private bool spawnAt(string otherUuid)
    {
        ensureBucket();
        if (m_tokens < 1.0f || !World.tryGetTransform(otherUuid, out Transform other))
        {
            return false;
        }

        m_tokens -= 1.0f;

        Vector3 position = other.getPosition();
        Vector3 point = World.raycast(position, -Vector3.UnitY, 20.0f, out RaycastHit hit, 0xFFFFFFFFu, otherUuid) &&
                        hit.objectUuid == EntityId
            ? hit.point
            : position;

        string id = World.spawnEffect(m_effect, point);
        if (id.Length == 0)
        {
            warnBadEffect();
        }
        else if (m_destroyAfter > 0.0f)
        {
            after(m_destroyAfter, () => World.destroy(id));
        }

        return true;
    }

    private void warnBadEffect()
    {
        if (m_warnedBadEffect)
        {
            return;
        }

        m_warnedBadEffect = true;
        Log.warn($"ContactEffect: effect '{m_effect}' could not be spawned; check the Effect uuid.");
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

    private void pruneForgotten()
    {
        List<string>? forgotten = null;
        foreach (KeyValuePair<string, Contact> entry in m_contacts)
        {
            if (m_time - entry.Value.lastTouch > ForgetAfter)
            {
                (forgotten ??= new List<string>()).Add(entry.Key);
            }
        }

        if (forgotten == null)
        {
            return;
        }

        foreach (string uuid in forgotten)
        {
            m_contacts.Remove(uuid);
        }
    }
}