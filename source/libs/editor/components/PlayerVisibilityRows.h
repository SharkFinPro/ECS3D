#ifndef PLAYERVISIBILITYROWS_H
#define PLAYERVISIBILITYROWS_H

class MixedFields;
struct PlayerVisibility;

// The inspector rows the drawable components share. True when a value was edited.
[[nodiscard]] bool drawPlayerVisibilityRows(PlayerVisibility& visibility, const MixedFields& mixed);

#endif //PLAYERVISIBILITYROWS_H
