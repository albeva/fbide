# Compiler {#compiler}

The compiler subsystem owns FBIde's relationship with `fbc`: probing
the binary, building command lines, spawning the process, parsing
errors, and feeding the result back into the editor as clickable
output. It is asynchronous end-to-end — the UI never blocks on
`fbc`, and work with the files of a project is done on a
[background thread](#background-thread).

## Players

| Type                | Lifetime              | Job                                                                |
|---------------------|-----------------------|--------------------------------------------------------------------|
| `CompilerManager`   | Stable, owned by `Context`. | Public surface (compile / run / quickRun / kill / log / probe). |
| `BuildTask`         | One-shot, owned by `CompilerManager::m_task`. | Per-operation state: source, log, exit handling. |
| `CompileCommand`    | Stack-local helper.   | Substitutes `<$fbc>`, `<$file>` etc. into the config template.     |
| `RunCommand`        | Stack-local helper.   | Substitutes `<$exe>`, `<$param>` for the run step.                 |
| `BuildView`         | Stable, owned by `CompilerManager`. | Where all of them show what they do: the window, or the console. |
| `ProjectCommand`    | Owned by `App`, for a command. | `fbide build`, `run` and `clean`, see [Command line](#command-line). |
| `AsyncProcess`      | Self-deleting (wxProcess). | wraps `wxExecute`; redirects stdout/stderr; one-shot callback. |

Of these, only `CompilerManager` and its `BuildView` are kept long-term. Everything else is
owned by the in-flight task.

## Single in-flight invariant

`CompilerManager::m_task` is a `unique_ptr<BuildTask>`. Replacing it
deletes the previous task, which cascades through `BuildTask::kill` to
abort any process the task spawned. The compile / run handlers always
call `m_task = std::make_unique<BuildTask>(...)` to enforce this — you
cannot have two builds racing.

## Compile flow

```
compile() / compileAndRun() / quickRun()
        │
        ▼
getActiveProject() — an open project is always what gets built, see
        │            docs/plans/project-build.md; else the active document,
        │            reject if missing or wrong type
        │
        ▼
ensureSaved() — autosave or prompt; returns false on cancel
        │
        ▼
m_task = make_unique<BuildTask>(...)
        │
        ▼
BuildTask::compile(sourceFile)
        │   CompileCommand::build → "<$fbc> -lang ... <$file>"
        ▼
AsyncProcess::exec(cmd, workdir, /*redirect=*/true, onCompileFinished)
        │
        ▼  (later, on UI thread when fbc exits)
BuildTask::onCompileFinished
        │  populate compiler log, parse errors → console rows
        │  if errors and not compileAndRun:  setStatus, return
        │  if compileAndRun and ok:           BuildTask::run(...)
```

`AsyncProcess` always invokes its callback exactly once — either with
`launched=true` and an exit code, or with `launched=false` if
`wxExecute` failed to start the process. The handler distinguishes
"compiler crashed" from "compiler ran and reported errors".

## QuickRun temp file

`BuildTask::TEMPNAME = "FBIDETEMP.BAS"` is the canonical name for
quickrun's temp source file. The flow:

1. Save the active editor's contents to `<workDir>/FBIDETEMP.BAS`.
2. Compile the temp file as if it were a normal source.
3. Run the resulting executable.
4. Clean up both the temp source and its compiled output via
   `cleanupTempFiles()` once the run process terminates.

If the user is editing an untitled buffer, quickrun is the only path
that produces a runnable binary without first prompting Save As.

## Command templates

Compile and run command lines are templates with meta-tags:

| Tag        | Substitution                                                |
|------------|-------------------------------------------------------------|
| `<$fbc>`   | Resolved compiler binary path.                              |
| `<$file>`  | Source file to compile.                                     |
| `<$exe>`   | Compiled executable to run (run step only).                 |
| `<$param>` | Runtime parameters (from the Parameters dialog).            |

`CompileCommand::build` and `RunCommand::build` perform the
substitutions; the templates themselves live in
`config_<plat>.ini` under `compiler.compile` and `compiler.run`.

## Working directory rule

The working directory is *always* the directory of the source file
being compiled or run. There is no per-build override and no fallback
to the IDE directory — the old `ActivePath` config option from
fbide-old was removed because it was a footgun (relative include
resolution behaved differently than the source file's neighbours).

## Error parsing & navigation

`BuildTask::showErrors` walks the compiler output, recognises
`<file>(<line>) error:` patterns, and emits clickable rows into the
Output Console (`UIManager`'s output pane). Activating a row calls
`CompilerManager::goToError(line, fileName)`, which opens the file
(if not already open) and navigates the editor to the offending line.

## Compiler probe

| Member                         | Job                                                              |
|--------------------------------|------------------------------------------------------------------|
| `resolveCompilerBinary()`      | Resolve `compiler.path` against `appDir`; verify file exists.    |
| `getFbcVersion()`              | Run `fbc --version`, cache the line. Empty on failure.           |
| `resetFbcVersion()`            | Drop the cache (call from settings dialog when path edited).     |
| `checkCompilerOnStartup()`     | Once-on-launch probe. Surfaces the silenced "missing compiler" prompt. |
| `promptMissingCompiler()`      | Build-time prompt — never silenced, the user just asked for it.  |

The startup prompt uses `wxRichMessageDialog` with a "Don't show
again" checkbox; the checkbox flips
`alerts.ignore.missingCompilerBinary`. The build-time prompt
deliberately omits the checkbox — if the user just clicked Compile
and the binary is missing, suppressing the alert would be hostile.

Both prompts route to "Yes" → `SettingsDialog::create(Page::Compiler)`
so the user lands directly on the Compiler tab.

## Compiler log

`CompilerLog` is a tab of the output pane, next to the messages in
`OutputConsole`. `UIManager::showCompilerLog` brings it to the front.
It is a read-only `wxStyledTextCtrl`, to which `add` appends lines in
one of its styles (`Title`, `Detail`, `Error`, ...), and `addOutput`
what a compiler wrote. Appending is cheap, so it happens at once.

`BuildReport` decides what is in it: `start` clears it and writes the
title, `logStep` adds a call of the compiler, and `logEnd` the file that
was made, the versions of FBIde, fbc and the system, and the summary.
`CommandRunner` adds the output of a command as it comes, and
`BuildTask::run` the program that runs, with its exit code.

## Command line {#command-line}

`fbide build|run|clean <project>` runs the same code without a main frame. `App` creates a `ProjectCommand`,
which gives `CompilerManager` a `ConsoleBuildView` in place of the `WindowBuildView`, loads the project, and starts the
build from the event loop. When nothing runs any more, it ends FBIde with the exit code.

So nothing here may use the main frame, the log or the status bar directly: go through
`CompilerManager::getView`. What asks the user something has to check `BuildView::isInteractive` first, and
fail with a message when that is false.

## Background thread

`CompilerManager` owns a `BackgroundWorker` for all work with files in
a project build: planning, checking what each compiler has made, the
build record, copying libraries, and Clean. It gets copies of what it
needs, never a `Project`. Its results come back through the event loop,
so everything else here stays on the UI thread. `wxExecute` has to be
called there, so starting compilers does too, for at most 20 ms at a
time. `shutDown` ends the processes first, then waits for the worker.

## Recipe: add a new compile-time toggle

1. Add the config key under `compiler.*` in `config_<plat>.ini`.
2. Add a UI control on the Compiler settings tab and wire its
   apply() back into `ConfigManager`.
3. Extend the compile template with the new meta-tag if it influences
   the command line, and expand it in `CompileCommand::build`.
4. If the toggle changes the compiler binary or its capabilities,
   call `resetFbcVersion()` on apply so the next probe re-reads.

## Cross-links

- @ref commands — Compile / Run / QuickRun / Kill / Parameters menu
  entries and the `UIState` flips that mask them.
- @ref documents — `ensureSaved` interacts with the document save
  flow.
- @ref settings — Compiler tab + the config template strings live
  there.
- @ref ui — Output Console and status-bar text are written by the
  compile pipeline.
