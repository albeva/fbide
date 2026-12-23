# Scripting {#scripting}

`src/lib/script/` has a small, statically typed language with the syntax
of FreeBASIC, and a machine that runs it. The guide for people who write
scripts is `docs/scripting.md`. This page is for code that runs scripts or
gives them something to work with.

The engine knows nothing about FBIde. It uses standard types only, starts
no threads, and has no window. `ScriptCommand`, which is
`fbide script <file>`, is its first host.

## Pipeline

```
   source (UTF-8)
        │
        ▼
Lexer ──► Parser            tokens, then a tree (Ast.hpp)
        │
        ▼
Checker ◄── Environment     names, types and conversions, written into the tree
        │
        ▼
Generator                   bytecode (Bytecode.hpp), the tree is discarded
        │
        ▼
Machine                     one for each run
```

`Script::compile` does everything up to the bytecode and returns either a
`Script` or all errors. `Script::run` creates a `Machine`.

```cpp
auto environment = std::make_shared<Environment>();
addCoreLibrary(*environment);
addFileLibrary(*environment);
addProcessLibrary(*environment); // Scripts can start programs.

const auto script = Script::compile(source, environment);
if (!script) {
    report(script.error()); // std::vector<Diagnostic>
    return;
}
const auto result = script->run({
    .folder = projectFolder,
    .print = [&](std::string_view text) { output.append(text); },
    .cancelled = &cancelled,
});
```

A `Script` doesn't change. It can run several times and on any thread.
`print` and all functions of the environment are called on the thread that
called `run`. Set `cancelled` from another thread to stop a script.

## Providing names

`Environment` has everything that a script can use besides the language.
The library is registered in the same way as the names of a host.

```cpp
environment->constant("App.Version", "0.6.0");
environment->variable("Build.Profile", [&] { return profile; });
environment->variable("Build.Output", [&] { return output; }, [&](const std::string& value) { output = value; });
environment->function("Greeting", { "who" }, [](const std::string& who) { return "Hi " + who; });
environment->function("Define", { "symbol", { "value", "" } }, [&](const std::string& symbol, const std::string& value) {
    defines[symbol] = value;
});
```

The types come from the C++ function, so they can't differ from it:

| C++ | Script |
|---|---|
| `bool`, `std::int64_t`, `double`, `std::string` | `Boolean`, `Integer`, `Double`, `String` |
| `std::vector` of these, as a parameter | array |
| parameter `T&` | `ByRef` |
| `void` | `Sub` |
| `Status` | `Integer`, the code. A failure stops the script when it ignores the result |
| `std::expected<T, std::string>` | `T`. An error stops the script with that message |

Take texts that don't change as `const std::string&`, which doesn't copy
them. Arrays are always copied.

A function can take a `Call&` before the other parameters, to resolve paths
against the folder of the script, print, or see that the script was
cancelled. Several functions can have the same name when their parameters
differ. A wrong registration throws `std::invalid_argument`.

`Call::state<T>()` gives an object that belongs to the run, for what
functions have to remember. It is made when it is first used, and
`RunState::finish` is called when the script ends without an error. The open
files are such a state.

## Namespaces

Dots in a name put it in namespaces, which work like those of a script:

```cpp
environment->function("App.Editor.Open", { "path" }, open);
```
```freebasic
App.Editor.Open("main.bas")

Using App
Editor.Open("main.bas")
```

A namespace needs no registration of its own. It can't have the name of a
function, constant or variable.

Names of a script win over names of the host. So adding names doesn't break
scripts that exist. There is one exception, as in FreeBASIC: a name without a
namespace comes before those that a script gets through `Using`. So put new
names in a namespace.

## Saving compiled scripts

`Script::save` gives the bytecode as bytes, and `Script::load` makes a
script from them without reading the source again.

```cpp
auto script = Script::load(cached, source, environment);
if (!script) { // LoadError has the reason. The script has to be compiled.
    ...
    store(compiled->save());
}
```

`load` refuses when `compile` could give something else: the source, the
names, signatures, default values or constants of the environment, or the
version of FBIde differ. So a cache needs no rules of its own for when an
entry is out of date. A value that changes often should be a variable and
not a constant of the environment, as scripts read variables when they run.

A checksum finds damaged bytes, but not a file that somebody made to do
harm. Keep a cache in the user's own folder, never in the folder of a
project, which can come from somebody else.

Compiling takes about 0.1 ms for 80 lines. Within one process, keep the
`Script` itself: it can run any number of times.

## Statements of the language

`Open`, `Print #`, `Input #` and the other statements for files have syntax of
their own. The parser turns each into calls of functions that the library
registers with `Environment::statement`, for example `Print #1, a; b` into two
calls of `Print #`. Scripts can't use these names in another way. A host that
doesn't add the file library gets a language without files.

## Programs

`runCommand` and `runProgram` in `library/Process.hpp` start a program, pass on
what it writes, and wait for its end without a thread. `ProcessWindows.cpp` and
`ProcessPosix.cpp` have one implementation each. When the host cancels, the
program and those that it started are ended.

## Bytecode

A procedure is a list of fixed-size instructions for a stack of values and
a stack of references. A reference is a variable and the steps to a part of
it, not a pointer, so it stays valid when an array changes its size. Calls
of a script don't use the stack of the thread.

Copies of a `Value` share texts, arrays and records until one of them
changes. Read with `as`, and use `change` only to write: it makes a copy when
others have the same.

`ScriptBytecodeTests` show what the generator makes of each construct, with
`toText` from `ScriptBytecodeText.hpp` in the tests.

To add an instruction: add it to `Opcode` with its operands and effect on
the stack, to `Machine::execute`, to `describeOpcode` in the tests, and emit it
in `Generator`. Raise `kBytecodeVersion` in `BytecodeFile.cpp`, also when the
generator makes something else of a script, so that saved scripts from
before are refused. Debug builds assert that statements leave nothing on the
stacks.

## See also

- @ref format — the other command without a window.
- @ref architecture — how commands without a window start.
