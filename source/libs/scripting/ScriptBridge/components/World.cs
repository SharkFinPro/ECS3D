using System;
using System.Globalization;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

[StructLayout(LayoutKind.Sequential)]
public unsafe struct WorldBindings
{
    public delegate* unmanaged<IntPtr, IntPtr> findObjectByName;
    public delegate* unmanaged<IntPtr, IntPtr> getObjectName;
    public delegate* unmanaged<IntPtr, bool> objectExists;
    public delegate* unmanaged<IntPtr> getAllObjectUuids;
    public delegate* unmanaged<IntPtr, float, float, float, IntPtr> spawnObject;
    public delegate* unmanaged<IntPtr, bool, void> destroyObject;
    public delegate* unmanaged<float, float, float, float, float, float, float, uint, IntPtr, bool, IntPtr> raycast;
    public delegate* unmanaged<float, float, float, float, uint, IntPtr, bool, IntPtr> overlapSphere;
    public delegate* unmanaged<IntPtr, float, float, float, IntPtr> spawnPrefab;
    public delegate* unmanaged<IntPtr, IntPtr, bool> setObjectName;
    public delegate* unmanaged<IntPtr, float, float, float, float, float, float, IntPtr> spawnEffect;
    public delegate* unmanaged<IntPtr, float, float, float, float, byte, bool> playSound;
    public delegate* unmanaged<int, IntPtr, float, float, float, float, byte, bool> playSoundFor;
    public delegate* unmanaged<IntPtr> getPlayerSlots;
    public delegate* unmanaged<IntPtr, float, float, float, float, byte, SoundShape, bool> playSoundShaped;
    public delegate* unmanaged<int, IntPtr, float, float, float, float, byte, SoundShape, bool> playSoundShapedFor;
    public delegate* unmanaged<IntPtr, bool> preloadSound;
    public delegate* unmanaged<IntPtr, IntPtr> getParent;
    public delegate* unmanaged<IntPtr, IntPtr> getChildren;
    public delegate* unmanaged<IntPtr, IntPtr, IntPtr> findChild;
    public delegate* unmanaged<IntPtr, IntPtr, bool, bool> setParent;
    public delegate* unmanaged<IntPtr, IntPtr, bool> loadScene;
    public delegate* unmanaged<QueryRequest*, QueryRecord**, int> raycastAll;
    public delegate* unmanaged<QueryRequest*, QueryRecord*, bool> shapeCast;
    public delegate* unmanaged<QueryRequest*, byte**, int> overlapShape;
}

// Mirrors the native SoundShape.
[StructLayout(LayoutKind.Sequential)]
public struct SoundShape
{
    public float minDistance;
    public float maxDistance;
    public float pitch;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct ComponentOpsBindings
{
    public delegate* unmanaged<IntPtr, IntPtr, bool> hasComponent;
    public delegate* unmanaged<IntPtr, IntPtr, bool> addComponent;
    public delegate* unmanaged<IntPtr, IntPtr, bool> removeComponent;
    public delegate* unmanaged<IntPtr, IntPtr> getComponentTypes;
}

// The result of a successful World.raycast: the object hit and where.
public struct RaycastHit
{
    public string objectUuid;
    public float distance;
    public Vector3 point;
    public Vector3 normal;
}

// World queries available to any user script: find objects, read names, and enumerate the scene.
// Returned uuids can be handed to a Transform/RigidBody wrapper to read/write another object's state.
public static unsafe partial class World
{
    public static string findObjectByName(string name)
    {
        var namePtr = Marshal.StringToCoTaskMemUTF8(name);
        try
        {
            // The native side returns a pointer into its own thread-local buffer; marshal it out
            // immediately and do not free it (argument ownership is ours, return ownership is native's).
            return Marshal.PtrToStringUTF8(NativeBindings.World.findObjectByName(namePtr)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(namePtr);
        }
    }

    public static string getObjectName(string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.getObjectName(uuidPtr)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    public static bool setObjectName(string uuid, string name)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        var namePtr = Marshal.StringToCoTaskMemUTF8(name);
        try
        {
            return NativeBindings.World.setObjectName(uuidPtr, namePtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(namePtr);
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // The parent's uuid, or "" for an object at the scene root and for an unknown uuid.
    public static string getParent(string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.getParent(uuidPtr)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // The children's uuids in sibling order; empty for a leaf and for an unknown uuid.
    public static string[] getChildren(string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            var raw = Marshal.PtrToStringUTF8(NativeBindings.World.getChildren(uuidPtr)) ?? "";
            return raw.Length == 0 ? Array.Empty<string>() : raw.Split(',');
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // The first descendant of uuid with this name, or "". An object's direct children are checked before any
    // of their descendants, then each child's subtree in turn, so a child wins over an earlier grandchild.
    public static string findChild(string uuid, string name)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        var namePtr = Marshal.StringToCoTaskMemUTF8(name);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.findChild(uuidPtr, namePtr)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(namePtr);
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Move an object under parentUuid ("" for the scene root), keeping where it is in the world. It goes last
    // among its new siblings. A RigidBody stays the object's own and keeps simulating under its parent.
    // Returns false, with a warning, for an unknown object or parent, itself or one of its descendants, an
    // object being destroyed, a tree nested too deep, and while the scene is stopped. The move lasts until the
    // scene stops.
    public static bool setParent(string uuid, string parentUuid) => setParent(uuid, parentUuid, true);

    // With keepWorldTransform false the object keeps its local transform, so it is placed relative to the new
    // parent.
    public static bool setParent(string uuid, string parentUuid, bool keepWorldTransform)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        var parentPtr = Marshal.StringToCoTaskMemUTF8(parentUuid);
        try
        {
            return NativeBindings.World.setParent(uuidPtr, parentPtr, keepWorldTransform);
        }
        finally
        {
            Marshal.FreeCoTaskMem(parentPtr);
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Move the running game to the project's scene of this name at the end of the tick. Views switch, players keep
    // their slots, and asking for the current scene restarts it. The listed objects (uuids) come along with their
    // children as the same live objects: values, script fields, timers and subscriptions are kept and start() does
    // not run again. Nothing else is carried. The last call in a tick wins. Returns false, and logs, for an unknown
    // name or a stopped scene; an unknown object is left behind with a warning.
    public static bool loadScene(string name, params string[] carriedObjects)
    {
        // Named, since a lone empty uuid would otherwise join to nothing and go unreported.
        string carried = string.Join(",", Array.ConvertAll(carriedObjects ?? Array.Empty<string>(),
            uuid => string.IsNullOrEmpty(uuid) ? "(empty)" : uuid));

        var namePtr = Marshal.StringToCoTaskMemUTF8(name);
        var carriedPtr = Marshal.StringToCoTaskMemUTF8(carried);
        try
        {
            return NativeBindings.World.loadScene(namePtr, carriedPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(carriedPtr);
            Marshal.FreeCoTaskMem(namePtr);
        }
    }

    public static bool objectExists(string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            return NativeBindings.World.objectExists(uuidPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    public static string[] getAllObjects()
    {
        var result = Marshal.PtrToStringUTF8(NativeBindings.World.getAllObjectUuids());
        if (string.IsNullOrEmpty(result))
        {
            return Array.Empty<string>();
        }

        return result.Split(',');
    }

    // The slots held by connected players, ascending. Inside onPlayerJoined(slot) the list contains slot, and
    // inside onPlayerLeft(slot) it does not. A script created mid-run, such as after a reload, gets no join
    // events for the players already in, so it reads this instead.
    public static int[] getPlayerSlots()
    {
        var result = Marshal.PtrToStringUTF8(NativeBindings.World.getPlayerSlots());
        if (string.IsNullOrEmpty(result))
        {
            return Array.Empty<int>();
        }

        return Array.ConvertAll(result.Split(','), text => int.Parse(text, CultureInfo.InvariantCulture));
    }

    // Acquire another object's Transform. Returns false (and a null wrapper) when the object doesn't
    // exist or has no Transform, so scripts branch instead of operating on a dead handle. This is the
    // project-wide convention for reaching another object's components; every component wrapper follows
    // it. A wrapper whose object is gone (e.g. destroyed later this tick) does nothing until an object is back
    // under its uuid.
    public static bool tryGetTransform(string uuid, out Transform transform)
    {
        if (has(NativeBindings.Transform.has, uuid))
        {
            transform = new Transform(uuid);
            return true;
        }

        transform = null!;
        return false;
    }

    // Reads many world positions in one native call. positions[i] belongs to transforms[i] and is zero where
    // there is nothing to read. Returns how many were read. positions must be at least as long as transforms.
    public static int getPositions(ReadOnlySpan<Transform> transforms, Span<Vector3> positions)
        => Transform.getPositions(transforms, positions);

    // setLocalPosition on many Transforms in one native call. Returns how many took one.
    public static int setLocalPositions(ReadOnlySpan<Transform> transforms, ReadOnlySpan<Vector3> positions)
        => Transform.setLocalPositions(transforms, positions);

    // setWorldPosition on many Transforms in one native call, applied in order: list a parent before its child.
    // Returns how many took one.
    public static int setWorldPositions(ReadOnlySpan<Transform> transforms, ReadOnlySpan<Vector3> positions)
        => Transform.setWorldPositions(transforms, positions);

    [Obsolete("setPositions sets local positions. Use setLocalPositions or setWorldPositions.")]
    public static int setPositions(ReadOnlySpan<Transform> transforms, ReadOnlySpan<Vector3> positions)
        => setLocalPositions(transforms, positions);

    public static bool tryGetRigidBody(string uuid, out RigidBody rigidBody)
    {
        if (has(NativeBindings.RigidBody.has, uuid))
        {
            rigidBody = new RigidBody(uuid);
            return true;
        }

        rigidBody = null!;
        return false;
    }

    public static bool tryGetCollider(string uuid, out Collider collider)
    {
        if (has(NativeBindings.Collider.has, uuid))
        {
            collider = new Collider(uuid);
            return true;
        }

        collider = null!;
        return false;
    }

    public static bool tryGetModelRenderer(string uuid, out ModelRenderer modelRenderer)
    {
        if (has(NativeBindings.ModelRenderer.has, uuid))
        {
            modelRenderer = new ModelRenderer(uuid);
            return true;
        }

        modelRenderer = null!;
        return false;
    }

    public static bool tryGetLightRenderer(string uuid, out LightRenderer lightRenderer)
    {
        if (has(NativeBindings.LightRenderer.has, uuid))
        {
            lightRenderer = new LightRenderer(uuid);
            return true;
        }

        lightRenderer = null!;
        return false;
    }

    public static bool tryGetParticleEmitter(string uuid, out ParticleEmitter particleEmitter)
    {
        if (has(NativeBindings.ParticleEmitter.has, uuid))
        {
            particleEmitter = new ParticleEmitter(uuid);
            return true;
        }

        particleEmitter = null!;
        return false;
    }

    public static bool tryGetAudioSource(string uuid, out AudioSource audioSource)
    {
        if (has(NativeBindings.AudioSource.has, uuid))
        {
            audioSource = new AudioSource(uuid);
            return true;
        }

        audioSource = null!;
        return false;
    }

    public static bool tryGetAudioListener(string uuid, out AudioListener audioListener)
    {
        if (has(NativeBindings.AudioListener.has, uuid))
        {
            audioListener = new AudioListener(uuid);
            return true;
        }

        audioListener = null!;
        return false;
    }

    public static bool tryGetEnvironment(string uuid, out SceneEnvironment environment)
    {
        if (has(NativeBindings.Environment.has, uuid))
        {
            environment = new SceneEnvironment(uuid);
            return true;
        }

        environment = null!;
        return false;
    }

    public static bool tryGetPostProcessing(string uuid, out PostProcessing postProcessing)
    {
        if (has(NativeBindings.PostProcessing.has, uuid))
        {
            postProcessing = new PostProcessing(uuid);
            return true;
        }

        postProcessing = null!;
        return false;
    }

    public static bool tryGetConstantMotion(string uuid, out ConstantMotion constantMotion)
    {
        if (has(NativeBindings.ConstantMotion.has, uuid))
        {
            constantMotion = new ConstantMotion(uuid);
            return true;
        }

        constantMotion = null!;
        return false;
    }

    public static bool tryGetAnimator(string uuid, out Animator animator)
    {
        if (has(NativeBindings.Animator.has, uuid))
        {
            animator = new Animator(uuid);
            return true;
        }

        animator = null!;
        return false;
    }

    // Also reaches the script's own object's PlayerController: pass ScriptBase.EntityId as uuid.
    public static bool tryGetPlayerController(string uuid, out PlayerController playerController)
    {
        if (has(NativeBindings.PlayerController.has, uuid))
        {
            playerController = new PlayerController(uuid);
            return true;
        }

        playerController = null!;
        return false;
    }

    // A call into the returned instance is not fault-gated the way ScriptHandle.tryInvoke is: a throw
    // faults the caller. Prefer the by-name overload for a target that may not be trusted.
    public static bool tryGetScript<T>(string uuid, out T script) where T : ScriptBase
        => Bridge.TryFindScript(uuid, out script);

    // Reaches a script by class name, with no compile-time reference to its type.
    public static bool tryGetScript(string uuid, string className, out ScriptHandle script)
        => Bridge.TryFindScript(uuid, className, out script);

    // The current scene's scene script of type T. Like tryGetScript, a call into it is not fault-gated.
    public static bool tryGetSceneScript<T>(out T script) where T : SceneScript
    {
        var found = Bridge.FindSceneScript<T>();
        script = found!;
        return found != null;
    }

    private static bool has(delegate* unmanaged<IntPtr, bool> nativeHas, string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            return nativeHas(uuidPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Spawn a minimal object (a Transform at the given position) and return its uuid. The object appears
    // on connected clients after the current tick. Hand the returned uuid to tryGetTransform to drive it.
    // For an object with models/colliders/scripts, save it as a prefab and use spawnPrefab. Returns "" and
    // spawns nothing while the scene is stopped (for example from a constructor in the editor before Play).
    public static string spawn(string name, float x, float y, float z)
    {
        var namePtr = Marshal.StringToCoTaskMemUTF8(name);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.spawnObject(namePtr, x, y, z)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(namePtr);
        }
    }

    public static string spawn(string name, Vector3 position) => spawn(name, position.X, position.Y, position.Z);

    // spawn under parentUuid ("" for the scene root), with the position and rotation (Euler degrees) in world
    // space. Returns "" and leaves nothing behind when the object has no Transform or setParent would refuse the
    // parent.
    public static string spawn(string name, Vector3 position, Vector3 rotation, string parentUuid)
        => hasParent(parentUuid) ? place(spawn(name, position), rotation, parentUuid) : "";

    // Spawn a prefab asset - its whole object subtree, with fresh uuids - with the root at the given
    // position, and return the root's uuid. Returns "" when prefabUuid isn't a registered prefab or its
    // body is malformed (the spawn is skipped and the server logs it; nothing throws), and while the scene is
    // stopped (for example from a constructor in the editor before Play). The prefab's asset
    // uuid is the one shown by the editor's asset browser. The spawned scripts exist
    // when this returns, so tryGetScript reaches them; their start() runs on their next pass, before their first
    // update.
    public static string spawnPrefab(string prefabUuid, float x, float y, float z)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(prefabUuid);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.spawnPrefab(uuidPtr, x, y, z)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    public static string spawnPrefab(string prefabUuid, Vector3 position)
        => spawnPrefab(prefabUuid, position.X, position.Y, position.Z);

    // spawnPrefab under parentUuid, placed in world space as the spawn overload with a parent is. The rotation
    // replaces the prefab root's own.
    public static string spawnPrefab(string prefabUuid, Vector3 position, Vector3 rotation, string parentUuid)
        => hasParent(parentUuid) ? place(spawnPrefab(prefabUuid, position), rotation, parentUuid) : "";

    private static bool hasParent(string parentUuid) => parentUuid.Length == 0 || objectExists(parentUuid);

    // Rotates a new root object, where local is world, then moves it under its parent.
    private static string place(string uuid, Vector3 rotation, string parentUuid)
    {
        if (uuid.Length == 0)
        {
            return "";
        }

        if (tryGetTransform(uuid, out Transform placed))
        {
            placed.setLocalRotation(rotation);
            if (parentUuid.Length == 0 || setParent(uuid, parentUuid))
            {
                return uuid;
            }
        }

        destroy(uuid);
        return "";
    }

    // Spawn an object that plays a particle effect asset once at the given position and rotation (Euler
    // degrees), and return its uuid. The server destroys the object when the effect has finished, so a looping
    // effect stays until the script destroys it. Returns "" when effectUuid isn't a particle effect whose body
    // loads, and while the scene is stopped. The effect's asset uuid is the one shown by the editor's asset
    // browser.
    public static string spawnEffect(string effectUuid, Vector3 position, Vector3 rotation)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(effectUuid);
        try
        {
            return Marshal.PtrToStringUTF8(NativeBindings.World.spawnEffect(
                uuidPtr, position.X, position.Y, position.Z, rotation.X, rotation.Y, rotation.Z)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    public static string spawnEffect(string effectUuid, Vector3 position)
        => spawnEffect(effectUuid, position, Vector3.Zero);

    // Ask every client to load an audio asset now, so that playing it later does not wait for the file. Call it
    // ahead of time, such as from start(). Clients keep the clip while the scene runs, and one that joins later
    // loads it too. Returns false when clipUuid isn't an audio asset, the scene is stopped or the scene run already
    // preloads 64 other clips.
    public static bool preloadSound(string clipUuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(clipUuid);
        try
        {
            return NativeBindings.World.preloadSound(uuidPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Play an audio asset once at a fixed position, heard by every joined client and attenuated by each one's
    // distance from it. Nothing is spawned, so there is nothing to move, and the sound cannot be stopped. volume is
    // clamped to [0, 1]. Returns false, sending nothing, when clipUuid isn't an audio asset, an argument isn't
    // finite, the group is unknown, the scene is stopped or too many sounds were played this tick. The first time a
    // client plays a clip the sound may be dropped while the file loads, even though this returned true; see
    // preloadSound.
    public static bool playSound(string clipUuid, Vector3 position, float volume = 1f,
                                 AudioGroup group = AudioGroup.Effects)
        => playOneShot(null, clipUuid, position, volume, group, null);

    // playSound with its own falloff and pitch, clamped like AudioSource's: full volume up to minDistance and silent
    // from maxDistance, both in world units, which is raised to minDistance if below it.
    public static bool playSound(string clipUuid, Vector3 position, float volume, AudioGroup group,
                                 float minDistance, float maxDistance, float pitch)
        => playOneShot(null, clipUuid, position, volume, group,
                       new SoundShape { minDistance = minDistance, maxDistance = maxDistance, pitch = pitch });

    // playSound heard only by the player holding playerSlot (PlayerController.getPlayerSlot()). Also returns false
    // for a slot outside 0..255. A slot nobody holds hears nothing, though this still returns true.
    public static bool playSoundFor(int playerSlot, string clipUuid, Vector3 position, float volume = 1f,
                                    AudioGroup group = AudioGroup.Effects)
        => playOneShot(playerSlot, clipUuid, position, volume, group, null);

    public static bool playSoundFor(int playerSlot, string clipUuid, Vector3 position, float volume, AudioGroup group,
                                    float minDistance, float maxDistance, float pitch)
        => playOneShot(playerSlot, clipUuid, position, volume, group,
                       new SoundShape { minDistance = minDistance, maxDistance = maxDistance, pitch = pitch });

    // Without a shape the native side applies its default one.
    private static bool playOneShot(int? playerSlot, string clipUuid, Vector3 position, float volume, AudioGroup group,
                                    SoundShape? shape)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(clipUuid);
        try
        {
            var (x, y, z, bus) = (position.X, position.Y, position.Z, (byte)group);
            var world = NativeBindings.World;

            if (playerSlot is not { } slot)
            {
                return shape is { } everyone
                    ? world.playSoundShaped(uuidPtr, x, y, z, volume, bus, everyone)
                    : world.playSound(uuidPtr, x, y, z, volume, bus);
            }

            return shape is { } own
                ? world.playSoundShapedFor(slot, uuidPtr, x, y, z, volume, bus, own)
                : world.playSoundFor(slot, uuidPtr, x, y, z, volume, bus);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Destroy an object and everything parented under it. With keepChildren only the object is destroyed, and
    // its children move up to its parent. Safe if the uuid is unknown/already gone (no-op). The removal takes
    // effect at the end of the tick (mark-for-deletion), so a wrapper held for a destroyed uuid degrades to
    // safe no-op calls afterward.
    public static void destroy(string uuid, bool keepChildren = false)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            NativeBindings.World.destroyObject(uuidPtr, keepChildren);
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    // Cast a ray against scene colliders. Returns true and fills `hit` with the nearest collider within
    // maxDistance whose layer is in layerMask; false (and hit = default) on a miss. The math runs on the
    // server via the sim query injected into BindingContext. Direction need not be normalized. Trigger colliders
    // are skipped unless includeTriggers is true.
    public static bool raycast(Vector3 origin, Vector3 direction, float maxDistance, out RaycastHit hit,
                               uint layerMask = 0xFFFFFFFFu, string ignoreUuid = "", bool includeTriggers = false)
    {
        hit = default;

        var ignorePtr = Marshal.StringToCoTaskMemUTF8(ignoreUuid);
        string raw;
        try
        {
            // Native returns "uuid,dist,px,py,pz,nx,ny,nz" into its thread-local buffer, or "" on a miss;
            // marshal it out immediately (return ownership is native's) and parse. ignoreUuid (our arg,
            // our ownership) lets the caller exclude an object and its own body's colliders - used to skip self.
            raw = Marshal.PtrToStringUTF8(NativeBindings.World.raycast(
                origin.X, origin.Y, origin.Z, direction.X, direction.Y, direction.Z,
                maxDistance, layerMask, ignorePtr, includeTriggers)) ?? "";
        }
        finally
        {
            Marshal.FreeCoTaskMem(ignorePtr);
        }

        if (raw.Length == 0)
        {
            return false;
        }

        var parts = raw.Split(',');
        if (parts.Length != 8)
        {
            return false;
        }

        // std::to_string writes with the C locale ('.' decimal), so parse invariant to match.
        hit = new RaycastHit
        {
            objectUuid = parts[0],
            distance = float.Parse(parts[1], CultureInfo.InvariantCulture),
            point = new Vector3(
                float.Parse(parts[2], CultureInfo.InvariantCulture),
                float.Parse(parts[3], CultureInfo.InvariantCulture),
                float.Parse(parts[4], CultureInfo.InvariantCulture)),
            normal = new Vector3(
                float.Parse(parts[5], CultureInfo.InvariantCulture),
                float.Parse(parts[6], CultureInfo.InvariantCulture),
                float.Parse(parts[7], CultureInfo.InvariantCulture))
        };
        return true;
    }

    // Every object whose collider overlaps the given sphere and whose layer is in layerMask, except
    // ignoreUuid and the colliders of its own body. Trigger colliders are skipped unless includeTriggers is true.
    // Hand a returned uuid to tryGetTransform/tryGetRigidBody to act on it.
    public static string[] overlapSphere(Vector3 center, float radius, uint layerMask = 0xFFFFFFFFu,
                                         string ignoreUuid = "", bool includeTriggers = false)
    {
        var ignorePtr = Marshal.StringToCoTaskMemUTF8(ignoreUuid);
        try
        {
            var raw = Marshal.PtrToStringUTF8(NativeBindings.World.overlapSphere(
                center.X, center.Y, center.Z, radius, layerMask, ignorePtr, includeTriggers)) ?? "";

            return raw.Length == 0 ? Array.Empty<string>() : raw.Split(',');
        }
        finally
        {
            Marshal.FreeCoTaskMem(ignorePtr);
        }
    }

    // Generic component operations, keyed by the same type-name strings the editor's component list and
    // ComponentRegistry use ("RigidBody", "Box", "Sphere", "ModelRenderer", "LightRenderer",
    // "ParticleEmitter", "AudioSource", "AudioListener", "Environment", "PostProcessing", "ConstantMotion",
    // "PlayerController", "Camera", "Animator", "Transform").
    // Transform is queryable but not addable/removable (it is structural); Script is not addressable through this
    // API at all (adding one needs a class name).
    //
    // addComponent/removeComponent apply immediately - a hasComponent call later in the same tick already
    // reflects them - but replicate to clients after the tick finishes, one message per changed object, so a
    // burst of calls on one object costs one message, not one per call.
    public static bool hasComponent(string uuid, string componentType) =>
        withTwoStrings(NativeBindings.ComponentOps.hasComponent, uuid, componentType);

    // Fails safely (returns false, no change) for: an unknown uuid, an unrecognized type name, Transform,
    // Script, or a unique-per-type component the object already carries.
    public static bool addComponent(string uuid, string componentType) =>
        withTwoStrings(NativeBindings.ComponentOps.addComponent, uuid, componentType);

    // Fails safely (returns false, no change) for: an unknown uuid, an unrecognized type name, Transform,
    // Script, or a component the object does not currently carry.
    public static bool removeComponent(string uuid, string componentType) =>
        withTwoStrings(NativeBindings.ComponentOps.removeComponent, uuid, componentType);

    // Every component type name the object currently carries (Transform included, Script excluded, order
    // unspecified). Empty for an unknown uuid.
    public static string[] getComponentTypes(string uuid)
    {
        var uuidPtr = Marshal.StringToCoTaskMemUTF8(uuid);
        try
        {
            var raw = Marshal.PtrToStringUTF8(NativeBindings.ComponentOps.getComponentTypes(uuidPtr)) ?? "";
            return raw.Length == 0 ? Array.Empty<string>() : raw.Split(',');
        }
        finally
        {
            Marshal.FreeCoTaskMem(uuidPtr);
        }
    }

    private static bool withTwoStrings(delegate* unmanaged<IntPtr, IntPtr, bool> native, string a, string b)
    {
        var aPtr = Marshal.StringToCoTaskMemUTF8(a);
        var bPtr = Marshal.StringToCoTaskMemUTF8(b);
        try
        {
            return native(aPtr, bPtr);
        }
        finally
        {
            Marshal.FreeCoTaskMem(aPtr);
            Marshal.FreeCoTaskMem(bPtr);
        }
    }
}
