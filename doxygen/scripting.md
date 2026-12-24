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
`Script` or all errors. `Script::run` runs it once, and `Script::start` gives an
`Instance` that stays, see [Calling a script](#scripting_calls).

```cpp
auto environment = std::make_shared<Environment>();
addCoreLibrary(*environment);
addFileLibrary(*environment);
addProcessLibrary(*environment); // Scripts can start programs.

const auto script = Script::compile({ .text = source, .origin = "Game: before compile" }, environment);
if (!script) {
    std::ranges::for_each(script.error(), show); // std::vector<Diagnostic>
    return;
}
const auto result = script->run({
    .folder = projectFolder,
    .print = [&](std::string_view text) { output.append(text); },
    .cancelled = &cancelled,
});
if (result.error) {
    show(*result.error); // std::optional<Diagnostic>
}
```

A `Script` doesn't change. It can run several times and on any thread.
`print` and all functions of the environment are called on the thread that
called `run`. Set `cancelled` from another thread to stop a script.

Many scripts can run at the same time, each on its own thread. They share the
`Environment` and nothing else, so the functions and variables of a host have
to allow calls from several threads when it does that. The library does.

`RunOptions` can also limit a script, without another thread:

- `timeLimit` counts for the main program and for each call on its own. The
  error has the code `TimeLimit`.
- `memoryLimit` counts what the values of the script use, and not the machine
  itself or what the host allocates. The error has the code `MemoryLimit`. A
  script can use about an eighth more for a moment. It is 512 MB when the host
  doesn't set it, and 0 is no limit.

Other limits are fixed: 10,000 calls inside each other, one million variables of
all active calls together, and 100 levels of blocks, calls and parentheses. A
thread needs a stack of 256 KB to compile and run a script, and 512 KB in debug
builds.

No error handler of the script gets these errors. A function of the host that
takes long has to look at `Call::isCancelled`, which is also true when the time
is over. One that makes a large value from a small one calls `Call::reserve`
with the bytes before that, or `Call::append` to make a text longer.

## Showing errors

Errors that `compile` finds and the one that stops a run are both a
`Diagnostic`. It has a copy of everything, so it can be kept, or sent to
another thread.

| Member | |
|---|---|
| `origin` | what the host gave as `Source::origin` |
| `position` | line and column from 1. Columns count bytes, like positions in the editor |
| `code` | a stable number for the kind of error. The message can change, the code doesn't |
| `message` | English, as valid UTF-8. `Fail` can make one with several lines |
| `calls` | only while running: the active procedures with their lines, the innermost first |

`toText` makes `<origin>(<line>,<column>): error: <message>` of it, with
the active procedures below. For the output console, the members are its
columns:

```cpp
void show(const Diagnostic& error) {
    console.addItem(error.position.line, static_cast<int>(error.code), wxString::FromUTF8(error.origin), wxString::FromUTF8(error.message));
}
```

- The engine doesn't look at the origin. When a script isn't a file, the host
  has to find the way back from the origin to the field itself.
- To check a script while somebody edits it, call `compile` and forget the
  `Script`. It takes about 0.1 ms for 80 lines, runs nothing, and calls
  nothing of the environment. The environment must have the same names and
  types as for the run, or `compile` reports names that exist later.
- Errors that only follow from another one are left out where possible. So
  after a correction, there can be new ones further down.
- A run ends with its first error. When a script is cancelled,
  `RunResult::isCancelled` is set and there is no error.
- `End 2` is no error. Look at `RunResult::exitCode`, which is also 1
  after an error.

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
| an enumeration | `Integer` |
| a type with a `HostRecord` | record |
| `std::vector` of any of these, also of another one | array |
| `std::map` to any of these, with a simple type or an enumeration as the key | dictionary. Not with `double`, as the map couldn't have `nan` as a key |
| parameter `T&` | `ByRef` |
| `Array&`, `Dictionary&`, `const Value&` | array, dictionary and value of any type |
| `ArrayView<T>` | array of `T` that the function only reads, without a copy |
| `ArrayEdit<T>&` | array of `T` that the function changes in place |
| `DictionaryView<T>` | dictionary with keys of the type `T` and any values, without a copy |
| `void` | `Sub` |
| `Status` | `Integer`, the code. A failure stops the script when it ignores the result |
| `std::expected<T, std::string>` | `T`. An error stops the script with that message |
| `std::expected<T, Raised>` | the same with a number for `Err`, or with `isFinal`, which no error handler gets |

Take texts that don't change as `const std::string&`, which doesn't copy
them. Arrays, dictionaries and records are copied, except for `ArrayView`,
`ArrayEdit`, `DictionaryView` and the three for any type. Results are moved, so
returning a large `std::vector` costs nothing extra.

In a call, everything of any type has the same type. The checker takes it from
the first array or dictionary, so a script can't add a `String` to an array of
`Integer`:

```cpp
environment->function("ArrayAdd", { "list", "value" }, [](const Call& call, Array& list, const Value& value) {
    call.reserve(list.memoryToHold(list.size() + 1));
    list.insert(list.size(), value);
});
```

When such a function has only one parameter by reference, it changes the
variable of the script itself. So adding to a large array takes no longer than
adding to a small one.

A function can take a `Call&` before the other parameters, to resolve paths
against the folder of the script, print, or see that the script was
cancelled. Several functions can have the same name when their parameters
differ. A wrong registration throws `std::invalid_argument`.

`Err` in a script is the number of the last failure. Functions that return a
`Status` set it, also to 0. Name others that should do so in
`Environment::setErrAfter`, or set `Call::lastError` in the function.

A script can have an error handler (`On Error Goto`), so a function that fails
doesn't always end the run. Leave everything in a state in which the script
can go on.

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

## Types of the host

A `HostRecord` describes a C++ type for scripts, once for the whole program:

```cpp
template<>
struct fbide::script::HostRecord<ProjectFile> {
    static constexpr auto kName = "Project.File";
    static constexpr std::tuple kFields {
        HostField { "path", &ProjectFile::path },
        HostField { "size", &ProjectFile::size },
    };
};

environment->variable("Project.Files", [&] { return project.files(); }); // std::vector<ProjectFile>
environment->enumeration<Mode>("Build.Mode", { { "Debug", Mode::Debug }, { "Release", Mode::Release } });
```
```freebasic
Dim first As Project.File = Project.Files(0)
Print first.path; Project.Files(1).size
Dim mode As Build.Mode = Build.Mode.Release
```

- An environment knows a record as soon as something in it uses the record. Use
  `Environment::record` for others.
- Scripts get copies. A script that changes a record gives it back with a
  function or by assigning to a variable of the host.
- A field can have any type that a variable can have. Fields that aren't listed
  have their default values after a script gives a record back.
- A variable of the host is read each time a script uses it, also in a loop. For
  a list that takes long to make, suggest `Dim files() As Project.File` and
  `files = Project.Files` in your documentation.

## Calling a script {#scripting_calls}

A script can stay loaded, so that the host can call its procedures. The
environment names them with their types. This gives a function for C++:

```cpp
const auto onSave = environment->procedure<void(const std::string&)>("OnSave", { "path" });
const auto canClose = environment->procedure<bool()>("CanClose", {});

auto instance = script->start({ .folder = folder, .print = print, .timeLimit = std::chrono::seconds { 1 } });
if (const auto result = instance.run(); result.error) { // The main program.
    show(*result.error);
}
if (instance.isLoaded() && onSave.isIn(instance)) {
    if (const auto result = onSave(instance, path); !result && result.error().error) {
        show(*result.error().error);
    }
}
```
```freebasic
Dim Shared count As Integer

Sub OnSave(path As String)
    count += 1
    Print path; count
End Sub
```

- A script doesn't need to have the procedure. One with other parameters or
  another result is refused by `compile`, with a message that shows the right
  one.
- Variables of the main program and open files stay between calls.
- An error ends only the call. After `End`, an error in the main program, or
  `Instance::finish`, the script is over.
- A function of the host can't call the script that is calling it. That throws
  `std::invalid_argument`, which stops the script.
- `T&` as a parameter gives the host what the script has changed.
- An instance can move to another thread, but only one at a time can use it.
  Another one gets `std::invalid_argument`.

## Archives

`addArchiveLibrary` in `script/ArchiveLibrary.hpp` adds `Zip` and `Unzip`. They
use wxWidgets, so they aren't part of the engine's own library.

## Saving compiled scripts

`Script::save` gives the bytecode as bytes, and `Script::load` makes a
script from them without reading the source again.

```cpp
auto script = Script::load(cached, { .text = source, .origin = origin }, environment);
if (!script) { // LoadError has the reason. The script has to be compiled.
    ...
    store(compiled->save());
}
```

`load` refuses when `compile` could give something else: the source, the
names, types, signatures, default values or constants of the environment, or the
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

The main program ends with `Finish`, and its variables stay on the stack until
the script is over. A call from the host puts a frame below that of the
procedure. It has the arguments by reference, and `Finish` as its only
instruction.

Types are known before a script runs, so what is most common has instructions
for one type: `AddInteger`, `CompareDouble`, `LoadElement`, `ForNext`. A
condition jumps with one instruction, `JumpIfInteger`. A statement such as
`list(i).count += 1` puts the index on the stack, and then goes to the place
with `PlaceLocal`, `PlaceElement` and `PlaceField`. References are only for what
stays longer than that: arguments by reference, `ReDim`, `Erase` and `Swap`.

`Goto` is a jump like those of loops, as it can't leave its procedure or pass
the declaration of a variable. `SetHandler` and `ClearHandler` are the
statements for errors. The machine keeps one active handler and, for each
call, the one to go back to. After an error it drops all calls down to the
procedure of the handler and what they had on the stacks, and goes on at the
label.

Copies of a `Value` share texts, arrays, dictionaries and records until one of
them changes. Read with `as`, and use `change` only to write: it makes a copy when
others have the same. That copy is one level deep, as its elements are shared
again.

So the fewer owners a value has, the better. `Return list` uses `TakeLocal`,
which moves the variable out as the procedure ends. The result is then moved on
to the variable that gets it, which owns the array alone and changes it without
a copy.

A `Type` has a base and a list of containers around it, packed into one number.
`element` takes the outermost one away, and `in` adds one.

A `Value` has 16 bytes. An array of numbers stores only the numbers: 8 bytes for
an `Integer` or `Double`, and one bit for a `Boolean`. So its elements have no
address as a `Value`. `Array::get` and `set` work with all types, and `visit`
gives the vector for a loop over many.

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
