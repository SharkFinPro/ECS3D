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
        public RigidBody? body;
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

    // Each ends in its base call, so a subclass that overrides the string form still hears the contact.
    public override void onCollisionEnter(ScriptBridge.Collision collision)
    {
        land(collision.otherUuid, contactPoint(collision));
        base.onCollisionEnter(collision);
    }

    public override void onCollisionStay(ScriptBridge.Collision collision)
    {
        touch(collision.otherUuid, contactPoint(collision));
        base.onCollisionStay(collision);
    }

    public override void onTriggerEnter(string otherUuid)
    {
        land(otherUuid, null);
        base.onTriggerEnter(otherUuid);
    }

    public override void onTriggerStay(string otherUuid)
    {
        touch(otherUuid, null);
        base.onTriggerStay(otherUuid);
    }

    private static Vector3? contactPoint(ScriptBridge.Collision collision) =>
        collision.hasContact ? collision.point : null;

    private void land(string otherUuid, Vector3? at)
    {
        if (!active())
        {
            return;
        }

        bool known = m_contacts.TryGetValue(otherUuid, out Contact? contact);
        contact ??= addContact(otherUuid);

        bool landing = !known || m_time - contact.lastTouch >= m_landingAfter;
        if (landing && contact.body != null)
        {
            spawnAt(otherUuid, at);
        }

        contact.lastTouch = m_time;
        contact.distance = 0.0f;
    }

    private void touch(string otherUuid, Vector3? at)
    {
        if (!active())
        {
            return;
        }

        if (!m_contacts.TryGetValue(otherUuid, out Contact? contact))
        {
            contact = addContact(otherUuid);
        }

        contact.lastTouch = m_time;

        if (contact.body != null && m_trailSpacing > 0.0f)
        {
            extendTrail(otherUuid, contact, contact.body.getVelocity().Length(), at);
        }
    }

    public override void onCollisionExit(string otherUuid)
    {
        if (m_contacts.TryGetValue(otherUuid, out Contact? contact))
        {
            contact.lastTouch = m_time;
        }
    }

    private bool active() => m_effect.Length > 0 && m_maxPerSecond > 0.0f;

    // The body is resolved once per record; an object without a RigidBody, or a player, keeps a record with no body so
    // it is not queried every tick. A player is skipped because a first-person camera sits inside its own landing puff.
    private Contact addContact(string otherUuid)
    {
        RigidBody? body = World.tryGetRigidBody(otherUuid, out RigidBody found) &&
                          !World.tryGetPlayerController(otherUuid, out _)
            ? found
            : null;

        var contact = new Contact { body = body };
        m_contacts[otherUuid] = contact;
        return contact;
    }

    private void extendTrail(string otherUuid, Contact contact, float speed, Vector3? at)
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
        contact.distance = spawnAt(otherUuid, at) ? contact.distance % m_trailSpacing : m_trailSpacing;
    }

    // at is the contact point, or null to find this object's surface below the body. Returns false when no effect was
    // attempted: the bucket is empty, or there is no point and the body has no Transform.
    private bool spawnAt(string otherUuid, Vector3? at)
    {
        ensureBucket();
        Vector3? place = at ?? belowBody(otherUuid);
        if (m_tokens < 1.0f || place is not Vector3 point)
        {
            return false;
        }

        m_tokens -= 1.0f;

        string id = World.spawnEffect(m_effect, point);
        if (id.Length == 0)
        {
            warnBadEffect();
        }
        else
        {
            m_warnedBadEffect = false;
            if (m_destroyAfter > 0.0f)
            {
                after(m_destroyAfter, () => World.destroy(id));
            }
        }

        return true;
    }

    private Vector3? belowBody(string otherUuid)
    {
        if (m_tokens < 1.0f || !World.tryGetTransform(otherUuid, out Transform other))
        {
            return null;
        }

        Vector3 position = other.getWorldPosition();
        return surfaceBelow(position, otherUuid, false) ?? surfaceBelow(position, otherUuid, true) ?? position;
    }

    // This object's surface under the body, or null when the ray meets something else first. Triggers are asked for
    // second, for a host that is one itself, so a trigger in between does not hide a solid host.
    private Vector3? surfaceBelow(Vector3 position, string otherUuid, bool includeTriggers) =>
        World.raycast(position, -Vector3.UnitY, 20.0f, out RaycastHit hit, ignoreUuid: otherUuid,
                      includeTriggers: includeTriggers) && hit.objectUuid == EntityId
            ? hit.point
            : null;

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