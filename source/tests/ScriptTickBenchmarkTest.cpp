#include "ScriptSystemTestFixtures.h"

#include <chrono>
#include <iostream>
#include <string>

using namespace scriptSystemFixtures;

namespace {
  constexpr int scriptCount = 5000;
  constexpr int ticks = 500;
  constexpr float step = 0.02f;

  class ScriptTickBenchmark : public ScriptSystemTest {};
}

// The fake stands in for the CLR, so the time is ScriptSystem's own plus recording each call it makes.
TEST_F(ScriptTickBenchmark, DISABLED_TimesFiveThousandIdleScripts)
{
  for (int i = 0; i < scriptCount; ++i)
  {
    addScriptedObject("Object" + std::to_string(i), { "Idle" });
  }

  state.needsByClass["Idle"] = {};
  scriptSystem.start(manager());

  // A moved structure revision is what a spawn or a despawn costs the sweep.
  for (const bool changing : { false, true })
  {
    std::size_t runtimeCalls = 0;
    const auto begin = std::chrono::steady_clock::now();
    for (int tick = 0; tick < ticks; ++tick)
    {
      state.calls.clear();
      if (changing)
      {
        ObjectManager::noteStructureChange();
      }

      scriptSystem.variableUpdate(manager());
      scriptSystem.fixedUpdate(manager(), step);
      runtimeCalls += state.calls.size();
    }

    const std::chrono::duration<double, std::milli> spent = std::chrono::steady_clock::now() - begin;
    std::cout << scriptCount << " idle scripts" << (changing ? ", structure changing" : "") << ": "
              << spent.count() / ticks << " ms per tick, " << runtimeCalls / ticks << " runtime calls per tick\n";
  }
}
