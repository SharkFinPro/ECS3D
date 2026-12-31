using System;
using System.Numerics;
using ScriptBridge;

public class PlayerScript : ScriptBase
{
    // Meters per second, at a full stride.
    [ExposeToEditor("Top Speed")]
    private float m_topSpeed = 1.8f;

    // Meters per second at a full stride while the sprint key is held.
    [ExposeToEditor("Sprint Speed")]
    private float m_sprintSpeed = 3.6f;

    // The vertical speed, in meters per second, a jump leaves at.
    [ExposeToEditor("Jump Force")]
    private float m_jumpForce = 3.0f;

    [ExposeToEditor("Look Sensitivity")]
    private float m_lookSensitivity = 0.15f;

    [ExposeToEditor("Invert Look")]
    private bool m_invertLook = false;

    // Look with the mouse alone, the cursor locked and hidden, rather than while the right button is held.
    [ExposeToEditor("Lock Cursor")]
    private bool m_lockCursor = false;

    // So that turning the option off withdraws only a wish this script made.
    private bool m_askedForLock = false;

    // The share of the gap between the player's horizontal velocity and the one it steers for that it closes each
    // tick, on the ground or in the air.
    private const float Grip = 0.1f;

    // Pitch stays shy of straight up/down so the view can't roll past vertical.
    private const float MaxPitch = 89.0f;

    // Degrees per component by which the Transform may stray from the look angles before they are written back.
    private const float RotationTolerance = 1e-3f;

    // Key names, read with StarterUtils.parseKey. The arrow keys always move too, and the right shift key always
    // sprints.
    [ExposeToEditor("Forward Key")]
    private string m_forward = "W";

    [ExposeToEditor("Back Key")]
    private string m_back = "S";

    [ExposeToEditor("Left Key")]
    private string m_left = "A";

    [ExposeToEditor("Right Key")]
    private string m_right = "D";

    [ExposeToEditor("Jump Key")]
    private string m_jump = "Space";

    [ExposeToEditor("Sprint Key")]
    private string m_sprint = "LeftShift";

    private readonly KeyBinding m_forwardBinding = new KeyBinding("PlayerScript Forward Key");
    private readonly KeyBinding m_backBinding = new KeyBinding("PlayerScript Back Key");
    private readonly KeyBinding m_leftBinding = new KeyBinding("PlayerScript Left Key");
    private readonly KeyBinding m_rightBinding = new KeyBinding("PlayerScript Right Key");

    private readonly KeyBinding m_jumpBinding = new KeyBinding("PlayerScript Jump Key");
    private readonly KeyBinding m_sprintBinding = new KeyBinding("PlayerScript Sprint Key");

    // The way the player steers this tick, of unit length or zero, read from input.
    private Vector3 m_heading = Vector3.Zero;

    private bool m_sprinting = false;

    private bool m_jumpRequested = false;

    // Set by a jump until the player is airborne or stops rising. The ground can still count as holding the player
    // for a tick or two after a jump, and a held key must not jump again from it.
    private bool m_rising = false;

    // Accumulated mouse-look angles (degrees). The camera follows the object's rotation (RenderSystem
    // rotates the Camera's direction by it), so rotating the Transform here is what turns the view.
    private float m_yaw = 0.0f;
    private float m_pitch = 0.0f;

    public override void start()
    {
        seedLookFromTransform();
        // A reload makes a new instance, but the object's wish stays.
        m_askedForLock = input.isCursorLocked();

        Log.info("Player is ready!");
    }

    public override void fixedUpdate(float dt)
    {
        updateCursorLock();

        if (isRespawnNeeded())
        {
            respawn();
        }

        // Changes of velocity, so the player moves the same whatever its mass; the mass only decides how hard it
        // pushes what it runs into.
        Vector3 velocity = rigidBody.getVelocity();
        if (rigidBody.isFalling() || velocity.Y <= 0.0f)
        {
            m_rising = false;
        }

        float speed = m_sprinting ? m_sprintSpeed : m_topSpeed;
        Vector3 steer = (m_heading * speed - new Vector3(velocity.X, 0.0f, velocity.Z)) * Grip;
        if (m_jumpRequested)
        {
            // Replaces the vertical velocity rather than adding to it, so every jump leaves at the same speed
            // whatever the player was moving at when it pressed the key.
            // A support already rising faster than a jump leaves carries the player on untouched, and must not lock
            // out the next jump while it does.
            steer.Y = MathF.Max(m_jumpForce - velocity.Y, 0.0f);
            m_rising = steer.Y > 0.0f;
        }

        rigidBody.applyForce(steer, rigidBody.getWorldCenterOfMass(), ForceMode.VelocityChange);

        m_heading = Vector3.Zero;
        m_sprinting = false;
        m_jumpRequested = false;

        // Mouse-look owns rotation, so cancel any physics spin (e.g. from a collision) before physics
        // integrates it this tick - otherwise the view would fight/jitter against the look direction.
        rigidBody.setAngularVelocity(0, 0, 0);
        restoreLookRotation();
    }

    public override void variableUpdate()
    {
        // Look first so movement uses this tick's heading (movement is relative to the current yaw).
        handleLook();
        handleInput();
    }

    public override void stop()
    {
        Log.info("Stopping.");
    }

    private bool isRespawnNeeded()
    {
        return transform.getWorldPosition().Y < -250.0f;
    }

    private void respawn()
    {
        transform.stop();
        transform.start();
        seedLookFromTransform();
        rigidBody.setVelocity(0, 0, 0);
    }

    // Seeds from any editor-set body rotation so mouse-look starts from the placed facing.
    private void seedLookFromTransform()
    {
        Vector3 rotation = transform.getLocalRotation();
        m_pitch = Math.Clamp(rotation.X, -MaxPitch, MaxPitch);
        m_yaw = rotation.Y;
    }

    // A contact can rewrite the stored Euler triple: it tilts the body, and the same orientation can come back as an
    // alternate triple (yaw mirrored through 180 degrees). Writing the look angles back keeps the view level.
    private void restoreLookRotation()
    {
        Vector3 rotation = transform.getLocalRotation();
        if (MathF.Abs(rotation.X - m_pitch) > RotationTolerance
            || MathF.Abs(rotation.Y - m_yaw) > RotationTolerance
            || MathF.Abs(rotation.Z) > RotationTolerance)
        {
            transform.setLocalRotation(m_pitch, m_yaw, 0.0f);
        }
    }

    // Read every tick, so the option can be changed while the scene runs.
    private void updateCursorLock()
    {
        if (m_lockCursor || m_askedForLock)
        {
            input.setCursorLocked(m_lockCursor);
            m_askedForLock = m_lockCursor;
        }
    }

    private void handleLook()
    {
        if (!input.windowIsFocused())
        {
            return;
        }

        // Without the lock, only look while the right mouse button is held (same convention as the free-fly camera),
        // so plain cursor movement doesn't swing the view.
        if (!m_lockCursor && !input.mouseButton(MouseButton.Right))
        {
            return;
        }

        Vector2 delta = input.mouseDelta();

        // Mouse right -> look right; mouse up -> look up (flip the vertical with Invert Look). Pitch is
        // clamped shy of straight up/down so the view can't roll past vertical.
        m_yaw -= delta.X * m_lookSensitivity;
        float pitchStep = delta.Y * m_lookSensitivity;
        m_pitch += m_invertLook ? pitchStep : -pitchStep;
        m_pitch = Math.Clamp(m_pitch, -MaxPitch, MaxPitch);

        transform.setLocalRotation(m_pitch, m_yaw, 0.0f);
    }

    private void handleInput()
    {
        if (!input.windowIsFocused())
        {
            return;
        }

        // Movement follows where the player faces: forward is the camera's forward projected onto the
        // ground plane (yaw only, so looking up/down doesn't tilt movement). Assumes the camera's forward
        // is the object's -Z, so the body's yaw is the movement heading.
        float forwardInput = 0;
        if (isHeld(m_forwardBinding.refresh(m_forward), Key.UP))
        {
            forwardInput += 1.0f;
        }

        if (isHeld(m_backBinding.refresh(m_back), Key.DOWN))
        {
            forwardInput -= 1.0f;
        }

        float strafeInput = 0;
        if (isHeld(m_rightBinding.refresh(m_right), Key.RIGHT))
        {
            strafeInput += 1.0f;
        }

        if (isHeld(m_leftBinding.refresh(m_left), Key.LEFT))
        {
            strafeInput -= 1.0f;
        }

        if (forwardInput != 0 || strafeInput != 0)
        {
            // Base heading is the camera's own facing (its direction field) on the ground plane, so
            // "forward" follows wherever the camera actually points - not an assumed -Z.
            Vector3 camDir = camera.getDirection();
            Vector3 baseForward = new Vector3(camDir.X, 0.0f, camDir.Z);
            baseForward = baseForward.LengthSquared() > 0.0001f
                ? Vector3.Normalize(baseForward)
                : new Vector3(0.0f, 0.0f, -1.0f); // camera looks straight up/down: fall back to forward

            // Rotate the base heading by the look yaw, not the Transform's Euler Y, which a contact can rewrite to
            // an alternate triple with the same orientation but a different yaw.
            float yawRad = m_yaw * (MathF.PI / 180.0f);
            float cos = MathF.Cos(yawRad), sin = MathF.Sin(yawRad);
            Vector3 forward = new Vector3(
                baseForward.X * cos + baseForward.Z * sin,
                0.0f,
                -baseForward.X * sin + baseForward.Z * cos
            );
            Vector3 right = new Vector3(-forward.Z, 0.0f, forward.X);

            Vector3 move = forward * forwardInput + right * strafeInput;
            if (move.LengthSquared() > 0.0f)
            {
                m_heading = Vector3.Normalize(move);
            }
        }

        m_sprinting = isHeld(m_sprintBinding.refresh(m_sprint), Key.RIGHTSHIFT);

        Key? jumpKey = m_jumpBinding.refresh(m_jump);
        if (!m_rising && !rigidBody.isFalling() && jumpKey.HasValue && input.keyIsPressed(jumpKey.Value))
        {
            m_jumpRequested = true;
        }
    }

    private bool isHeld(Key? bound, Key alternate)
    {
        return (bound.HasValue && input.keyIsPressed(bound.Value)) || input.keyIsPressed(alternate);
    }
}
