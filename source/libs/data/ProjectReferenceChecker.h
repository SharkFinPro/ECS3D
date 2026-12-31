#ifndef PROJECTREFERENCECHECKER_H
#define PROJECTREFERENCECHECKER_H

#include "ProjectSchema.h"
#include <nlohmann/json_fwd.hpp>
#include <string>

// Reports the uuids a project refers to that nothing in it has. The engine loads such a reference as nothing, so
// these are warnings.
void checkProjectReferences(const nlohmann::json& document, ProjectProblems& problems);

// Whether a component's field of this name holds the uuid of an asset or an object.
[[nodiscard]] bool isReferenceField(const std::string& key);

#endif //PROJECTREFERENCECHECKER_H
