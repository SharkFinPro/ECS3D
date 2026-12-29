#ifndef SCRIPTFAULTBINDINGS_H
#define SCRIPTFAULTBINDINGS_H

#include <ScriptFaultWire.h>
#include <vector>

struct ScriptFaultBindings
{
  void(*report)(const char* uuid, const char* className, const char* method, const char* message);
};

// Holds the faults the bridge reports until ScriptSystem takes them.
class ScriptFaultBindingsProvider {
public:
  [[nodiscard]] static ScriptFaultBindings getBindings();

  // The reports since the last call, in order, their strings already cut to the wire limits.
  [[nodiscard]] static std::vector<ScriptFault> take();

private:
  static void bindReport(const char* uuid, const char* className, const char* method, const char* message);
};

#endif //SCRIPTFAULTBINDINGS_H
