#include <gtest/gtest.h>

#include "ComponentRegistration.h"
#include "ComponentRegistry.h"
#include "Log.h"
#include "ProjectSerializer.h"
#include "Replication.h"
#include "RingBufferSink.h"
#include "TestScene.h"
#include "WireTypes.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Camera.h"
#include "objects/components/Component.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <Protocol.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>
#include <vector>
#include <uuid.h>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  std::shared_ptr<ComponentRegistry> dataRegistry()
  {
    auto registry = std::make_shared<ComponentRegistry>();
    registerDataComponents(*registry);
    return registry;
  }

  bool holdsOnlyFinite(const nlohmann::json& value)
  {
    if (value.is_number_float())
    {
      return std::isfinite(value.get<double>());
    }

    if (!value.is_structured())
    {
      return true;
    }

    for (const auto& item : value)
    {
      if (!holdsOnlyFinite(item))
      {
        return false;
      }
    }

    return true;
  }

  // Where each float, and each array holding floats, sits in a serialized component.
  void collectFloatPaths(const nlohmann::json& value, const nlohmann::json::json_pointer& path,
                         std::vector<nlohmann::json::json_pointer>& floats,
                         std::vector<nlohmann::json::json_pointer>& arrays)
  {
    if (value.is_number_float())
    {
      floats.push_back(path);
    }
    else if (value.is_array())
    {
      if (!value.empty() && value.front().is_number_float())
      {
        arrays.push_back(path);
      }

      for (std::size_t i = 0; i < value.size(); ++i)
      {
        collectFloatPaths(value[i], path / i, floats, arrays);
      }
    }
    else if (value.is_object())
    {
      for (const auto& [key, item] : value.items())
      {
        collectFloatPaths(item, path / key, floats, arrays);
      }
    }
  }

  // Fields that name the component or cannot simply be changed; an empty list has nothing to change. A lock would
  // clear the velocities changed beside it.
  bool isFixedField(const std::string& field, const nlohmann::json& value)
  {
    return (value.is_array() && value.empty()) || field == "type" || field == "subType" || field == "indices" ||
           field == "lockedMovement" || field == "lockedRotation";
  }

  std::string changedString(const std::string& field)
  {
    if (field == "lightType")
    {
      return "spot";
    }

    if (field == "group")
    {
      return "voice";
    }

    if (field == "toneMap")
    {
      return "reinhard";
    }

    if (field == "repeat")
    {
      return "backAndForth";
    }

    return field == "className" ? "Mover" : "12345678-1234-1234-1234-123456789abc";
  }

  nlohmann::json changedInteger(const std::int64_t value)
  {
    return value == 0 ? 1 : value - 1;
  }

  // A valid value other than the one given, so that a component holding it differs from a fresh one.
  nlohmann::json changed(const std::string& field, const nlohmann::json& value)
  {
    switch (value.type())
    {
      case nlohmann::json::value_t::array:
      {
        nlohmann::json result = nlohmann::json::array();
        for (const auto& item : value)
        {
          result.push_back(changed(field, item));
        }

        return result;
      }
      case nlohmann::json::value_t::number_float:
        // These default to their upper limit, so they can only change downwards.
        return value.get<double>() + (field == "volume" || field == "fogColor" ? -0.25 : 0.25);
      case nlohmann::json::value_t::number_integer:
        return changedInteger(value.get<std::int64_t>());
      case nlohmann::json::value_t::number_unsigned:
        // A full 64-bit mask does not fit a signed integer.
        return value.get<std::uint64_t>() == 0 ? std::uint64_t{ 1 } : value.get<std::uint64_t>() - 1;
      case nlohmann::json::value_t::boolean:
        return !value.get<bool>();
      case nlohmann::json::value_t::string:
        return changedString(field);
      default:
        return { { "speed", 2 } };
    }
  }

  // A static surface refuses to be a trigger, and a mesh and its counts only change together.
  bool keepsDefault(const std::string& key, const std::string& field, const nlohmann::json& value)
  {
    const bool mesh = field == "mesh" || field == "vertexCount" || field == "triangleCount";

    return isFixedField(field, value) || ((key == "Terrain" || key == "StaticMesh") && field == "isTrigger")
           || (key == "StaticMesh" && mesh);
  }

  // A component of one registry key with every serialized field away from its default.
  std::shared_ptr<Component> changedComponent(const ComponentRegistry& registry, const std::string& key)
  {
    const auto component = registry.create(key);
    const auto defaults = component->serialize();

    auto data = defaults;
    for (const auto& [field, value] : defaults.items())
    {
      data[field] = keepsDefault(key, field, value) ? value : changed(field, value);
    }

    component->loadFromJSON(data);
    const auto held = component->serialize();

    for (const auto& [field, value] : defaults.items())
    {
      EXPECT_TRUE(keepsDefault(key, field, value) || held.at(field) != value) << key << " " << field;
    }

    return component;
  }

  bool nearlyEqualValue(const nlohmann::json& actual, const nlohmann::json& expected)
  {
    if (actual.is_number_float() && expected.is_number_float())
    {
      return std::abs(actual.get<double>() - expected.get<double>()) < 1e-5;
    }

    return actual == expected;
  }

  // Equal up to float rounding, which renormalizing a held axis can introduce.
  bool nearlyEqual(const nlohmann::json& actual, const nlohmann::json& expected)
  {
    const auto actualValues = actual.flatten();
    const auto expectedValues = expected.flatten();

    for (const auto& [path, value] : expectedValues.items())
    {
      if (!actualValues.contains(path) || !nearlyEqualValue(actualValues.at(path), value))
      {
        return false;
      }
    }

    return actualValues.size() == expectedValues.size();
  }

  std::string fieldOf(const nlohmann::json::json_pointer& path)
  {
    const std::string text = path.to_string();
    return text.substr(1, text.find('/', 1) - 1);
  }

  class LogCapture {
  public:
    LogCapture() : m_sink(std::make_shared<RingBufferSink>())
    {
      Log::addSink(m_sink);
    }

    ~LogCapture()
    {
      Log::removeSink(m_sink);
    }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    [[nodiscard]] bool warned(const std::string& object, const std::string& field) const
    {
      return std::ranges::any_of(m_sink->snapshot(), [&](const LogEntry& entry) {
        return entry.level == LogLevel::warn && entry.message.find("'" + object + "'") != std::string::npos
          && entry.message.find(" " + field + " ") != std::string::npos;
      });
    }

  private:
    std::shared_ptr<RingBufferSink> m_sink;
  };

  // The payload after the discriminator (and, for a script, the class name), which is what unpack reads.
  std::size_t bodyStart(const net::Message& packed, const ComponentType type)
  {
    net::MessageReader reader(packed);
    static_cast<void>(reader.read<ComponentType>());

    if (type == ComponentType::script)
    {
      static_cast<void>(reader.readString());
    }

    return packed.size() - reader.remaining();
  }

  // Unpacks a payload with four bytes overwritten, into a component that differs from the payload's source in
  // every field, and returns whether the component refused it.
  bool unpackOverwritten(const ComponentRegistry& registry, const std::string& key, const net::Message& packed,
                         const std::size_t start, const std::size_t offset, const float value)
  {
    std::vector<std::uint8_t> bytes(packed.bytes().begin(), packed.bytes().end());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
    const net::Message corrupted(net::MessageType::undefined, bytes);

    const auto component = changedComponent(registry, key);
    const auto before = component->serialize();

    net::MessageReader reader(corrupted);
    static_cast<void>(reader.readBytes(start));

    bool refused = false;
    try
    {
      component->unpack(reader);
    }
    catch (const RefusedPayload&)
    {
      refused = true;
    }
    catch (const std::exception&)
    {
      // A corrupted string, uuid or count; only what was stored matters here.
    }

    const auto after = component->serialize();
    EXPECT_TRUE(holdsOnlyFinite(after)) << key << " offset " << offset << ": " << after.dump();
    if (refused)
    {
      EXPECT_EQ(after, before) << key << " offset " << offset;
    }

    return refused;
  }

  // Loads a component's own values with one replaced, onto a component that holds them, so that keeping the
  // held value and falling back to the default differ. Hull vertices are validated as a whole shape and
  // refused; every other float keeps the held value with a warning.
  void expectReplacementHandled(const ComponentRegistry& registry, const std::string& key,
                                const nlohmann::json::json_pointer& path, const nlohmann::json& replacement)
  {
    const auto component = changedComponent(registry, key);
    const auto object = std::make_shared<Object>(std::vector<std::shared_ptr<Component>>{}, "Crate");
    object->addComponent(component);

    const auto held = component->serialize();
    auto data = held;
    data[path] = replacement;
    const std::string context = key + " " + path.to_string() + " = " + replacement.dump();
    const LogCapture log;

    if (key == "ConvexMesh" && fieldOf(path) == "vertices")
    {
      EXPECT_ANY_THROW(component->loadFromJSON(data)) << context;
      EXPECT_EQ(component->serialize(), held) << context;
      return;
    }

    EXPECT_NO_THROW(component->loadFromJSON(data)) << context;
    const auto loaded = component->serialize();
    EXPECT_TRUE(holdsOnlyFinite(loaded)) << context;
    EXPECT_TRUE(nearlyEqual(loaded, held)) << context << ": " << loaded.dump();
    EXPECT_TRUE(log.warned("Crate", fieldOf(path))) << context;
  }

  net::Message boxEdit(const uuids::uuid& target, const glm::vec3& scale)
  {
    net::Message edit(net::MessageType::editComponent);
    edit.writeString(uuids::to_string(target));
    edit.write(ComponentType::SubComponentType_boxCollider);
    edit.write(true);
    edit.write(glm::vec3(1.0f, 2.0f, 3.0f));
    edit.write(scale);
    edit.write(glm::vec3(0.0f));
    edit.write(false);
    edit.write(std::uint32_t{ 0 });
    edit.write(std::uint32_t{ 1 });
    edit.write(0.0f);
    edit.write(uuids::uuid{});
    return edit;
  }

  template <typename T>
  void expectCustomSurvives(T& source)
  {
    T fromJson;
    fromJson.loadFromJSON(source.serialize());
    EXPECT_EQ(fromJson.serialize(), source.serialize());
    EXPECT_NE(fromJson.serialize(), T{}.serialize());

    net::Message message(net::MessageType::undefined);
    source.pack(message);
    net::MessageReader reader(message);
    static_cast<void>(reader.read<ComponentType>());

    T fromWire;
    fromWire.unpack(reader);
    EXPECT_EQ(fromWire.serialize(), source.serialize());
  }
}

TEST(ComponentFiniteValues, NoWirePayloadStoresANonFiniteFloat)
{
  const auto registry = dataRegistry();

  for (const auto& [type, key] : componentTypeToRegistryKey)
  {
    const auto source = registry->create(key);
    ASSERT_NE(source, nullptr) << key;

    net::Message packed(net::MessageType::undefined);
    source->pack(packed);
    const std::size_t start = bodyStart(packed, type);

    // Positive control: the payload as packed is accepted.
    net::MessageReader reader(packed);
    static_cast<void>(reader.readBytes(start));
    EXPECT_NO_THROW(registry->create(key)->unpack(reader)) << key;

    int refusals = 0;
    for (std::size_t offset = start; offset + sizeof(float) <= packed.size(); ++offset)
    {
      for (const float value : { notANumber, infinity })
      {
        refusals += unpackOverwritten(*registry, key, packed, start, offset, value) ? 1 : 0;
      }
    }

    const auto defaults = source->serialize();
    std::vector<nlohmann::json::json_pointer> floats;
    std::vector<nlohmann::json::json_pointer> arrays;
    collectFloatPaths(defaults, nlohmann::json::json_pointer(), floats, arrays);

    // Script fields are free-form json sent as text, so they carry no float on the wire.
    if (!floats.empty() && type != ComponentType::script)
    {
      EXPECT_GT(refusals, 0) << key;
    }
  }
}

TEST(ComponentFiniteValues, NoJsonValueStoresANonFiniteFloat)
{
  const auto registry = dataRegistry();
  const nlohmann::json replacements[] = {
    nullptr, std::numeric_limits<double>::quiet_NaN(), 1e39
  };

  for (const auto& [type, key] : componentTypeToRegistryKey)
  {
    const auto source = registry->create(key);
    ASSERT_NE(source, nullptr) << key;

    std::vector<nlohmann::json::json_pointer> floats;
    std::vector<nlohmann::json::json_pointer> arrays;
    collectFloatPaths(source->serialize(), nlohmann::json::json_pointer(), floats, arrays);

    for (const auto& path : floats)
    {
      for (const auto& replacement : replacements)
      {
        expectReplacementHandled(*registry, key, path, replacement);
      }
    }

    // A whole vector saved as null.
    for (const auto& path : arrays)
    {
      expectReplacementHandled(*registry, key, path, nullptr);
    }
  }
}

TEST(ComponentFiniteValues, CustomBoxAndSphereValuesStillLoad)
{
  BoxCollider box;
  box.setPosition({ 1.0f, 2.0f, 3.0f });
  box.setScale({ 4.0f, 5.0f, 6.0f });
  expectCustomSurvives(box);

  SphereCollider sphere;
  sphere.setRadius(2.5f);
  sphere.setPosition({ 1.0f, 2.0f, 3.0f });
  expectCustomSurvives(sphere);
}

TEST(ComponentFiniteValues, AStringInAStrictFieldStillThrows)
{
  BoxCollider box;
  auto data = box.serialize();
  data["scale"] = { "wide", 1.0f, 1.0f };

  EXPECT_THROW(box.loadFromJSON(data), nlohmann::json::exception);
}

TEST(ComponentFiniteValues, ACameraNearPlaneAtTheFloatLimitKeepsTheFarPlaneFinite)
{
  constexpr float largest = std::numeric_limits<float>::max();

  // The path a script takes.
  Camera camera;
  camera.setNearPlane(largest);
  EXPECT_EQ(camera.getNearPlane(), std::nextafter(largest, 0.0f));
  EXPECT_EQ(camera.getFarPlane(), largest);
  EXPECT_GT(camera.getFarPlane(), camera.getNearPlane());
  EXPECT_TRUE(holdsOnlyFinite(camera.serialize()));

  Camera loaded;
  loaded.loadFromJSON(camera.serialize());
  EXPECT_EQ(loaded.serialize(), camera.serialize());

  net::Message message(net::MessageType::undefined);
  camera.pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());

  Camera unpacked;
  EXPECT_NO_THROW(unpacked.unpack(reader));
  EXPECT_EQ(unpacked.serialize(), camera.serialize());
}

TEST(ComponentFiniteValues, ANonFiniteBoxEditIsMalformedAndChangesNothing)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Crate");
  const auto box = std::make_shared<BoxCollider>();
  object->addComponent(box);

  // Positive control: the same edit with a finite scale applies.
  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager, boxEdit(object->getUUID(), { 2.0f, 3.0f, 4.0f })),
            replication::ComponentEditResult::applied);
  const auto before = box->serialize();
  EXPECT_EQ(box->getLocalScale(), glm::vec3(2.0f, 3.0f, 4.0f));

  EXPECT_EQ(replication::applyComponentEdit(*scene.objectManager,
                                            boxEdit(object->getUUID(), { notANumber, 1.0f, 1.0f })),
            replication::ComponentEditResult::malformedPayload);
  EXPECT_EQ(box->serialize(), before);
}

namespace {
  struct Project {
    std::shared_ptr<ComponentRegistry> componentRegistry = dataRegistry();
    AssetRegistry assetRegistry;
    SceneManager sceneManager;
    ProjectSerializer serializer{ &assetRegistry, &sceneManager, componentRegistry };
  };

  const uuids::uuid sceneUUID = uuids::uuid::from_string("66666666-6666-6666-6666-666666666666").value();

  // A crate with a box collider of a non-default scale, beside an object that has been moved.
  nlohmann::json crateProject()
  {
    Project project;
    const auto scene = std::make_shared<SceneAsset>(sceneUUID, "Main", project.componentRegistry);
    project.sceneManager.addScene(scene);

    const auto crate = std::make_shared<Object>("Crate");
    scene->getObjectManager()->addObject(crate);
    const auto box = std::make_shared<BoxCollider>();
    box->setScale({ 2.0f, 3.0f, 4.0f });
    crate->addComponent(box);

    const auto other = std::make_shared<Object>("Other");
    scene->getObjectManager()->addObject(other);
    fixtures::transformOf(other)->setPosition({ 7.0f, 8.0f, 9.0f });

    return project.serializer.serialize();
  }

  bool replaceBoxScale(nlohmann::json& blob, const nlohmann::json& scale)
  {
    for (auto& scene : blob.at("assets").at("scenes"))
    {
      for (auto& object : scene.at("objects"))
      {
        for (auto& component : object.at("components"))
        {
          if (component.at("type") == "Collider")
          {
            component["scale"] = scale;
            return true;
          }
        }
      }
    }

    return false;
  }
}

TEST(ComponentFiniteValues, AProjectWithANullFloatLoadsAndNamesTheObjectAndField)
{
  auto blob = crateProject();
  ASSERT_TRUE(replaceBoxScale(blob, { nullptr, 1.0f, 1.0f }));

  const auto* info = testing::UnitTest::GetInstance()->current_test_info();
  const auto directory = std::filesystem::temp_directory_path()
    / ("ecs3d-" + std::string(info->test_suite_name()) + "-" + std::string(info->name()));
  std::filesystem::create_directories(directory);
  const auto file = (directory / "project.json").string();
  {
    std::ofstream out(file);
    out << blob.dump();
  }

  Project project;
  const LogCapture log;
  const bool loaded = project.serializer.load(file);

  std::error_code error;
  std::filesystem::remove_all(directory, error);

  ASSERT_TRUE(loaded);
  EXPECT_TRUE(log.warned("Crate", "scale"));

  const auto scene = project.sceneManager.getScenes().at(sceneUUID);
  const auto& objects = scene->getObjectManager()->getObjects();
  ASSERT_EQ(objects.size(), 2u);

  for (const auto& object : objects)
  {
    if (object->getName() == "Crate")
    {
      const auto box = object->getComponent<BoxCollider>(ComponentType::collider);
      ASSERT_NE(box, nullptr);
      EXPECT_EQ(box->getLocalScale(), glm::vec3(1.0f));
    }
    else
    {
      EXPECT_EQ(fixtures::transformOf(object)->getLocalPosition(), glm::vec3(7.0f, 8.0f, 9.0f));
    }
  }
}
