#include <gtest/gtest.h>

#include <PortFile.h>
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
  using namespace std::chrono_literals;
  using nlohmann::json;
  using std::filesystem::path;

  // Below the 120 second CTest timeout, so a stuck run still reports and cleans up.
  constexpr auto scenarioTimeout = 60s;

  // A child process with its output discarded, killed when this goes away or the test process dies (on Windows
  // and Linux). Its log file is what it says.
  class Child {
  public:
    Child(const path& executable, const std::vector<path>& arguments, const path& workingDirectory)
    {
#if defined(_WIN32)
      std::wstring commandLine = L"\"" + executable.wstring() + L"\"";
      for (const auto& argument : arguments)
      {
        commandLine += L" \"" + argument.wstring() + L"\"";
      }

      start(executable, commandLine, workingDirectory);
#else
      std::vector<std::string> storage { executable.string() };
      for (const auto& argument : arguments)
      {
        storage.push_back(argument.string());
      }

      std::vector<char*> argv;
      for (auto& argument : storage)
      {
        argv.push_back(argument.data());
      }
      argv.push_back(nullptr);

      const std::string directory = workingDirectory.string();
      m_process = fork();
      if (m_process == 0)
      {
#if defined(__linux__)
        prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        const int devNull = open("/dev/null", O_WRONLY);
        dup2(devNull, STDOUT_FILENO);
        dup2(devNull, STDERR_FILENO);
        if (chdir(directory.c_str()) == 0)
        {
          execv(argv.front(), argv.data());
        }
        _exit(127);
      }
#endif
    }

    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    ~Child()
    {
#if defined(_WIN32)
      if (m_process)
      {
        TerminateProcess(m_process, 1);
        WaitForSingleObject(m_process, 5000);
        CloseHandle(m_process);
      }
      if (m_job)
      {
        CloseHandle(m_job);
      }
#else
      if (m_process > 0 && !m_exitCode)
      {
        kill(m_process, SIGKILL);
        waitpid(m_process, nullptr, 0);
      }
#endif
    }

    // The exit code, -1 for a child that ended by a signal; empty while it runs.
    [[nodiscard]] std::optional<int> exitCode()
    {
#if defined(_WIN32)
      DWORD code = 0;
      if (!m_process)
      {
        return -1;
      }

      if (WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(m_process, &code))
      {
        m_exitCode = static_cast<int>(code);
      }
#else
      int status = 0;
      if (m_process <= 0)
      {
        return -1;
      }

      if (!m_exitCode && waitpid(m_process, &status, WNOHANG) == m_process)
      {
        m_exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
      }
#endif
      return m_exitCode;
    }

  private:
#if defined(_WIN32)
    HANDLE m_process = nullptr;
    // Ends the child once its last handle closes, which the system does for a killed test.
    HANDLE m_job = nullptr;

    // Suspended until it is in the job, so it cannot run outside it.
    void start(const path& executable, std::wstring& commandLine, const path& workingDirectory)
    {
      m_job = CreateJobObjectW(nullptr, nullptr);
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
      limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      if (!m_job || !SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
      {
        return;
      }

      STARTUPINFOW startup {};
      startup.cb = sizeof(startup);
      PROCESS_INFORMATION process {};
      if (!CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                          CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, workingDirectory.c_str(), &startup, &process))
      {
        return;
      }

      if (AssignProcessToJobObject(m_job, process.hProcess))
      {
        ResumeThread(process.hThread);
        m_process = process.hProcess;
      }
      else
      {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hProcess);
      }
      CloseHandle(process.hThread);
    }
#else
    pid_t m_process = -1;
#endif
    std::optional<int> m_exitCode;
  };

  [[nodiscard]] std::string contentsOf(const path& file)
  {
    std::ifstream stream(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
  }

  [[nodiscard]] int occurrences(const std::string& text, const std::string& part)
  {
    int count = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size()))
    {
      ++count;
    }

    return count;
  }

  [[nodiscard]] json transform(const std::vector<float>& position, const std::vector<float>& scale)
  {
    return { { "type", "Transform" }, { "position", position }, { "rotation", { 0, 0, 0 } }, { "scale", scale } };
  }

  [[nodiscard]] json object(const std::string& name, const std::string& uuid, json components, json scripts)
  {
    return { { "name", name }, { "uuid", uuid }, { "children", json::array() },
             { "components", std::move(components) }, { "scripts", std::move(scripts) } };
  }

  [[nodiscard]] json player(const int slot, const float x, const std::string& uuid)
  {
    return object("Player " + std::to_string(slot + 1), uuid, json::array({
      transform({ x, 1, 0 }, { 1, 1, 1 }),
      { { "type", "RigidBody" }, { "velocity", { 0, 0, 0 } }, { "angularVelocity", { 0, 0, 0 } },
        { "friction", 0.0 }, { "doGravity", true }, { "gravity", -9.81 }, { "mass", 4.0 } },
      { { "type", "Collider" }, { "subType", "Sphere" }, { "radius", 1.0 }, { "position", { 0, 0, 0 } } },
      { { "type", "PlayerController" }, { "playerSlot", slot } },
      { { "type", "Camera" }, { "direction", { 0, 0, -1 } }, { "fov", 45.0 }, { "nearPlane", 0.1 },
        { "farPlane", 1000.0 }, { "active", true } }
    }), json::array({ { { "type", "Script" }, { "className", "PlayerScript" }, { "fields", json::array() } } }));
  }

  // A floor, wider than a walk lasts, with one walking body for each of two player slots and a carrier in constant
  // motion above them.
  [[nodiscard]] json project()
  {
    const std::string scene = "6f0c6a1e-2b64-4c59-9a53-1f0d1c7b9a01";
    const json floor = object("Floor", "6f0c6a1e-2b64-4c59-9a53-1f0d1c7b9a02", json::array({
      transform({ 0, -1, 0 }, { 500, 1, 500 }),
      { { "type", "Collider" }, { "subType", "Box" }, { "position", { 0, 0, 0 } }, { "rotation", { 0, 0, 0 } },
        { "scale", { 1, 1, 1 } } }
    }), json::array());
    const json carrier = object("Carrier", "6f0c6a1e-2b64-4c59-9a53-1f0d1c7b9a05", json::array({
      transform({ 0, 50, 0 }, { 1, 1, 1 }),
      { { "type", "ConstantMotion" }, { "spin", { 0, 90, 0 } }, { "velocity", { 2, 0, 0 } }, { "period", 0.0 },
        { "repeat", "restart" } }
    }), json::array());

    return {
      { "formatVersion", 1 },
      { "currentSceneUUID", scene },
      { "assets", { { "scenes", json::array({ {
        { "uuid", scene }, { "name", "Main" }, { "scripts", json::array() },
        { "objects", json::array({ floor, carrier, player(0, -5, "6f0c6a1e-2b64-4c59-9a53-1f0d1c7b9a03"),
                                   player(1, 5, "6f0c6a1e-2b64-4c59-9a53-1f0d1c7b9a04") }) }
      } }) } } }
    };
  }

  // Main has a traveler that counts its own ticks and a scene script that takes it to Second once both players have
  // been in for a while; each scene also has an object of its own.
  constexpr const char* sceneSwitcherScript = R"(using ScriptBridge;

public class SceneSwitcher : SceneScript
{
    private float m_time;
    private bool m_asked;

    public override void fixedUpdate(float dt)
    {
        if (m_asked || World.getPlayerSlots().Length < 2)
        {
            return;
        }

        // Counted from the second join, so the observer has seen Main before the switch.
        m_time += dt;
        if (m_time < 2.0f)
        {
            return;
        }

        m_asked = true;
        Log.info($"switcher: Nowhere {World.loadScene("Nowhere")}");
        World.loadScene("Second", World.findObjectByName("Traveler"));
    }

    public override void onSceneUnloading() => Log.info("switcher: unloading");
}

public class ArrivalWatcher : SceneScript
{
    public override void onSceneLoaded()
    {
        bool kept = World.tryGetScript(World.findObjectByName("Traveler"), out TravelerTicks traveler)
            && traveler.Ticks >= 40;
        Log.info($"arrival: loaded, count kept {kept}");
    }

    public override void onPlayerJoined(int slot) => Log.info($"arrival: joined {slot}");
}

public class TravelerTicks : ScriptBase
{
    private bool m_reported;

    public int Ticks { get; private set; }

    public override void start() => Log.info("traveler: start");

    public override void fixedUpdate(float dt)
    {
        ++Ticks;
        if (!m_reported && World.findObjectByName("Second only") != "")
        {
            m_reported = true;
            Log.info("traveler: ticking in Second");
        }
    }
}
)";

  [[nodiscard]] json sceneScript(const std::string& className)
  {
    return { { "type", "Script" }, { "className", className }, { "fields", json::array() } };
  }

  [[nodiscard]] json scene(const std::string& name, const std::string& uuid, const std::string& script, json objects)
  {
    return { { "uuid", uuid }, { "name", name }, { "scripts", json::array({ sceneScript(script) }) },
             { "objects", std::move(objects) } };
  }

  [[nodiscard]] json twoScenes()
  {
    const std::string main = "7a1b2c3d-0000-4000-8000-000000000001";
    const auto still = json::array({ transform({ 0, 0, 0 }, { 1, 1, 1 }) });
    const json traveler = object("Traveler", "7a1b2c3d-0000-4000-8000-000000000003", still,
                                 json::array({ sceneScript("TravelerTicks") }));
    const json mainOnly = object("Main only", "7a1b2c3d-0000-4000-8000-000000000004", still, json::array());
    const json secondOnly = object("Second only", "7a1b2c3d-0000-4000-8000-000000000005", still, json::array());

    return {
      { "formatVersion", 1 },
      { "currentSceneUUID", main },
      { "assets", { { "scenes", json::array({
        scene("Main", main, "SceneSwitcher", json::array({ traveler, mainOnly })),
        scene("Second", "7a1b2c3d-0000-4000-8000-000000000002", "ArrivalWatcher", json::array({ secondOnly }))
      }) } } }
    };
  }

  // A kinematic platform with a box on it.
  [[nodiscard]] json platform()
  {
    const std::string scene = "8b2c3d4e-0000-4000-8000-000000000001";
    const json box = { { "type", "Collider" }, { "subType", "Box" }, { "position", { 0, 0, 0 } },
                       { "rotation", { 0, 0, 0 } }, { "scale", { 1, 1, 1 } } };
    json body = { { "type", "RigidBody" }, { "velocity", { 0, 0, 0 } }, { "angularVelocity", { 0, 0, 0 } },
                  { "friction", 0.5 }, { "doGravity", true }, { "gravity", -9.81 }, { "mass", 4.0 } };
    const json rider = object("Rider", "8b2c3d4e-0000-4000-8000-000000000003",
                              json::array({ transform({ 0, 2, 0 }, { 1, 1, 1 }), box, body }), json::array());
    body["kinematic"] = true;
    const json lift = object("Lift", "8b2c3d4e-0000-4000-8000-000000000002",
                             json::array({ transform({ 0, 0, 0 }, { 4, 1, 4 }), box, body }), json::array());

    return {
      { "formatVersion", 1 },
      { "currentSceneUUID", scene },
      { "assets", { { "scenes", json::array({ {
        { "uuid", scene }, { "name", "Main" }, { "scripts", json::array() },
        { "objects", json::array({ lift, rider }) }
      } }) } } }
    };
  }

  constexpr const char* knight = "9c3d4e5f-0000-4000-8000-000000000001";
  constexpr const char* squire = "9c3d4e5f-0000-4000-8000-000000000002";

  struct RiggedProject {
    json document;
    std::string skeleton;
    std::string clip;
  };

  // Two models, and a skeleton and a clip of the first.
  [[nodiscard]] RiggedProject twoModels()
  {
    const auto first = uuids::uuid::from_string(knight).value();
    const auto skeleton = makeSkeletonRecord(first, Skeleton::create({ Bone{ .name = "hip" } }).value());
    const auto clip = makeClipRecord(first, { .name = "walk", .duration = 1.0f,
                                              .tracks = { { "hip", {}, { glm::vec3(1.0f) }, {} } } });

    AssetRegistry registry;
    registry.registerAsset({ .uuid = first, .type = AssetType::Model, .path = "models/knight.glb" });
    registry.registerAsset({ .uuid = uuids::uuid::from_string(squire).value(), .type = AssetType::Model,
                             .path = "models/squire.glb" });
    registry.registerAsset(skeleton);
    registry.registerAsset(clip);

    const std::string scene = "9c3d4e5f-0000-4000-8000-000000000003";
    json assets = registry.serialize();
    assets["scenes"] = json::array({ { { "uuid", scene }, { "name", "Main" }, { "scripts", json::array() },
                                       { "objects", json::array() } } });

    return { { { "formatVersion", 1 }, { "currentSceneUUID", scene }, { "assets", std::move(assets) } },
             uuids::to_string(skeleton.uuid), uuids::to_string(clip.uuid) };
  }

  // Plays a one-shot by name and holds it at speed 0 until a player presses W, so that a player sees it however long
  // it takes to join. Its finished handler plays the second.
  constexpr const char* animatedHeroScript = R"(using ScriptBridge;

public class Hero : ScriptBase
{
    private Animator m_animator;
    private bool m_released;
    private int m_sinceWalk = -1;

    public override void start()
    {
        World.tryGetAnimator(EntityId, out m_animator);
        Log.info($"hero: play {m_animator.play("attack")}");
        m_animator.setSpeed(0.0f);
    }

    public override void fixedUpdate(float dt)
    {
        // Steps in which a finished clip could be reported again.
        if (m_sinceWalk >= 0 && ++m_sinceWalk == 30)
        {
            Log.info("hero: settled");
        }

        if (!m_released && InputUtils.keyIsPressed(Key.W))
        {
            m_released = true;
            m_animator.setSpeed(1.0f);
        }
    }

    public override void onAnimationFinished(string clipName)
    {
        Log.info($"hero: finished {clipName}");
        if (clipName == "attack")
        {
            m_animator.play("walk");
        }
        else if (m_sinceWalk < 0)
        {
            m_sinceWalk = 0;
        }
    }
}
)";

  struct AnimatedProject {
    json document;
    std::string attack;
    std::string walk;
  };

  // "Hero" has a model with a skeleton and two clips, and an Animator that plays nothing by itself and does not loop.
  [[nodiscard]] AnimatedProject animatedHero()
  {
    const auto model = uuids::uuid::from_string(knight).value();
    const auto clipNamed = [model](const char* name) {
      return makeClipRecord(model, { .name = name, .duration = 0.5f,
                                     .tracks = { { "hip", {}, { glm::vec3(1.0f) }, {} } } });
    };
    const auto attack = clipNamed("attack");
    const auto walk = clipNamed("walk");

    AssetRegistry registry;
    registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = "models/knight.glb" });
    registry.registerAsset(makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value()));
    registry.registerAsset(attack);
    registry.registerAsset(walk);

    const std::string none = uuids::to_string(uuids::uuid{});
    const json hero = object("Hero", "9c3d4e5f-0000-4000-8000-000000000004", json::array({
      transform({ 0, 0, 0 }, { 1, 1, 1 }),
      { { "type", "ModelRenderer" }, { "shouldRender", true }, { "reflectivity", 0 }, { "modelUUID", knight },
        { "textureUUID", none }, { "specularMapUUID", none } },
      { { "type", "Animator" }, { "clip", "" }, { "playOnStart", false }, { "speed", 1.0 }, { "loop", false } }
    }), json::array({ sceneScript("Hero") }));

    const std::string scene = "9c3d4e5f-0000-4000-8000-000000000003";
    json assets = registry.serialize();
    assets["scenes"] = json::array({ { { "uuid", scene }, { "name", "Main" }, { "scripts", json::array() },
                                       { "objects", json::array({ hero }) } } });

    return { { { "formatVersion", 1 }, { "currentSceneUUID", scene }, { "assets", std::move(assets) } },
             uuids::to_string(attack.uuid), uuids::to_string(walk.uuid) };
  }

  [[nodiscard]] std::string heroPlays(const std::string& clip, const int seconds)
  {
    return "expect animation \"Hero\" " + clip + " within " + std::to_string(seconds) + "\n";
  }

  // The host finds a runtime that no installer registered (a user-local one) only through DOTNET_ROOT.
  void pointChildrenAtDotnet()
  {
#if !defined(_WIN32)
    std::error_code error;
    const auto dotnet = std::filesystem::canonical(ECS3D_TEST_DOTNET, error);
    if (!error)
    {
      setenv("DOTNET_ROOT", dotnet.parent_path().c_str(), 0);
    }
#endif
  }
}

class ScriptedPlayers : public ::testing::Test {
protected:
  path m_directory;
  std::optional<Child> m_server;
  std::optional<Child> m_walker;
  std::optional<Child> m_observer;
  std::chrono::steady_clock::time_point m_deadline = std::chrono::steady_clock::now() + scenarioTimeout;

  void SetUp() override
  {
    pointChildrenAtDotnet();

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    m_directory = std::filesystem::temp_directory_path() / ("ecs3d-players-" + std::to_string(stamp));
    std::filesystem::create_directories(m_directory);
    write("project.ecs3d", project().dump());
  }

  void TearDown() override
  {
    m_observer.reset();
    m_walker.reset();
    m_server.reset();

    if (HasFailure())
    {
      for (const char* log : { "server.log", "observer.log", "walker.log", "editor.log" })
      {
        std::cout << "--- " << log << "\n" << contentsOf(m_directory / log) << std::endl;
      }
    }

    std::error_code ignored;
    std::filesystem::remove_all(m_directory, ignored);
  }

  void write(const char* name, const std::string& text) const
  {
    std::ofstream(m_directory / name, std::ios::binary) << text;
  }

  // Serves the animated hero, and lets one observer join with this script.
  void watchHero(const AnimatedProject& hero, const std::string& observerScript)
  {
    write("project.ecs3d", hero.document.dump());
    std::filesystem::create_directories(m_directory / "scripts");
    write("scripts/Hero.cs", animatedHeroScript);
    write("observer.txt", observerScript);

    int port = 0;
    ASSERT_NO_FATAL_FAILURE(startServer(false, port));
    startPlayer(m_observer, "observer", port);
  }

  [[nodiscard]] bool logs(const char* file, const std::string& text) const
  {
    return contentsOf(m_directory / file).find(text) != std::string::npos;
  }

  // Waits for a child to write a line, and gives up once it has exited without doing so.
  [[nodiscard]] bool awaitLog(Child& child, const char* file, const std::string& text) const
  {
    while (std::chrono::steady_clock::now() < m_deadline && !logs(file, text) && !child.exitCode())
    {
      std::this_thread::sleep_for(20ms);
    }

    return logs(file, text);
  }

  void startPlayer(std::optional<Child>& child, const std::string& name, const int port,
                   const char* role = "player") const
  {
    child.emplace(path(ECS3D_TEST_PLAYER),
                  std::vector<path> { "--port", std::to_string(port), "--script", m_directory / (name + ".txt"),
                                      "--log-file", m_directory / (name + ".log"), "--role", role },
                  path(ECS3D_TEST_SERVER).parent_path());
  }

  // Serves the written project, with editors let in when openEdit is set. Gives the port.
  void startServer(const bool openEdit, int& port)
  {
    const path portFile = m_directory / "port.txt";
    std::vector<path> arguments { "--project", m_directory / "project.ecs3d", "--bind", "127.0.0.1", "--port", "0",
                                  "--port-file", portFile, "--ephemeral", "--log-file", m_directory / "server.log" };
    if (openEdit)
    {
      arguments.emplace_back("--open-edit");
    }

    m_server.emplace(path(ECS3D_TEST_SERVER), arguments, path(ECS3D_TEST_SERVER).parent_path());

    const auto remaining =
      std::chrono::duration_cast<std::chrono::milliseconds>(m_deadline - std::chrono::steady_clock::now());
    const auto found = net::waitForPortFile(portFile, remaining, [this] { return m_server->exitCode().has_value(); });
    ASSERT_EQ(found.status, net::PortFileWait::found);
    port = found.port;
  }

  [[nodiscard]] std::optional<int> awaitExit(Child& child) const
  {
    std::optional<int> exitCode;
    while (!(exitCode = child.exitCode()) && std::chrono::steady_clock::now() < m_deadline)
    {
      std::this_thread::sleep_for(20ms);
    }

    return exitCode;
  }

  // Runs the two players to the observer's end and returns its exit code.
  void play(const std::string& walkerScript, const std::string& observerScript, std::optional<int>& exitCode)
  {
    write("walker.txt", walkerScript);
    write("observer.txt", observerScript);

    int port = 0;
    ASSERT_NO_FATAL_FAILURE(startServer(false, port));

    // The walker joins first, taking slot 0 and holding the server open, so the observer's window covers no
    // other process starting.
    startPlayer(m_walker, "walker", port);
    ASSERT_TRUE(awaitLog(*m_walker, "walker.log", "Joined as player slot 0"));
    startPlayer(m_observer, "observer", port);
    ASSERT_TRUE(awaitLog(*m_observer, "observer.log", "Joined as player slot 1"));

    exitCode = awaitExit(*m_observer);
  }
};

// Kept as a write, the move would fling the box several units up.
TEST_F(ScriptedPlayers, APlatformMovedWhilePausedFlingsNothingOnResume)
{
  write("project.ecs3d", platform().dump());
  write("editor.txt",
        "play\nwait 1\npause\nwait 0.5\nshift \"Lift\" 0 0.6 0\nexpect near \"Lift\" 0 0.6 0 0.05 within 10\n"
        "wait 0.5\nplay\nwait 0.6\nexpect near \"Rider\" 0 2.6 0 1\n");

  int port = 0;
  ASSERT_NO_FATAL_FAILURE(startServer(true, port));
  startPlayer(m_walker, "editor", port, "editor");

  EXPECT_EQ(awaitExit(*m_walker), 0);
}

// The editor does not apply its own edits, so what either player holds is what the server sent.
TEST_F(ScriptedPlayers, AModelsSkeletonReachesEveryViewAndAMissingOneIsRefused)
{
  const RiggedProject rig = twoModels();
  write("project.ecs3d", rig.document.dump());
  const std::string missing = "9c3d4e5f-0000-4000-8000-00000000000f";
  const std::string none = uuids::to_string(uuids::uuid{});
  const std::string held = "expect asset " + rig.skeleton + "\nexpect asset " + rig.clip + "\nexpect skeleton "
                           + squire + " " + none + "\n";
  const auto skeletonBecomes = [&](const char* model) {
    return "expect skeleton " + std::string(model) + " " + rig.skeleton + " within 10\n";
  };

  write("observer.txt", held + "log ready\n" + skeletonBecomes(squire));
  // The valid edit after the refused one is answered later, so the refusal's answer has arrived by then.
  write("editor.txt", held + "skeleton " + squire + " " + rig.skeleton + "\n" + skeletonBecomes(squire)
                        + "skeleton " + squire + " " + missing + "\nskeleton " + knight + " " + rig.skeleton + "\n"
                        + skeletonBecomes(knight) + "expect skeleton " + squire + " " + rig.skeleton + "\n");

  int port = 0;
  ASSERT_NO_FATAL_FAILURE(startServer(true, port));
  startPlayer(m_observer, "observer", port);
  ASSERT_TRUE(awaitLog(*m_observer, "observer.log", "ready"));
  startPlayer(m_walker, "editor", port, "editor");

  EXPECT_EQ(awaitExit(*m_walker), 0);
  EXPECT_EQ(awaitExit(*m_observer), 0);
  EXPECT_TRUE(awaitLog(*m_server, "server.log", "Refused a model's skeleton."));
}

TEST_F(ScriptedPlayers, OnePlayerSeesTheOtherWalk)
{
  std::optional<int> exitCode;
  play("press W\nwait 60\n", "expect object \"Player 1\"\nexpect moved \"Player 1\" 3 within 15\n", exitCode);

  EXPECT_EQ(exitCode, 0);
}

// Its state deltas leave it out, so it moves only if the player works out its motion.
TEST_F(ScriptedPlayers, AnObjectInConstantMotionMovesForAPlayer)
{
  std::optional<int> exitCode;
  play("wait 60\n", "expect moved \"Carrier\" 3 within 15\n", exitCode);

  EXPECT_EQ(exitCode, 0);
}

TEST_F(ScriptedPlayers, FailsWhenTheOtherPlayerStandsStill)
{
  std::optional<int> exitCode;
  play("wait 60\n", "expect object \"Player 1\"\nexpect moved \"Player 1\" 3 within 2\n", exitCode);

  EXPECT_EQ(exitCode, 1);
  EXPECT_TRUE(logs("observer.log", "line 2: \"Player 1\" did not move more than 3"));
}

TEST_F(ScriptedPlayers, AViewFollowsTheClipsAScriptAndItsFinishedHandlerPlay)
{
  const AnimatedProject hero = animatedHero();
  ASSERT_NO_FATAL_FAILURE(watchHero(hero, heroPlays(hero.attack, 20) + "press W\n" + heroPlays(hero.walk, 20)
                                            + "log saw both clips\nwait 60\n"));

  ASSERT_TRUE(awaitLog(*m_observer, "observer.log", "saw both clips"));
  // Some steps after the second clip ended, which stays on the Animator and so could be reported again.
  ASSERT_TRUE(awaitLog(*m_server, "server.log", "hero: settled"));

  const std::string log = contentsOf(m_directory / "server.log");
  EXPECT_EQ(occurrences(log, "hero: finished attack"), 1);
  EXPECT_EQ(occurrences(log, "hero: finished walk"), 1);
}

TEST_F(ScriptedPlayers, FailsWhenTheObjectPlaysAnotherClip)
{
  const AnimatedProject hero = animatedHero();
  ASSERT_NO_FATAL_FAILURE(watchHero(hero, heroPlays(hero.attack, 20) + heroPlays(hero.walk, 1)));

  EXPECT_EQ(awaitExit(*m_observer), 1);
  EXPECT_TRUE(logs("observer.log", "line 2: \"Hero\" did not play clip " + hero.walk));
}

TEST_F(ScriptedPlayers, AScriptTakesBothPlayersToAnotherSceneWithACarriedObject)
{
  write("project.ecs3d", twoScenes().dump());
  std::filesystem::create_directories(m_directory / "scripts");
  write("scripts/SceneSwitcher.cs", sceneSwitcherScript);

  std::optional<int> exitCode;
  play("wait 60\n",
       "expect object \"Main only\"\nexpect gone \"Main only\" within 20\nexpect object \"Second only\"\n"
       "expect object \"Traveler\"\n",
       exitCode);

  EXPECT_EQ(exitCode, 0);
  ASSERT_TRUE(awaitLog(*m_server, "server.log", "traveler: ticking in Second"));

  const std::string log = contentsOf(m_directory / "server.log");
  const auto refused = log.find("switcher: Nowhere False");
  const auto unloading = log.find("switcher: unloading");
  const auto loaded = log.find("arrival: loaded, count kept True");
  const auto joined = log.find("arrival: joined 0");

  ASSERT_NE(refused, std::string::npos);
  ASSERT_NE(unloading, std::string::npos);
  ASSERT_NE(loaded, std::string::npos);
  ASSERT_NE(joined, std::string::npos);
  EXPECT_LT(refused, unloading);
  EXPECT_LT(unloading, loaded);
  EXPECT_LT(loaded, joined);
  EXPECT_NE(log.find("arrival: joined 1"), std::string::npos);
  EXPECT_NE(log.find("no scene is named 'Nowhere'"), std::string::npos);

  const auto started = log.find("traveler: start");
  ASSERT_NE(started, std::string::npos);
  EXPECT_EQ(log.find("traveler: start", started + 1), std::string::npos);
}
