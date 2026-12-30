// Makes this object's AudioSource follow how fast the object moves, so a rolling or motor loop is heard only while
// it moves. The source's authored volume and pitch are the full-speed loudness and the base pitch.
using System;
using System.Numerics;
using ScriptBridge;

public class MotionSound : ScriptBase
{
    // Meters per second at which the source reaches its authored volume.
    [ExposeToEditor("Full Speed")]
    private float m_fullSpeed = 1.0f;

    // Meters per second at or below which the source is silent.
    [ExposeToEditor("Min Speed")]
    private float m_minSpeed = 0.02f;

    // Multipliers of the base pitch from standstill to full speed.
    [ExposeToEditor("Min Pitch")]
    private float m_minPitch = 0.85f;

    [ExposeToEditor("Max Pitch")]
    private float m_maxPitch = 1.15f;

    // Time constant of the fade; 0 means immediate.
    [ExposeToEditor("Smooth Seconds")]
    private float m_smoothSeconds = 0.15f;

    // Meters per second above which a move is taken to be a teleport or a respawn.
    private const float TeleportSpeed = 50.0f;

    private AudioSource? m_source;
    private Vector3 m_lastPosition = Vector3.Zero;
    private float m_volume;
    private float m_pitch;
    private float m_sentVolume;
    private float m_sentPitch;
    private float m_level;

    public override void start()
    {
        m_source = StarterUtils.findAudioSource(EntityId, "MotionSound");
        if (m_source == null)
        {
            return;
        }

        m_volume = m_source.getVolume();
        m_pitch = m_source.getPitch();
        m_sentPitch = m_pitch;
        m_sentVolume = 0.0f;
        m_source.setVolume(0.0f);
        m_lastPosition = transform.getWorldPosition();
        m_level = 0.0f;
    }

    public override void fixedUpdate(float dt)
    {
        if (m_source == null || dt <= 0.0f)
        {
            return;
        }

        Vector3 position = transform.getWorldPosition();
        float speed = Vector3.Distance(position, m_lastPosition) / dt / StarterUtils.UnitsPerMeter;
        m_lastPosition = position;

        float target = levelAt(speed > TeleportSpeed ? 0.0f : speed);
        float blend = m_smoothSeconds > 0.0f ? 1.0f - MathF.Exp(-dt / m_smoothSeconds) : 1.0f;
        m_level += (target - m_level) * blend;

        apply(m_source, StarterUtils.quantize(m_level));
    }

    private float levelAt(float speed)
    {
        if (speed <= m_minSpeed)
        {
            return 0.0f;
        }

        float range = m_fullSpeed - m_minSpeed;
        return range > 0.0f ? Math.Min((speed - m_minSpeed) / range, 1.0f) : 1.0f;
    }

    private void apply(AudioSource source, float level)
    {
        float volume = m_volume * level;
        if (volume != m_sentVolume)
        {
            m_sentVolume = volume;
            source.setVolume(volume);
        }

        float pitch = m_pitch * (m_minPitch + (m_maxPitch - m_minPitch) * level);
        if (pitch != m_sentPitch)
        {
            m_sentPitch = pitch;
            source.setPitch(pitch);
        }
    }
}
