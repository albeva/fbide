# Project Build — Design and Plan

Status: **accepted**, in progress. This document says *what* and *why*.
[project-build-tasks.md](./project-build-tasks.md) has the work packages, their state,
and what was learned on the way. The layout of the `.fbp` is specified in
[project-file-format.md](./project-file-format.md).

## Goal

Build, run and manage a multi-file FreeBASIC project from FBIde: compile what
changed, in parallel, with settings that travel with the project, and with
projects that use the output of other projects.

## Terms

| Term | Meaning |
|---|---|
| **Module** | A `.bas` that is compiled to its own object file. |
| **Main file** | The module where the program starts. |
| **Compiler configuration** | An entry from FBIde's settings: which `fbc`, and its command template. Belongs to the machine. |
| **Target** | A way to build the project, such as Debug or Release. The user adds and removes them. Belongs to the project. |
| **System** | What the program is built *for*, as `fbc` reports it, such as `win64`. Not the one FBIde runs on. |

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
| With `-c`, `__FB_OUT_OBJ__` is set instead of `__FB_OUT_EXE__` / `__FB_OUT_DLL__` / `__FB_OUT_LIB__`. | Code that checks these builds differently. See [Other ways to build](#other-ways-to-build). |
| `-g` is needed at link time too, or the debug information is stripped. `-mt` is remembered in the object. | Pass the same flags to compile and link. `fbc` accepts them all. |
| Libraries named by `#inclib` or `-l` are stored in a static library and linked for whoever uses it, in one call and in steps, with 32 and 64 bit. So are absolute `-p` folders, but not relative ones: then the link fails with "cannot find -lfoo". | Users of a library project don't repeat its libraries. FBIde passes the library folders on. |
| A static library can be given by its path, before or after the sources. The order of several doesn't matter, as `fbc` puts them into a group for `ld`. `-lib` ignores one: the new library has only the objects. | A static library gets none of the ones it uses. Whoever links gets them all. |
| The import library `lib<name>.dll.a` can be given by its path as well, also with spaces and umlauts. | No `-p` and `-l`, so a library may have a space in its name. |
| A `.so` or `.dylib` given by its path is "error 81: Invalid command-line option", also with `-target linux`. | `-p` with its folder and `-l` with its name. |
| 32-bit and 64-bit objects or libraries don't link together. | One compiler configuration for a project and everything it depends on. |
| Linking objects with the same flags runs `ld` with the same options as one call, except that a `#libpath` is searched after the `-p` folders and the project root, not before. Compared for `-s gui`, `-t`, `-Wl`, `-mt`, `-gen gcc` and `gas64`, `-O`, `-exx`, `-g`, `-profile`, `-export`, `-map`, `-l`, `-p`, `#inclib`. Programs, dynamic libraries (exports, import library) and static libraries behave the same, with 64 and 32 bit. | Linking gets all flags again. |
| Libraries of `#inclib` are read from the objects. `-noobjinfo` turns that off, and linking fails. | Don't use it with several modules. |
| `#cmdline` counts more than the command line of `fbc`: its `-x`, `-s` and `-lib` or `-dll` win. It only counts before the first statement of the first file, also from a macro, an `#if` or an included file. `fbc -pp main.bas -o <file>` writes those that count as the first lines, builds nothing, and takes 30 to 75 ms, also for the source of `fbc` itself. `-z nocmdline` turns all of them off, with a warning. All of that exists since 1.09. | FBIde asks `fbc` instead of reading the source itself. See [Other ways to build](#other-ways-to-build). |
| `#cmdline` in a source, or in a file it includes, only applies to that module when compiled with `-c`. Options for linking in it have no effect: with `#cmdline "-s gui"` the program is a console program, and with `-profile` linking fails. A library named with `-l` isn't found, unlike one with `#inclib`. Only `-mt` reaches the link. | Put such flags into the project settings, or use one of the [other ways to build](#other-ways-to-build). |
| `__FB_ARGC__` and `__FB_ARGV__` outside of procedures are unknown in a dynamic library made in steps. | An error when compiling. |
| `fbc` replaces an existing static library, it doesn't add to it. | No need to delete it first. |
| `fbc` passes all objects to `ld` or `ar` on the command line. At 32767 characters Windows refuses it, and `fbc` reports "error 91: Executable not found: ld.exe". 400 objects with 55 characters each work, 600 don't. | About 500 modules are the limit on Windows, depending on the length of the names. |
| `@file` reads arguments from a file: separated by spaces or lines, in quotes when they have spaces, in the code page of the system, not as UTF-8. It doesn't help with the limit above. | Not used. |
| A resource script among the files is compiled with `-c`, too. On Windows `fbc` runs `GoRC.exe` for that. | Files in the flags are passed to the link only. |
| With `-c -o x.o app.rc`, `fbc` has GoRC write `x.o.obj` and renames it. When there is an `x.o` that fails: exit code 1 without a message. An object with another extension is refused by the link. | Delete the old object first. |
| Names in a `.rc`, also after `#include`, are relative to the folder `fbc` runs in. Neither the folder of the `.rc` nor the `-i` folders are searched. A name that comes from a macro isn't found, and a missing `#include` is no error. UTF-8 and UTF-16 work for other letters, the code page of Windows doesn't. | Names in it start at the project root. |
| Of two `.rc` files in a program, only the resources of the first one are there, also in one call. | Have one that includes the others, and exclude these or leave them out of the project. |
| GoRC needs the line ends of Windows. With others it ignores what follows a line with `#`, and all errors are in line 1. | Nothing FBIde can do. |
| `-d`, `-i`, `-l`, `-p`, `-s`, `-Wl`, `-Wa`, `-Wc` want the value as the next argument. Glued to the option (`-iinc`) it is an error. | Always two arguments. |
| Folders for `-i` and `-p` may have spaces. Quotes that are part of a define stay: `TITLE="My app"` is a string constant, `TITLE=My app` is two words of code. | Pass values as they are, quoted only for the command line. |
| A library with a space in its name isn't found: `fbc` passes `-l` to the linker without quotes. | Such a library has to be renamed. |
| Of two defines with the same name, the **first** one counts, without a message. | Pass only the one of the target. One in the compiler configuration's template can't be changed by a project. |
| `-Wl`, `-Wa`, `-Wc`: commas become spaces, the rest is appended to the command of the tool as written. Given twice, both count. | One text with commas or spaces. An item with a space needs quotes of its own. A comma can't be passed on. |
| The last one wins for `-O`, `-s`, `-gen`, `-lang`, `-arch`, `-target` and mostly `-w`; `-w pedantic` isn't undone by a level after it. Of `-e`, `-ex`, `-exx` the strictest wins, in any order. `-g` can't be undone. | See [Order](#build-settings). |
| `-i` and `-p` folders are searched in the given order, `-i` folders before the compiler's own `inc`. | Keep the order that the user gave them. |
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
  it is for any target, so the answer doesn't depend on the chosen one.
- Include folders with `<$system>` are not searched, as only the compiler knows the system.
  Neither are the `-i` folders in the template of the compiler configuration.
- What an excluded file includes doesn't count, unless a file that is built includes the
  excluded one. So test programs that include the project's sources can be excluded.
- Of files that include each other, and that no other file includes, one is compiled: the
  chosen main file, else the first `.bas` in the tree.
- A file that is missing on disk stays in the list, so the build reports it.
- Files are scanned as they are on disk, not with unsaved changes.

The tree shows `.bas` files that are not compiled, and excluded folders, in grey, so it is visible what goes into
the program.

**Resource scripts.** Each `.rc` of the project that isn't excluded is compiled when building for
Windows, and ignored for other systems. The tree shows an excluded one in grey. They follow the modules
in the command of the link, and in one call. A project with one module and a `.rc` is built in one call.
In a static library they are of no use: the program that links it doesn't get the resources (tested).

### Build settings

| Setting | Key in the `.fbp` | fbc | Per target |
|---|---|---|---|
| Main file | `main` | `-m` | no |
| Output type: executable, static library, dynamic library | `type` | `-lib`, `-dll` | no |
| Build with: FBIde, `fbc` in one command, `fbc` with the main file only, GNU make | `method`: `steps`, `oneCall`, `mainFile`, `makefile` | – | no |
| Use the `#Cmdline` options in the main file | `cmdline` | `-z nocmdline` when off | no |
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
| For make: the makefile, arguments, and the rules to build, run and clean with | `makefile`, `makeArguments`, `makeBuild`, `makeRun`, `makeClean` | – | yes |

**Targets.** The project has any number of targets, at least one, which the user adds, copies,
renames, removes and sorts. A new project has Debug (`-g -exx`) and Release (`-O 2`), and
Debug is chosen. All targets make the same type of output.

- Each target has all of its settings itself. What its page shows is what is built, and an empty field
  means what `fbc` does without it. A copy is the way to get one with nearly the same.
- A target has a name that is unique, ignoring case, and can be a folder name, as `<$target>`
  stands for it. Its id stays when it is renamed.
- There are no settings per system. A project that needs other libraries on Linux has a target
  for that. Often it needs none, as `#ifdef __FB_LINUX__` with `#inclib` in the source does it.

Of flags that exclude each other the dialog keeps one. A define or a flag in the template of the
compiler configuration can't be taken back by a project.

**Order** of the arguments: those of the compiler configuration's template that stand
before `<$file>`, output, window type, defines, include folders, libraries, library folders,
options for the tools, flags, files, and what the template has after `<$file>`.

**System.** The compiler tells which one it builds for. It is asked with the `-target` and `-arch`
of the compiler configuration's template, so that cross-compiling works. It decides the name of
the output and whether the window type is used.

- Names are such as `win64`, `win32`, `linux-x86_64`, `darwin-x86_64`, `dos` and
  `freebsd-x86_64`. Cygwin counts as Windows, the other BSDs as FreeBSD, and any other
  system as Linux.
- The answer is remembered per compiler, `-target` and `-arch` until FBIde ends. A build that
  starts before it is there waits, and Stop ends the waiting.
- Without a usable answer it is the system that FBIde runs on. `<$system>` is then
  `win64`, `win32`, `linux`, `darwin` or `freebsd`.
- `-arch` in the flags of the project is allowed, as it also selects the processor. It
  doesn't change `<$system>`.

**Names of the output:** `name.exe` on Windows and DOS, else `name`; `libname.a`;
`name.dll`, `name.dxe` on DOS, `libname.dylib` on macOS, else `libname.so`.

**Paths** are relative to the project root, use `/`, and `fbc` runs in the project
root.

**Tags** are replaced in all texts and lists: `<$target>` with the name of the target,
`<$system>` with the name of the system, such as `win64`, and `<$name>` with the name
of the output without folder and extension. In the setting for the name itself, `<$name>` is
the name of the `.fbp`, which is also the default.

**Refused flags**, because FBIde sets them or because they break the build: `-c`,
`-o`, `-x`, `-m`, `-a`, `-b`, `-lib`, `-dll`, `-dylib`, `-r`, `-rr`, `-pp`, `-print`,
`-prefix`, `-target`, `@file`, a `.bas` file, which fbc would take as the main file, and an
option without its value, which would take the next flag as that.
`-target` belongs in the compiler configuration. A build stops when any target has
one of them, also a target that isn't used, and the message names the flag and the reason. The
value of an option isn't checked.

**Run** starts what was built last, as long as a build would still make the same. After a
change of the settings, the main file, the target, the compiler configuration or its
command, it asks to compile first. The same after a build during which one of them changed. Going
back to what was built makes it valid again. When the folder to run in doesn't exist, FBIde says
so and doesn't start the program.

**Run parameters** are asked for by *Parameters*. A project has its own, in `options.ini`.
Standalone files share one text, which is gone when FBIde ends.

### Compiler configuration

Each target has one, chosen in Project Settings. Without a choice it is the active one of
FBIde. The choices are stored per user, never in the `.fbp`,
because names like `cfg-2` mean something else on another machine.

Its command template is used as it is: `<$file>` is replaced by the arguments that
FBIde makes, so flags and wrappers in the template keep working.

A configuration that was deleted, or that this computer doesn't have, is replaced by the active one, as
for a standalone file.

**One dropdown in the toolbar** picks what the next build uses. It shows the targets
while a project is open, and else the compiler configurations for the active file. The same with the setting
that puts the configurations into the status bar: field and menu have the targets for a project.
Before it is the one with the [project to build](#project-to-build), when there are several.

### Incremental and parallel build

A build has five steps: run the command *before*, plan, compile, link, run the command *after*.

A module is compiled when any of these is true. The first one is the reason in the log:

- there is no record of a successful compile;
- the compiler differs (path, size or time of `fbc`);
- the command line differs from last time;
- its object is missing, or has another time or size;
- the source, or a file it included last time, has other content or is gone.

A resource script is a step like a module. As nothing lists what it uses, FBIde looks itself: every word
or quoted text in it that names a file, relative to its folder or to the project root, counts as
included. So do those in a file that it names after `#include`.

Content is compared by time and size first, and by hash when those differ. So a
`git checkout`, or a script that writes the same `version.bi` again, doesn't cause a
rebuild. Files in the compiler's own `inc` folder count like all others: many people copy
libraries there, and the 38 files of `windows.bi` cost 1 ms.

The program is linked when

- a module was compiled, or the last link was not completed;
- the command line changed, which has the list of objects, or the command *after*;
- the output is missing, or has another time or size, for example as another target
  wrote it; the same for the import library of a dynamic library on Windows;
- a library file in a library folder (`-p`) or in the project root, where `fbc` searches as
  well, was added, removed, or has another time or size. The same for a file that the flags
  name. There is no hash for these, as linking again is quick. In a folder, what the projects of this build
  write doesn't count: two libraries that search the folder where both go would link again for ever. Those that
  are linked are watched by their path. So a project has to list each one whose library it uses.

**Doubt means compile.**

- The time a build starts is taken from a file that it writes, so it is the clock and the unit
  of the file system. A file with that time or a later one can change again without that
  showing. Its content is compared by hash each time.
- After a compile, the files that the record knew must have the time and size that they had when the
  build was planned. The same content isn't enough: saving a file empties it first, and `fbc` may
  have read it then. A file that nobody knew before must have a time before the start of the build.
  If not, the module isn't recorded and is compiled again by the next build.
- An object, output or import library counts only when its time is not before the start of the build,
  also in one call. `fbc` may write to another place, for example with `-x` in a `#cmdline`, and then
  a file with that name isn't ours. In steps that is an error. In one call Run has nothing to start.
- All modules in the record were compiled with the same content of an included file. So what
  has to be compiled leaves the record when the build is planned, not when it is compiled.
- Two FBIdes must not build in the same folder at the same time. There is a lock for that, held until
  the last compiler has ended, also in one call. A build locks the folders of all its projects first.

**Not noticed**, so it needs *Rebuild*:

- a new file that hides an included one, as `fbc` finds it earlier. Make and Ninja have the same gap;
- a library found through `#libpath`, or in the compiler's own folder;
- a file with other content but the same time and size, when a tool sets the time back;
- an include that nobody knew before, when it is replaced during the compile by a file with an old time;
- a file that `fbc` doesn't list, such as one that `.incbin` in an `asm` block reads;
- another compiler, when the template names it instead of using `<$fbc>`;
- in a resource script: a file whose name comes from a macro, one that was missing when the script was
  compiled, one that a file in the compiler's `inc` folder names, and one whose name starts with two
  slashes, as asking another computer can take seconds. Neither is a name without quotes that starts with
  a digit and has no dot, as scripts can have very many numbers. A word that names a file by chance only causes
  a compile that wasn't needed;
- a file that a command before or after the build reads. *Before* runs each time, *after* only
  after a link.

**Objects** are in one folder and named `<name>-<id>.o`. The name is for people who read messages of
the linker. The id tells files with the same name apart, and stays when a file is renamed or
moved. An object of a file that isn't compiled any more stays until *Clean*, and isn't linked.

**Cost** of a check without changes, in a release build: 30 ms for 200 modules that include
100 files each, 680 different ones in all. 20 ms of that is asking for the time of each file.
Reading the record is another 5 ms.

- As many compiles at once as the processor has threads. Adjustable in FBIde's
  settings, page Compiler, as it depends on the machine (`processes` in `[build]`, 0 for automatic).
- They are started bit by bit, 20 ms at a time with a pause of 10 ms, as starting one blocks the UI for about
  6 ms, and wxWidgets can't do it on another thread. On Windows they run with a lower priority than FBIde.
- **All other work is done on a background thread**, as many users have old computers, where it takes much
  longer than in the measurements here: planning, reading what each compiler has made, the record, the output
  folder with copies of libraries, and Clean.
- An error in one module doesn't stop the others. Linking is skipped.
- A module is recorded only after success, so an interrupted build is never taken as
  complete. The record is saved however the build ends, so the next one goes on from there.
- **Stop** ends the running compilers with their children and starts no more. Closing the project
  or FBIde does the same, but a program that runs goes on when only the project is closed. On
  Windows the processes of a compiler are in a job object, on other systems in a process group.
- The project can be edited, changed and saved during a build. The build goes on with what was
  planned, and the next one sees the difference.

Measured on Windows with 32 threads: 200 modules that include 80 files each, fbc 1.10.1, release
build of FBIde.

| Build | Time |
|---|---|
| First, or after a change in an include that all have | 5 to 19 s, with the same program on the same computer |
| After a change in one module | 1.8 s |
| Without a change | below 0.1 s |
| In one call | 120 s |

The longest time that the UI was blocked in a first build, and how often it was more than 50 ms. *Before* is
without the background thread and with the log in a window, measured on the same day:

| | Messages, before | Messages | Log, before | Log |
|---|---|---|---|---|
| Without warnings | 0.15 to 0.16 s, 13 times | up to 0.06 s, 0 or 1 times | 0.15 s, 17 times | up to 0.08 s, 0 to 7 times |
| 2,000 warnings | 0.22 s, 14 times | 0.05 s, in half of the builds once 0.23 s | 0.37 s, 20 times | 0.10 s, 10 to 15 times |

What is left is starting the compilers and drawing the new lines.

### Other ways to build

*Build with* in the project settings has four entries:

| Entry | What runs | For |
|---|---|---|
| FBIde build system | The steps above, only for what has changed | Most projects |
| fbc: the whole project in one command | One `fbc` with all modules and `.rc` files | Code that depends on `__FB_OUT_EXE__` and its siblings |
| fbc: only the main file | One `fbc` with nothing but the main file | Projects that include all their files, or name them in a `#cmdline` |
| Makefile | `make` | Projects that have a makefile |

The two in the middle always compile everything, and stop at the first file with errors. A project with one module
that uses no other project is built with a single call too. It is quicker, and those macros have the values that
the author expects.

**Only the main file.** All settings for `fbc` count: flags, defines, folders, libraries, output. The project decides
nothing about which files are built. So *Exclude from Build* is off, what was excluded before doesn't matter, and `.rc`
files are not passed on. The tree shows the main file and what it includes as built. A library needs a main file, too.

**`#cmdline`.** In a single call it decides more than the settings do. Unless *Use the #Cmdline options* is off, FBIde
asks `fbc` before each build and *Clean* what the main file has, and takes the type and path of the output, the
window type and additional files from there. So Run, Clean and projects that use this one find the output. It only
asks when a file of the project has the word in it. Off, `fbc` gets `-z nocmdline`, so that both ignore it. It also
asks in the background when the project is loaded, its settings change or a file of it is saved, for the tree and the
commands, and when the settings open. The dialog shows all options, and greys the fields that they replace.

An `fbc` before 1.09 is not asked. Which `#cmdline` counts can depend on defines and so on the target. The
dialog has the answer for the chosen one. **Not covered:** `-o` in a `#cmdline`, and an answer that depends on `-c` or `-pp`.

**Makefile.** FBIde runs `make [-f makefile] [arguments] [rules]` in the project folder. The rules:

| Command | Rule in the settings | Without one |
|---|---|---|
| Build | *Build rule* | The first one of the makefile |
| Run | *Run rule*. It gets the run parameters as `ARGS=...`. There is no question whether to compile, as make does that | FBIde starts the program that is on the *Output* tab |
| Clean | *Clean rule* | `clean` |
| Rebuild | Clean, then Build | |

- `FBC=<$fbc>` is the first argument in a project that is switched to make. So `$(FBC)` is the compiler that the user
  chose, whatever the makefile sets. The path has slashes, and quotes when there is a space in it.
- The environment has the same `FBIDE_*` variables as for the commands, for example `$(FBIDE_TARGET)`.
- Its output is read like that of `fbc`, for errors and warnings. *Entering directory* and *Leaving directory* say
  which folder a file name starts from.
- FBIde looks for `make`, `mingw32-make` and `gmake` in `PATH`. The settings of FBIde have a field for another one, on the
  *Compiler* page, `[build] make` in the configuration. When there is none, a message offers to open that page.
- *Compile File*, *Exclude from Build* and the main file are off. Flags, defines and libraries are the business of the
  makefile, so these fields are off. The include folders are still used for IntelliSense.
- When a project uses one with a makefile, its output must be where its *Output* tab says.
- There is nothing that writes a makefile.

The record then has the output only, for *Clean*. What it says about modules stays.

When projects use each other, those with one module are built in steps too. Else each build would make the
libraries again, and with them everything that uses them. So a `#cmdline` with options for the linker has no
effect there. *Build with* still counts, at that price.

### Feedback

- **Status bar:** `Compiling 3 of 12: src/util.bas`, with the file that takes longest so far, then
  `Build failed: 2 errors, 1 warning (1.4 s)` or `Build done: 3 files compiled (1.4 s)`. Nothing
  for a standalone file.
- **Progress bar** at the end of that text, after 0.3 s, so that it doesn't flash for a quick build. It has the
  share of the steps that are done. With several projects each gets an equal part, as the steps of the later
  ones aren't known yet. While there is nothing to count, it only moves: during the plan, for a standalone
  file, and in one call.
- **Output list:** errors and warnings with an icon, grouped by module, shown as soon
  as that module is done. A failed link names the source file, not the object file.
  With debug information the linker also knows the line. The file is shown relative to the root of the open
  project, such as `src/net.bas` or `../engine/draw.bas`, and absolute on another drive. For a standalone file
  it is relative to its folder, or absolute when it isn't in there. The list keeps the whole path for the
  double click, and its column grows with the texts.
- **Messages of gcc and the assembler**, which `fbc` uses for files that it makes and then deletes. An error in
  such a file, for example in an `asm` block, is shown for the module that it was made from, without a line. A
  warning is only in the log, as it is about C code that the user hasn't written: a build of the FreeBASIC
  compiler with `-O 2` has 56 of them. When gcc names a source file, as it does with `-g`, the message is
  like one of `fbc`. Code and notes that gcc adds to a message are only in the log.
- **Compiler log**, a tab next to the output list. View > Show log or a right click on the list goes there. The
  output pane opens by itself for messages only, with the list, and never changes the tab that the user sees.
  For each step the log has one line, then the command in grey, then what the compiler wrote, with errors and
  warnings in colour. A double click on a message opens the file. The last line is that of the status bar. It
  scrolls along unless the user has scrolled up or selected something. See the [example](#example-of-the-log).
- **Jump to the first error**, not to a warning, once per build. Not when the user has typed,
  moved the caret or gone to another file since the build started.
- **Commands:** status bar and log have `Before the build: tools\make-version.cmd`. The log has
  what it writes while it runs, its exit code and time. When it fails, status bar and output list
  say which one did, with the exit code. The list then has the errors that the command wrote in the form of
  `fbc` or gcc, 100 at most, or else its last 5 lines. Relative names start at the project folder, so a file
  can be opened when a tool in another folder writes the full path.
- **Nothing to do** is reported as `Up to date`.
- **Several projects:** the progress starts with the name of the project, such as `engine: Compiling 1 of 3:
  draw.bas`. The log has a title and the path of the `.fbp` before the steps of each. The summary counts all
  of them, without the files of those built in one call.

#### Example of the log

```
Build: Demo (Debug)
[1/3] src/util.bas (0.2 s) - changed: inc/util.bi
"C:\FreeBASIC\fbc64.exe" -showincludes -c -g -exx -o .fbide\build\d4Rb9nW\obj\util-k3Lm8Xc.o src\util.bas
src\util.bas(3) warning 1(1): Passing scalar as pointer
[2/3] main.bas (0.3 s) - changed: inc/util.bi
"C:\FreeBASIC\fbc64.exe" -showincludes -c -m main -g -exx -o .fbide\build\d4Rb9nW\obj\main-p9Tn2Hd.o main.bas
[3/3] Linking bin/Debug/demo.exe (0.4 s)
"C:\FreeBASIC\fbc64.exe" -x bin\Debug\demo.exe -g -exx .fbide\build\d4Rb9nW\obj\main-p9Tn2Hd.o ...
Generated file: C:\Projects\demo\bin\Debug\demo.exe
FBIde 0.5.3, FreeBASIC Compiler - Version 1.10.1 (2023-12-24), built for win64 (64bit), Windows 11
Build done: 2 files compiled, 1 warning (0.8 s)

Run: demo.exe
"C:\Projects\demo\bin\Debug\demo.exe"
Exit code: 0 (5.3 s)
```

`FbcOutput` reads the messages. A file or folder name may contain parentheses, such as
`d (x86)`, and the line number may be missing. `ResourceScript` reads those of GoRC, which have several
lines, and those of `windres`, which other builds of `fbc` use. **Not tested** with `windres`.

### Commands

While a project is open, all of them work with the project, whichever file is active, also a standalone one. So a
standalone file can't be compiled then: it needs another window, or the project closed.

| Command | In a project |
|---|---|
| Build, Build & Run, Run | The project |
| Rebuild *(new)* | Clean, then build. The projects it uses are only brought up to date |
| Clean *(new)* | Delete objects, record and output of the chosen target. Not in the projects it uses, and not the copies of their dynamic libraries |
| Compile File *(new)* | Look for errors in the active `.bas`, with the settings of its own project. No link, and nothing is recorded |
| Stop | Ends all running compilers and scripts |
| Quick Run | Not available: it runs a copy of one file, which isn't the program |

They are in the Run menu. The toolbar has buttons for Build, Run, Build & Run and, only without a project, Quick Run.
Rebuild and Clean have icons too, so they can be added to `toolbar` in `layout.ini`, and show only with a project.
The top item of each project in the tree has Build, Build & Run, Run, Rebuild and Clean in its menu, and makes that
project the one to build. In the code, Build is still `CommandId::Compile`.

Libraries can only be compiled, not run. Rebuild, Clean and Compile File are off for a standalone
file.

#### Project to build

A project that uses others is a workspace. The toolbar then has a second dropdown with all projects of the tree,
which picks the one that the commands work with. At first that is the open one.

- The chosen one is built and run **as if it were open itself**: with its own targets, compiler configuration and run
  parameters, which come from its own `options.ini` and are stored there. The dropdown with the targets has its targets.
- The first time, when it has no `options.ini` yet, it gets the target with the same name as that of the open project.
- The choice is stored in the `options.ini` of the open project, as the id in `[dependencies]`. When that
  project is gone or can't be loaded, the open one takes its place.
- The projects that it uses are built with it, as always. The open one isn't.
- Choosing another one doesn't stop a build. When the project that is built leaves the workspace, its build ends.
- **Compile File** and IntelliSense use the settings that a file has in a build of the chosen project, or in one of
  the open project when the chosen one doesn't use the file.
- Tabs, session and tree stay those of the open project.

**Run needs a build that succeeded.** When the last build failed or was stopped, Run asks whether to
compile first, as when nothing was built yet. Else an older program would start without a word.
The same goes for a standalone file. A quick run changes nothing for Run, as it makes another program.

**Clean never deletes a file that isn't ours.** The name of the output comes from the `.fbp`, which
may be from someone else and can point anywhere. So the output and its import library go only when
their time and size are those that the record has for the last build of this target. Else they stay, and the status bar names one. In the build folder Clean deletes `obj`,
`record.txt` and `started`, and the folder itself when it is empty then. So it asks nothing. When a
file can't be deleted, for example as the program runs, there is a message, the record stays for the
next try, and Rebuild stops. What a link left that was stopped stays, too.

**Compile File is off for a `.bi`.** An include has no meaning without the files that include it.
Build checks it with these.

When another FBIde builds the project, Build, Rebuild and Clean say so and do nothing.

Without a project the active file builds by itself. When it is one that
can't be compiled, such as a text file, the commands are off.

Unsaved files are saved before the build, after one question for all
of them. A setting turns the question off. That includes files of no project, as the build may use them: an include
from another folder, or a C file that a command compiles. Only a file without a name stays as it is.

### Projects that use other projects

One `.fbp` makes one output. A project lists the projects it needs, in `[dependencies]`. They may be anywhere,
also outside the project root.

- They are built first, and before them the ones that they use. One project after the other: the modules of
  each are compiled in parallel already, so building projects side by side would save little. A project that is
  reached in several ways is built once.
- All use the compiler configuration of the project being built, and the target with the same
  name, ignoring case, or their first one when there is none.
- A `.fbp` that is missing or damaged, or a loop, stops the build with a message that names the projects.
- Everything that can keep one of them from being built comes before the first one is: refused flags, unsaved
  files, the main file, the locks, commands that Windows can't run. Only what depends on the
  files is checked when its turn comes, as a command can make some.
- Two projects that would write the same file aren't built, and a message names both and the file. That can be
  an output, an import library, or a dynamic library that is copied next to an output.
- A dependency whose path starts with two slashes or backslashes, such as `//server/share/a.fbp`, can't be used,
  neither when the project is opened nor in a build. Looking for it blocks FBIde for many seconds when that
  computer is off. Else Windows logs in there, on a server that the author of a cloned project has chosen. The
  message says to connect a drive letter. A relative path works also when the project itself is in such a folder.
  For the same reason FBIde skips such include folders where it searches by itself: for the modules, and for
  IntelliSense. `fbc` gets them in a build.
- The loaded ones are kept for the next build as long as no `.fbp` among them has another time or size, so not
  all their sources are searched for includes again.
- When one fails, those after it aren't built. **Stop** ends the whole build. So does closing the project, or
  changing its settings meanwhile.
- When a library was changed, only what changed there is compiled, and who uses it is linked again. When a file
  in its public include folders was changed, whatever includes it is compiled.

| Output of the dependency | What the user of it gets |
|---|---|
| Static library | Linked, together with the libraries that it uses |
| Dynamic library | Linked, and copied next to the output when it differs, with the dynamic ones that it uses |
| Executable | Only built first, e.g. a tool that generates code |

A library has two more settings, *Public include folders* and *Public defines*. They
apply to the projects that use it, also through other libraries, so these don't repeat them. They
don't apply to the library itself. The folders come after the project's own ones, and those of a library before
those of the ones that it uses. Of two defines with the same name the nearer one counts, first of all the own.
Only those under *Defines* count as own ones here: a `-d` in *Other options* loses to a public define, as it
comes before that in the command line.

- Libraries are linked by their path. A static library isn't linked with the ones that it uses: whoever uses it
  gets them instead, with its library folders. A dynamic library has its static ones in it, so its users don't
  get these. Only the folders under *Library folders* are handed on, not a `-p` in *Other options*.
- On Windows the import library of a dynamic one is linked. Elsewhere it is found by folder and name, and on
  Linux and FreeBSD the program looks for it in its own folder (`-rpath=$ORIGIN`). **Not tested** on Linux,
  FreeBSD and macOS.
- A build has a private copy of each dependency: a `Project` loaded from its `.fbp`, which gets target and compiler
  configuration in memory. So all functions that use the chosen target work for it. The copy never writes
  a file, and its own choice in `options.ini` doesn't count, unless it is the [project to build](#project-to-build) itself.
  Its build folder is the
  one that it has when it is opened itself, so nothing is compiled twice.
- A library without modules, which has only include files, can't be built. Its folder belongs into the include
  folders of the project then.
- Give a library an output folder with `<$target>`. Else Debug and Release write the same file, and going from
  one to the other links everything again.
- Two projects in the same folder should have different session files. Else they share the build folder, and
  compile more often than needed.
- Resources in a static library get lost, as the linker takes only what something refers to.

#### In the tree

The project tree has one top item per project: the open one, then each one that it uses, once. They are flat,
not nested: first its own dependencies in the order of their paths, then what those use. The used ones are closed
until the user opens them. A project without dependencies looks as if there were nothing of this.

One that can't be loaded is shown in red with its path, in its place, like a missing file. A double click
says why. It has no menu. FBIde tries again when the user comes back from another program and with each change of a project.

- **Files and folders** of a used project work like those of the open one: open, add, new, rename, remove, delete,
  drag, exclude, main file, settings. Nothing can be dragged from one project to another. The menu of
  its top item also has *Open Project*, which opens it in place of the open one.
- **Its settings dialog** leaves out *This computer* and the compiler configuration, as a build takes neither
  from it. The [project to build](#project-to-build) has both. Nothing is written to the `options.ini` of a project
  before it is chosen as that.
- **Its `.fbp`** is saved after each change, like that of the open project. When another program has changed it, the same
  question comes with its path, and *Load from Disk* loads only this project again. Its open files without unsaved
  changes take their type, encoding and line endings from there. A `.fbp` of a used project that is gone isn't written again:
  with the next change FBIde notices, and shows it as missing. After each change the open
  project loads its private copies again, so the next build and IntelliSense have it at once.
- **A file belongs to the first project that has it**, in the order of the tree. There is one tab for it, wherever it is
  opened. When the projects, their order or their files change, the tab moves to the project that is the first one then. Only
  a file that has two names on disk can have two tabs. Type, encoding and line endings are stored in each project that has
  the file and is in the tree, when the file is saved or they are chosen.
- **Compile File** and IntelliSense use the settings of the file's own project, with the target and
  compiler configuration that it has in a build of the project to build.
- **When the open project doesn't use it any more**, it leaves the tree. Its open files stay open as
  standalone ones, unsaved changes included. A standalone file that belongs to a new one moves into it.
- **Renaming, moving or deleting** in FBIde: all projects in the tree follow, also when it is a `.fbp` or a folder around it.
  The paths in `[dependencies]` are changed, and a project that was deleted is taken out of there. A project can't follow a
  file out of its root folder, or to a place where it has another one. It keeps the old path, which is missing then, and a tab
  of the file goes to the project that has it now, or becomes a standalone one.
- **Closing** the open project closes all. Before anything is closed, it asks for each unsaved file of all of them, as
  it does for one project. *Cancel* keeps everything open.

A file from Explorer or another instance of FBIde waits while a dialog is open. A project would close the one that the dialog
works with.

The session is that of the open project. It has the open files of all, see
[project-file-format.md](./project-file-format.md#session-file--per-user-runtime-state).

### Commands before and after the build

One command line each, for the shell of the system. Anything longer goes into a script file. Each
target can have its own. They belong to Build, Build & Run, and Rebuild of a project, and not to
Compile File, Clean, Run or a standalone file.

- They run in the project root, with the environment of FBIde and these variables. Paths are absolute.

  | Variable | Value |
  |---|---|
  | `FBIDE_PROJECT_DIR` | Project root |
  | `FBIDE_OUTPUT` | The program or library |
  | `FBIDE_TARGET` | Name of the target |
  | `FBIDE_SYSTEM` | As for `<$system>` |
  | `FBIDE_FBC` | The compiler |

- *Before* runs on every build, before FBIde looks for modules and changes, so it can generate sources.
- *After* runs after a link that succeeded, and not when the output is up to date. The build is only
  recorded after it, so it may change the output. When it fails or is stopped, the next build links and
  runs it again. *Clean* deletes the output as the command left it, unless FBIde was closed meanwhile.
- A result other than 0 fails the build.
- **Stop**, and closing the project or FBIde, end the command and all that it has started.
- When settings, target or main file change while *before* runs, the build stops and says so, as the
  command ran for something else. During *after* the build goes on, but Run doesn't start the output.
- A command can't read input. One that asks for something gets an end of file.

**Shell.** On Windows `cmd.exe`, by its full path from the system, as the project could have one of its
own. With `/D`, so without the AutoRun commands of the user, and with `/S`, so that quotes in the command
work. wxWidgets gives a process two pipes, which loses the order of output and errors. So one `cmd`
joins them and starts a second one with the command, which it gets in the variable `FBIDE_COMMAND`. That
costs about 10 ms. Elsewhere it is `/bin/sh -c`. **Not tested** on Linux and macOS.

**Encoding of the output.** On Windows, programs without a console write in different code pages
(measured): `cmd` and PowerShell in that of the console, such as 850, Python and `fbc` in that of Windows,
such as 1252, Node in UTF-8. Nothing tells which one it is. So each line that is valid UTF-8 is read as
that, and any other one in the code page of the console. Umlauts of Python and `fbc` are wrong then.

**Much output.** The log gets the first 500,000 characters, then only the last 50 lines and how many were
left out.

**Network folders.** `cmd` can't run in a folder such as `\\server\share`, and would use that of Windows.
So a project there that has commands isn't built, with a message.

**Long commands.** `cmd` ignores a line with more than 8191 characters, and takes a variable with a longer
value as empty, both with 0 as the exit code. So on Windows a project isn't built when a command or a
value has more than 8000. When values make a command too long, `cmd` fails and so does the build.

FBIde doesn't ask before it runs the commands of a project for the first time. Building runs code from the
project anyway, and whoever opens a project is expected to know what it does. See
[decision 6](#decisions).

### IntelliSense

`#include` lookup and `#ifdef` branches follow the include folders and defines of the chosen
target, and the system it is built for. Relative folders start at the project root for project files, not
at the folder of the source file as for standalone ones. Files are searched for in the
order that `fbc` uses: folder of the including file, project root, `-i` folders, `inc` of the
compiler. Defines and folders with `-d` and `-i` in the flags count too.

What the project gets from the libraries it uses counts as well. Their `.fbp` files are read when the project
is opened, when its settings, target or compiler configuration change, when one of them is changed in the
tree, and when a build starts. A change made elsewhere is seen then. One that is missing or damaged is left out without a message.

A file of a used project has the include folders and defines of its own project.
All open documents share one set of defines and folders, the sum of what each one has. So a
define of the project is also seen in a standalone file that is open next to it.

## Project Settings dialog

Looks like FBIde's own Settings dialog: a notebook, bold group titles with a line below,
labels in front of fields, OK and Cancel. Dense, no wizard, no hidden pages. Code::Blocks
is the reference for how options are arranged, not for how they look. It is about as high as FBIde's Settings and can be made larger. Then the list
of flags grows.

Built from `Panel` and `Layout` (`src/lib/ui/controls/`), like
`src/lib/settings/panels/`. The dialog edits a copy of the settings and assigns it on OK.

```
[ General ][ Build ]

General
  Project ────────────────────────────────────────────
    Name:                   [ snake game             ]
    Main file:              [ Automatic (main.bas)  v]
    Output type:            [ Executable            v]
    Build with:             [ FBIde build system    v]
    [x] Use the #Cmdline options in the main file
    #Cmdline in main.bas: -s gui -x snake.exe
  This computer ──────────────────────────────────────
    Run parameters:         [                        ]

Build
  +-----------+ Name: [ Debug      ]
  | Debug     | [ Compiler ][ Folders ][ Linker ][ Output ][ Commands ]
  | Release   | +---------------------------------------------------+
  | Win32 GUI | | Compiler configuration: [ FreeBASIC 64-bit      v]|
  |           | | +-----------------------------------------------+ |
  |           | | | Debugging                                     | |
  |           | | | [x] Add debug information ... [-g]            | |
  |           | | | [ ] Check errors at run time [-e]             | |
  |           | | | ...                                           | |
  |           | | +-----------------------------------------------+ |
  |           | | Other options: [                                ] |
  |           | | Defines, one per line:                            |
  +-----------+ | [ APP_VERSION=12                                ] |
  [+][=][x]     | [                                               ] |
  [^][v]        +---------------------------------------------------+
```

```
Dependencies
  Projects that this one uses:
  +----------------------+---------------------------------+-----------------+
  | Project file         | Name                            | Output type     |
  | ../engine/engine.fbp | My Engine                       | Dynamic library |
  | ../user/user.fbp     | Level Editor: Leads to a loop   | Executable      |   red
  | ../net/net.fbp       | The project file could not be ..|                 |   red
  +----------------------+---------------------------------+-----------------+
  [+][x][ New Project... ]
```

**General** has what applies to the project as a whole. *This computer* is stored in
`options.ini`, the rest in the `.fbp`.

**Build** has what can differ. The list on the left has the targets, with buttons
for add, copy, remove, up and down below it, like the list of configurations on FBIde's Compiler
page. The page opens with the chosen target. A target is renamed in the field *Name*. The last one can't
be removed.

- *Copy* asks for a name, with *Debug (copy)* as the offer. The copy has the settings and the compiler
  configuration of the original, and an id of its own. *Add* asks for a name too, and makes one without settings.
- Removing asks first. When the chosen target is removed, the first one is chosen.
- Nothing of this is stored before OK.

The tabs show what a build of the selected target uses.

- **Text:** a grey hint in an empty field says what is used without it, such as the folder of the program.
- **Dropdown:** the first entry is what is used without a choice.
- **Tooltip:** the tags, and what else can be in the field, such as the environment variables for commands. No
  texts on the pages explain them.
- **Compiler configuration:** one that was deleted in FBIde's settings, or that this computer
  doesn't have, is shown as *Not found, so the active one is used (...)*. It stays until another is chosen.

| Tab | Content |
|---|---|
| Makefile | Only with make, and then the first one: makefile, rules, arguments |
| Compiler | Compiler configuration, which is stored for this computer only; list of checkboxes for common flags; other options; defines |
| Folders | Include folders; library folders |
| Linker | Not with make. Libraries; options for linker, assembler and C compiler; window type |
| Output | Name; folder; folder to run in; for libraries the public folders and defines |
| Commands | Before the build; after the build |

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

**Dependencies** has the projects that this one uses, the same for all targets. *Add* picks a `.fbp`. It
refuses the project itself, one that is in the list, one that leads to a loop, one that can't be read, and
one on another computer without a drive letter, and says why. One that uses a project with such a problem can be added, and is shown in red with the reason.
The path is stored relative to the project root with `/`, and absolute only on another drive.

**OK** checks all targets. For a refused flag, an output name that can't be a file
name, or a target name that is empty, used twice or no folder name, it goes to the target and
field, says why, and the dialog stays open.

## New Project dialog

Two pages in a small dialog of system controls, without texts that explain them: a list with the
icon and name of each template, then name, location and build method, and what else the template asks
for. Wrong input is reported when Create is pressed, and nothing is lost by it.

- File > New Project creates a project and opens it. While one is open, *Use it in "..."* adds it to
  that one's dependencies instead.
- *Add New Project...* in the menu of a project in the tree, and *New Project...* on the page
  Dependencies, create one for that project to use. The static library is selected, and the location is
  next to the project.
- The main file is opened then, except for one created in Project Settings.
- Files that exist are never replaced. The dialog names them and stays open. When a file can't be written,
  those that were written before it are removed again.
- The kinds of projects are templates, folders with files to copy. See `../project-templates.md`.

## Storage

### In the `.fbp`, shared

```ini
[build]
main=d4Rb9nW
type=executable
[targets]
a4Tn8Rw=Debug
q7Lm2Xc=Release
v9Hs3Kd=Linux Release
[targets/a4Tn8Rw]
output=bin/<$target>
includes=inc "third party/inc"
defines=APP_VERSION=12 "TITLE=My app"
flags=-g -exx
[targets/q7Lm2Xc]
output=bin/<$target>
includes=inc "third party/inc"
defines=APP_VERSION=12 "TITLE=My app"
flags=-O 3
after=scripts\\pack.cmd
[targets/v9Hs3Kd]
output=bin/<$target>
includes=inc "third party/inc"
defines=APP_VERSION=12 "TITLE=My app"
flags=-O 3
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
- Only values that are set are written. The order in `[targets]` is that of the list.
- An FBIde that doesn't know a key drops it on the next save. So **`[build]`, `[targets]`
  and `[dependencies]` have to be settled before the branch is merged**, and from then on
  FBIde reads and writes all of these keys, also those that nothing uses yet. `format`
  can stay 1, as no released version has project files. Keys added after that need a
  higher `format`.

### In `.fbide/`, per user

```
.fbide/
├── .gitignore                    # contains "*"
└── snake/
    ├── session.ini               # tabs, carets, tree
    ├── options.ini               # project to build, chosen target, compiler configurations, run parameters
    └── build/
        └── a4Tn8Rw/              # id of the target
            ├── record.txt
            ├── started           # its time is the start of the last build
            └── obj/main-d4Rb9nW.o
```

- **`options.ini` rather than the session file:** the session is rewritten all the time
  and can be deleted without loss. These are choices the user made.
- **`record.txt` per target**, not one per project: a file may include different things in
  each. With another compiler configuration a target is compiled again, as the command differs.
- The folder of a target that was removed stays, as it may come back with another branch.
- New projects get `session=.fbide/snake/session.ini`. The folder of the session file is
  the project's folder for all of this.
- Our own `.gitignore` keeps objects out of git without touching the user's. The folder is hidden and not
  indexed, see [state folder](project-file-format.md#state-folder).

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
  the import library. `library .` is the project root. A hash of 0 for the command of the output
  means that it has to be linked again, and is there for *Clean* only.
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
| `BuildFlags` | Table of the flags with a checkbox; functions that read and change flags, and find refused ones | no |
| `BuildSettings` | Struct with the values of `[build]`, `[targets]` and `[dependencies]`; functions that replace the tags in a target and make the arguments for `fbc`. `Project` has the main file, as it follows changes in the tree | no |
| `ProjectOptions` | Struct with the values of `options.ini`; load and save | no |
| `FbcOutput` | Functions that turn compiler output into messages and included files | no |
| `BuildRecord` | Struct with what was built from what; reads and writes `record.txt` | no |
| `BuildPlan` | Functions that decide what to compile and link, and why, that record what is done, and that clean | no |
| `ResourceScript` | Functions that find the files a `.rc` uses, and read the messages of resource compilers | no |
| `SourceOptions` | Struct with what `#cmdline` says about the output; functions that read it from the answer of `fbc` | no |
| `SourceQuery` | Asks `fbc` for that | yes |
| `MakeCommand` | Finds make, and has the arguments to build, run or clean with | no |
| `BuildCommands` | Struct with the commands of a build and their variables, also those for make; a function for the call of the shell | no |
| `CommandRunner` | Runs one of these commands, with its output in the log | yes |
| `BuildReport` | Shows how a build goes: output list, jump to the first error, log, progress, summary | yes |
| `BuildRunner` | Runs the plan with several `AsyncProcess`; shows progress | yes |
| `BuildTask` | One `fbc` call for a standalone file, a project in one call, or Compile File; runs the program | yes |
| `ProjectDependencies` | Struct with the projects that one needs, in the order in which they are built, and what is wrong with them; the function that loads them | no |
| `CompilerManager` | Starts builds: questions, checks, locks, one project after the other, the command *before* | yes |

`describeBuild` turns the project into a `BuildRequest`, without a look at a file. `planBuild` gets that and the
record, looks at the files, and returns a list of steps with the commands to run. So the rules above can be
tested without a compiler, and planning works on another thread while the project is changed or closed. `BuildRunner` and `BuildTask`
have no common base. They share `BuildReport`, `CommandRunner` and the functions of `FbcOutput`.

Points to watch:

- **Threads.** `CompilerManager` has one `BackgroundWorker` (`utils`). It does one thing after the other, and hands
  each result to the UI thread. What it works with must not be used on the UI thread meanwhile, so it gets no
  `Project`, `Document` or `Context`: their data can change, and `Context::tr` isn't made for two threads. The
  build record belongs to it alone. After each such step `CompilerManager::canGoOn` looks whether the project is
  still there.
- **No synchronous `wxExecute` in a build.** It runs a nested event loop, which was behind the
  startup crash in issue 127. `CompilerManager::askSystem` asks for the system and the version
  without it.
- A process that fills its pipe waits until someone reads, and a pipe holds 4 KB on
  Windows. So `AsyncProcess` reads both streams every 10 ms while the process runs, and goes on for up to
  5 ms when there is more. That
  costs nothing for `windows.bi` with `-showincludes` (7 KB: 96 ms, and 97 ms on the
  command line), and about 25 ms for 150 warnings (9 KB: 80 ms, and 54 ms). With 50 ms
  between the reads it is 150 ms and 179 ms.
- `AsyncProcess` hands the output of a compiler over when it ends, and that of a command as it comes.
- `ProjectBase` asks for artefact and configuration per document. A `Project` answers
  the same for all of its documents, and for null when none is open.
- `WorkspaceManager` holds one open project, and next to it a live `Project` for each one that it uses, for the tree
  and the editor. `getProject` is the open one, `getProjects` all. `Document::getProject` can be any of them.
- Projects can have the same ids, when a project folder was copied. So a node is known by its id only together with
  its project.

## Phases

Each phase leaves FBIde usable. Details, acceptance criteria and state are in
[project-build-tasks.md](./project-build-tasks.md).

1. **Build a project.** Main file, choice of modules, output, compiler configuration. The
   whole project in one `fbc` call.
2. **Settings.** All build settings with targets, the dialog, IntelliSense.
   Projects are useful from here on, so this is the point to merge to `develop`.
3. **Build engine.** Only what changed, in parallel, with progress. Rebuild, Clean, Compile
   File.
4. **Commands and resources.** Before and after the build. `.rc` files.
5. **Dependencies.** Projects that use other projects: first building them, then showing
   and editing them in the tree.

### Command line

`fbide build snake.fbp`, `fbide run snake.fbp` and `fbide clean snake.fbp` are for scripts and CI, next to the
`format` command. They do the same as Build, Build & Run and Clean in the window, with the same code:

- They take the settings of FBIde, and the target, compiler configuration and run parameters that the user chose in
  the window. `--target Release` uses another target without storing it.
- They build the `.fbp` that is given, also when another project was chosen in the window to be built.
- The console shows what the log does, without the details unless `--verbose` is given. What the window shows in a
  message box goes to stderr.
- Nothing asks. Without a main file, compiler or make, the command fails with a message.
- The exit code is 0 or 1, and for `run` that of the program. The program shares the console with FBIde, so the
  `<$terminal>` of the run command is empty.
- Ctrl+C ends the compilers. A program that runs gets it itself.

On Windows `fbide.exe` is a program with windows, so a prompt doesn't wait for it. The output comes after the prompt,
and at the end FBIde sends Enter to the console to get a new one, as `format` and `--help` do. As a build takes longer
than those, it doesn't when the user has typed something meanwhile, which Enter could run, or when the shell waits, as
in a batch file. `run` shares the keyboard with the prompt. When that matters, or the exit code,
`start /b /wait fbide ...` waits, or `fbide ... | Out-Host` in PowerShell.
When there is no console at all, as the parent is another program with windows, the program of the user gets one of its
own. On Linux the commands need a display, as `format` does, since GTK starts first.

### Tests

Unit tests for each class without UI. In addition `BuildPlanFbcTests` builds small projects with
a real compiler. It is skipped unless the environment variable `FBIDE_TEST_FBC` has the path of one.
`ProjectBuildTests`, `ProjectCommandTests` and `ProjectDependencyTests` in `tests/ui` run whole builds with a
program that plays `fbc`. `ProjectDependencyFbcTests` builds projects that use each other with a real compiler,
and runs them. `ProjectMethodTests` and `ProjectMethodFbcTests` are the same for the other ways to build, with a
program that plays make and with the real one. `ProjectUsedTests` works with the used projects in the tree. `ProjectCommandLineTests` runs
the commands for the console without a main frame.

## Recommended additions

Not in the original request, included above: Debug and Release, include and
library folders, output type and name, window type, the other ways to build, Rebuild, Clean,
Compile File, files excluded from the build, `.rc` files, folder to run in, public
settings of libraries, IntelliSense that follows the project.

For later, each on its own:

- Export of the build commands as a script, for people without FBIde.
- Flags for a single file.
- Errors marked in the tree and in the editor margin.
- Minimum compiler version in the `.fbp`.

Left out: a scripting language, targets that inherit from other targets, and a debugger.

## Decisions

Accepted by the maintainer on 2026-12-23.

1. **All `.bas` files are compiled**, except `#include`d and excluded ones. Only the main
   file and files that the user marks would be safer for a folder full of small programs,
   but tedious for real projects.
2. **One output per `.fbp`**, with dependencies between projects, rather than several
   outputs in one `.fbp`.
3. **Flags of the compiler configuration apply to projects too**, as users expect from the
   toolbar. The price is that a project may build differently on another machine.
4. **`__FB_OUT_OBJ__` is acceptable** in projects with several modules, with a single call of `fbc`
   as the way out.
5. **Targets instead of fixed platforms and profiles.** With the project, the system and the
   target there would be three places a value can come from, which is hard to show. The price
   is more targets in a project that needs other settings on each system.
6. **No question before the commands of a project run**, decided on 2026-12-24. There was one that showed the
   commands and remembered the answer. Who opens a project knows what they are doing.
7. **Targets are independent**, decided on 2026-12-24. They inherited from *Default* first. It was hard to
   see where a value comes from and what a build uses. The price is that a change for all targets has to be
   made in each.
