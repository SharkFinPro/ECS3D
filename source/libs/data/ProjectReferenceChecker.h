#ifndef PROJECTREFERENCECHECKER_H
#define PROJECTREFERENCECHECKER_H

#include "ProjectSchema.h"
#include <nlohmann/json_fwd.hpp>

// Reports the uuids a project refers to that nothing in it has. The engine loads such a reference as nothing, so
// these are warnings.
void checkProjectReferences(const nlohmann::json& document, ProjectProblems& problems);

#endif //PROJECTREFERENCECHECKER_H
