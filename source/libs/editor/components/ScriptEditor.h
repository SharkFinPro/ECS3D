#ifndef SCRIPTEDITOR_H
#define SCRIPTEDITOR_H

#include <nlohmann/json_fwd.hpp>
#include <functional>
#include <memory>
#include <string>

class AssetRegistry;
class Component;
class ComponentEditor;
class GpuAssetCache;
class MixedFields;
class ObjectManager;

// Why a script is stopped, empty when it is not. The fields name the other selected objects.
using ScriptErrorLine = std::function<std::string(const Component&, const MixedFields&)>;

// Draws one widget per exposed field and writes an edited value back into `fields`. Returns whether any
// field changed this frame. manager holds the objects a reference field can name, registry names the assets an
// asset slot shows and cache draws a texture slot's thumbnail; all may be null. Shared by the object Script
// handler and the Scene Scripts panel.
bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const ObjectManager* manager,
                            const AssetRegistry* registry, const std::shared_ptr<GpuAssetCache>& cache);

// errorLineFor may be empty.
void registerScriptEditor(ComponentEditor& componentEditor, const AssetRegistry* registry,
                          const std::shared_ptr<GpuAssetCache>& cache,
                          const ScriptErrorLine& errorLineFor);

// The error line of a stopped script; draws nothing for an empty one.
void drawScriptFaultLine(const std::string& line);

#endif //SCRIPTEDITOR_H
