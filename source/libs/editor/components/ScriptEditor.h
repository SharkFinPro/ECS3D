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

// Draws one widget per exposed field and writes an edited value back into `fields`. Returns whether any
// field changed this frame. registry names the assets an asset slot shows and cache draws a texture slot's
// thumbnail; both may be null. Shared by the object Script handler and the Scene Scripts panel.
bool drawScriptFieldWidgets(nlohmann::json& fields, const MixedFields& mixed, const AssetRegistry* registry,
                            const std::shared_ptr<GpuAssetCache>& cache);

// errorLineFor names why a script is stopped, empty when it is not; it may be empty itself.
void registerScriptEditor(ComponentEditor& componentEditor, const AssetRegistry* registry,
                          const std::shared_ptr<GpuAssetCache>& cache,
                          const std::function<std::string(const Component&)>& errorLineFor);

// The error line of a stopped script; draws nothing for an empty one.
void drawScriptFaultLine(const std::string& line);

#endif //SCRIPTEDITOR_H
