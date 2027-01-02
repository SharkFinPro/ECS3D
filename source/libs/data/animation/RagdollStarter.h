#ifndef RAGDOLLSTARTER_H
#define RAGDOLLSTARTER_H

#include "Ragdoll.h"

inline constexpr float defaultRagdollMass = 70.0f;

// A definition to adjust, made from the rest pose alone. It passes ragdollProblem for every skeleton.
[[nodiscard]] RagdollDefinition starterRagdoll(const Skeleton& skeleton, float totalMass = defaultRagdollMass);

#endif //RAGDOLLSTARTER_H
