// Strikes this object's AudioSource when something hits the object hard enough. Turn the source's Play On Start off:
// the script sets volume and pitch for each strike, and stops the source once it has rung out.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using ScriptBridge;

public class ImpactSound : ScriptBase
{
    // Meters per second; softer hits are silent.
    [ExposeToEditor("Min Speed")]
    private float m_minSpeed = 0.3f;

    // Meters per second at or above which the source's authored volume plays.
    [ExposeToEditor("Full Speed")]
    private float m_fullSpeed = 2.5f;

    [ExposeToEditor("Cooldown")]
    private float m_cooldown = 0.08f;

    // Comma-separated semitone offsets from the base pitch, one picked per strike.
    [ExposeToEditor("Semitones")]
    private string m_semitones = "";

    // Random +/- fraction of the base pitch, used when Semitones is empty.
    [ExposeToEditor("Pitch Variation")]
    private float m_pitchVariation = 0.04f;

    // A client that joins late plays any one-shot still set to playing, so the source is stopped after this long.
    [ExposeToEditor("Ring Seconds")]
    private float m_ringSeconds = 1.5f;

    private const float QuietestLoudness = 0.2f;

    // A fast body is slowed to meet the surface a tick before the contact is reported, so one sample is too few.
    private const int SampleTicks = 3;

    // World units beyond the object's extent within which a static object watches for incoming bodies.
    private const float WatchMargin = 5.0f;

    private readonly Random m_random = new();
    private readonly Queue<Vector3> m_velocities = new();
    private Dictionary<string, Queue<Vector3>> m_nearby = new();
    private Dictionary<string, Queue<Vector3>> m_previousNearby = new();
    private List<float> m_offsets = new();
    private string? m_parsedSemitones;
    private int m_lastOffset = -1;

    private AudioSource? m_source;
    private RigidBody? m_body;
    private bool m_trigger;
    private float m_watchRadius;
    private float m_dt;
    private float m_volume;
    private float m_pitch;
    private float m_sentVolume;
    private float m_sentPitch;
    private float m_time;
    private float m_readyAt;
    private float m_quietAt;
    private bool m_ringing;

    public override void start()
    {
        m_source = StarterUtils.findAudioSource(EntityId, "ImpactSound");
        if (m_source == null)
        {
            return;
        }

        m_volume = m_sentVolume = m_source.getVolume();
        m_pitch = m_sentPitch = m_source.getPitch();
        m_body = World.tryGetRigidBody(EntityId, out RigidBody body) ? body : null;
        m_trigger = isTrigger(EntityId);
        m_watchRadius = watchRadius();
    }

    public override void fixedUpdate(float dt)
    {
        if (m_source == null)
        {
            return;
        }

        m_time += dt;
        m_dt = dt;
        sampleVelocities();

        if (m_ringing && m_ringSeconds > 0.0f && m_time >= m_quietAt)
        {
            m_ringing = false;
            m_source.stop();
        }
    }

    public override void onCollisionEnter(string otherUuid)
    {
        // A trigger stops nothing, so touching one is not a hit unless this object is the trigger.
        if (m_source == null || m_time < m_readyAt || (!m_trigger && isTrigger(otherUuid)))
        {
            return;
        }

        float speed = impactSpeed(otherUuid);
        if (speed > 0.0f && speed >= m_minSpeed)
        {
            strike(m_source, speed);
        }
    }

    // Contacts are reported after the solver has stopped the bodies, so the hit is measured as the velocity it took
    // away: this object's own, or for a static object the other body's. A trigger stops nothing.
    private float impactSpeed(string otherUuid)
    {
        if (m_body != null && !m_trigger)
        {
            return changeFrom(m_velocities, m_body);
        }

        if (!World.tryGetRigidBody(otherUuid, out RigidBody other))
        {
            return 0.0f;
        }

        if (m_trigger)
        {
            return other.getVelocity().Length();
        }

        // Without a sample from before the contact there is nothing to tell what it took away.
        return m_nearby.TryGetValue(otherUuid, out Queue<Vector3>? history) ? changeFrom(history, other) : 0.0f;
    }

    // A body in free fall has gained gravity since a sample and a supported one has not, so the smaller of the two
    // differences is what the contact did.
    private float changeFrom(Queue<Vector3> history, RigidBody body)
    {
        Vector3 velocity = body.getVelocity();
        Vector3 fall = body.getDoGravity() ? new Vector3(0.0f, body.getGravity() * m_dt, 0.0f) : Vector3.Zero;
        float change = 0.0f;
        int age = history.Count;
        foreach (Vector3 earlier in history)
        {
            float kept = Vector3.Distance(velocity, earlier);
            float fallen = Vector3.Distance(velocity, earlier + fall * age);
            change = MathF.Max(change, MathF.Min(kept, fallen));
            age--;
        }

        return change;
    }

    private static bool isTrigger(string uuid) =>
        World.tryGetCollider(uuid, out Collider collider) && collider.getIsTrigger();

    // A box collider gives the object's extent; any other shape is taken to be no larger than the object's scale.
    private float watchRadius()
    {
        Vector3 extent = transform.getWorldScale();
        if (World.tryGetCollider(EntityId, out Collider collider) && collider.getShape() == ColliderShape.Box &&
            collider.tryGetBoxOffset(out Vector3 offset) && collider.tryGetBoxSize(out Vector3 size))
        {
            extent *= Vector3.Abs(offset) + Vector3.Abs(size);
        }

        return extent.Length() + WatchMargin;
    }

    private void sampleVelocities()
    {
        if (m_trigger)
        {
            return;
        }

        if (m_body != null)
        {
            sample(m_velocities, m_body.getVelocity());
            return;
        }

        (m_nearby, m_previousNearby) = (m_previousNearby, m_nearby);
        m_nearby.Clear();
        foreach (string uuid in World.overlapSphere(transform.getWorldPosition(), m_watchRadius, ignoreUuid: EntityId))
        {
            if (World.tryGetRigidBody(uuid, out RigidBody body))
            {
                Queue<Vector3> history = m_previousNearby.GetValueOrDefault(uuid) ?? new Queue<Vector3>();
                sample(history, body.getVelocity());
                m_nearby[uuid] = history;
            }
        }
    }

    private static void sample(Queue<Vector3> history, Vector3 velocity)
    {
        history.Enqueue(velocity);
        if (history.Count > SampleTicks)
        {
            history.Dequeue();
        }
    }

    private void strike(AudioSource source, float speed)
    {
        float range = m_fullSpeed - m_minSpeed;
        float strength = range > 0.0f ? Math.Clamp((speed - m_minSpeed) / range, 0.0f, 1.0f) : 1.0f;
        float volume = m_volume * StarterUtils.quantize(QuietestLoudness + (1.0f - QuietestLoudness) * strength);
        if (volume != m_sentVolume)
        {
            m_sentVolume = volume;
            source.setVolume(volume);
        }

        // Not quantized: a step of 1/64 is audibly out of tune.
        float pitch = m_pitch * pitchFactor();
        if (pitch != m_sentPitch)
        {
            m_sentPitch = pitch;
            source.setPitch(pitch);
        }

        source.play();
        source.restart();
        m_readyAt = m_time + m_cooldown;
        m_quietAt = m_time + m_ringSeconds;
        m_ringing = true;
    }

    private float pitchFactor()
    {
        parseSemitones();
        if (m_offsets.Count == 0)
        {
            return 1.0f + m_pitchVariation * (2.0f * m_random.NextSingle() - 1.0f);
        }

        // Draws from every offset but the last one used, when there is another.
        bool skipLast = m_lastOffset >= 0 && m_offsets.Count > 1;
        int index = m_random.Next(m_offsets.Count - (skipLast ? 1 : 0));
        if (skipLast && index >= m_lastOffset)
        {
            index++;
        }

        m_lastOffset = index;
        return MathF.Pow(2.0f, m_offsets[index] / 12.0f);
    }

    private void parseSemitones()
    {
        string text = m_semitones ?? "";
        if (text == m_parsedSemitones)
        {
            return;
        }

        m_parsedSemitones = text;
        m_lastOffset = -1;
        var offsets = new List<float>();
        bool bad = false;
        foreach (string entry in text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            if (float.TryParse(entry, NumberStyles.Float, CultureInfo.InvariantCulture, out float offset) &&
                float.IsFinite(offset))
            {
                offsets.Add(offset);
            }
            else
            {
                bad = true;
            }
        }

        m_offsets = offsets.Distinct().ToList();
        if (bad)
        {
            Log.warn($"ImpactSound: ignoring entries of Semitones '{text}' that are not numbers.");
        }
    }
}
