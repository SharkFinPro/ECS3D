#ifndef OBJECTCLIPBOARDFIXTURES_H
#define OBJECTCLIPBOARDFIXTURES_H

#include "ObjectManagerFixtures.h"
#include <ClipboardText.h>
#include <ComponentRegistry.h>
#include <ObjectClipboard.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>

#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace objectClipboardFixtures {
  using namespace objectManagerFixtures;

  inline void addReferenceScript(const Scene& scene, const std::shared_ptr<Object>& object, const uuids::uuid& target)
  {
    const auto script = std::dynamic_pointer_cast<Script>(scene.componentRegistry->create("Script"));
    object->addComponent(script);
    script->setClassName("Follower");
    script->setFields({ { { "name", "target" }, { "type", "string" }, { "value", uuids::to_string(target) } } });
  }

  inline std::string copied(const Scene& scene, const std::vector<uuids::uuid>& objects)
  {
    return objectClipboard::copyText(*scene.objectManager, objects).text.value();
  }

  inline nlohmann::json contentOf(const std::string& text)
  {
    return clipboardText::parse(text, objectClipboard::clipboardKind).content.value();
  }

  inline std::string textOf(const nlohmann::json& content)
  {
    return clipboardText::write(objectClipboard::clipboardKind, content).value();
  }

  inline nlohmann::json pasted(const Scene& scene, const std::string& text,
                               const std::shared_ptr<Object>& parent = nullptr)
  {
    const auto paste = objectClipboard::pasteEdit(text, *scene.objectManager, parent);
    EXPECT_TRUE(paste.edit.has_value()) << paste.error;
    return paste.edit.value_or(nlohmann::json());
  }

  inline std::string refusal(const Scene& scene, const std::string& text,
                             const std::shared_ptr<Object>& parent = nullptr)
  {
    const auto paste = objectClipboard::pasteEdit(text, *scene.objectManager, parent);
    EXPECT_FALSE(paste.edit.has_value());
    return paste.error;
  }
}

#endif //OBJECTCLIPBOARDFIXTURES_H
