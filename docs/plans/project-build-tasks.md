# Project Build — Work Packages

Design: [project-build.md](./project-build.md). File layout:
[project-file-format.md](./project-file-format.md).

Packages run one after another, as they touch the same files. Whoever finishes one updates
its state and adds what the next one needs to know under [Notes](#notes).

| Package | Content | State |
|---|---|---|
| [1A](#1a-settings-storage-and-modules) | Settings, storage, modules | done |
| [1B](#1b-compiler-output) | Compiler output parser | done |
| [1C](#1c-build-and-run-a-project) | Build and run a project | done |
| [2A](#2a-layers-profile-and-intellisense) | Layers, profile, IntelliSense | done |
| [2B](#2b-settings-dialog) | Settings dialog | done |
| [3A](#3a-build-plan) | Build plan and record | done |
| [3B](#3b-build-runner) | Build runner, progress, new commands | done |
| [3C](#3c-targets) | Targets instead of platforms and profiles | done |
| [4](#4-commands-and-resources) | Commands and resources | done |
| [5A](#5a-build-dependencies) | Build dependencies | done |
| [5B](#5b-dependencies-in-the-tree) | Dependencies in the tree | done |

The packages before 3C name layers, platforms and profiles. 3C has replaced these by targets, and the
notes describe the code as it is now.

## Rules

**Scope**

- Do the package, nothing from a later one. No refactoring that it doesn't need.
- KISS before SOLID. No interface with one implementation, no factory, no option that
  nobody asked for, no "manager" for two functions. Prefer changing an existing class to
  adding one. If a plain struct and a function do it, use them.
- If the design is wrong or unclear in a point that matters, stop and report instead of
  building something else. For small gaps choose the simplest behaviour and note it.

**Code**

- C++23, but it must also compile with GCC 13 and `-Werror`: no `std::ranges::contains` or
  `starts_with`, no `std::print`.
- `std::unique_ptr` for what we own, `Unowned` / `make_unowned` for what wxWidgets owns. No
  raw `new` or `delete`.
- Platform-neutral. The strings that users see go into `resources/ide/locales/en.ini` first.
  A text that another language lacks shows as blank, so all of them need it before a release.
  `resources/scripts/check_locales.py` lists what is missing.
- Match the style, naming and comment density of the code around. Comments say why, not
  what.
- Paths as `std::filesystem::path`, converted with `utils/PathConversions.hpp`. Compare them
  with the existing helpers, as file names ignore case on some systems.
- No synchronous `wxExecute`. See *Points to watch* in the design.

**Tests**

- Each rule in the design that the package implements has a unit test. Tests that need a
  window go into `tests/ui`.
- All existing tests pass. New files are added to `CMakeLists.txt` by hand.

**Docs**

- Update this file, and the design or the format specification when behaviour differs from
  what they say. Short sentences, facts, no history: these documents are read by people and
  AI agents who don't know what was discussed.

**Git:** don't commit, stash, reset or switch branches.

## Phase 1: build a project

### 1A Settings, storage and modules

No UI and no compiling, only data and rules.

- `BuildSettings`: all values of the *Build settings* table in the design, for the three
  kinds of layers. Read and written by `ProjectFile`, including `[dependencies]` and
  `build=no` for files and folders. Unset values aren't written.
- `Project` holds the settings, reports changes like any other change to the project, and
  forgets the main file when that is removed.
- `ProjectOptions`: `options.ini` with the slug of the compiler configuration, the profile
  and the run parameters. Written only when changed.
- New projects store their session in `.fbide/<name>/session.ini`, and `.fbide/.gitignore`
  with `*` is created when the folder is.
- Which files are modules, and which one is the main file, as the design says. The scan for
  `#include` uses the lexer that exists, reads files that aren't open from disk, and
  remembers results while a file doesn't change.
- `project-file-format.md` describes all of it.

*Accepted when* a file with every key survives load and save unchanged, an old file without
`[build]` too, and the rules for modules are tested with included, excluded, missing and
upper-case files.

### 1B Compiler output

- `FbcOutput`: turns a line into file, line, severity, number and text, and the output of
  `-showincludes` into a list of files. Paths are resolved against a given directory.
- `BuildTask` uses it instead of its own parser. Only errors are jumped to.
- The output list shows whether a line is an error or a warning.

*Accepted when* tests cover the messages listed under Notes, and single files build as
before.

### 1C Build and run a project

- Compile, Compile and Run, Run work for the open project with *build in one call*, also
  when no file is open. (Later: whichever file is active, also a standalone one.)
- Save all changed files of the project first, with one question.
- Output name, folder and type are used. The toolbar's configuration dropdown works for a
  project and is stored in `options.ini`.
- Tree: main file in bold, **Set as Main File**, **Exclude from Build**, files that aren't
  compiled in grey.
- Clear messages for: no main file, no modules, a second file named like the main file, a
  name that `fbc` can't open.

*Accepted when* a project with several modules in folders, one of them included by another,
builds and runs with a real compiler, and a click on an error opens the right file.

## Phase 2: settings

### 2A Layers, profile and IntelliSense

- Function that combines the layers for a platform and a profile, replaces the tags, and
  makes the arguments for `fbc`. Flags that FBIde sets itself are refused with a reason.
- The platform comes from the compiler, asked asynchronously and remembered per compiler and
  flags.
- Profile dropdown in the toolbar.
- `#include` lookup and `#ifdef` branches follow the project.

*Accepted when* the same project gives the right command line for Debug and Release on two
platforms in unit tests, and builds with a define, an include folder and a library.

### 2B Settings dialog

As drawn in the design: *General* and *Build* with the tabs Compiler, Folders, Linker and
Output. *Commands* and *Dependencies* come with their phases.

*Accepted when* every setting can be edited, Cancel changes nothing, unknown flags survive,
and the dialog looks like the existing Settings dialog in light and dark.

## Phase 3: build engine

### 3A Build plan

`BuildRecord` and `BuildPlan` with all rules under *Incremental and parallel build*. No
processes, no UI.

*Accepted when* each rule has a test, including: touched but equal file, changed `.bi` two
levels down, deleted include, changed flags, changed compiler, missing object, interrupted
build.

### 3B Build runner

- `BuildRunner` runs the plan with several processes. Progress, messages per module and log
  as described under *Feedback*. Stop ends everything.
- Rebuild, Clean and Compile File in menu, shortcuts and layout.
- No synchronous question for the version of `fbc` at the start of a build.
- Setting for the number of processes, next to the other compiler settings of FBIde.
- Checkbox *Build in one call* on the page General of Project Settings.

*Accepted when* a change to a `.bi` compiles exactly the modules that include it, a second
build starts no compiler, all errors of several broken modules are shown, and Stop during a
large build leaves a state from which the next build is correct.

### 3C Targets

Replaces the fixed platforms and profiles of 2A and 2B, before anything else builds on them.

- `BuildSettings` has a list of targets, each with all of its settings. Tags, storage in `.fbp` and
  `options.ini`, build folder and compiler configuration per target as in the design. No reading of
  the old sections, as no released version has written them.
- Page *Build*: list with its buttons, and the settings of the selected target.
- One dropdown in the toolbar, and the same in the status bar.
- A new project gets Debug and Release.

*Accepted when* targets can be added, copied, renamed, removed and sorted; each shows exactly what it is
built with; and nothing is left in the code of platforms as layers or of profiles.

## Phase 4: commands and resources

### 4 Commands and resources

Commands before and after the build with their variables, their output as it comes, and
the *Commands* tab. `.rc` files.

*Accepted when* a command that writes the same file again causes no compile, a failing one
stops the build.

## Phase 5: dependencies

### 5A Build dependencies

`[dependencies]`, build order with loops reported, public folders and defines, linking,
copying of dynamic libraries, *Dependencies* page in the settings.

*Accepted when* an executable that uses a static library, which uses another one, builds
from clean and rebuilds only what changed; the same with a dynamic library.

### 5B Dependencies in the tree

Projects that the open one depends on are shown below it and can be edited there.

*Accepted when* files of both projects can be open, saved and built, each with the settings
of its own project, and the session restores them.

## Notes

### From 1A: settings, storage and modules

All in `src/lib/workspace/`.

| What | Where |
|---|---|
| Values of `[build]`, `[targets]` and `[dependencies]` | `BuildSettings.hpp` |
| The targets, in the order of the list; never empty | `BuildSettings::targets`; `getTarget(id)` is the first one when there is none with that id |
| The chosen target | `Project::getTarget` |
| Read and change settings | `Project::getBuildSettings`, `setBuildSettings` (assigns a whole copy) |
| Main file to build with | `Project::getMainFile(modules)`; null means ask the user, or a static library |
| Main file the user chose, for the dialog | `Project::getChosenMainFile`, `setMainFile` |
| Files to compile, in tree order | `Project::getModules` |
| Exclude from Build | `Project::isExcluded` (looks at the folders too), `setExcluded`, `Node::excluded` (own value) |
| Chosen target, compiler configuration of each target, run parameters | `Project::getOptions`, `setOptions` (`ProjectOptions.hpp`) |
| Folder for `build/` | `Project::getStateFolder`; create it with `createStateFolder` (`ProjectOptions.hpp`) |
| Lists as text | `CompileCommand::tokenizeTemplate`, `joinTokens` |

- Changes to settings, main file and exclusion save the `.fbp` and call the listener
  (`Project::onChange`), which refreshes the tree. `setOptions` writes `options.ini` and
  doesn't call it. The caller has to update the toolbar.
- The main file is in `Project`, not in `BuildSettings`: it is a pointer to a node that is
  cleared when the node goes. A dialog that changes both saves twice.
- `getMainFile` takes what `getModules` returned, and is always one of these.
- `getModules` reads files from disk, not from open editors: the tree is redrawn when a
  file is saved, not while typing, and a build saves first.
- Cost with 2000 files of 20 KB in a release build: 55 ms per call when nothing changed (it
  asks for the time stamp of each file), 0.3 s for the first call, and 5 s when the files
  are new to the system, probably as the virus scanner checks them. Call it once per
  redraw and keep the result.
- The result of `getModules` is kept until the project or the includes of a file change. A
  file *outside* the project that appears on disk and hides a member is noticed only then.
- Files are searched for `#include` when they are `.bas` or their document type is
  FreeBASIC, which depends on the file patterns in FBIde's settings (`.bas`, `.bi`, `.inc`).

### Finding included files

fbc 1.10.1 looks in the folder of the including file, then in the folder it runs in, then
in the `-i` folders. Tested on Windows.

### Messages of fbc 1.10.1

```
src\err.bas(2) error 42: Variable not declared, foo in 'a = foo(1)'
src\warn.bas(3) warning 4(2): Suspicious pointer assignment
C:\d (x86)\e.bas(1) error 42: Variable not declared, x in 'x = nope(1)'
src\util.bas() error 26: File access error, newdir/util.c
C:\fb\bin\win64\ld.exe: obj/undef.o:fake:(.text+0x9): undefined reference to `NOPE'
```

All on standard output, linker messages on standard error. `-showincludes` prints the
source without indent, and then one line per file: ` |  ` for each level, in parentheses when
it was skipped by `#include once`, and followed by ` (not found in include dirs)` when it is
missing:

```
src/multi.bas
 |  inc\util.bi
 |   |  inc\deep.bi
 |  (inc\util.bi)
 |  nope.bi (not found in include dirs)
```

### From 1B: compiler output

| What | Where |
|---|---|
| One line of output: `file`, `line` (-1: none), `severity` (`None`, `Warning`, `Error`), `number`, `text` | `parseFbcLine(line, directory)` returns `FbcMessage` (`compiler/FbcOutput.hpp`) |
| Output of `-showincludes`: `files` and `other` | `parseFbcIncludes(output, directory, source)` returns `FbcIncludes` |
| Add a row to the output list | `OutputConsole::addItem(const FbcMessage&)`; plain text is `{ .text = ... }` |

- `directory` is the one `fbc` was started in. Neither function accesses the disk.
- With severity `None` there is no file, and `text` is the whole line.
- `files` are absolute and normalised, each once, without `source` and without files that
  were not found. `other` has the remaining lines in order, to be read with `parseFbcLine`.
- A message about an included file is printed between the lines of the tree.
- `parseFbcIncludes` is for a call with one source. Its files go to
  `finishCompile`.

### From 1C: build and run a project

| What | Where |
|---|---|
| Start a build: which project or file, saving, questions, checks | `CompilerManager::build`, `buildProject`, `findSources` |
| Command, folder and output of one `fbc` call | `CompileJob::forProject`, `forFile` (`compiler/BuildTask.hpp`) |
| Arguments in place of `<$file>`, with quotes | `CompileCommand::makeProject` |
| What the commands can do | `Project::getCapabilities`; `UIManager::syncBuildCommands` shows it |
| What the dropdown in the toolbar and the status bar show and change | `CompilerManager::configurationProject`, `getChoices`, `choose` |
| Look of the tree | `ProjectTreeView::readFileStates`, `colourFor`, `updateItem` |

For all packages:

- `WorkspaceManager::getActiveProject` is the open project when no document is active. A
  null document in the functions of `ProjectBase` and in `BuildTask` means the project as a
  whole.
- `getCapabilities` is called all the time, so it must not call `getModules`. That there is
  nothing to compile is found when the build starts.
- While a message box is shown, another FBIde can have a file opened here that replaces the
  project (`InstanceHandler` refuses that only for a modal `wxDialog`). Use nothing of the
  project after a question before `CompilerManager::isOpen` says it is still there.
- `BuildTask::getProject` compares the id too, as a new project can get the same address.
- `AsyncProcess::exec` has the output of a process only at its end, stdout before stderr. Each
  running process looks at its pipes every 10 ms, on the UI thread.
- The tree looks at the files once after several were saved: not at once, but as soon as the
  event loop runs again (`ProjectTreeView::onFileSaved`).

`-dll` also makes the import library `lib<name>.dll.a` next to the `.dll`. It is
`LinkStep::importLibrary`.

### From 2A: settings of the target and IntelliSense

| What | Where |
|---|---|
| Replace the tags in the settings of a target | `resolveSettings` (`BuildSettings.hpp`) |
| The settings of the project for its chosen target, with what it gets from the libraries it uses | `Project::getTargetSettings(system)` |
| Arguments for `fbc` from that | `makeArguments`. Without `-lib`, `-dll` and `-x`, which `CompileJob::forProject` adds |
| Refused flags | `findRefusedFlag`; `describeRefusedFlag` gives the text to show (`BuildFlags.hpp`) |
| The system that the compiler builds for | `FbcSystem`. `CompilerManager::getSystem(configuration)` answers at once, `findSystem` returns null when it isn't known, `askSystem` asks the compiler |
| Paths of the output and folder to run in | `Project::getOutputPath(system)`, `getRunDirectory(system)` |
| What a build depends on besides the files | `Project::getBuildInputs`; `getArtefact` is empty when it differs from the last build |
| Include folders and defines of a document | `DocumentManager::compilerInputs` |
| A compiler for tests | `compile` in `tests/ui/uimain.cpp`: `ui-tests` plays `fbc` and writes its arguments to the output. Comments in a source make it fail, warn or wait, see `compileModule`. `ProjectBuildTests::useFakeCompiler` turns it on |

For all packages:

- After `Project::setOptions`, and after `setBuildSettings` when targets were changed, call
  `CompilerManager::refreshConfigurationCombo`. It updates the dropdown, the status bar and
  IntelliSense.
- A string constant needs its quotes in the define: `TITLE="My app"`, without any around it.
  Include and library folders must not have quotes around them.
- Only the dialog checks that `TargetSettings::name` can be a file name (`isValidOutputName`), and
  the name of a target too (`isValidFileName`). A `.fbp` edited by hand can have anything there.
- `CompilerManager::waitForSystem` delays a build until the system is known. The UI is in the
  state `Compiling` meanwhile, and `m_task` is null or an old one.

### From 2B: settings dialog

| What | Where |
|---|---|
| The dialog, with copies of the settings and options that its pages edit | `ProjectSettingsDialog` (`workspace/settings/`) |
| Page General | `ProjectGeneralPage` |
| Page Build: list of targets, tabs | `ProjectBuildPage` |
| Page Dependencies | `ProjectDependenciesPage` |
| Table of the flags with a checkbox; functions that read, combine and change flags | `BuildFlags.hpp` |
| Functions for lists, folders and names, without UI | `SettingsText.hpp` |
| Button with an icon, as below the lists here and on the Compiler page | `Panel::iconButton` |
| Main file that is used without a choice | `Project::findMainFile` |
| Tests that use the dialog like a user | `tests/ui/ProjectSettingsTests.cpp`. Fields are found by their window name, which is the locale key |

For all packages:

- A new flag with a checkbox is one line in `kKnownFlags` and a text in
  `[project/settings/flags]`.
- The project gets settings and options once, on OK.
- Page *Build* writes each change into the copies at once, so there is nothing to store when the
  user goes to another target. `select` shows all values of one.
- A page is a `Panel` that gets the project and `m_settings`, added in
  `ProjectSettingsDialog::create`, with its `validate` and `apply` called in `applyChanges`.

### From 3A: build plan and record

All in `src/lib/compiler/`, without processes and UI.

| What | Where |
|---|---|
| What to compile and link, with commands and reasons | `describeBuild`, then `planBuild` returns `BuildPlan` (`BuildPlan.hpp`) |
| Write down a finished step | `finishCompile`, `finishLink` |
| What the last build made | `BuildRecord::load`, `save` (`BuildRecord.hpp`) |
| Folder for it, and the lock | `Project::getBuildFolder`, `lockBuildFolder` |
| Text of a reason | `BuildReason::key` in the locale section `[project/build/reasons]`, with `{file}` |
| Arguments that both ways to build share | `makeOutputArguments` (`BuildTask.hpp`), `makePathArgument` (`DocumentPath.hpp`) |
| Tests with a real compiler | `BuildPlanFbcTests`, with its path in `FBIDE_TEST_FBC` |

- `planBuild` and the two `finish` functions change the record, so only the background thread calls them, with
  the same plan and record for the whole build. `planBuild` also writes to the build folder.
- The project may be closed or changed while the steps run: they need only the plan and the record.
- A `finishCompile` takes 4 ms with 80 to 140 included files. The first one of a build, which hashes
  them all, takes 11 ms in a release build: `fbc` has just read the files, so they are in the cache of
  the system. Only a debug build is slow at it.
- After a build in one call the record of an earlier build in steps still fits its objects, but not
  the output. So going back links again.
- A file among the arguments of the link, such as `../engine/lib/libengine.a`, is watched by itself. So a
  project has to be built before `planBuild` is called for one that uses it.
- Each project has its own build folder, lock and record. The folder has the id of the chosen target.

### From 3B: build runner

All in `src/lib/compiler/`.

| What | Where |
|---|---|
| Order of a build: save, checks, main file, locks, commands that Windows can't run, Clean for Rebuild | `CompilerManager::buildProject` |
| Then for each project: command *before* | `CompilerManager::buildNext` |
| The rest: modules, output folder, then one call or steps | `CompilerManager::continueBuild`, `prepareOutput`, `buildInOneCall`, `buildInSteps` |
| Whether the project is still open and the same, after each part that takes a while | `CompilerManager::canGoOn` |
| Plan and run the steps | `BuildRunner`. `next` starts what can be started, `onProcessEnd` gets each result, `checkCompile` and `checkLink` look at it in the background, `onChecked` shows it, `finish` is the end of every build |
| Work on the background thread | `BackgroundWorker` (`utils/BackgroundWorker.hpp`), owned by `CompilerManager` |
| What Run starts after the build | `BuildTask::prepare` forgets the last program, `finishBuild` sets the new one and runs it. `m_task` exists for a build in steps, too |
| Output list, jump to the first error, log, progress, summary | `BuildReport`; the tab is `CompilerLog`, the bar is in `StatusBarHandler` |
| Messages of the linker, with sources in place of objects | `parseLinkerLine`, with `LinkStep::objects` |
| Clean, Compile File, record of a build in one call | `cleanBuild`, `makeCheck`, `recordOutput` (`BuildPlan.hpp`) |
| Closing the project, closing FBIde | `CompilerManager::stopBuild`, `shutDown` |

For all packages:

- The callback of `AsyncProcess` runs before `exec` returns when the process can't be started.
- A message box or a file that is opened runs an event loop, in which other compilers can end. So
  `BuildRunner` records a result before it shows its messages, and `next` checks that the build
  still runs.
- `AsyncProcess` with `redirect` is for compilers: it has a lower priority on Windows, and `kill`
  ends the children by a job object. `kill` returns at once; the callback comes later.
- Not tested on Linux and macOS: that Stop ends the children there. wxWidgets kills the process group,
  which `fbc` and its children share.

- The command for the linker is limited on Windows: with names like `src/mod001.bas` it worked for 601
  modules, and not for 901. Resource files count as well. `BuildRunner::onLinked` explains the failure.


### From 3C: targets

- A project file without targets has one with the id `1`, so that its build folder and its compiler
  configuration stay the same whenever it is loaded.
- An id in `options.ini` that the project doesn't have means the first target, and stays there: the target may
  come back with another branch. The same for a compiler configuration that this computer doesn't have.
- `getTargetSettings`, `getOutputPath`, `getRunDirectory`, `getBuildFolder` and `getCompilerConfig` all
  use the chosen target of the project itself.
- The build folder of a removed target stays on disk.
- Two targets with the same output overwrite each other's program. The record of each notices that and
  links again.

### From 4: commands and resources

All in `src/lib/compiler/`.

| What | Where |
|---|---|
| Commands, folder and variables for the chosen target | `BuildCommands::forProject` |
| Commands that Windows can't run: too long, or in a network folder | `CompilerManager::checkCommands` |
| Run a command | `CommandRunner`. Its callback gets the text for the status bar when it failed, and may destroy it |
| The build of a project, from its first command to its end | `CompilerManager::m_build`. There is no new `m_task` while a command *before* runs |
| Command *after* | `BuildRunner::onLinked`, `onCommandDone`; in one call `BuildTask::onCompileFinished`, `onBuilt` |
| Resource scripts to compile | `findResources` (`BuildTask.hpp`), `Project::getResources` |
| Files that a `.rc` uses | `findResourceFiles` (`ResourceScript.hpp`) |
| Tests | `ProjectCommandTests` in `tests/ui/ProjectTreeTests.cpp`. With a file `order.txt` in the project, the program that plays `fbc` writes there what it was called for |

- A new variable has to be added in `BuildCommands::forProject` only.
- The compiler of the configuration is checked before the files of the project, as *before* runs in
  between.
- While *after* runs, and when it has failed, the record has the output with a command of 0. So Clean knows it, and the next build
  links again if FBIde ends.
- In a static library the resources of a `.rc` get lost (tested), as the linker takes only objects that
  something refers to. They are passed on anyway, as `fbc` does it in one call.

### From 5A: build dependencies

| What | Where |
|---|---|
| The projects that one needs, in the order in which they are built; the ones it uses directly; what is wrong | `ProjectDependencies` (`workspace/ProjectDependencies.hpp`), text with `describeProblem` |
| Those of the open project | `Project::getDependencies`; `loadDependencies` reads them again, `refreshDependencies` only when a `.fbp` has changed |
| What all projects of a build write, and two that write the same | `findWrittenFiles`, `findClash` (`BuildTask.hpp`) |
| Paths on other computers, which FBIde doesn't touch by itself | `isNetworkPath` (`DocumentPath.hpp`); `getTargetSettings` with `isLookup` |
| Libraries to link, their folders, dynamic libraries to copy | `Project::getUsedLibraries`; `prepareOutputFolder` (`BuildTask.hpp`) |
| Public include folders and defines of the libraries | in `Project::getTargetSettings`, so builds, `DocumentManager::compilerInputs` and `getModules` have them |
| One project after the other | `CompilerManager::ProjectBuild`, with `buildNext`, `continueBuild`, `onProjectBuilt`, `endBuild`. Clean has one without projects, so that nothing else starts |
| Tests | `ProjectDependenciesTests` (unit); `ProjectDependencyTests`, `ProjectDependencyFbcTests`, `ProjectDependenciesPageTests` (`tests/ui`) |

- `m_build` lives from the first step to the end, also for a project without dependencies. `BuildRunner` and
  `BuildTask` only refer to its report, and tell its end by `onProjectBuilt`. The next project starts by
  `CallAfter`, as the runner is still on the stack.
- Only `CompilerManager::showBuildProblem` with a project names it, when it isn't the open one.
- `isNetworkPath` has to see a path as it is written in the `.fbp`. A resolved one from a connected drive can
  start with two slashes as well, and that is allowed.
- `#include "//server/x.bi"` in a source that is open still makes FBIde look there, as it always did:
  `resolveInclude` in `IntellisenseService.cpp`. The search for modules doesn't, as it only looks for files of
  the project.
- `OutputConsole` keeps the path of each row, as the text is only for reading.
- Not tested: linking with `.so` and `.dylib`, and starting such a program.
- The projects in `getDependencies` are copies as they are on disk. They are `const`, and are replaced by each
  `loadDependencies`: hold the `shared_ptr` while you use one, and keep no pointer to its nodes.

### From 5B: dependencies in the tree

| What | Where |
|---|---|
| The used projects that can be edited | `WorkspaceManager::getUsedProjects`, `updateUsedProjects` |
| All projects; the one of a node; the first node with an id; the document for a file | `getProjects`, `getProjectOf`, `findNode`, `getDocumentOf` |
| The settings to compile a file with | `getBuildProject`: the private copy for a used project, else the project itself |
| One of them has changed | `onProjectChanged`, `refreshProjects` |
| Renaming, moving and deleting on disk | `renamePath`, `moveNode`, `deletePath`; `Project::followRename`, `followDeletion` |
| Top items, and items by project and id | `ProjectTreeView::sync`, `placeItem`, `Key` |
| Tests | `ProjectUsedTests`, `ProjectDependencyFbcTests.LibraryIsEditedInTheTree` (`tests/ui`), `FollowWhatIsRenamedAndDeleted` (unit) |

- Which project is meant: title and session take the open one (`getProject`). Build commands and the dropdown with the
  targets take the one that the user chose (`getProjectToBuild`). Settings for
  a file, Save As and saving a changed option take the one of the document. Closing and `contains` take all.
- `getActiveProject` is `getProjectToBuild` while a project is open, and else the one for standalone files.
- A build keeps the id of its project, `m_build->project`. The user can choose another one while it runs, so ask
  `CompilerManager::findBuilt` and not `getProjectToBuild`. A project that leaves calls `stopBuild` first.
- A file is compiled as in a build of `getBuildRoot`, with the settings of `getBuildProject`.
- A live used project is loaded with `Project::read` and `loadOptions`, so `session()` is null. `getDependencies` is null
  until it is the one to build, or its settings change.
- While projects follow a change on disk, `withProjectsFollowing` holds back the updates. Else one whose
  path has changed already would seem to be gone to one that hasn't followed yet.
- A document moves between projects with `Project::releaseDocument` and `adoptDocument`, and keeps its tab. That writes
  nothing to the old project. `claimOpenDocuments` alone decides where a document belongs. It runs after each change of a project.
- `BuildSettings::sortDependencies` keeps the dependencies in the order of their paths, so opening a project again changes nothing.
- `WorkspaceManager::openFiles` waits for the end of all modal dialogs with a `wxModalDialogHook`. It also sees the dialogs of the system.
- A `.fbp` of a used project that another program changes is noticed with the next change here, like that of the
  open one. Until then the tree has the old one, and a build the new one.
- When a file is taken out of a used project, its `[files/<id>]` stays in the session. It does no harm.

### From the New Project dialog

| What | Where |
|---|---|
| Reads a template; all of them | `ProjectTemplate::load`, `loadAll`; `ConfigManager::getTemplateFolders` |
| Placeholders, copying, the `.fbp` | `NewProject::create`, without any UI |
| The dialog, which creates nothing | `NewProjectDialog` |
| Creating and opening, or adding to a project | `WorkspaceManager::newProject`, `addNewProject`, `createDependency` |
| Tests | `NewProjectTests` (unit), `ProjectWizardTests` and `ProjectDependencyFbcTests.NewLibrariesFromTheTree` (`tests/ui`) |

- `[build]` and `[targets/...]` of a template are read by the code for `.fbp` files, so a new key works in both.
- `wxDialog::IsModal` stays true after `EndModal` until the loop has ended. In tests ask `IsShown`.
