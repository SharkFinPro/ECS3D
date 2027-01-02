# AGENTS.md — ECS3D Launcher

> **Living document.** Keep this current. When architecture, conventions, workflows, dependencies, or
> structure change, update this file in the same change. Keep it concise. Read this before making changes.
>
> **This is a standalone project.** The ECS3D Launcher is a self-contained C# / Avalonia desktop app.
> It shares no code, build step, or runtime with the C++ engine that lives in the rest of the repo —
> you do **not** need to understand the engine to work on it. (For how it fits into the whole repo, see
> the root `AGENTS.md`; you rarely need it here.)

## Project Overview

- **ECS3DLauncher** is the project-management front door for the ECS3D engine: a dark-themed desktop GUI
  for browsing recent projects, the template and sample library, and learning material — the "hub" you'd open before
  launching the editor.
- Built with **Avalonia 12** (cross-platform XAML UI) on **.NET 10**, using the **MVVM** pattern via
  **CommunityToolkit.Mvvm** (`ObservableObject`, `SetProperty`, `RelayCommand`).
- **Status: the shell locates and launches the engine.** At startup it finds the engine executables, shows the
  engine-not-found banner when one is missing, opens projects and the built-in Welcome project in the editor,
  and toasts a failed start or an early exit. The launcher loads `launcher-settings.json` at startup and uses it:
  editor launches take their console flags from it, the engine folder override feeds `EngineLocator`, and the
  Projects grid/list choice starts from it. The Settings tab saves each change at once (text boxes when they lose focus or on Enter), and a changed engine folder
  re-locates the engine and refreshes the banner and the Explore/Open actions. Its About section shows the launcher version,
  which is the repo-root `VERSION` file read by `Version.props`; the `minEngineVersion` gate compares against it.
  The Projects tab lists the stored recent projects (pinned first, then newest). A card opens, plays, pins,
  removes (from the list only) and shows the project in the file manager. While the list is empty, three first-run
  cards replace it and the grid/list toggle is hidden. The list reloads when the window regains focus; a file that
  cannot be read is never overwritten. A project whose folder or project file is gone keeps its card, shows
  "Folder not found" and offers Locate (pick the new folder) and Remove instead of Open. The check runs on every
  refresh. Open existing... in the Projects header records a project folder (via its `project.ecs3d`) or a legacy
  `.json` file and opens it. While an editor the launcher started is running, its card shows "In editor"
  (`RunningEditors`, counted per project; the launcher never kills an editor). The Library tab is real and one flat list (it replaced the
  separate Templates and Samples tabs; the old `templates` and `samples` keys still open it): the Welcome scene first,
  bound to the shell's Explore command and always present, then each `template` entry of `TemplateCatalog` (gated by
  `minEngineVersion`; New project opens the New Project dialog), then one row per `sample`. Every row has a kind pill
  (Tour, Template, Sample) and the actions of its kind. `LibraryViewModel` builds the rows as `LibraryItem`s from
  `TemplatesViewModel` and `SamplesViewModel`, which hold the cards, and forwards one header search to both. An empty,
  unreadable or missing catalog shows its explanation as a notice row where the templates would be, and a search that
  matches nothing shows one empty state. The header New Project button and the Projects tab's New card open
  it too, with Empty 3D chosen, or the first usable template when that one is missing or needs a newer engine.
  The dialog is an in-window overlay (`NewProject` on the shell, null when closed) that disables everything behind
  it. It takes a name and a location. Name rules apply at once; the disk checks of the location (a missing Windows
  drive letter or network share is unreachable) and the target folder run off the UI thread 250 ms after the last
  edit, with "Checking..." and Create disabled meanwhile. It creates the project with `ProjectCreator` off the UI
  thread, records it with its template and, if asked, opens it in the editor. Enter in either box presses Create
  project (its `IsDefault`), and does nothing while Create is disabled. A failed copy keeps the dialog open with the
  reason in plain words. Closing the window mid-copy cancels the copy,
  waits for it to remove its hidden `.<name>.creating` folder, then closes. `TemplateCatalog`
  reads `<engine>/templates`, and a sample's Play runs
  `ECS3DClient --project <shipped folder>`. Open a copy opens the New Project dialog for that sample
  (named after it, the same `ProjectCreator` copy a template gets, always available) and records the sample's id, so
  the shipped folder is never edited. A multiplayer sample (`players.max` above 1) also has a Host button that
  hosts the shipped folder in place through the same flow as a project card's Host a game....
  Hosting is real: a project card's "Host a game..." starts only `ECS3DServer` through `HostSession`, after asking
  whether to stop a game that is already running. Once the server listens, the launcher opens the hosting panel
  (running time, `address : port` rows with Copy, firewall note, Open a game window, Stop server, Hide). It also
  shows a green pill naming the hosted project in the sidebar that reopens the panel. Hosting opens no game window:
  Open a game window is how to join on this machine.
  A window opened there is watched for an early exit like Play and Join, until hosting ends.
  The launcher passes `--log-file <user data>/logs/server-<project>-<port>.log`
  (`UserDataDirectory.HostedServerLogFile`) only to the server it hosts, so servers hosted at once write separate logs
  and the toasts name the right one. Editors and clients keep their default log slot, and an early exit of
  one names the newest of `<app>.log` and `<app>-<k>.log` written since the launch (`UserDataDirectory.LatestLogFile`).
  A server that exits on its own closes the panel and toasts the code and that server's log.
  The toast is one slot. One without a log link dismisses itself after 15 seconds (`ToastDelay` is the injectable
  pause; a newer notice restarts it, a manual dismiss cancels it); one with an Open logs link stays until dismissed.
  Once the window exists, an unhandled exception on the UI thread is written to `logs/launcher.log` and shown as a
  toast with the Open logs link instead of ending the launcher. More than five within ten seconds, or an
  out-of-memory error, still ends it. A fire-and-forget command task that fails (`Forget()`) is logged and toasted the
  same way, but never ends the launcher; after a storm its notices are only suppressed. AppDomain and
  unobserved-task exceptions are only logged.
  A `LaunchNotice` may carry a `NoticeTopic`: a Hosting failure toast clears when a later host starts listening, and
  the no-templates toast clears when a catalog reload finds templates. A toast of another topic stays. The toast
  is an assertive live region for screen readers. The engine banner hides its Open Settings button while
  the Settings tab is active. Closing the window
  by the title-bar button or Alt+F4 while a game is hosted or starting asks first (`MainWindowViewModel.RequestClose`,
  called from the window's `OnClosing`): Stop server and quit, or Keep hosting, which minimizes; Escape leaves the
  window as it is. When the OS or the application is shutting down there is no one to ask, so the server is stopped
  and the window closes; the lifetime's Exit stops it too as a backstop.
  The server is started with `--control-stdin`: `ProcessLaunch.ControlInput` redirects its standard input, and the
  runner writes an empty first line. Stopping a server that is up closes that input, so it can stop its scripts, and
  kills it only if it is still running after `HostSession.StopGrace` (5 seconds, `ProcessStop.StopAsync`, which then gives the killed process up to 2 s to be gone). `Stop()`
  does not block; `HostSession.Stopping` completes when the server is gone, a later start waits for it before probing
  the port, and a quit or window close waits for it too, with the window disabled, since the launcher's exit kills the server
  (`StopHosting` blocks, bounded, where there is no later chance). A server that is still starting, or failed to start,
  is killed at once. If the launcher is killed outright, Windows ends the
  server too: `SystemProcessRunner` assigns every `ProcessLaunch` with `EndWithLauncher` (only the server) to a
  `KillOnCloseJob`. Editors and game windows are not tied and outlive the launcher.
  The Learn tab is real: six guide cards from `LearnCatalog` that open on GitHub in the browser, plus a "What's
  in the box" banner.
  The sidebar's Play section has a Join a game button: it opens an in-window dialog (`JoinDialogViewModel`) for the
  host address and port, runs `ECS3DClient --host <address> --port <port>`, and saves the last join. Escape closes
  the Join dialog, the question prompt or the hosting panel, and the window behind them is disabled.
  With "Close the launcher after opening a project" on, opening a project or the Welcome project closes the launcher
  3 seconds after the editor's window appears, if it is still running (where no window can be seen, or with the
  editor's console on: once the early-exit watch ends with it running). It stays open while a game is hosted or
  starting, a dialog, question or picker is open, an update runs or waits for a restart, or a failure toast shows,
  and it waits for any other launch still being watched (`EditorCloseGate`).
  A launcher run from a release package (a `build.json` beside it) updates itself. `UpdateCoordinator` is the one
  place the flow lives (check, running-app guard, download, verify, extract, swap, restart); any failure of the
  update or rollback ends as a `Failed` outcome after a clean-up, and a restart that fails after the install ends as
  `InstalledNotRestarted`. `UpdateViewModel` shows the banner (Update, Later, Skip this version, Cancel, Try again
  while an editor, game window or server still runs from the install folder, or while a game is hosted, its server is still stopping or a project
  is being created) and the Settings UPDATES section (channel, automatic check, Check now, installed build, Roll
  back). A failed or negative check leaves a shown offer alone; only an up-to-date answer clears it. A channel change
  while a check or update runs waits for it and then checks again. When the restart did not happen, or the launcher
  is still open after a restart began, the banner reads "Close and reopen the launcher to finish updating." and
  Update, Check now and Roll back stay disabled. A rollback runs off the UI thread and skips the build that is
  actually on disk. `App` recovers an interrupted swap before the window exists (a failed recovery toasts "The last
  update could not be finished") and toasts "Updated to"/"Rolled back to" from `--updated-from`/`--rolled-back-from`.
  Relaunch arguments travel as a list. Only Nightly is available; one previous version is kept (in `previous` or, while
  its filing away is pending, `previous.next`). The feed and package formats are in `tools/release/README.md`.
- Ships as a single-file `ECS3DLauncher.exe` beside the C++ executables in `bin/`. It is
  **framework-dependent** (shares the machine's installed .NET 10) and does **not** boot the CLR the way
  the engine apps do — it is just an ordinary .NET desktop process.

## Layout

All source lives under `source/` (mirrored by the `avares://ECS3DLauncher/source/...` resource authority).

| Path | Responsibility |
|------|----------------|
| `source/Program.cs` | Avalonia entry point (`BuildAvaloniaApp`). Minimal — no app logic. |
| `source/App.axaml{,.cs}` | Application composition: merges `Theme.axaml` + `Icons.axaml` resources and `AppStyles.axaml`; sets the dark `FluentTheme`; creates the single `MainWindow` with its `MainWindowViewModel`. Subscribes the dispatcher, AppDomain and unobserved-task exception handlers and forwards them to `UnhandledErrorPolicy`. Attaches Avalonia DevTools (F12) in DEBUG only. |
| `source/Shell/` | The window frame and navigation. `MainWindow.axaml{,.cs}` (custom title bar over the native frame; caption button handlers in code-behind), `MainWindowViewModel` (sidebar nav, the active tab and its header, the engine banner, the toast, the Explore/Open commands, the New Project dialog host, the Join dialog), `JoinDialogViewModel`, `JoinDialog.axaml{,.cs}` (the dialog view; its address box takes focus through `Dispatcher.Post` after the attach, because a UI Automation peer built mid-attach breaks sibling navigation for the window), `NavItemViewModel`, `HostingViewModel` (the hosted game's session, panel and pill), `HostPanelViewModel`, `ConfirmPromptViewModel`, `UpdateViewModel` and `UpdateBanner.axaml{,.cs}` (the update banner and the UPDATES state). |
| `source/Tabs/` | One folder per tab: `Projects`, `Library`, `Learn`, `Settings`. Each has a `*View.axaml{,.cs}` + `*ViewModel.cs`; `Library` shows the `Templates` and `Samples` view models, which stay in their own folders as its children. The shell owns navigation; a tab only asks the shell to switch or to open the New Project dialog. `Templates/` holds `TemplatesViewModel`, `NewProjectDialog.axaml{,.cs}` and `NewProjectViewModel` - the dialog's fields, validation and create flow. |
| `source/Services/` | UI-free services behind interfaces (`EngineLocator`, `EngineLauncher`, `EarlyExitWatcher`, `UserDataDirectory`, `AppVersion`, `IFileSystem`, `ILauncherLog`/`FileLauncherLog`, `LauncherSettings`/`LauncherSettingsStore`, `SettingsInput`, `EnginePorts`, `HostSession`, `IPortProbe`/`TcpPortProbe`, `ProcessStop`, `LauncherTabs`, `EngineActions`, `EarlyExitNotice`, `LaunchCoordinator`, `EditorCloseGate`, `VersionLabel`, `SearchMatch`, `INetworkInfo`/`SystemNetworkInfo`/`LanAddresses`, `JoinTarget`, `RecentProjectsStore` (the launcher side of `recent-projects.json`), `RecentProjectsView` (order, search, missing check and Edited text of that list), `ProjectPathKind` (classifies an Open existing... choice: folder, `project.ecs3d` or legacy `.json`), `RunningEditors` (editors started per project, for the In editor badge), `TemplateCatalog`/`TemplateManifest`, `ProjectCreator` (copies a template into a new project folder: hidden `.<name>.creating` copy, object-uuid rewrite, which also retargets the joints and `object`-marked script fields that name those objects, rename as the commit), `LearnCatalog` (the Learn tab's guides and shipped-content counts), `EngineVersion`, `ProjectNameRules`, `HostingServices` (network info and session factory for hosting), `KillOnCloseJob` (Windows job object that kills its processes when the launcher dies), `SettingsEditor` - the Settings tab's decisions: apply, validate, re-locate and save), `UnhandledErrorPolicy` (logs an unhandled UI-thread exception, asks for the toast and keeps the launcher running; background ones are only logged), `FireAndForget` (`Forget()` observes a dropped command task and reports its exception to the policy through an installed reporter), and the self-update services: `UpdateCoordinator` (+ `UpdateCoordinatorFactory`), `UpdateChecker`/`IUpdateFeed`/`NightlyReleaseFeed`, `HttpUpdateClient`/`IUpdateHttp`, `PackageDownloader`, `PackageExtractor`, `UpdateInstaller` (journaled swap and rollback), `EngineProcessScan`, `InstalledBuild`, `UpdateLayout`, `UpdateStartup`, `UpdateText`, `LauncherRestart`/`LauncherRelauncher`. No Avalonia types. |
| `source/Shared/` | Cross-cutting pieces: `Models/` (`Project`, `SampleCard`, `TemplateCard` — plain records), `Resources/` (`Theme.axaml` palette+fonts, `Icons.axaml` geometries), `Styles/AppStyles.axaml` (style selectors), `Controls/` (`EmptyState`, `CardMenu` - opens a card's context menu from its ... button, `InvokableMenuItem` - a `MenuItem` that assistive technology can invoke), `Converters/` (`IconKeyConverter`), `DesignData.cs`. |
| `source/Assets/` | Bundled `AvaloniaResource`s: `Fonts/` (Geist, GeistMono), `scene_render.png`, `launcher.ico` and `launcher-mark.png`. The icon is the exe icon (`ApplicationIcon` in the `.csproj`) and `MainWindow`'s `Icon`; the PNG is the custom title bar's top-left mark; the launcher has no other top-level window (its dialogs are overlays), and `LauncherIconTests` pins both. |

**Shared files:** `recent-projects.json` is also written by the editor; its schema is in
`source/libs/settings/RecentProjects.md` (repository root).
`launcher-settings.json` is the launcher's own (`LauncherSettingsStore`, schema in `LauncherSettings.md`). It is
written atomically, keeps unknown fields, and falls back to defaults with a line in `logs/launcher.log` when unreadable.

## Build & Run

- **Standalone (the normal way to develop this):** `dotnet run` from this directory, or open the folder in
  Rider/VS. The SDK uses default `obj/` and `bin/` locations (both git-ignored).
- **As part of the engine (CMake):** the root build treats this as an `add_executable` target for CLion's
  sake — it compiles a trivial C stub to `bin/ECS3DLauncher.exe`, then a `POST_BUILD` step overwrites it
  in place with the real single-file `dotnet publish` output. See `CMakeLists.txt` (heavily commented).
  Under CMake, `obj/bin` intermediates are redirected into the CMake tree via `Directory.Build.props`
  (`LauncherObjDir`/`LauncherBinDir`) so the source tree stays clean.
- **Config split matters:** `BaseIntermediateOutputPath`/`BaseOutputPath` live in `Directory.Build.props`
  (not the `.csproj`) because they must be set before the SDK imports its common props and be visible to
  `restore`. Don't move them into the `.csproj`.
- **Release vs Debug:** CMake always publishes **Release**. Debug-only dev tooling (HotAvalonia XAML
  hot-reload, `AvaloniaUI.DiagnosticsSupport` DevTools) is gated to `Debug` in the `.csproj` and must
  never ship. The `AssemblyName` is `ECS3DLauncher` (also the `avares://` authority) — keep it in sync
  with `Theme.axaml`/`ProjectsViewModel` resource URIs if renamed.

## Conventions

- **MVVM, strictly.** Views are XAML; state and commands live in view models (`ObservableObject` +
  hand-written `SetProperty` properties and `RelayCommand` fields built in the constructor - no source generators, so no `partial` classes). `AvaloniaUseCompiledBindingsByDefault` is on —
  give bindings an `x:DataType` so they compile. `Nullable` is enabled.
- **Services stay free of Avalonia and CommunityToolkit references.** This is a convention, so they remain
  plain, testable logic; a type that needs those packages belongs in `Tabs` or `Shared`. `ECS3DManagedTests`
  links `source/Services/**`, the view models (`Shell/*ViewModel.cs`,
  `Tabs/**/*ViewModel.cs`), `Shared/Models`, `Shared/Converters`, the controls, the four tab views, the two dialogs,
  `MainWindow` with its icon and mark, and `Theme.axaml`, `Icons.axaml` and `AppStyles.axaml`.
  `LauncherViewSmokeTests` builds each tab view over its view model and presses every enabled button, toggle and
  context-menu item (toggles are toggled, not clicked). `LauncherMainWindowSmokeTests` does the same over the whole
  window in these states: projects, no engine, toast, hosting panel, hidden panel, quit prompt, Join dialog and New
  Project dialog. A new control is pressed in the states that show it, which catches throws and an unbound command,
  but its effect still needs its own assertion. A new overlay needs its own state there, and a new tab view must be
  linked and added. A view model not named `*ViewModel.cs` must be added to that link list. Name an image or icon in XAML
  with a root-relative path (`/source/Assets/...`), so it also resolves in the tests. Anything that touches the
  filesystem, processes or the environment goes behind an interface or an injected function.
- **Navigation is centralized.** `MainWindowViewModel.ActiveNav` (a string key) selects `CurrentTab`; the
  window's `ContentControl` maps the active view model to its view by type. Tabs never navigate directly —
  they call back into the shell (see `ProjectsViewModel`'s `openNewProject`).
- **Theming lives in `Shared/Resources` + `Shared/Styles`.** Colors, brushes, fonts → `Theme.axaml`;
  icon geometries → `Icons.axaml`; control/style selectors → `AppStyles.axaml`. Don't hardcode colors in
  views — reference the palette resources. Icons are chosen by string key resolved through
  `IconKeyConverter` (uses `TryGetResource` so it traverses merged dictionaries).
- **Design-time preview:** reference `Shared/DesignData` via `d:DataContext` so views render real content
  in the previewer. `DesignData` is design-only and stripped at runtime.
- **Custom title bar:** `MainWindow` keeps the native resizable frame (`WindowDecorations="BorderOnly"`) and
  extends its client area over it, so Windows still snaps, moves and resizes it. The title bar and caption
  buttons carry `WindowDecorationProperties.ElementRole` (TitleBar, Minimize/Maximize/CloseButton) for the OS hit
  test. `Full` would make Avalonia draw a second title bar, and `None` loses snapping. `LauncherWindowChromeTests`
  pins this. Keep window-chrome logic in `MainWindow.axaml.cs`; keep app logic in view models.
- **Code-behind loads XAML itself.** Views call `AvaloniaXamlLoader.Load(this)` and nothing in the
  launcher is `partial` (Sonar S2333). Avalonia's name generator is filtered to an empty namespace in the
  `.csproj`, so a view that needs a named control looks it up with `FindControl<T>` right after the load, as
  `MainWindow` does. View models use `SetProperty` and `RelayCommand` by hand for the same reason.
- **Every button has an accessible name.** Avalonia names a button after its `Content` only when that is a string or a
  lone `TextBlock`; an icon, a `Grid` or a card is announced by its type. Give those buttons `AutomationProperties.Name`
  (bound to the item's title for template, guide and nav buttons; code-behind updates the Maximize/Restore name).
  Context menus use `InvokableMenuItem`, never `MenuItem`: Avalonia's menu item peer has no invoke pattern, so UI
  Automation could list the entries but not run them. `LauncherAccessibleNameTests` and `LauncherInvokableMenuItemTests`
  pin both. A `DockPanel` that ends in a button sets `LastChildFill="False"`, or the button's bounds span the leftover space.
- **A dialog focuses its first field with `Dispatcher.UIThread.Post` after `AttachedToVisualTree`,** never inside it:
  focus makes the Windows UI Automation provider build peers mid-attach, and a peer built then loses its parent,
  which breaks sibling navigation for the whole window. `LauncherJoinDialogViewTests` pins it for the Join dialog.
- **Code-loaded brushes:** where a bound brush won't inherit the item `DataContext` (e.g. gradient stops),
  build the brush in the model instead of XAML — see `Project.GlowBrush` for the pattern and the why.
- **Every wrapped `TextBlock` sets an explicit `LineHeight`** (a `Style` that sets `TextWrapping` to `Wrap` sets it
  too). At 125% display scale a font-derived line height made Avalonia drop the last wrapped line. Use 16-18 for
  font size 12 and 18 for 12.5-13. `LauncherWrappedTextTests` pins it for every `.axaml` file.
- **The New Project dialog's target preview** is one line that trims in the middle (`PathSegmentEllipsis`) with a
  tooltip. Avalonia draws no ellipsis where `MaxLines` cuts wrapped text, so card and dialog descriptions wrap in full
  instead.
- **`EmptyState.Detail`** is the line under the heading. The Library's no-results `EmptyState` sets none; an empty
  catalog is a notice row built from `TemplatesViewModel.EmptyHeading` and `EmptyDetail`.

## AI Agent Guidelines

- Read this file before changing the launcher. You should **not** need the root `AGENTS.md` or any C++
  engine knowledge for launcher work.
- Engine location and launching, settings, the recent-projects store, the template catalog and project creation
  and the Samples Host button are real. When asked to "load projects" and the like, confirm
  whether the task is to build the missing service and its wiring or to extend the mock UI.
- Keep the MVVM split clean: no app logic in code-behind, no view construction in view models.
- Add UI dependencies via `PackageReference` in `ECS3DLauncher.csproj`; keep Debug-only tooling under the
  `Configuration == Debug` item group so it never ships. `ECS3DManagedTests.csproj` pins the same Avalonia and
  CommunityToolkit.Mvvm versions, so bump both together.
- Prefer extending existing tabs/resources over introducing parallel navigation or theming systems.
- Update this document when the launcher's structure or conventions meaningfully change — especially once
  a real backend is wired in.
