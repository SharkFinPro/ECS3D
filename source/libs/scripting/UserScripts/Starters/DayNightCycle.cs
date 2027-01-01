// Scene script: moves a light over an arc and blends its color and ambient through a day. A spot or
// directional light is aimed at the arc's center, which is the way a directional sun's light travels. The
// arc tilts about the X axis toward +Z so a scene can put the sun behind a camera looking toward -Z. When the
// light's object also has an Environment, its sky follows: colors, stars and a disc that is the sun or moon.
// The density of fog authored there is scaled by the time of day.
using System;
using System.Collections.Generic;
using System.Numerics;
using ScriptBridge;

public class DayNightCycle : SceneScript
{
    [ExposeToEditor("Light")]
    private string m_light = "Sun";

    [ExposeToEditor("Period Seconds")]
    private float m_periodSeconds = 120.0f;

    [ExposeToEditor("Arc Radius")]
    private float m_arcRadius = 40.0f;

    [ExposeToEditor("Arc Center")]
    private Vector3 m_arcCenter = Vector3.Zero;

    // 0-1 through the day: 0 is sunrise in the east (+X), 0.25 noon, 0.5 sunset in the west, 0.75 midnight.
    [ExposeToEditor("Start Time")]
    private float m_startTime = 0.3f;

    [ExposeToEditor("Arc Tilt Degrees")]
    private float m_arcTiltDegrees = 0.0f;

    [ExposeToEditor("Day Color")]
    [Color]
    private Vector3 m_dayColor = new Vector3(1.0f, 0.96f, 0.88f);

    [ExposeToEditor("Dusk Color")]
    [Color]
    private Vector3 m_duskColor = new Vector3(1.0f, 0.5f, 0.2f);

    [ExposeToEditor("Night Color")]
    [Color]
    private Vector3 m_nightColor = new Vector3(0.1f, 0.15f, 0.4f);

    [ExposeToEditor("Day Ambient")]
    private float m_dayAmbient = 0.3f;

    [ExposeToEditor("Night Ambient")]
    private float m_nightAmbient = 0.06f;

    [ExposeToEditor("Day Sky Zenith")]
    [Color]
    private Vector3 m_daySkyZenith = new Vector3(0.118f, 0.490f, 0.784f);

    [ExposeToEditor("Day Sky Horizon")]
    [Color]
    private Vector3 m_daySkyHorizon = new Vector3(0.902f, 0.949f, 1.0f);

    [ExposeToEditor("Dusk Sky Zenith")]
    [Color]
    private Vector3 m_duskSkyZenith = new Vector3(0.16f, 0.20f, 0.42f);

    [ExposeToEditor("Dusk Sky Horizon")]
    [Color]
    private Vector3 m_duskSkyHorizon = new Vector3(0.98f, 0.52f, 0.26f);

    [ExposeToEditor("Night Sky Zenith")]
    [Color]
    private Vector3 m_nightSkyZenith = new Vector3(0.012f, 0.022f, 0.065f);

    [ExposeToEditor("Night Sky Horizon")]
    [Color]
    private Vector3 m_nightSkyHorizon = new Vector3(0.055f, 0.095f, 0.190f);

    [ExposeToEditor("Star Brightness")]
    private float m_starBrightness = 1.0f;

    // Multiply the fog density authored on the Environment.
    [ExposeToEditor("Day Fog Multiplier")]
    private float m_dayFog = 1.0f;

    [ExposeToEditor("Dusk Fog Multiplier")]
    private float m_duskFog = 1.5f;

    [ExposeToEditor("Night Fog Multiplier")]
    private float m_nightFog = 1.25f;

    // Height thresholds of the color blend: night at or below -0.1, dusk at 0, day at or above 0.3.
    private const float NightHeight = -0.1f;
    private const float DuskHeight = 0.0f;
    private const float DayHeight = 0.3f;

    // A directional sun's share of its diffuse as it reaches the horizon, where it then cuts to none. It does
    // not follow the ambient, so a brighter night does not make that cut any larger.
    private const float SunHorizonDiffuse = 0.2f;

    // The sky blends over a wider band below the horizon than the light does, as a real sky stays lit after
    // sunset.
    private const float SkyNightHeight = -0.3f;
    private const float SkyDayHeight = 0.35f;

    private const float MoonSwapHeight = -0.12f;

    // Day, dusk and night multipliers as the fields above declare them.
    private static readonly Vector3 DefaultFogMultipliers = new(1.0f, 1.5f, 1.25f);

    private readonly NamedObject m_sun = new NamedObject("DayNightCycle");
    private float m_elapsed;
    private string m_litUuid = "";
    private string m_litName = "";
    private readonly Dictionary<string, float> m_baseDiffuse = new();
    private readonly Dictionary<string, SkySettings> m_baseSky = new();
    private readonly Dictionary<string, FogKeeper> m_fog = new();
    private bool m_warnedNoFog;
    private bool m_warnedNoLight;
    private bool m_warnedRigidBody;

    public override void fixedUpdate(float dt)
    {
        if (m_light != m_litName)
        {
            restoreAuthored();
            m_litName = m_light;
        }

        m_sun.Name = m_light;
        m_elapsed += dt;
        if (!m_sun.tryResolve(dt, out string uuid) || !World.tryGetTransform(uuid, out Transform transform))
        {
            return;
        }

        warnIfRigidBody(uuid);

        (bool hasFog, bool hasLight) = shine(uuid, transform, currentPhase());
        warnIfNoFog(hasFog);
        if (!hasLight && !m_warnedNoLight)
        {
            m_warnedNoLight = true;
            Log.warn($"DayNightCycle: '{m_light}' has no LightRenderer; no light settings will change.");
        }
    }

    public override float previewStart => m_startTime - MathF.Floor(m_startTime);

    // time is the phase, as Start Time counts it. Logs nothing, since it runs again for every edit.
    public override void preview(float time)
    {
        string uuid = World.findObjectByName(m_light);
        if (uuid.Length > 0 && World.tryGetTransform(uuid, out Transform transform))
        {
            shine(uuid, transform, time - MathF.Floor(time));
        }
    }

    // Puts the light, sky and fog where they are at this phase, and says what it found to work on.
    private (bool hasFog, bool hasLight) shine(string uuid, Transform transform, float phase)
    {
        float angle = 2.0f * MathF.PI * phase;
        float height = MathF.Sin(angle);
        float tilt = m_arcTiltDegrees * MathF.PI / 180.0f;
        Vector3 position = m_arcCenter + m_arcRadius *
            new Vector3(MathF.Cos(angle), height * MathF.Cos(tilt), height * MathF.Sin(tilt));
        transform.setLocalPosition(position);
        bool hasFog = applySky(uuid, height, position);

        if (!World.tryGetLightRenderer(uuid, out LightRenderer light))
        {
            return (hasFog, false);
        }

        applyLight(uuid, light, height, position);
        return (hasFog, true);
    }

    public override void stop()
    {
        restoreAuthored();
    }

    // Puts back the diffuse, sky and fog the object had before this script first changed them.
    private void restoreAuthored()
    {
        if (m_baseDiffuse.TryGetValue(m_litUuid, out float baseDiffuse) &&
            World.tryGetLightRenderer(m_litUuid, out LightRenderer light))
        {
            light.setDiffuse(baseDiffuse);
        }

        if (m_baseSky.TryGetValue(m_litUuid, out SkySettings baseSky) &&
            World.tryGetEnvironment(m_litUuid, out SceneEnvironment environment))
        {
            environment.setSky(baseSky);
        }

        if (m_fog.Remove(m_litUuid, out FogKeeper? fog) && fog.HasWritten &&
            World.tryGetEnvironment(m_litUuid, out SceneEnvironment foggy))
        {
            fog.restore(foggy);
        }

        m_litUuid = "";
    }

    private float currentPhase()
    {
        float phase = m_periodSeconds > 0.0f ? m_startTime + m_elapsed / m_periodSeconds : m_startTime;
        return phase - MathF.Floor(phase);
    }

    private void applyLight(string uuid, LightRenderer light, float height, Vector3 position)
    {
        m_litUuid = uuid;
        if (!m_baseDiffuse.TryGetValue(uuid, out float baseDiffuse))
        {
            baseDiffuse = light.getDiffuse();
            m_baseDiffuse[uuid] = baseDiffuse;
        }

        float ambient = lerp(m_nightAmbient, m_dayAmbient, saturate(height));
        LightType type = light.getLightType();

        float diffuseScale = m_dayAmbient > 0.0f ? saturate(ambient / m_dayAmbient) : 1.0f;
        if (type == LightType.Directional)
        {
            diffuseScale = lerp(SunHorizonDiffuse, 1.0f, saturate(height));
        }

        // A directional sun below the horizon would shine upward and light surfaces from underneath.
        bool sunBelowHorizon = type == LightType.Directional && height < 0.0f;

        light.setColor(colorAt(height));
        // Ambient and the scale are brightness as seen; a light takes linear factors, which baseDiffuse already is.
        light.setAmbient(toLinear(ambient));
        light.setDiffuse(sunBelowHorizon ? 0.0f : baseDiffuse * toLinear(diffuseScale));

        if (type != LightType.Point)
        {
            Vector3 toCenter = m_arcCenter - position;
            if (toCenter.LengthSquared() > 1e-8f)
            {
                light.setDirection(Vector3.Normalize(toCenter));
            }
        }
    }

    // The sRGB decode.
    private static float toLinear(float level) =>
        level <= 0.04045f ? level / 12.92f : MathF.Pow((level + 0.055f) / 1.055f, 2.4f);

    // False when the object has no fog to scale.
    private bool applySky(string uuid, float height, Vector3 position)
    {
        if (!World.tryGetEnvironment(uuid, out SceneEnvironment environment))
        {
            return false;
        }

        m_litUuid = uuid;
        if (!m_baseSky.TryGetValue(uuid, out SkySettings sky))
        {
            sky = environment.getSky();
            m_baseSky[uuid] = sky;
        }

        blendSky(ref sky, height);
        placeDisc(ref sky, height, position - m_arcCenter);
        environment.setSky(sky);
        return applyFog(uuid, environment, height);
    }

    private bool applyFog(string uuid, SceneEnvironment environment, float height)
    {
        float multiplier = fogMultiplier(height);
        if (m_fog.TryGetValue(uuid, out FogKeeper? fog))
        {
            fog.adopt(environment.getFog(), multiplier);
        }
        else
        {
            fog = new FogKeeper(environment.getFog());
            m_fog[uuid] = fog;
        }

        fog.write(environment, multiplier);
        return fog.Authored.Density > 0.0f;
    }

    // Changed multipliers do nothing without a density to scale.
    private void warnIfNoFog(bool hasFog)
    {
        if (hasFog)
        {
            m_warnedNoFog = false;
            return;
        }

        if (!m_warnedNoFog && new Vector3(m_dayFog, m_duskFog, m_nightFog) != DefaultFogMultipliers)
        {
            m_warnedNoFog = true;
            Log.warn($"DayNightCycle: '{m_light}' has no fog to scale; set a Fog Density on its Environment.");
        }
    }

    private float fogMultiplier(float height)
    {
        (bool isDay, float t) = skyBlend(height);
        float dusk = MathF.Max(m_duskFog, 0.0f);
        return isDay
            ? lerp(dusk, MathF.Max(m_dayFog, 0.0f), t)
            : lerp(MathF.Max(m_nightFog, 0.0f), dusk, t);
    }

    // Which side of dusk the sky is on, and how far it is from night to dusk, or from dusk to day.
    private static (bool isDay, float t) skyBlend(float height)
    {
        bool isDay = height >= 0.0f;
        float t = isDay ? smoothstep(0.0f, SkyDayHeight, height) : smoothstep(SkyNightHeight, 0.0f, height);
        return (isDay, t);
    }

    private void blendSky(ref SkySettings sky, float height)
    {
        (bool isDay, float t) = skyBlend(height);

        sky.ZenithColor = isDay
            ? Vector3.Lerp(m_duskSkyZenith, m_daySkyZenith, t)
            : Vector3.Lerp(m_nightSkyZenith, m_duskSkyZenith, t);
        sky.HorizonColor = isDay
            ? Vector3.Lerp(m_duskSkyHorizon, m_daySkyHorizon, t)
            : Vector3.Lerp(m_nightSkyHorizon, m_duskSkyHorizon, t);
        sky.HorizonFalloff = isDay ? lerp(5.0f, 6.0f, t) : lerp(4.0f, 5.0f, t);
        sky.GroundColor = sky.ZenithColor;
        sky.StarIntensity = MathF.Max(m_starBrightness, 0.0f) * smoothstep(0.1f, 0.3f, -height);
        sky.StarDensity = 0.05f;
    }

    // The disc fades to nothing before it changes from sun to moon, so the jump across the sky is not seen.
    private static void placeDisc(ref SkySettings sky, float height, Vector3 toLight)
    {
        if (toLight.LengthSquared() <= 1e-8f)
        {
            return;
        }

        Vector3 direction = Vector3.Normalize(toLight);
        if (height > MoonSwapHeight)
        {
            float day = smoothstep(0.0f, SkyDayHeight, height);
            Vector3 color = Vector3.Lerp(new Vector3(1.0f, 0.88f, 0.62f), new Vector3(1.0f, 0.98f, 0.92f), day);
            sky.DiscGlowFalloff = lerp(24.0f, 200.0f, day);
            setDisc(ref sky, direction, color, 2.0f, lerp(0.45f, 0.3f, day),
                smoothstep(MoonSwapHeight, -0.02f, height));
        }
        else
        {
            sky.DiscGlowFalloff = 80.0f;
            setDisc(ref sky, -direction, new Vector3(0.90f, 0.92f, 1.0f), 1.5f, 0.12f,
                smoothstep(-MoonSwapHeight, 0.3f, -height));
        }
    }

    private static void setDisc(ref SkySettings sky, Vector3 direction, Vector3 color, float radius, float glow,
        float visibility)
    {
        float towardHorizon = MathF.Max(1.0f - MathF.Abs(direction.Y), 0.0f);
        Vector3 behind = Vector3.Lerp(sky.ZenithColor, sky.HorizonColor,
            MathF.Pow(towardHorizon, sky.HorizonFalloff));

        sky.DiscDirection = direction;
        sky.DiscColor = Vector3.Lerp(behind, color, visibility);
        sky.DiscRadius = radius * visibility;
        sky.DiscGlow = glow * visibility;
    }

    private Vector3 colorAt(float height)
    {
        if (height <= NightHeight)
        {
            return m_nightColor;
        }

        if (height < DuskHeight)
        {
            return Vector3.Lerp(m_nightColor, m_duskColor, (height - NightHeight) / (DuskHeight - NightHeight));
        }

        if (height < DayHeight)
        {
            return Vector3.Lerp(m_duskColor, m_dayColor, (height - DuskHeight) / (DayHeight - DuskHeight));
        }

        return m_dayColor;
    }

    private void warnIfRigidBody(string uuid)
    {
        if (!m_warnedRigidBody && StarterUtils.hasDynamicBody(uuid))
        {
            m_warnedRigidBody = true;
            Log.warn($"DayNightCycle: '{m_light}' has a RigidBody, so physics and this script will fight over it.");
        }
    }

    private static float lerp(float a, float b, float t) => a + (b - a) * t;

    private static float saturate(float value) => Math.Clamp(value, 0.0f, 1.0f);

    private static float smoothstep(float from, float to, float value)
    {
        float t = saturate((value - from) / (to - from));
        return t * t * (3.0f - 2.0f * t);
    }

    // Tells an edit of an Environment's fog apart from what this script wrote there.
    private sealed class FogKeeper
    {
        private const int RememberedDensities = 50;

        // Dividing an edited density by less than this would make the authored one huge.
        private const float MinDivisor = 0.05f;

        // An edit of another field carries the whole component, so also a density written a few ticks ago.
        private readonly Queue<float> m_densities = new();
        private float m_multiplier;

        public FogKeeper(FogSettings authored)
        {
            Authored = authored;
            m_densities.Enqueue(authored.Density);
        }

        // The fog without the time of day's scale.
        public FogSettings Authored { get; private set; }

        public bool HasWritten { get; private set; }

        public void adopt(FogSettings current, float multiplier)
        {
            float density = Authored.Density;
            if (!m_densities.Contains(current.Density))
            {
                density = multiplier > MinDivisor ? current.Density / multiplier : current.Density;

                // Forgotten so that setting an earlier density again still counts as an edit.
                m_densities.Clear();
                m_densities.Enqueue(current.Density);
            }

            Authored = current with { Density = density };
        }

        // No authored density means no fog, which is left alone.
        public void write(SceneEnvironment environment, float multiplier)
        {
            m_multiplier = multiplier;
            if (Authored.Density <= 0.0f)
            {
                return;
            }

            FogSettings fog = Authored;
            fog.Density *= multiplier;
            environment.setFog(fog);
            HasWritten = true;

            // Read back, since setFog clamps.
            m_densities.Enqueue(environment.getFog().Density);
            while (m_densities.Count > RememberedDensities)
            {
                m_densities.Dequeue();
            }
        }

        public void restore(SceneEnvironment environment)
        {
            adopt(environment.getFog(), m_multiplier);
            environment.setFog(Authored);
        }
    }
}
