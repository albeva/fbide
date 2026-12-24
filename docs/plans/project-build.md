# Project Build — Design and Plan

Status: **accepted**, in progress. This document says *what* and *why*.
[project-build-tasks.md](./project-build-tasks.md) has the work packages, their state,
and what was learned on the way. The layout of the `.fbp` is specified in
[project-file-format.md](./project-file-format.md).

## Goal

Build, run and manage a multi-file FreeBASIC project from FBIde: compile what
changed, in parallel, with settings that travel with the project, and with
projects that use the output of other projects.

A project is built with one `fbc` call so far, see [Phases](#phases).

## Terms

| Term | Meaning |
|---|---|
| **Module** | A `.bas` that is compiled to its own object file. |
| **Main file** | The module where the program starts. |
| **Compiler configuration** | An entry from FBIde's settings: which `fbc`, and its command template. Belongs to the machine. |
| **Profile** | Debug or Release. Belongs to the project. |
| **Platform** | The system the program is built *for*, as `fbc` reports it. Not the one FBIde runs on. |

## What fbc does

Tested with fbc 1.10.1 on Windows, 64-bit unless noted. Linux, macOS and DOS are
**not tested**.

| Finding | Consequence |
|---|---|
| `fbc -c main.bas` makes an object without an entry point; linking then fails with "undefined reference to `WinMain`". `-c -m main` fixes it. | The main file must be known before compiling. |
| In a dynamic library, code outside of procedures in a module compiled with `-c -m` never runs, as it goes into a function that nobody calls. Without `-m` it runs when the library is loaded, as after one call. | `-m` only for an executable. |
| `-lib` or `-dll` together with `-c` makes a library of each module: the last one of them wins. | Pass them to the link only. |
| The main module is matched by file name without folder and extension, and with case, on Windows too. In one call, `main.bas` and `a/main.BAS` both become main, with or without `-m`, and linking fails, also for a dynamic library (`DllMain`). Compiled one by one it works, and so do `a/Main.bas` and `-lib`. | In one call the main file goes first, without `-m`; refuse a second file with exactly that name and say why. |
| Code outside of procedures in the other modules runs **before** the main file, the last module first. Linking objects in the order of the sources keeps that. | A stray `.bas` in the build changes what the program does, without an error. |
| `-showincludes` lists the files that were really included, during a normal compile and at hardly any cost (145 ms against 137 ms). Includes behind an inactive `#ifdef` are not listed. Available since fbc 1.02. | The compiler gives us the dependencies. No own preprocessor needed. |
| Paths in messages and in that list are relative to the working directory or absolute, both in one run. | Resolve them against the directory `fbc` was started in. |
| A failed compile leaves the old object file in place. | Record only a success, and only when the object is newer than the start of the build. |
| One call with several files stops at the first file with errors. | One process per module shows the errors of all files. |
| `.c` and `.asm` files are made next to the `-o` file. The folder must exist. | Parallel compiles don't collide when each object has a name of its own. |
| With `-c`, `__FB_OUT_OBJ__` is set instead of `__FB_OUT_EXE__` / `__FB_OUT_DLL__` / `__FB_OUT_LIB__`. | Code that checks these builds differently. See [Build in one call](#build-in-one-call). |
| `-g` is needed at link time too, or the debug information is stripped. `-mt` is remembered in the object. | Pass the same flags to compile and link. `fbc` accepts them all. |
| Libraries named by `#inclib` or `-l` are stored in a static library and linked for whoever uses it. | Users of a library project don't repeat its libraries. |
| 32-bit and 64-bit objects or libraries don't link together. | One compiler configuration for a project and everything it depends on. |
| Linking objects with the same flags runs `ld` with the same options as one call, except that a `#libpath` is searched after the `-p` folders and the project root, not before. Compared for `-s gui`, `-t`, `-Wl`, `-mt`, `-gen gcc` and `gas64`, `-O`, `-exx`, `-g`, `-profile`, `-export`, `-map`, `-l`, `-p`, `#inclib`. Programs, dynamic libraries (exports, import library) and static libraries behave the same, with 64 and 32 bit. | Linking gets all flags again. |
| Libraries of `#inclib` are read from the objects. `-noobjinfo` turns that off, and linking fails. | Don't use it with several modules. |
| `#cmdline` in a source, or in a file it includes, only applies to that module when compiled with `-c`. Options for linking in it have no effect: with `#cmdline "-s gui"` the program is a console program, and with `-profile` linking fails. A library named with `-l` isn't found, unlike one with `#inclib`. Only `-mt` reaches the link. | Put such flags into the project settings, or use [Build in one call](#build-in-one-call). |
| `__FB_ARGC__` and `__FB_ARGV__` outside of procedures are unknown in a dynamic library made in steps. | An error when compiling. |
| `fbc` replaces an existing static library, it doesn't add to it. | No need to delete it first. |
| `fbc` passes all objects to `ld` or `ar` on the command line. At 32767 characters Windows refuses it, and `fbc` reports "error 91: Executable not found: ld.exe". 400 objects with 55 characters each work, 600 don't. | About 500 modules are the limit on Windows, depending on the length of the names. |
| `@file` reads arguments from a file: separated by spaces or lines, in quotes when they have spaces, in the code page of the system, not as UTF-8. It doesn't help with the limit above. | Not used. |
| A resource script among the files is compiled with `-c`, too. | Files in the flags are passed to the link only. |
| `-d`, `-i`, `-l`, `-p`, `-s`, `-Wl`, `-Wa`, `-Wc` want the value as the next argument. Glued to the option (`-iinc`) it is an error. | Always two arguments. |
| Folders for `-i` and `-p` may have spaces. Quotes that are part of a define stay: `TITLE="My app"` is a string constant, `TITLE=My app` is two words of code. | Pass values as they are, quoted only for the command line. |
| A library with a space in its name isn't found: `fbc` passes `-l` to the linker without quotes. | Such a library has to be renamed. |
| Of two defines with the same name, the **first** one counts, without a message. | Pass only the one of the last layer. One in the compiler configuration's template can't be changed by a project. |
| `-Wl`, `-Wa`, `-Wc`: commas become spaces, the rest is appended to the command of the tool as written. Given twice, both count. | One text with commas or spaces. An item with a space needs quotes of its own. A comma can't be passed on. |
| The last one wins for `-O`, `-s`, `-gen`, `-lang`, `-arch`, `-target` and mostly `-w`; `-w pedantic` isn't undone by a level after it. Of `-e`, `-ex`, `-exx` the strictest wins, in any order. `-g` can't be undone. | See [Order](#build-settings). |
| `-i` and `-p` folders are searched in the given order, `-i` folders before the compiler's own `inc`. | The folders of *all* come first. |
| `fbc -v -pp file.bas` prints the target (`target: win64, x86-64, 64bit`) and what `#print` in the file says, in 20 ms and without starting another tool. So it works for `-target linux` when there is no `gcc` for that. | One question to the compiler gives the target and its `__FB_*` macros. |
| A name outside the system code page (`日本.bas`) is "not found". Only the names in the command matter, not the folder `fbc` runs in. | Pass paths relative to the project root. Say so, instead of showing the compiler's message. |

Time for 16 modules that each include `windows.bi`, on a machine with 32 threads:

| Build | Time |
|---|---|
| All in one call | 1.7 s |
| One process each, 8 at a time | 0.4 s |
| One module changed: compile it and link | 0.2 s |

## Features

### Main file

- Context menu of a `.bas` in the tree: **Set as Main File**. Shown in bold.
- The same choice in Project Settings, as a list of the files that are compiled. The first
  entry is *Automatic* and names the file that is used then. Disabled for a static library.
- Not set: use the only `.bas`, or `main.bas` in the project root. Otherwise ask
  when the user builds, and store the answer.
- Deleting or removing the main file clears it. Renaming and moving keep it, as it
  is stored by id.
- A chosen main file is always compiled, also when it is in an excluded folder or
  included by another file.
- A static library has no main file. A dynamic library doesn't need one: without a
  choice it is the first module, as for `fbc`, and nobody is asked.

### Which files are compiled

Every `.bas` in the project, except

- those that another file of the project `#include`s, found by scanning the text for
  `#include`, also in inactive branches;
- files and folders that the user excluded: **Exclude from Build** in the context
  menu. A folder covers everything in it.

Details:

- The older dialects write an include as a comment: `'$include: 'q.bas'` or
  `Rem $include: 'q.bas'`. It counts in every file, whatever its dialect.
- Not recognised, so that the included `.bas` is compiled too unless it is excluded:
  `#include` with the name in a macro (`#define f "q.bas"`, `#include f`), and
  `#cmdline "q.bas"`, which adds a module.
- An `#include` is searched like `fbc` does: the folder of the including file, the
  project root (where `fbc` runs), then the include folders. A file counts as included when
  it is for any platform and profile, so the answer doesn't depend on them.
- Include folders with `<$target>` are not searched, as only the compiler knows the target.
  Neither are the `-i` folders in the template of the compiler configuration.
- What an excluded file includes doesn't count, unless a file that is built includes the
  excluded one. So test programs that include the project's sources can be excluded.
- Of files that include each other, and that no other file includes, one is compiled: the
  chosen main file, else the first `.bas` in the tree.
- A file that is missing on disk stays in the list, so the build reports it.
- Files are scanned as they are on disk, not with unsaved changes.

The tree shows `.bas` files that are not compiled, and excluded folders, in grey, so it is visible what goes into
the program. `.rc` files are compiled too when building for Windows.

### Build settings

| Setting | Key in the `.fbp` | fbc | Layers |
|---|---|---|---|
| Main file | `main` | `-m` | no |
| Output type: executable, static library, dynamic library | `type` | `-lib`, `-dll` | no |
| Build in one call | `oneCall` | – | no |
| Output name and folder | `name`, `output` | `-x` | yes |
| Window type: console or GUI (Windows) | `subsystem` | `-s` | yes |
| Defines | `defines` | `-d` | yes |
| Include folders | `includes` | `-i` | yes |
| Libraries | `libraries` | `-l` | yes |
| Library folders | `libraryPaths` | `-p` | yes |
| Compiler flags | `flags` | as written | yes |
| Options for linker, assembler, C compiler | `linkerFlags`, `assemblerFlags`, `cFlags` | `-Wl`, `-Wa`, `-Wc` | yes |
| Commands before and after the build | `before`, `after` | – | yes |
| Folder to run in; default is the folder of the program, as today | `runDir` | – | yes |
| Public include folders and defines, for libraries | `publicIncludes`, `publicDefines` | – | yes |

**Layers.** Settings are combined in this order: *all* → *platform* → *profile*.
Lists are joined; for a single value, and for a define with the same name, the last one
wins. There is no "Windows and Debug" layer: three layers stay understandable, and paths
can use tags instead, such as `lib/<$target>`.

**Order** of the arguments: those of the compiler configuration's template that stand
before `<$file>`, output, window type, defines, include folders, libraries, library folders,
options for the tools, flags, files, and what the template has after `<$file>`. Within each group *all* comes
first, then platform, then profile. So for most flags the more specific one wins. It
doesn't for these, because of how `fbc` works:

- A define in the template of the compiler configuration can't be changed by a project.
- A later layer can't turn off `-g`, or choose a weaker one of `-e`, `-ex` and `-exx`.

**Profiles** are Debug (`-g -exx`) and Release (`-O 2`), with editable flags.

**Platforms** are `windows`, `linux`, `macos`, `dos` and `freebsd`. The compiler tells
which one it builds for. It is asked with the `-target` and `-arch` of the compiler
configuration's template, so that cross-compiling picks the right layer.

- Names are such as `win64`, `win32`, `linux-x86_64`, `darwin-x86_64`, `dos` and
  `freebsd-x86_64`. Cygwin counts as `windows`, the other BSDs as `freebsd`, and any other
  system as `linux`.
- The answer is remembered per compiler, `-target` and `-arch` until FBIde ends. A build that
  starts before it is there waits, and Stop ends the waiting.
- Without a usable answer it is the platform that FBIde runs on. `<$target>` is then
  `win64`, `win32`, `linux`, `darwin` or `freebsd`.
- `-arch` in the flags of the project is allowed, as it also selects the processor. It
  doesn't change `<$target>`.

**Names of the output:** `name.exe` on Windows and DOS, else `name`; `libname.a`;
`name.dll`, `name.dxe` on DOS, `libname.dylib` on macOS, else `libname.so`.

**Paths** are relative to the project root, use `/`, and `fbc` runs in the project
root.

**Tags** are replaced in all texts and lists of the layers: `<$target>` with the name of the
target, such as `win64`, `<$profile>` with `debug` or `release`, and `<$name>` with the name
of the output without folder and extension. In the setting for the name itself, `<$name>` is
the name of the `.fbp`, which is also the default.

**Refused flags**, because FBIde sets them or because they break the build: `-c`,
`-o`, `-x`, `-m`, `-a`, `-b`, `-lib`, `-dll`, `-dylib`, `-r`, `-rr`, `-pp`, `-print`,
`-prefix`, `-target`, `@file`, and a `.bas` file, which fbc would take as the main file.
`-target` belongs in the compiler configuration. A build stops when any layer has one of
them, also a layer that isn't used, and the message names the flag and the reason. The value
of an option isn't checked.

**Run** starts what was built last, as long as a build would still make the same. After a
change of the settings, the main file, the profile, the compiler configuration or its
command, it asks to compile first. The same after a build during which one of them changed. Going back to what was built makes it valid again. When the folder to run in
doesn't exist, FBIde says so and doesn't start the program.

**Run parameters** are asked for by *Parameters*. A project has its own, in `options.ini`.
Standalone files share one text, which is gone when FBIde ends.

### Compiler configuration

The user picks it in the toolbar, as for single files, or in Project Settings. It is
stored per user, never in the `.fbp`, because names like `cfg-2` mean something else
on another machine.

Its command template is used as it is: `<$file>` is replaced by the arguments that
FBIde makes, so flags and wrappers in the template keep working.

### Incremental and parallel build

A build has four steps: run the *before* command, plan, compile, link.

A module is compiled when any of these is true. The first one is the reason in the log:

- there is no record of a successful compile;
- the compiler differs (path, size or time of `fbc`);
- the command line differs from last time;
- its object is missing, or has another time or size;
- the source, or a file it included last time, has other content or is gone.

Content is compared by time and size first, and by hash when those differ. So a
`git checkout`, or a script that writes the same `version.bi` again, doesn't cause a
rebuild. Files in the compiler's own `inc` folder count like all others: many people copy
libraries there, and the 38 files of `windows.bi` cost 1 ms.

The program is linked when

- a module was compiled, or the last link was not completed;
- the command line changed, which has the list of objects;
- the output is missing, or has another time or size, for example as the other profile
  wrote it; the same for the import library of a dynamic library on Windows;
- a library file in a library folder (`-p`) or in the project root, where `fbc` searches as
  well, was added, removed, or has another time or size. The same for a file that the flags
  name. There is no hash for these, as linking again is quick.

**Doubt means compile.**

- The time a build starts is taken from a file that it writes, so it is the clock and the unit
  of the file system. A file with that time or a later one can change again without that
  showing. Its content is compared by hash each time.
- After a compile, all its files must be as they were when the build started. If not, or for
  a file that nobody knew before and that has no earlier time, the module isn't recorded and is
  compiled again by the next build.
- All modules in the record were compiled with the same content of an included file. So what
  has to be compiled leaves the record when the build is planned, not when it is compiled.
- Two FBIdes must not build in the same folder at the same time. There is a lock for that.

**Not noticed**, so it needs *Rebuild*:

- a new file that hides an included one, as `fbc` finds it earlier. Make and Ninja have the same gap;
- a library found through `#libpath`, or in the compiler's own folder;
- a file with other content but the same time and size, when a tool sets the time back;
- another compiler, when the template names it instead of using `<$fbc>`.

**Objects** are in one folder and named `<name>-<id>.o`. The name is for people who read messages of
the linker. The id tells files with the same name apart, and stays when a file is renamed or
moved. An object of a file that isn't compiled any more stays until *Clean*, and isn't linked.

**Cost** of a check without changes, in a release build: 30 ms for 200 modules that include
100 files each, 680 different ones in all. 20 ms of that is asking for the time of each file.
Reading the record is another 5 ms.

- As many compiles at once as the processor has threads. Adjustable in FBIde's
  settings, as it depends on the machine.
- An error in one module doesn't stop the others. Linking is skipped.
- A record is written only after success, so an interrupted build is never taken as
  complete.

### Build in one call

A project with one module is built with a single `fbc` call. It is quicker, and
`__FB_OUT_EXE__` and its siblings have the values that the author expects.

*Build in one call* in the project settings does the same for several modules, for
code that depends on those macros. It always compiles everything, and stops at the
first file with errors.

### Feedback

- **Status bar:** `Compiling 3 of 12: src/util.bas`, then
  `Build failed: 2 errors, 1 warning (1.4 s)`.
- **Output list:** errors and warnings with an icon, grouped by module, shown as soon
  as that module is done. A failed link names the source file, not the object file.
- **Compiler log:** every command with its output and time.
- **Jump to the first error**, not to a warning.
- **Nothing to do** is reported as `Up to date`.

`FbcOutput` reads the messages. A file or folder name may contain parentheses, such as
`d (x86)`, and the line number may be missing.

### Commands

| Command | In a project |
|---|---|
| Compile, Compile and Run, Run | The project, whichever of its files is active, or when no file is open |
| Rebuild *(new)* | Clean, then build |
| Clean *(new)* | Delete objects, records and output of the current configuration and profile |
| Compile File *(new)* | Check only the active module. No link |
| Stop | Ends all running compilers and scripts |
| Quick Run | Not available: it runs a copy of one file, which isn't the program |

Libraries can only be compiled, not run.

A standalone file that is active still builds by itself, as today. When it is one that
can't be compiled, such as a text file, the commands are off, also with a project open.

Unsaved files of the project are saved before the build, after one question for all
of them. A setting turns the question off.

### Projects that use other projects

One `.fbp` makes one output. A project lists the projects it needs:

- **Add Dependency** picks a `.fbp`. It may be anywhere, also outside the project root.
- Dependencies are built first, recursively. Independent ones are built in parallel. A
  loop is an error that names the projects in it.
- All use the compiler configuration and the profile of the project being built.

| Output of the dependency | What the user of it gets |
|---|---|
| Static library | Linked |
| Dynamic library | Linked, and the library is copied next to the program |
| Executable | Only built first, e.g. a tool that generates code |

A library has two more settings, *Public include folders* and *Public defines*. They
apply to the projects that use it, so these don't repeat them.

### Commands before and after the build

One shell command each: `cmd /C` on Windows, `sh -c` elsewhere. Anything longer goes
into a script file. Platforms can have different ones through layers.

- They run in the project root and get `FBIDE_PROJECT_DIR`, `FBIDE_OUTPUT`,
  `FBIDE_TARGET`, `FBIDE_PROFILE` and `FBIDE_FBC`.
- *Before* runs on every build, before planning, so it can generate sources.
- *After* runs only when a new output was made.
- A result other than 0 fails the build. Output goes to the log.

**Safety.** A cloned project would run its author's commands on the first build. So
FBIde shows the commands and asks once per project, and again when they change. The
answer is stored in the user's FBIde settings, not in `.fbide/`, which could come with
the clone.

This doesn't make it safe to build a project from a stranger: `#cmdline "-prefix evil"`
in a source file makes `fbc` look for `gcc.exe` in the project's own folder (tested).
The question should say that building runs code from the project.

### IntelliSense

`#include` lookup and `#ifdef` branches follow the project's include folders, defines,
platform and profile. Relative folders start at the project root for project files, not
at the folder of the source file as for standalone ones. Files are searched for in the
order that `fbc` uses: folder of the including file, project root, `-i` folders, `inc` of the
compiler. Defines and folders with `-d` and `-i` in the flags count too.

All open documents share one set of defines and folders, the sum of what each one has. So a
define of the project is also seen in a standalone file that is open next to it.

## Project Settings dialog

Looks like FBIde's own Settings dialog: a notebook, bold group titles with a line below,
labels in front of fields, OK and Cancel. Dense, no wizard, no hidden pages. Code::Blocks
is the reference for how options are arranged, not for how they look.

Built from `Panel` and `Layout` (`src/lib/ui/controls/`), like
`src/lib/settings/panels/`. The dialog edits a copy of the settings and assigns it on OK.

```
[ General ][ Build ]

General
  Project ────────────────────────────────────────────
    Name:                   [ snake game             ]
    Main file:              [ Automatic (main.bas)  v]
    Output type:            [ Executable            v]
  This computer ──────────────────────────────────────
    Compiler configuration: [ FBC 64bit (active)    v]
    Profile:                [ Debug                 v]
    Run parameters:         [                        ]

Build
  +-----------+ Lists and options are added to those of All. Other ...
  | All       | [ Compiler ][ Folders ][ Linker ][ Output ]
  | Windows   | +---------------------------------------------------+
  | Linux     | | Debugging                                         |
  | macOS     | | [x] Add debug information, turn on Assert [-g]    |
  | DOS       | | [ ] Check errors at run time [-e]                 |
  | FreeBSD   | | [ ] ... and support Resume [-ex]                  |
  | Debug     | | [x] ... and check array bounds and null ... [-exx]|
  | Release   | | Optimization, for code generated with gcc         |
  |           | | [ ] Optimize [-O 1]                               |
  |           | | ...                                               |
  |           | +---------------------------------------------------+
  |           | Other options: [                                    ]
  |           | Defines, one per line, such as ...:
  +-----------+ [                                                   ]
```

Phase 3 adds *Build in one call* to General, phase 4 the tab *Commands*, and phase 5 the page
*Dependencies*.

**General** has what applies to the project as a whole. *This computer* is stored in
`options.ini`, the rest in the `.fbp`.

**Build** has what can differ. The list on the left picks the layer, as the list of
configurations does on FBIde's Compiler page. The tabs show the values of that layer only.
In a platform or profile, lists and options are added to those of *All*. Any other field means
"as in *All*" when it is empty, and shows that value as a grey hint. A line above the tabs says
so. A flag that is ticked in *All* has "on in All" behind it, and stays unticked here.

| Tab | Content |
|---|---|
| Compiler | List of checkboxes for common flags; other options; defines |
| Folders | Include folders; library folders |
| Linker | Libraries; options for linker, assembler and C compiler; window type, except in the platforms other than Windows |
| Output | Name; folder; folder to run in; for libraries the public folders and defines |
| Commands (phase 4) | Before the build; after the build |

**Flags as checkboxes.** One checklist with a title for each group (debugging, optimization,
warnings, code), each line with a description and the flag in brackets. Lines that exclude
each other (`-O 1` / `-O 2`, `-gen gas` / `-gen gcc`, `-e` / `-ex` / `-exx`, `-w all` / `-w
pedantic` / `-w none`, `-lang fblite` / `-lang qb`) untick one another. The list is one
table in the code: flag, text, group. Checkboxes and *Other options* are two views of the
one `flags` value: known flags are ticked, the rest is in the text field. So the `.fbp`
stays readable, and a flag that FBIde doesn't know is never lost. The text stays exactly as
it is unless the user changes something in it; a newly ticked flag goes to the end. A flag
typed as other option that has a checkbox becomes a tick. `-static` has no checkbox, as
linking with it fails on Windows.

**Lists** (defines, folders, libraries) are plain text fields with one item per line. That
is quick to edit, sort and paste. Folders have an *Add…* button that picks a folder and
appends it relative to the project root, or absolute when it is on another drive. A field for a
single folder has a *...* button.

**OK** checks all layers. For a refused flag, or an output name that can't be a file name, it
goes to the layer and field, says why, and the dialog stays open.

**Profile in the toolbar.** A second dropdown next to the compiler configuration, there while
a project is open and enabled when the project is what gets built. So the buttons after it
don't move when the user goes to a standalone file. It belongs to the entry `configuration` of
the layout, so it is there with a layout that the user made earlier. With the setting that
puts the configurations into the status bar, the field shows `Default - Release` and its menu
has the profiles as well.

## Storage

### In the `.fbp`, shared

```ini
[build]
main=d4Rb9nW
type=executable
name=snake
output=bin/<$profile>
includes=inc "third party/inc"
defines=APP_VERSION=12 "TITLE=My app"
flags=-mt
[build/debug]
flags=-g -exx -w all
[build/release]
flags=-O 3
[build/windows]
subsystem=gui
libraries=gdi32 user32
libraryPaths=lib/<$target>
after=scripts\\pack.cmd
[build/linux]
libraries=X11
after=sh scripts/pack.sh
[dependencies]
h3Vn5Qs=../engine/engine.fbp
[options/f2Yh7Qm]
build=no
```

- Lists are written as on the command line: separated by spaces, with quotes around
  items that contain one. `CompileCommand::tokenizeTemplate` and `joinTokens` do this.
- wxFileConfig doubles backslashes in values. That only affects commands, as paths use
  `/`.
- Only values that differ from the default are written. The flags of the profiles have
  one: `-g -exx` and `-O 2`.
- An FBIde that doesn't know a key drops it on the next save. So **`[build]` and
  `[dependencies]` have to be settled before the branch is merged**, and from then on
  FBIde reads and writes all of these keys, also those that nothing uses yet. `format`
  can stay 1, as no released version has project files. Keys added after that need a
  higher `format`.

### In `.fbide/`, per user

```
.fbide/
├── .gitignore                    # contains "*"
└── snake/
    ├── session.ini               # tabs, carets, tree
    ├── options.ini               # compiler configuration, profile, run parameters
    └── build/
        └── default-debug/        # <compiler configuration>-<profile>
            ├── record.txt
            ├── started           # its time is the start of the last build
            └── obj/main-d4Rb9nW.o
```

- **`options.ini` rather than the session file:** the session is rewritten all the time
  and can be deleted without loss. These are choices the user made.
- **`record.txt` per configuration and profile**, not one per project: a file may
  include different things on Windows and Linux, or in Debug. *Clean* deletes the
  folder.
- New projects get `session=.fbide/snake/session.ini`. The folder of the session file is
  the project's folder for all of this.
- Our own `.gitignore` keeps objects out of git without touching the user's.

`record.txt` has one entry per line. Modules refer to files by number, from 0, as many include
the same ones. The first one is the source:

```
fbide-build-record 1
compiler <time> <size>
file <time> <size> <hash> src/main.bas
file <time> <size> <hash> inc/util.bi
module d4Rb9nW <hash of the command> <time> <size> 2 0 1
output <hash of the command> <time> <size> <time> <size>
library <hash of names, times and sizes> lib/win64
end
```

- The `2` is the number of files that follow. The second time and size of the output are those of
  the import library. `library .` is the project root.
- It is no INI file: names need no escaping, and a file that was cut off has no `end`. A line that
  isn't understood, or another number in the first line, makes the whole record empty.
- It is replaced as a whole, once at the end of a build. A crash loses what the build has
  recorded, but nothing wrong stays.

## Code structure

KISS before SOLID: plain structs and free functions where they do, a class only when it
owns state or a process, no interface with a single implementation, and nothing built for a
later phase, except that the file format reads and writes all keys from the start.

| Unit | Does | wx UI |
|---|---|---|
| `BuildSettings` | Struct with the values of `[build]` and `[dependencies]`; functions that combine the layers, make the arguments for `fbc` and find refused flags. `Project` has the main file, as it follows changes in the tree | no |
| `ProjectOptions` | Struct with the values of `options.ini`; load and save | no |
| `FbcOutput` | Functions that turn compiler output into messages and included files | no |
| `BuildRecord` | Struct with what was built from what; reads and writes `record.txt` | no |
| `BuildPlan` | Functions that decide what to compile and link, and why, and that record what is done | no |
| `BuildRunner` | Runs the plan with several `AsyncProcess`; reports progress | no |
| `CompilerManager` | Starts builds, connects them to console, log and status bar | yes |

`planBuild` gets the project and the record, looks at the files, and returns a list of steps with
the commands to run. So the rules above can be tested without a compiler. `BuildTask` stays for standalone
files and also uses `FbcOutput`.

Points to watch:

- **No synchronous `wxExecute` in a build.** It runs a nested event loop, which already
  needs a workaround in `BuildTask::startCompiler` and was behind the startup crash in
  issue 127. `CompilerManager::askTarget` asks for the target without it. The version is
  still asked for synchronously at the start of a build.
- A process that fills its pipe waits until someone reads, and a pipe holds 4 KB on
  Windows. So `AsyncProcess` reads both streams every 10 ms while the process runs. That
  costs nothing for `windows.bi` with `-showincludes` (7 KB: 96 ms, and 97 ms on the
  command line), and about 25 ms for 150 warnings (9 KB: 80 ms, and 54 ms). With 50 ms
  between the reads it is 150 ms and 179 ms.
- `AsyncProcess` hands the output over when the process ends. Fine for modules. Scripts
  need it while they run.
- `ProjectBase` asks for artefact and configuration per document. A `Project` answers
  the same for all of its documents, and for null when none is open.
- `WorkspaceManager` holds exactly one project, and several places rely on it.

## Phases

Each phase leaves FBIde usable. Details, acceptance criteria and state are in
[project-build-tasks.md](./project-build-tasks.md).

1. **Build a project.** Main file, choice of modules, output, compiler configuration. The
   whole project in one `fbc` call.
2. **Settings.** All build settings with layers and profiles, the dialog, IntelliSense.
   Projects are useful from here on, so this is the point to merge to `develop`.
3. **Build engine.** Only what changed, in parallel, with progress. Rebuild, Clean, Compile
   File.
4. **Commands and resources.** Before and after the build, with the safety question. `.rc`
   files.
5. **Dependencies.** Projects that use other projects: first building them, then showing
   and editing them in the tree.

### Tests

Unit tests for each class without UI. In addition `BuildPlanFbcTests` builds small projects with
a real compiler. It is skipped unless the environment variable `FBIDE_TEST_FBC` has the path of one.

## Recommended additions

Not in the original request, included above: Debug and Release profiles, include and
library folders, output type and name, window type, build in one call, Rebuild, Clean,
Compile File, files excluded from the build, `.rc` files, folder to run in, public
settings of libraries, the safety question, IntelliSense that follows the project.

For later, each on its own:

- `fbide build snake.fbp` on the command line, for scripts and CI. Next to the existing
  `format` command.
- Export of the build commands as a script, for people without FBIde.
- Flags for a single file.
- Errors marked in the tree and in the editor margin.
- Project templates: console, GUI, library.
- Minimum compiler version in the `.fbp`.

Left out: a scripting language, custom layers, and a debugger.

## Decisions

Accepted by the maintainer on 2026-12-23.

1. **All `.bas` files are compiled**, except `#include`d and excluded ones. Only the main
   file and files that the user marks would be safer for a folder full of small programs,
   but tedious for real projects.
2. **One output per `.fbp`**, with dependencies between projects, rather than several
   outputs in one `.fbp`.
3. **Flags of the compiler configuration apply to projects too**, as users expect from the
   toolbar. The price is that a project may build differently on another machine.
4. **`__FB_OUT_OBJ__` is acceptable** in projects with several modules, with *build in one
   call* as the way out.
