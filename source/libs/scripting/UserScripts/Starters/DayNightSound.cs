// Fades this object's AudioSource with the height of a light such as DayNightCycle's sun, for birds by day or
// crickets by night. The source's authored volume is the loudest.
using System;
using System.Numerics;
using ScriptBridge;

public class DayNightSound : ScriptBase
{
    [ExposeToEditor("Light")]
    private string m_light = "Sun";

    [ExposeToEditor("At Night")]
    private bool m_atNight = false;

    // The fade spans this far below and above the horizon, as the sine of the sun's elevation.
    [ExposeToEditor("Fade Height")]
    private float m_fadeHeight = 0.15f;

    private readonly NamedObject m_sun = new NamedObject("DayNightSound");
    private AudioSource? m_source;
    private float m_volume;
    private float m_sentVolume;
    private bool m_warnedNoLight;
    private bool m_warnedPointLight;

    public override void start()
    {
        m_source = StarterUtils.findAudioSource(EntityId, "DayNightSound");
        if (m_source == null)
        {
            return;
        }

        m_volume = m_source.getVolume();
        m_sentVolume = 0.0f;
        m_source.setVolume(0.0f);
    }

    public override void fixedUpdate(float dt)
    {
        if (m_source == null || !tryGetHeight(dt, out float height))
        {
            return;
        }

        send(m_volume * StarterUtils.quantize(levelAt(height)));
    }

    private void send(float volume)
    {
        if (volume != m_sentVolume)
        {
            m_sentVolume = volume;
            m_source!.setVolume(volume);
        }
    }

    // A point light has no direction to read a height from.
    private void silenceForPointLight()
    {
        send(0.0f);
        if (!m_warnedPointLight)
        {
            m_warnedPointLight = true;
            Log.warn($"DayNightSound: '{m_light}' is a point light, so the source stays silent.");
        }
    }

    // The light travels from the sun, so the sun is as high as the direction points down.
    private bool tryGetHeight(float dt, out float height)
    {
        height = 0.0f;
        m_sun.Name = m_light;
        if (!m_sun.tryResolve(dt, out string uuid))
        {
            return false;
        }

        if (!World.tryGetLightRenderer(uuid, out LightRenderer light))
        {
            warnNoLight();
            return false;
        }

        if (light.getLightType() == LightType.Point)
        {
            silenceForPointLight();
            return false;
        }

        Vector3 direction = light.getDirection();
        if (direction.LengthSquared() < 1e-8f)
        {
            return false;
        }

        height = -Vector3.Normalize(direction).Y;
        return true;
    }

    private void warnNoLight()
    {
        if (!m_warnedNoLight)
        {
            m_warnedNoLight = true;
            Log.warn($"DayNightSound: '{m_light}' has no LightRenderer, so the source stays as it is.");
        }
    }

    private float levelAt(float height)
    {
        float day = height > 0.0f ? 1.0f : 0.0f;
        if (m_fadeHeight > 0.0f)
        {
            float t = Math.Clamp((height + m_fadeHeight) / (2.0f * m_fadeHeight), 0.0f, 1.0f);
            day = t * t * (3.0f - 2.0f * t);
        }

        return m_atNight ? 1.0f - day : day;
    }
}
