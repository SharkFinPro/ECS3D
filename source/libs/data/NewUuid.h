#ifndef NEWUUID_H
#define NEWUUID_H

#include <uuid.h>

// A random (version 4) uuid, safe from any thread. The engine behind it is seeded to its full state: one 32-bit
// seed allows only 2^32 streams, so two sessions could create the same ids in the same order.
[[nodiscard]] uuids::uuid newUuid();

#endif //NEWUUID_H
