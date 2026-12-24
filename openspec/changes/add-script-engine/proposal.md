# Proposal

## Why

FBIde projects will need custom tasks around a build: copy and rename assets, pack a release, generate a file. Shell commands do that differently on each platform, so a project needs a `.cmd` and a `.sh` for the same job. A small scripting language that reads like FreeBASIC lets FBIde users write such a task once, in a language they already know.

This change adds the language and the engine that runs it. Projects don't use it yet: project support is still in progress, and the engine doesn't depend on it.

## What Changes

- **A scripting language with FreeBASIC grammar.** Statically typed: a script is checked completely before its first line runs. It has `Boolean`, `Integer`, `Double`, `String`, records declared with `Type`, and arrays of all of these; variables and constants; `Enum`; `If`, `Select Case`, `For`, `While`, `Do`; `Sub` and `Function`; labels and `Goto`; `Print`.
- **One compatibility rule:** what is valid in both languages means the same in both. A FreeBASIC feature that scripts don't have is refused with a message that says so. It never does something else silently.
- **Records and dynamic arrays.** `Type` groups values, including strings, other records and arrays. Records are plain values: assigning one copies everything in it. They have no methods, no inheritance and no visibility. Every array can change its size. Unlike in FreeBASIC, arrays are values too: they can be assigned, returned by a function, and be in each other.
- **Dictionaries**, which FreeBASIC doesn't have. They look like arrays with a text, number or enumeration as index: `Dim ages(String) As Integer`, `ages("Ann") = 30`.
- **Namespaces as in FreeBASIC.** `Namespace` and `Using` keep the names of a longer script apart. A host puts its names into namespaces too, such as `Project.Files`, so more of them can come later without clashing with scripts.
- **Almost no syntax of its own.** Apart from dictionaries and arrays as values, scripts use only syntax that FreeBASIC has. What it lacks, such as `Split` or `Glob`, comes as ordinary functions. A few rules are relaxed, for example a procedure can be called before its definition.
- **Files and programs as in FreeBASIC:** `Open … For Input As #1`, `Print #`, `Line Input #`, `Get #`, `Close`, `Dir`, `Shell`, `Exec`, `Open Pipe`. They work the same on every platform, on any thread, and with a current folder and environment that belong to the script.
- **Bytecode and a small virtual machine inside the FBIde binary.** No LLVM, no `fbc`, no new dependency.
- **Checked scripts can be saved and loaded** as bytes, so a host can cache them. A saved script is refused when its source, the host or the version has changed.
- **A context provided by the host.** The application that runs a script decides what the script can see: functions, constants, live variables, arrays, records and enumerations, plain (`Glob`) or in a namespace (`Project.Files`). They are typed, and checked like the script's own code. The engine knows nothing about FBIde.
- **Scripts that stay loaded.** A host can call procedures of a script by name, with arguments and a result, while the script keeps its variables. Time and memory can be limited, so a script can also run on the thread of a window.
- **A standard library, provided the same way:** strings, conversion, maths, dates, sorting and other help for arrays and dictionaries, files, folders, paths and starting programs. A host can leave the parts for files and programs out. FBIde adds `Zip` and `Unzip`.
- **Failures stop the script.** When a script ignores the result of a file operation that failed, it stops with file, line and reason. A script that uses the result handles the failure itself.
- **`On Error Goto` as in FreeBASIC.** A script can send all errors to a label instead, for example to remove temporary files. `On Local Error` does this for one procedure. `Err` and `Erl` tell what happened and where.
- **`fbide script <file> [arguments]`** runs a script from the command line, and `--check` only checks it. This makes the engine usable and testable before anything in the GUI uses it.

Out of scope, each for a later change:

- Projects: `Project.*` and `Build.*` values, commands before and after a build, a menu of tasks, asking the user whether to trust a project's scripts.
- The editor: a file extension and document type for scripts, highlighting, completion, a debugger.
- `Random` files, `Lock`, devices such as `Open Com` and `Open Cons`, and input from the keyboard.
- Automating FBIde itself: which names FBIde provides, and which procedures of a script it calls. This change only makes both possible.

Not planned: classes, methods and inheritance, pointers (also to procedures), `#include`, the preprocessor, inline assembler, `Gosub`, `Resume`, compatibility with the older FreeBASIC dialects.

Classic-FBIde parity: the classic IDE had no scripting, so this is a new feature and parity is unaffected. Legacy formats: no `.fbt`, `.fbl`, `.ini`, `.lng` or `.fbs` change.

## Capabilities

### New Capabilities
- `script-language`: what a script can contain and what it means: types, statements, expressions, procedures, and what is refused.
- `script-host`: how an application runs scripts: the context it provides, checking before running, output, errors, cancelling and limits.
- `script-library`: the functions that come with the engine: strings, conversion, maths, dates, arrays, files, folders, paths, programs and archives.
- `script-cli`: the `fbide script` command.

### Modified Capabilities
<!-- none: format-cli, code-formatter and block-structure keep their behaviour -->

## Impact

- New `src/lib/script/`: lexer, parser, checker, bytecode, machine, environment, library. About 9,000 lines without tests.
- `src/lib/app/App.{hpp,cpp}`: the `script` subcommand and its help text, next to `format`.
- Reused: `DocumentIO` (decoding the script file), `ConsoleOutput`.
- Not reused: `StyleLexer` and `TreeParser`. Their keyword classes follow the user's keyword settings, and their tree has no expressions.
- New unit tests, sample scripts in `tests/data/script/`, and `docs/scripting.md` as the language reference.
- Platforms: Windows, macOS and Linux behave the same, including path separators and the order of file lists. Starting programs needs code for Windows and for POSIX systems. Script engine code stays within what the macOS 11.0 deployment target offers.
