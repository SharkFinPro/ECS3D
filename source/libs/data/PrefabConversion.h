#ifndef PREFABCONVERSION_H
#define PREFABCONVERSION_H

#include <functional>
#include <memory>
#include <string_view>

class AssetRegistry;
class ComponentRegistry;
class ObjectManager;

// Runs `convert` over a scratch tree of every prefab body and stores the bodies it says it changed. A body that does
// not restore is left as it is, with a warning that names `what`.
void convertPrefabBodies(AssetRegistry& assets, const std::shared_ptr<ComponentRegistry>& componentRegistry,
                         std::string_view what, const std::function<bool(const ObjectManager&)>& convert);

#endif //PREFABCONVERSION_H
