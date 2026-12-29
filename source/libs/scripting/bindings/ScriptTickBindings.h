#ifndef SCRIPTTICKBINDINGS_H
#define SCRIPTTICKBINDINGS_H

#include "ScriptRuntime.h"

struct ScriptTickBindings
{
  void(*setTickNeeds)(int handle, int needs);
};

// What the managed side says each instance needs per tick. It reports changes as they happen, so a timer
// scheduled during a pass counts for the rest of that pass.
class ScriptTickBindingsProvider {
public:
  [[nodiscard]] static ScriptTickBindings getBindings();

  // False for a handle nothing was reported for.
  [[nodiscard]] static bool needsTick(ScriptInstanceHandle handle, TickNeed need);

private:
  static void bindSetTickNeeds(int handle, int needs);
};

#endif //SCRIPTTICKBINDINGS_H
