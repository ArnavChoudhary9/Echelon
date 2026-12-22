# Plan: Debug Console

*Status: **implemented on `pre-dev`** (2026-12-22), awaiting the user's test before it merges to `dev`.*

A Unity-style Console tab, docked beside the Content Browser. It shows every log line
from the engine, the renderer and the editor, and takes commands. It is built so the
AngelScript runtime (planned) can print into it, report errors with `file:line`, and
evaluate typed lines later, without changing the console itself.

## Decisions (agreed with the user)

| Topic | Decision |
| ----- | -------- |
| Scope | Logs **and** commands |
| Built-in commands | `help`, `clear`, `vsync [on\|off]`, `renderer`, `stats`, `log_level <lvl>` |
| Filters | Per-level toggles (Trace, Debug, Info, Warn, Error/Fatal) with counts, per-source toggles (auto-discovered logger names), text search |
| Extras | Collapse duplicates, right-click copy menu, unseen warn/error count in the tab title, timestamps toggle |
| Source location | Every `ECHELON_LOG_*` call records `file:line`, shown in a tooltip |
| Script input | **Fallback**: if the first word is a registered command, run it; otherwise hand the line to the fallback handler (the AngelScript evaluator, later) |
| Errors | Printed to the Console as errors (`Console::Print`). The console is focused when an action **the user started** fails (see "Focus policy") |
| History | Saved to `<config dir>/console_history`, last 100 entries |
| Placement | A tab in the same dock node as the Content Browser |
| CVars | Later (board card) |
| Renderer logs | Ray gets its own `RAY` logger this round, so it is a separate source |
| Automated tests | Later, on their own branch after this feature (board card). This round is checked with throwaway programs + GUI runs |
| Scripting language | **AngelScript** (later; board cards below) |

## Architecture

```
 any thread                      main thread
 ──────────                      ───────────
 ECHELON_LOG_*  ─┐
 app m_Logger   ─┼─► spdlog ─► LogBuffer sink ──(poll: ReadSince)──► ConsolePanel ─► list view
 future Script  ─┘    (+console, file sinks)       ▲                     │
 logger                                            │ Push("Console",…)   │ input line
                                                   └─────────────────────┤
                                                                         ▼
                                                   Console::Execute(line) ── command fn
                                                                         └─ else fallback (AngelScript later)
```

- **LogBuffer** (engine) is a thread-safe ring buffer and a spdlog sink. Any logger that
  adds its sink appears in the console as a new *source*. A future `Script` logger is
  one `AddSink` call.
- **Console** (engine) is a command registry. Engine, renderer, editor and (later)
  scripts register commands. It lives in the engine so shipped games can use it too,
  and it is **not** compiled out in Dist.
- **ConsolePanel** (editor) only reads from the buffer and calls `Execute`. It never
  publishes events from inside the sink, because the sink runs on whatever thread logged.

## Work package 0: contract (lead, on `pre-dev`, before any branch)

Commit these headers to `pre-dev` with stub bodies that compile and link, so every branch
codes against the same API.

`Echelon/Logger/LogBuffer.hpp`
```cpp
namespace Echelon {
    enum class LogLevel : uint8_t { Trace, Debug, Info, Warn, Error, Fatal };

    struct LogEntry {
        uint64_t    Seq = 0;          // monotonically increasing, never reused
        LogLevel    Level = LogLevel::Info;
        std::chrono::system_clock::time_point Time;
        std::string Source;           // logger name: "ECHELON", app name, later "Script"
        std::string Message;          // payload only, no pattern decoration
        std::string File;             // repo-relative, empty when unknown
        int         Line = 0;
    };

    class LogBuffer {
    public:
        static LogBuffer& Get();                  // defined in a .cpp: one instance across .so/.dll
        Ref<Sink> GetSink();                      // add to any Logger to route it here
        void Push(LogLevel, std::string source, std::string message,
                  std::string file = {}, int line = 0);   // direct injection (echo, scripts)
        uint64_t ReadSince(uint64_t afterSeq, std::vector<LogEntry>& out) const; // appends Seq > afterSeq; returns newest Seq
        uint64_t LatestSeq() const;
        void     SetCapacity(size_t);             // default 5000; oldest dropped first
    };
}
```

`Echelon/Console/Console.hpp`
```cpp
namespace Echelon::Console {
    using Args      = std::vector<std::string>;
    using CommandFn = std::function<void(const Args&)>;
    using Fallback  = std::function<bool(const std::string& line)>; // true = handled

    struct CommandInfo { std::string Name, Usage, Help; };
    enum class ExecResult { Ok, Empty, Unknown, Failed };

    void Register(const std::string& name, const std::string& usage,
                  const std::string& help, CommandFn fn);   // same name replaces + warns
    void Unregister(const std::string& name);
    ExecResult Execute(const std::string& line);            // main thread only
    void SetFallback(Fallback fn);                          // nullptr clears
    void Print(LogLevel level, const std::string& message); // reply as source "Console"; not a log line
    std::vector<CommandInfo> List();                        // sorted by name
    std::vector<std::string> Complete(std::string_view prefix);
    Args Tokenize(std::string_view line);                   // whitespace split, "quoted args", \" escapes
    void RegisterBuiltins();                                // help, log_level, vsync, renderer, stats
}
```

`EchelonEditor/EditorContext.hpp`: add `struct ShowConsoleEvent {};` and
`ImGuiID ContentBrowserDockId = 0;`.

**Acceptance:** `pre-dev` builds; nothing behaves differently.

## Work package 1: `feat/log-capture` (engine)

**Files:** `Logger/LogBuffer.{hpp,cpp}`, `Logger/Logger.{hpp,cpp}`, `Core/Log.hpp`,
`Application/Application.cpp` (one `AddSink` line), new `Ray/RayLog.hpp`, and the 41
`ECHELON_LOG_*` call sites in `Ray/` (`RayRenderer.cpp`, `Render/RenderPassGraph.cpp`,
`Material/RayMaterialCache.cpp`).

1. Implement `LogBuffer` as a `spdlog::sinks::base_sink<std::mutex>` plus a `std::deque`
   ring. Map spdlog levels to `LogLevel` (`critical` maps to `Fatal`).
2. Add `Logger::Log(spdlog::source_loc, LogLevel, fmt, args...)`. With **no** args it logs
   the string raw, so a message containing `{}` never throws. Make the existing
   `Trace/Info/...` wrappers forward to it.
3. Change `ECHELON_LOG_*` to pass `spdlog::source_loc{__FILE__, __LINE__, __func__}`.
   Trim `File` to a repo-relative path at compile time with `-fmacro-prefix-map` in
   premake (GCC/Clang only; Visual Studio builds keep the full path).
4. Attach `LogBuffer::Get().GetSink()` in `INIT_ECHELON_LOGGER()` (the core logger,
   also used by Ray) and in `Application`'s constructor (the app logger).
5. The Dist build must still compile. Macros stay no-ops, and `LogBuffer` still exists.
6. **RAY logger.**
   - `Ray/RayLog.hpp` holds `s_RayLogger` and `RAY_LOG_*` macros (same shape as
     `ECHELON_LOG_*`, with source location, no-ops in Dist).
   - The logger is created in `RayRenderer::Init` and **shares the core logger's sinks**
     (terminal, `ECHELON.log`, LogBuffer) via a new `Logger::AddSinksFrom(const Logger&)`.
     That avoids a second file sink truncating `ECHELON.log`. It also copies the core
     logger's level (`CopyLevelFrom`), so a renderer swap doesn't undo `log_level`.
   - It is reset in `Shutdown()`. Before `Init`, the macros fall back to the core logger.
   - Change Ray's 41 call sites to `RAY_LOG_*`. Engine code that Ray calls keeps `ECHELON`.

**Acceptance (throwaway program in the scratchpad, linked to `libEchelon.so`):**
- [ ] Lines from 2 threads × 10k logs all arrive, and `Seq` is strictly increasing
- [ ] Capacity 100: only the newest 100 remain, and `ReadSince(0)` returns those
- [ ] Every level maps correctly, including `Fatal`
- [ ] A macro call records `File` (repo-relative) and the correct `Line`
- [ ] `ECHELON_LOG_INFO("{not a format}")` doesn't throw
- [ ] Terminal and `.log` output look exactly as before
- [ ] The editor runs; the `Debug` and `Dist` configurations build
- [ ] Editor log shows Ray lines tagged `[RAY]` in the terminal and `ECHELON.log`; renderer hot-swap/shutdown doesn't crash

## Work package 2: `feat/console-commands` (engine)

**Files:** `Console/Console.cpp`, `Console/BuiltinCommands.cpp`,
`Application/Application.cpp` (calls `Console::RegisterBuiltins()` once the renderer exists).

1. Registry: a function-local static map (one instance across `.so` files). Command
   exceptions are caught, printed to the console as an error, and return `Failed`.
   A plugin must unregister its commands and clear its fallback before it is unloaded.
2. Tokenizer: whitespace, `"double quotes"`, `\"` escapes, unterminated quote = rest of line.
3. `Execute`: empty → `Empty`; known command → run; else fallback (if set and it returns
   true → `Ok`); else `Unknown`.
4. `Complete(prefix)`: sorted command names starting with `prefix`.
5. Built-in commands. They reply through `Console::Print`, not the log macros, so
   `log_level` never hides a reply and replies work in Dist. Replies don't reach the
   terminal or the log files.

   | Command | What it does |
   | ------- | ------------ |
   | `help [cmd]` | Lists commands, or one command's usage and help |
   | `log_level [trace\|debug\|info\|warn\|error\|off]` | Shows the level, or sets it with `spdlog::set_level`. Its help explains that this changes what is **recorded**, unlike the panel's level filter, which only changes what is shown |
   | `vsync [on\|off]` | Shows or sets VSync on the active renderer |
   | `renderer` | Prints `GetInfo()` |
   | `stats` | Prints the draw calls (`GetStats()`) and the last frame time |

   The panel registers `clear` itself, because it is panel state.

**Acceptance (assert-based throwaway program):**
- [ ] Register + Execute passes the arguments through; replacing an existing name warns
- [ ] `Tokenize(R"(open "My Project" -x)")` gives `{open, My Project, -x}`, plus escapes and an unterminated quote
- [ ] An unknown command with no fallback returns `Unknown`; with a fallback that handles it, `Ok`; with a fallback that declines, `Unknown`
- [ ] A throwing command returns `Failed` and the program doesn't crash
- [ ] `Complete("v")` gives `{vsync}`; `Complete("")` lists everything, sorted
- [ ] In the editor (after merge): `vsync off` works and `log_level warn` hides Info output in the terminal

## Work package 3: `feat/console-panel` (editor)

Can start alongside packages 1 and 2, against the contract stubs. Full testing needs both
merged. Only this branch and package 4 touch `EditorLayer.hpp`.

**Files:** `Panels/ConsolePanel.hpp`, `ConsoleHistory.hpp`, `EditorLayer.hpp`,
`Panels/ContentBrowserPanel.hpp` (one line: record the dock id).

1. **Data.** The panel keeps its own copy of entries (same cap) and the last `Seq` it
   read. Each frame it calls `ReadSince`. **Clear** drops only the panel's copy.
2. **Filtering.** A cached list of the indices that pass the filters, rebuilt only when
   entries arrive or a filter changes. Drawn with `ImGuiListClipper`. Text is drawn
   with `TextUnformatted`, because messages contain `%` and `{}`.
3. **Toolbar.**
   - Buttons: Clear, Collapse, Timestamps, Auto-scroll.
   - Level toggles with counts: `Trace 3`, `Debug 12`, `Info 40`, `Warn 2`, `Error 1`.
   - A Sources popup with a checkbox per source seen.
   - A search box (`ImGuiTextFilter`).
4. **Rows.** Coloured by level, with a `×N` badge when collapsed. Hover shows time, source
   and `file:line`. Right-click offers Copy line, Copy all visible, Only this source, and
   Hide this source.
5. **Collapse is global, like Unity** (except source `Console`). Identical `(level, source, message)` entries merge
   into the first occurrence, with a count.
6. **Tab title** `Console  W2 E1###Console`. Use ASCII only, because OpenSans has no ⚠/✕.
   The fixed `###Console` ID keeps its dock slot. Counts reset when the tab becomes visible.
7. **Input line.**
   - Enter runs the line, echoes it with `Push(Info, "Console", "> " + line)` and keeps focus.
     It also makes the `Console` source visible again if it was hidden.
   - ↑/↓ walk through history.
   - Tab completes a single match, or prints the candidates when there are several.
   - `Unknown` prints `Unknown command 'x'. Type help.` as a Warn from source `Console`.
8. **History** (`ConsoleHistory.hpp`, same pattern as `RecentProjects`). It is stored at
   `OS::GetUserConfigDir()/console_history`, one command per line, last 100, skipping
   consecutive duplicates, and saved after every command.
9. **Docking.**
   - The Content Browser stores `ImGui::GetWindowDockID()` in `EditorContext`.
   - The Console is pushed *after* it and calls
     `SetNextWindowDockID(ctx->ContentBrowserDockId, ImGuiCond_FirstUseEver)`.
   - This also works with an existing `imgui.ini`, because the seed file never overwrites.
10. **Events.** The panel subscribes to `ShowConsoleEvent`, which opens the panel and runs
    `SetNextWindowFocus()` on the next frame.
11. **View menu:** add a "Console" entry.
12. **Shortcuts.** Ctrl+S, Ctrl+O and Ctrl+Shift+N are ignored in `EditorLayer::OnEvent`
    only while one of the Console's own text fields (command input, search box) is active.
    The panel writes `EditorContext::ConsoleInputActive` each frame (false when it is closed
    or its tab is hidden). Not gated on `io.WantTextInput`: Ctrl+S would then silently stop
    saving while any other text field is active, such as an entity's name in the Inspector.
    P and backtick are already gated on viewport focus.

**Acceptance (GUI, screenshots + xsend):**
- [ ] With an **existing** `imgui.ini` (the user's) and with a fresh seed: Console is a tab beside Content Browser
- [ ] Startup log lines are visible, including lines logged before the panel existed
- [ ] Each level toggle and each source toggle hides and shows the right rows; the counts are right
- [ ] Search filters; Collapse merges repeated lines with `×N`; Timestamps toggles
- [ ] The hover tooltip shows `file:line`; the right-click copies land in the clipboard
- [ ] `help`, `vsync off`, `renderer`, `stats`, `clear` work; an unknown command shows the warning
- [ ] ↑/↓ history survives an editor restart; Tab completion works
- [ ] Typing `o` or `s` with Ctrl in the input line doesn't open the project picker or save
- [ ] The tab title counts unseen warnings and errors and resets when viewed
- [ ] 5000+ lines scroll smoothly (no per-frame rebuild)

## Work package 4: `feat/console-errors` (editor, after 3)

**Files:** `ProjectManager.hpp`, `EditorLayer.hpp` (only if needed); delete `MessageModal.hpp`.

**Focus policy:** focus the console only when **an action the user started** fails, such
as Open Project…, Browse… or Create. Background errors, for example a shader that keeps
failing to hot-reload, only bump the tab's error count, so they never steal focus.

1. Open Project… failures (picker error, not a `.ehproj`): `Console::Print(LogLevel::Error, …)` +
   `PublishEvent(ShowConsoleEvent{})`.
2. Failures **inside** the New Project modal (Browse or Create): a console behind a modal
   is invisible, so show a red inline error line in the dialog **and** print it to the console. The
   console isn't focused while the modal is open.
3. Delete `MessageModal.hpp` and the `m_MessageDrawn` workaround. Update the board card.

**Acceptance (GUI, with a bogus `DBUS_SESSION_BUS_ADDRESS`):**
- [ ] Open Project… → the Console comes forward with the red error line
- [ ] New Project → Browse… → an inline error in the dialog; the dialog stays open; the line is also in the console
- [ ] Nothing references `MessageModal`; the build has 0 warnings in the changed files

## Work package 5: `docs/console` (any time after 0)

- Guide: a new `editor/console.md` (filters, commands, history, file:line), linked from
  `SUMMARY.md`; update the project-manager error text in `troubleshooting.md` and `projects.md`.
- Internal: a "Debug console" section in `notes/editor.md` (polling, not events; why
  Console is engine-level; Dist behaviour; focus policy).
- Board: move the card; add the `EchelonTests` card; replace "Scripting layer (Lua or Python)" with **AngelScript**;
  add the cards below; mark this plan as done.

## Later (board cards, not in this round)

- **AngelScript runtime**: embed the engine, script components, hot reload, Play Mode systems.
- **Script output into the console**: a `Script` logger with the `LogBuffer` sink;
  `print()`/`log()` bindings; errors carry the script's `file:line` from the AS context.
- **Script REPL**: `Console::SetFallback` runs typed lines through the AngelScript evaluator.
- **Scripts register commands**: bind `Console::Register` for scripts.
- **Jump to source**: double-click an entry with a `File` to open it in an external editor (`$EDITOR`/VS Code).
- **CVars**: a typed registry (`r.vsync 0`) readable from code and scripts, saved per project.
- **Automated tests**: an `EchelonTests` premake project (doctest, one vendored header) on its own branch after this feature. Start by turning the throwaway checks from packages 1 and 2 into permanent tests.

## Parallel schedule

| Wave | Branches | Merge gate |
| ---- | -------- | ---------- |
| 0 | contract commit on `pre-dev` | `pre-dev` builds |
| 1 | `feat/log-capture`, `feat/console-commands`, `feat/console-panel`, `docs/console` in parallel worktrees | Tester passes the branch's acceptance list |
| 2 | merge 1 and 2 into `pre-dev`, then merge `pre-dev` into `feat/console-panel` for its full GUI checks | Tester passes package 3's list |
| 3 | `feat/console-errors` | Tester passes package 4's list |
| 4 | full build and regression run on `pre-dev`, graphify update | 0 errors |
| 5 | the user tests `pre-dev` and merges it to `dev` | the user's approval |

**Loop for each branch:** an implementer agent writes the code and leaves it uncommitted →
a separate tester agent reviews the diff, builds, and runs the acceptance list → failures go
back to the implementer → once the tester passes it, the work is committed and merged into
`pre-dev`. The orchestrator only stops for decisions that need the user.
