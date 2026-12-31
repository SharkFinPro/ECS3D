#include "DefaultWelcome.h"
#include "DefaultProjectParts.h"
#include "DefaultShapes.h"
#include "RestPose.h"
#include <WorldUnits.h>
#include <nlohmann/json.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;
using namespace defaultproject;

namespace {
  // The Shape Shelf is a slab; its top is the plane the library shapes rest on.
  const glm::vec3 shelfCenter(-17.0f, 0.5f, 22.0f);
  const glm::vec3 shelfScale(1.5f, 0.5f, 4.0f);
  constexpr float shapeScale = 0.5f;
  constexpr float welcomeSunArcTiltDegrees = 30.0f;

  // The cart's ramp is a static wedge rising toward -x, so the cart rolls downhill toward +x. The cart is laid out
  // in the slope's frame: its wheels sit a radius above the surface.
  constexpr float cartRampDegrees = 8.0f;
  constexpr float cartRampEndX = -6.0f;
  constexpr float cartZ = 0.0f;
  constexpr float cartRampHalfRun = 3.5f;
  constexpr float cartRampHalfWidth = 2.5f;
  constexpr float cartStartAlongRamp = 1.5f;
  const glm::vec3 cartChassisHalf(1.5f, 0.3f, 0.8f);
  constexpr float cartWheelRadius = 0.5f;
  constexpr float cartWheelX = 1.0f;
  constexpr float cartWheelY = -0.3f;
  constexpr float cartWheelZ = 1.3f;
  constexpr float cartTireWidth = 0.3f;
  constexpr float cartChassisHeight = cartWheelRadius - cartWheelY;
  constexpr float cartChassisMass = 10.0f;
  constexpr float cartWheelMass = 1.0f;
  constexpr float cartWheelFriction = 0.5f;
  constexpr float cartBearingDamping = 0.05f;

  json named(json object, const std::string& name)
  {
    object["name"] = name;

    return object;
  }

  json retextured(json object, const std::string& texture)
  {
    for (auto& component : object.at("components"))
    {
      if (component.at("type") == "ModelRenderer")
      {
        component["textureUUID"] = texture;
        component["specularMapUUID"] = whiteTexture;
      }
    }

    return object;
  }

  json hidden(json object)
  {
    for (auto& component : object.at("components"))
    {
      if (component.at("type") == "ModelRenderer")
      {
        component["shouldRender"] = false;
      }
    }

    return object;
  }

  json withoutRigidBody(json object)
  {
    json kept = json::array();
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") != "RigidBody")
      {
        kept.push_back(component);
      }
    }

    object["components"] = std::move(kept);

    return object;
  }

  json withoutModel(json object)
  {
    json kept = json::array();
    for (const auto& component : object.at("components"))
    {
      if (component.at("type") != "ModelRenderer")
      {
        kept.push_back(component);
      }
    }

    object["components"] = std::move(kept);

    return object;
  }

  json withFriction(json object, const float friction)
  {
    for (auto& component : object.at("components"))
    {
      if (component.at("type") == "RigidBody")
      {
        component["friction"] = friction;
      }
    }

    return object;
  }

  // Replaces the object's collider with a solid cylinder whose axis, local y turned a quarter about x, is the
  // object's z.
  json withAxleCylinderCollider(json object, const float radius, const float height)
  {
    for (auto& component : object.at("components"))
    {
      if (component.at("type") == "Collider")
      {
        component = {
          { "type", "Collider" },
          { "subType", "Cylinder" },
          { "position", vec(glm::vec3(0.0f)) },
          { "rotation", vec(glm::vec3(90.0f, 0.0f, 0.0f)) },
          { "radius", radius },
          { "height", height },
          { "renderCollider", false },
          { "isTrigger", false },
          { "layer", 0u },
          { "mask", 0xFFFFFFFFu },
          { "bounciness", 0.0f },
          { "material", "" }
        };
      }
    }

    return object;
  }

  json field(const std::string& name, const std::string& type, json value)
  {
    json entry;
    entry["name"] = name;
    entry["type"] = type;
    entry["value"] = std::move(value);

    return entry;
  }

  json floatField(const std::string& name, const float value)
  {
    return field(name, "float", value);
  }

  json intField(const std::string& name, const int value)
  {
    return field(name, "int", value);
  }

  json stringField(const std::string& name, const std::string& value)
  {
    return field(name, "string", value);
  }

  json boolField(const std::string& name, const bool value)
  {
    return field(name, "bool", value);
  }

  json vectorField(const std::string& name, const glm::vec3& value)
  {
    return field(name, "vector3", vec(value));
  }

  json script(const std::string& className, json fields)
  {
    json entry;
    entry["type"] = "Script";
    entry["className"] = className;
    entry["fields"] = std::move(fields);

    return entry;
  }

  json withScripts(json object, std::initializer_list<json> scripts)
  {
    for (const auto& entry : scripts)
    {
      object["scripts"].push_back(entry);
    }

    return object;
  }

  // A looping sound plays from the start of the scene; a one-shot waits for a script to strike it.
  struct SoundSettings
  {
    std::string clip;
    float volume = 1.0f;
    float minDistance = 1.0f;
    float maxDistance = 50.0f;
    float pitch = 1.0f;
    bool loop = true;
    bool spatial = true;
    std::string group = "effects";
  };

  json withSound(json object, const SoundSettings& sound)
  {
    object["components"].push_back({
      { "type", "AudioSource" },
      { "clip", sound.clip },
      { "group", sound.group },
      { "loop", sound.loop },
      { "volume", sound.volume },
      { "pitch", sound.pitch },
      { "spatial", sound.spatial },
      { "minDistance", sound.minDistance },
      { "maxDistance", sound.maxDistance },
      { "playOnStart", sound.loop },
      { "restartSequence", 0u }
    });

    return object;
  }

  json emptyObject(const std::string& name, const glm::vec3& position)
  {
    return makeObject(name, json::array({ transform(position) }));
  }

  json child(json parent, json object)
  {
    parent["children"].push_back(std::move(object));

    return parent;
  }

  json accentLight(const std::string& name, const glm::vec3& position, const glm::vec3& color)
  {
    // The accents bob 5.5 to 8.5 above the ground they light, where this brightness attenuates to about 0.8.
    return named(pointLight(position, color, 40.0f, 20.0f, 30.0f), name);
  }

  void append(json& objects, const json& more)
  {
    for (const auto& object : more)
    {
      objects.push_back(object);
    }
  }

  // Four by four tiles of 20 x 20 under one invisible collider. The tiles inherit the collider's scale, so
  // their local scale and offsets divide it back out.
  json buildGround()
  {
    constexpr float halfSize = 40.0f;
    constexpr float tileSize = 20.0f;
    constexpr float localHalfTile = tileSize / 2.0f / halfSize;

    auto ground = hidden(named(rigidBlock({ 0.0f, -1.0f, 0.0f }, { halfSize, 1.0f, halfSize }), "Ground"));

    for (int row = 0; row < 4; ++row)
    {
      for (int column = 0; column < 4; ++column)
      {
        const float x = (static_cast<float>(column) - 1.5f) * tileSize / halfSize;
        const float z = (static_cast<float>(row) - 1.5f) * tileSize / halfSize;

        ground = child(std::move(ground), makeObject("Ground Tile", json::array({
          transform({ x, 1.0f, z }, { localHalfTile, 1.0f, localHalfTile }),
          modelRenderer(planeTileModel, gridCheckerTexture, whiteTexture)
        })));
      }
    }

    return json::array({ ground });
  }

  json motionSound(const float fullSpeed)
  {
    return script("MotionSound", json::array({ floatField("m_fullSpeed", fullSpeed) }));
  }

  json buildHero()
  {
    const auto satellite = makeObject("Satellite", json::array({
      transform({ 0.0f, 0.0f, 1.5f }, { 0.06f, 0.06f, 0.12f }),
      modelRenderer(cubeModel, whiteTexture, whiteTexture)
    }));

    const auto earth = child(makeObject("Earth", json::array({
      transform({ 0.0f, 8.0f, -16.0f }, glm::vec3(4.0f)),
      modelRenderer(sphereModel, earthTexture, earthSpecularTexture)
    }), json::array({
      script("Spinner", json::array({
        vectorField("m_axis", { 0.0f, 1.0f, 0.0f }),
        floatField("m_degreesPerSecond", 10.0f)
      }))
    })), satellite);

    const auto moon = makeObject("Moon", json::array({
      transform({ 9.0f, 8.0f, -16.0f }, glm::vec3(1.2f)),
      modelRenderer(sphereModel, whiteTexture, whiteTexture)
    }), json::array({
      script("Orbiter", json::array({
        stringField("m_centerObject", "Earth"),
        floatField("m_radius", 9.0f),
        floatField("m_periodSeconds", 20.0f)
      }))
    }));

    return json::array({
      withSound(earth, { .clip = planetHumSound, .volume = 0.5f, .minDistance = 8.0f, .maxDistance = 60.0f }),
      withSound(moon, { .clip = moonChimesSound, .volume = 0.25f, .minDistance = 4.0f, .maxDistance = 45.0f })
    });
  }

  json buildLights()
  {
    // DayNightCycle owns the Sun's position from the first tick; this is where it stands at its Start Time.
    constexpr float startTime = 0.3f;
    constexpr float arcRadius = 40.0f;
    const float angle = 2.0f * std::numbers::pi_v<float> * startTime;
    const float tilt = welcomeSunArcTiltDegrees * std::numbers::pi_v<float> / 180.0f;
    const glm::vec3 sunPosition(arcRadius * std::cos(angle), arcRadius * std::sin(angle) * std::cos(tilt),
                                arcRadius * std::sin(angle) * std::sin(tilt));

    // Its icon sits at the arc point, which is 40 units from the arc center, so aiming at the center puts it there.
    json objects = json::array({
      sun(glm::normalize(-sunPosition), { 1.0f, 0.97f, 0.9f }, 0.25f, 0.8f, 0.5f, 100.0f)
    });

    // DayNightCycle blends the sky held here (the defaults are a clear day) and scales this light haze.
    objects.front().at("components").push_back({ { "type", "Environment" }, { "fogDensity", 0.0003f } });

    struct Accent
    {
      const char* name;
      glm::vec3 position;
      glm::vec3 color;
      float phase;
    };

    const Accent accents[] = {
      { "Light Red", { -10.0f, 7.0f, -22.0f }, { 1.0f, 0.15f, 0.15f }, 0.0f },
      { "Light Green", { 10.0f, 7.0f, -22.0f }, { 0.15f, 1.0f, 0.2f }, 120.0f },
      { "Light Blue", { 0.0f, 7.0f, -29.0f }, { 0.2f, 0.35f, 1.0f }, 240.0f }
    };

    for (const auto& accent : accents)
    {
      objects.push_back(withScripts(accentLight(accent.name, accent.position, accent.color), {
        script("Bobber", json::array({
          floatField("m_amplitude", 1.5f),
          floatField("m_frequencyHz", 0.2f),
          floatField("m_phaseDegrees", accent.phase)
        }))
      }));
    }

    return objects;
  }

  // 24 one-unit blocks, 2 x 2 x 6, each face exactly against its neighbors and the ground.
  json buildBlockTower()
  {
    json objects = json::array();

    for (int layer = 0; layer < 6; ++layer)
    {
      for (int x = 0; x < 2; ++x)
      {
        for (int z = 0; z < 2; ++z)
        {
          const glm::vec3 position(-31.5f + static_cast<float>(x),
                                   0.5f + static_cast<float>(layer),
                                   -0.5f + static_cast<float>(z));

          const auto towerBlock = withScripts(retextured(named(block(position, glm::vec3(0.5f)), "Tower Block"),
                                                         checkerOrangeTexture), {
            script("ImpactSound", json::array({
              floatField("m_cooldown", 0.15f),
              floatField("m_pitchVariation", 0.12f),
              floatField("m_ringSeconds", 0.5f)
            }))
          });

          objects.push_back(withSound(towerBlock, { .clip = blockKnockSound, .volume = 0.9f, .minDistance = 4.0f,
                                                    .maxDistance = 60.0f, .loop = false }));
        }
      }
    }

    return objects;
  }

  json spawner(const std::string& name, const glm::vec3& position, const std::string& prefab,
               const float interval, const int maxAlive, const float radius)
  {
    return withScripts(emptyObject(name, position), {
      script("Spawner", json::array({
        stringField("m_prefab", prefab),
        floatField("m_interval", interval),
        intField("m_maxAlive", maxAlive),
        floatField("m_offsetRadius", radius)
      }))
    });
  }

  json buildRampAndPad()
  {
    const auto ramp = named(instanceOf(rampBody(), { -25.0f, 3.0f, 10.0f }, { 7.0f, 3.0f, 2.0f },
                                       { 0.0f, 180.0f, 0.0f }), "Ramp");

    const auto pad = withScripts(retextured(named(rigidBlock({ -25.0f, 0.25f, 22.0f }, { 2.5f, 0.25f, 2.5f }),
                                                  "Bounce Pad"), paletteGreenTexture), {
      script("BouncePad", json::array({ floatField("m_strength", 2.4f) })),
      script("ColorOnHit", json::array({ stringField("m_hitTexture", paletteRedTexture) })),
      // Only D and A, so the steady bouncing never clashes with the music.
      script("ImpactSound", json::array({
        stringField("m_semitones", "0,7,-5"),
        floatField("m_fullSpeed", 14.0f),
        floatField("m_cooldown", 0.3f),
        floatField("m_ringSeconds", 1.3f)
      }))
    });

    return json::array({
      ramp,
      spawner("Ball Spawner", { -31.0f, 7.5f, 9.0f }, spherePrefab, 3.0f, 4, 0.5f),
      spawner("Capsule Spawner", { -31.0f, 7.5f, 11.0f }, capsulePrefab, 3.0f, 4, 0.5f),
      withSound(pad, { .clip = padBounceSound, .volume = 0.7f, .minDistance = 3.0f, .maxDistance = 24.0f,
                       .loop = false }),
      spawner("Dice Spawner", { -25.0f, 14.0f, 22.0f }, d20Prefab, 1.5f, 8, 1.2f)
    });
  }

  json buildShapeShelf()
  {
    const float top = shelfCenter.y + shelfScale.y;

    json objects = json::array({
      retextured(named(rigidBlock(shelfCenter, shelfScale), "Shape Shelf"), checkerBlueTexture)
    });

    int index = 0;
    for (const auto& shape : libraryShapes())
    {
      const auto hull = shape.hull();
      const auto pose = restPose(hull);
      const glm::vec3 position(shelfCenter.x + (index % 2 == 0 ? -0.75f : 0.75f),
                               top - pose.lowest * shapeScale,
                               shelfCenter.z + (static_cast<float>(index / 2) - 2.0f) * 1.6f);
      const float mass = hullVolume(hull) * shapeScale * shapeScale * shapeScale;

      objects.push_back(withMass(instanceOf(libraryBody(shape.name), position, glm::vec3(shapeScale), pose.rotation),
                                 mass));
      ++index;
    }

    return objects;
  }

  json buildPhysicsCorner()
  {
    json objects = buildBlockTower();
    append(objects, buildRampAndPad());
    append(objects, buildShapeShelf());

    return objects;
  }

  json spinnerRing(const std::string& name, const float z, const glm::vec3& axis, const float degrees)
  {
    // The hum is one turn long at this rate, so the pitch matches it to the speed of the spin.
    constexpr float humDegreesPerSecond = 60.0f;

    const auto ring = withScripts(makeObject(name, json::array({
      transform({ 32.0f, 3.0f, z }),
      modelRenderer(torusModel, palettePurpleTexture, whiteTexture)
    })), {
      script("Spinner", json::array({ vectorField("m_axis", axis), floatField("m_degreesPerSecond", degrees) }))
    });

    return withSound(ring, { .clip = ringHumSound, .volume = 0.35f, .minDistance = 2.0f, .maxDistance = 22.0f,
                             .pitch = degrees / humDegreesPerSecond });
  }

  json mover(const std::string& name, const glm::vec3& position, const glm::vec3& scale, const glm::vec3& offset,
             const float speed, const float motorPitch)
  {
    const auto platform = withScripts(retextured(named(rigidBlock(position, scale), name), palettePurpleTexture), {
      script("PingPongMover", json::array({
        vectorField("m_offset", offset),
        floatField("m_speed", speed),
        floatField("m_pauseSeconds", 1.5f),
        boolField("m_carryRiders", true)
      })),
      // The mover's speed is in world units, and easing carries the middle of each leg past it.
      // A maximum pitch of 1 has the hum settle on its own note, in the music's key.
      script("MotionSound", json::array({
        floatField("m_fullSpeed", speed / worldUnitsPerMeter),
        floatField("m_maxPitch", 1.0f)
      }))
    });

    return withSound(platform, { .clip = liftMotorSound, .volume = 0.45f, .minDistance = 3.0f, .maxDistance = 28.0f,
                                 .pitch = motorPitch });
  }

  json buildMotionGarden()
  {
    return json::array({
      spinnerRing("Spinner Ring X", -11.0f, { 1.0f, 0.0f, 0.0f }, 30.0f),
      spinnerRing("Spinner Ring Y", -8.0f, { 0.0f, 1.0f, 0.0f }, 60.0f),
      spinnerRing("Spinner Ring Z", -5.0f, { 0.0f, 0.0f, 1.0f }, 90.0f),
      mover("Lift", { 20.0f, 0.25f, 4.0f }, { 2.0f, 0.25f, 2.0f }, { 0.0f, 6.0f, 0.0f }, 1.5f, 1.0f),
      mover("Ferry", { 14.0f, 0.25f, 12.0f }, { 2.0f, 0.25f, 2.0f }, { 12.0f, 0.0f, 0.0f }, 2.0f, 0.891f),
      retextured(named(rigidBlock({ 29.0f, 3.0f, 4.0f }, { 4.0f, 3.0f, 4.0f }), "Ledge"), checkerBlueTexture)
    });
  }

  json buildWatcher()
  {
    const auto nose = makeObject("Watcher Nose", json::array({
      transform({ 0.0f, 0.0f, -1.2f }, { 0.3f, 0.3f, 0.5f }),
      modelRenderer(cubeModel, paletteRedTexture, whiteTexture)
    }));

    const auto body = withScripts(withoutRigidBody(named(block({ 30.0f, 7.0f, 3.0f }, glm::vec3(0.7f)), "Watcher")), {
      script("LookAtTarget", json::array({
        intField("m_targetPlayerSlot", 0),
        floatField("m_turnSpeed", 120.0f),
        boolField("m_yawOnly", false)
      })),
      script("LaserPointer", json::array({ stringField("m_marker", "LaserMarker") }))
    });

    const auto marker = makeObject("LaserMarker", json::array({
      transform({ 30.0f, 6.15f, 5.0f }, glm::vec3(0.15f)),
      modelRenderer(sphereModel, paletteRedTexture, whiteTexture)
    }));

    const auto watcher = withSound(body, { .clip = watcherScanSound, .volume = 0.35f, .minDistance = 2.0f,
                                           .maxDistance = 18.0f });

    return json::array({ child(watcher, nose), marker });
  }

  json hingeJoint(const std::string& connectedObject, const glm::vec3& axis, const float bearingDamping)
  {
    return {
      { "type", "HingeJoint" },
      { "connectedObject", connectedObject },
      { "anchor", vec(glm::vec3(0.0f)) },
      { "axis", vec(axis) },
      { "collideConnected", false },
      { "bearingDamping", bearingDamping }
    };
  }

  // A cylinder model has its axis along local y; turned a quarter about x it lies along the object's z.
  json axleCylinder(const std::string& name, const glm::vec3& position, const glm::vec3& scale,
                    const std::string& texture)
  {
    return makeObject(name, json::array({
      transform(position, scale, { 90.0f, 0.0f, 0.0f }),
      modelRenderer(cylinderModel, texture, whiteTexture)
    }));
  }

  // The chassis rides on four cylinder wheels, each hinged to it about the z axis, and nothing drives them: the
  // cart goes only where gravity on the ramp and a shove take it. The moving parts are siblings under a root with
  // no body, since a body cannot move under another body.
  json buildRollingCart()
  {
    constexpr float radians = std::numbers::pi_v<float> / 180.0f;
    const float tilt = cartRampDegrees * radians;
    const glm::vec2 downhill(std::cos(tilt), -std::sin(tilt));

    // The wedge's thin edge lies on the ground at the lower end, so the cart rolls off the ramp with no step.
    const float rise = cartRampHalfRun * std::tan(tilt);
    const glm::vec2 top(cartRampEndX - 2.0f * cartRampHalfRun, 2.0f * rise);
    const glm::vec3 slabRotation(0.0f, 0.0f, -cartRampDegrees);

    const auto ramp = named(instanceOf(rampBody(), { cartRampEndX - cartRampHalfRun, rise, cartZ },
                                       { cartRampHalfRun, rise, cartRampHalfWidth }, { 0.0f, 180.0f, 0.0f }),
                            "Cart Ramp");

    const glm::vec2 seat = top + cartStartAlongRamp * downhill;
    auto chassis = retextured(withMass(named(block({ 0.0f, cartChassisHeight, 0.0f }, cartChassisHalf),
                                             "Chassis"), cartChassisMass), paletteBlueTexture);

    for (const float side : { 1.0f, -1.0f })
    {
      constexpr float rodRadius = 0.08f;
      chassis = child(std::move(chassis), axleCylinder("Axle", { side * cartWheelX / cartChassisHalf.x,
                                                                 cartWheelY / cartChassisHalf.y, 0.0f },
                                                       { rodRadius / cartChassisHalf.x,
                                                         cartWheelZ / cartChassisHalf.y,
                                                         rodRadius / cartChassisHalf.z },
                                                       paletteYellowTexture));
    }

    chassis = withSound(withScripts(std::move(chassis), { motionSound(1.0f) }),
                        { .clip = cartRollSound, .volume = 1.0f, .minDistance = 3.0f, .maxDistance = 35.0f });

    const std::string chassisUuid = chassis.at("uuid");

    struct Wheel
    {
      const char* name;
      glm::vec3 position;
    };

    const Wheel wheels[] = {
      { "Wheel Front Left", { cartWheelX, cartWheelY, -cartWheelZ } },
      { "Wheel Front Right", { cartWheelX, cartWheelY, cartWheelZ } },
      { "Wheel Rear Left", { -cartWheelX, cartWheelY, -cartWheelZ } },
      { "Wheel Rear Right", { -cartWheelX, cartWheelY, cartWheelZ } }
    };

    auto root = makeObject("Cart", json::array({ transform({ seat.x, seat.y, cartZ }, glm::vec3(1.0f), slabRotation) }));
    root = child(std::move(root), chassis);

    for (const auto& wheel : wheels)
    {
      auto body = withFriction(withMass(withAxleCylinderCollider(
        withoutModel(named(sphere(glm::vec3(0.0f, cartChassisHeight, 0.0f) + wheel.position, glm::vec3(1.0f)),
                           wheel.name)), cartWheelRadius, cartTireWidth), cartWheelMass), cartWheelFriction);
      body["components"].push_back(hingeJoint(chassisUuid, { 0.0f, 0.0f, 1.0f }, cartBearingDamping));
      body = child(std::move(body), axleCylinder("Wheel Visual", glm::vec3(0.0f),
                                                 { cartWheelRadius, cartTireWidth / 2.0f, cartWheelRadius },
                                                 checkerOrangeTexture));
      root = child(std::move(root), body);
    }

    return json::array({ ramp, root });
  }

  // Stardust around the spinning Earth and a portal swirl on the middle spinner ring, turning at the ring's own rate.
  json buildEffects()
  {
    return json::array({
      emitterObject("Earth Stardust", { 0.0f, 8.0f, -16.0f }, stardustEffect),
      withSound(spinningEmitterObject("Ring Portal Swirl", { 32.0f, 3.0f, -8.0f }, portalSwirlEffect,
                                      { 0.0f, 1.0f, 0.0f }, 60.0f),
                { .clip = portalSwirlSound, .volume = 0.35f, .minDistance = 2.0f, .maxDistance = 22.0f })
    });
  }

  json daySound(const std::string& name, const glm::vec3& position, const bool atNight, const SoundSettings& sound)
  {
    return withSound(withScripts(emptyObject(name, position), {
      script("DayNightSound", json::array({ stringField("m_light", "Sun"), boolField("m_atNight", atNight) }))
    }), sound);
  }

  // Each pair is pitched apart so its two loops never line up.
  json buildAmbience()
  {
    SoundSettings birds{ .clip = birdsongSound, .volume = 0.07f, .minDistance = 8.0f, .maxDistance = 55.0f,
                         .group = "ambience" };
    SoundSettings crickets{ .clip = nightCricketsSound, .volume = 0.06f, .minDistance = 5.0f, .maxDistance = 45.0f,
                            .group = "ambience" };

    json objects = json::array({
      daySound("Birds East", { 34.0f, 9.0f, -30.0f }, false, birds),
      daySound("Crickets", { -14.0f, 0.5f, 34.0f }, true, crickets)
    });

    birds.pitch = 0.92f;
    crickets.pitch = 0.95f;
    objects.push_back(daySound("Birds West", { -34.0f, 9.0f, -24.0f }, false, birds));
    objects.push_back(daySound("Crickets Far", { 26.0f, 0.5f, 30.0f }, true, crickets));

    return objects;
  }

  json buildMusic()
  {
    return json::array({
      withSound(emptyObject("Music", glm::vec3(0.0f)),
                { .clip = welcomeThemeSound, .volume = 0.2f, .spatial = false, .group = "music" })
    });
  }

  json buildPlayers()
  {
    const auto buddy = withScripts(withFriction(retextured(named(sphere({ 19.0f, 0.6f, 18.0f }, glm::vec3(0.6f)),
                                                                 "Buddy"), checkerOrangeTexture), 0.0f), {
      script("Follower", json::array({
        intField("m_targetPlayerSlot", 0),
        floatField("m_speed", 1.0f),
        floatField("m_stopDistance", 2.5f)
      })),
      motionSound(1.0f)
    });

    return json::array({
      withSound(buddy, { .clip = ballRollSound, .volume = 0.9f, .minDistance = 3.0f, .maxDistance = 25.0f }),
      player({ 0.0f, 1.0f, 18.0f }, 0, glm::normalize(glm::vec3(0.0f, 7.0f, -34.0f))),
      emptyObject("SpawnPoint1", { 0.0f, 1.0f, 18.0f }),
      emptyObject("SpawnPoint2", { -6.0f, 1.0f, 18.0f }),
      emptyObject("SpawnPoint3", { 6.0f, 1.0f, 18.0f }),
      emptyObject("SpawnPoint4", { 0.0f, 1.0f, 24.0f })
    });
  }
}

json buildWelcomeObjects()
{
  json objects = json::array();

  append(objects, buildGround());
  append(objects, buildHero());
  append(objects, buildLights());
  append(objects, buildPhysicsCorner());
  append(objects, buildRollingCart());
  append(objects, buildMotionGarden());
  append(objects, buildWatcher());
  append(objects, buildEffects());
  append(objects, buildPlayers());
  append(objects, buildAmbience());
  append(objects, buildMusic());

  return objects;
}

json buildWelcomeSceneScripts()
{
  return json::array({
    script("DayNightCycle", json::array({
      stringField("m_light", "Sun"),
      floatField("m_periodSeconds", 120.0f),
      floatField("m_arcTiltDegrees", welcomeSunArcTiltDegrees),
      // The starter's night all but blacks out the scene; this is a faint fill that keeps it readable.
      vectorField("m_nightColor", { 0.4f, 0.48f, 0.8f }),
      floatField("m_nightAmbient", 0.25f)
    })),
    script("PlayerSpawnManager", json::array())
  });
}
