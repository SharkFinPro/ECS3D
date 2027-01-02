using System;
using System.Collections.Generic;
using System.Numerics;

namespace ScriptBridge;

public abstract class ScriptBase : ScriptInstance
{
    public string EntityId
    {
        get => OwnerId;
        internal set => OwnerId = value;
    }

    protected RigidBody rigidBody { get; private set; } = null!;

    protected Transform transform { get; private set; } = null!;

    // This script's own camera (read-only), for moving relative to where the view faces. Reads a forward
    // default (0,0,-1) if the object has no Camera.
    protected Camera camera { get; private set; } = null!;

    // This script's own player's input, resolved through its object's PlayerController. Reads as "nothing
    // pressed" if the object has no PlayerController. Prefer this over the global InputUtils, which reads
    // every player's input aggregated together.
    protected PlayerInput input { get; private set; } = null!;

    private TickNeeds? _contactNeeds;

    // Worked out once, since tickNeeds is read again on every timer change.
    internal override TickNeeds contactNeeds => _contactNeeds ??= overriddenContacts();

    private TickNeeds overriddenContacts()
    {
        Action<Collision> enter = onCollisionEnter;
        Action<Collision> stay = onCollisionStay;

        var needs = TickNeeds.None;
        if (enter.Method.DeclaringType != typeof(ScriptBase))
        {
            needs |= TickNeeds.EnterContact;
        }

        if (stay.Method.DeclaringType != typeof(ScriptBase))
        {
            needs |= TickNeeds.StayContact;
        }

        return needs;
    }

    internal void initComponents()
    {
        rigidBody = new RigidBody(EntityId);
        transform = new Transform(EntityId);
        camera = new Camera(EntityId);
        input = new PlayerInput(EntityId);
    }

    // Reach another script by type. Returns null if the object has no script of type T (or no such
    // object). The no-argument overloads target this script's own object, for sibling-script access.
    protected T? getScript<T>(string uuid) where T : ScriptBase => Bridge.FindScript<T>(uuid);

    protected T? getScript<T>() where T : ScriptBase => Bridge.FindScript<T>(EntityId);

    // All scripts on an object, for the untyped case (e.g. broadcasting an intent to whatever is there).
    protected IReadOnlyList<ScriptBase> getScripts(string uuid) => Bridge.FindScripts(uuid);

    protected IReadOnlyList<ScriptBase> getScripts() => Bridge.FindScripts(EntityId);

    // Scene queries that automatically ignore this script's own object and the colliders of its own body
    // (a compound body's child colliders), so a ray/overlap cast from an object does not report itself.
    // Use these instead of the World.* versions unless you specifically want
    // self included (the World.* ones take an optional ignoreUuid too). Triggers are skipped by default.
    protected bool raycast(Vector3 origin, Vector3 direction, float maxDistance, out RaycastHit hit,
                           uint layerMask = 0xFFFFFFFF, bool includeTriggers = false)
        => World.raycast(origin, direction, maxDistance, out hit, layerMask, EntityId, includeTriggers);

    protected string[] overlapSphere(Vector3 center, float radius, uint layerMask = 0xFFFFFFFF,
                                     bool includeTriggers = false)
        => World.overlapSphere(center, radius, layerMask, EntityId, includeTriggers);

    protected RaycastHit[] raycastAll(Vector3 origin, Vector3 direction, float maxDistance,
                                      uint layerMask = 0xFFFFFFFF, bool includeTriggers = false)
        => World.raycastAll(origin, direction, maxDistance, layerMask, EntityId, includeTriggers);

    protected bool sphereCast(Vector3 center, float radius, Vector3 direction, float maxDistance, out RaycastHit hit,
                              uint layerMask = 0xFFFFFFFF, bool includeTriggers = false)
        => World.sphereCast(center, radius, direction, maxDistance, out hit, layerMask, EntityId, includeTriggers);

    // #lizard forgives
    [System.Diagnostics.CodeAnalysis.SuppressMessage("Major Code Smell", "S107",
        Justification = "Mirrors World.boxCast.")]
    protected bool boxCast(Vector3 center, Vector3 halfExtents, Vector3 rotation, Vector3 direction,
                           float maxDistance, out RaycastHit hit, uint layerMask = 0xFFFFFFFF,
                           bool includeTriggers = false)
        => World.boxCast(center, halfExtents, rotation, direction, maxDistance, out hit, layerMask, EntityId,
                         includeTriggers);

    // #lizard forgives
    [System.Diagnostics.CodeAnalysis.SuppressMessage("Major Code Smell", "S107",
        Justification = "Mirrors World.capsuleCast.")]
    protected bool capsuleCast(Vector3 center, float radius, float height, Vector3 rotation, Vector3 direction,
                               float maxDistance, out RaycastHit hit, uint layerMask = 0xFFFFFFFF,
                               bool includeTriggers = false)
        => World.capsuleCast(center, radius, height, rotation, direction, maxDistance, out hit, layerMask, EntityId,
                             includeTriggers);

    protected string[] overlapBox(Vector3 center, Vector3 halfExtents, Vector3 rotation,
                                  uint layerMask = 0xFFFFFFFF, bool includeTriggers = false)
        => World.overlapBox(center, halfExtents, rotation, layerMask, EntityId, includeTriggers);

    protected string[] overlapCapsule(Vector3 center, float radius, float height, Vector3 rotation,
                                      uint layerMask = 0xFFFFFFFF, bool includeTriggers = false)
        => World.overlapCapsule(center, radius, height, rotation, layerMask, EntityId, includeTriggers);

    // Contact events, dispatched by the server after each tick's collision pass: enter the tick contact begins, stay
    // every tick it persists, exit the tick it ends (otherUuid may already be destroyed by then). Override either form
    // of enter and stay; the Collision one gets solid contacts only.
    public virtual void onCollisionEnter(Collision collision) => onCollisionEnter(collision.otherUuid);
    public virtual void onCollisionStay(Collision collision) => onCollisionStay(collision.otherUuid);
    public virtual void onCollisionEnter(string otherUuid) {}
    public virtual void onCollisionStay(string otherUuid) {}
    public virtual void onCollisionExit(string otherUuid) {}

    // The same for a pair with a trigger collider, on both of its objects.
    public virtual void onTriggerEnter(string otherUuid) => onCollisionEnter(otherUuid);
    public virtual void onTriggerStay(string otherUuid) => onCollisionStay(otherUuid);
    public virtual void onTriggerExit(string otherUuid) => onCollisionExit(otherUuid);

    // A clip that does not loop reached the end on this object's Animator.
    public virtual void onAnimationFinished(string clipName) {}
}
