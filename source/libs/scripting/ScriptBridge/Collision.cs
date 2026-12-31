using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.InteropServices;

namespace ScriptBridge;

// A solid contact as one of its two objects saw it. On the enter, relativeSpeed and impulse cover the whole hit, the
// tick before included if the two were about to meet on it; on a stay they are this tick's.
public sealed class Collision
{
    public Collision(string otherUuid, IReadOnlyList<Vector3>? points = null, Vector3 point = default,
                     Vector3 normal = default, float relativeSpeed = 0.0f, Vector3 impulse = default)
    {
        this.otherUuid = otherUuid;
        this.points = points ?? Array.Empty<Vector3>();
        this.point = point;
        this.normal = normal;
        this.relativeSpeed = relativeSpeed;
        this.impulse = impulse;
    }

    public string otherUuid { get; }

    // Where the surfaces touch, in world units.
    public IReadOnlyList<Vector3> points { get; }

    // The points' average, weighted by the load on each.
    public Vector3 point { get; }

    // Unit length, from the other object toward this one.
    public Vector3 normal { get; }

    // Meters per second the two closed at along the normal before the contact was solved. An object at rest reads about
    // 0.2 while awake, the speed gravity adds each tick, and 0 once it falls asleep.
    public float relativeSpeed { get; }

    // Newton-seconds the contact gave this object, normal, bounce and friction. A light body that takes only a share
    // of it changes velocity by less. A stay's divided by the tick length is newtons.
    public Vector3 impulse { get; }

    // False when nothing was measured: points is empty and the numbers are zero.
    public bool hasContact => points.Count > 0;
}

// The layout of ScriptEngine::NativeContact.
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct CollisionContactData
{
    public Vector3 point;
    public Vector3 normal;
    public Vector3 impulse;
    public float relativeSpeed;
    public int pointCount;
    public float* points;

    // Copies the points, which are only valid during the call.
    public readonly Collision toCollision(string otherUuid)
    {
        var copy = new Vector3[pointCount];
        for (var i = 0; i < copy.Length; i++)
        {
            copy[i] = new Vector3(points[3 * i], points[3 * i + 1], points[3 * i + 2]);
        }

        return new Collision(otherUuid, copy, point, normal, relativeSpeed, impulse);
    }
}
