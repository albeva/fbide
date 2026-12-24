# Design

## Context

See proposal.md for the motivation. What shapes the approach:

- `StyleLexer` classifies words with the user's keyword settings (`lexer::setFbKeywords`), and `ProgramTree` keeps a statement as a flat list of tokens. Both are right for the editor, and neither can be the front end of a language.
- `wxExecute` works only on the main thread, and starting a process synchronously there has caused hangs (#127). Scripts start processes, so the engine must be able to run on another thread, and can't use `wxExecute`.
- macOS builds target 11.0, and Linux CI uses GCC 13. That rules out `std::stop_token`, `std::to_chars` for `double`, and explicit object parameters.
- `fbide format` shows how a headless command is built: `App::parseCli`, a command class, `std::exit` before any window exists.
- `App` and `Context` can't be constructed in unit tests.

## Goals / Non-Goals

**Goals:**
- An engine that knows nothing about FBIde, and is testable without `App`, `Context` or a window.
- One way to provide names to a script, used by the library, the command line, and later projects.
- Adding a host function takes one statement, and its script signature can't differ from its C++ signature.

**Non-Goals:**
- Speed as such. Scripts spend their time on files. No optimizer beyond calculating constants, and no machine code.
- A sandbox. A script with the file library can do what the user can do. Whether to run a script is the host's decision.
- Addons for FBIde: what FBIde provides to them, when it calls them, and how they are distributed. The engine has what they need, see D23 and D24.

## Decisions

### D1: Module and pipeline

`src/lib/script/`, namespace `fbide::script`:

| File | Content |
|---|---|
| `Diagnostic` | `Position`, `ErrorCode`, `Diagnostic`, and an error as text |
| `Lexer`, `Token.hpp` | source to a `std::vector<Token>` |
| `Ast.hpp`, `Parser` | tokens to a tree |
| `Value`, `Shared.hpp` | `Type`, `Value`, `Array`, `Record`, numbers to text and back, and how copies share memory |
| `Signature.hpp` | parameters and result of a procedure or function |
| `Operators` | the table of binary operators, what operators do with types and values, conversions |
| `Environment`, `HostTypes.hpp` | what the host provides, and how C++ functions become functions of a script |
| `Columns.hpp` | the columns that `,` in `Print` and `Print #` goes to |
| `Names` | what a script has declared, and the rules for finding a name |
| `Checker` | names, types and conversions, written into the tree |
| `Bytecode.hpp`, `Generator` | instructions, and the translation of the checked tree to them |
| `Machine` | executes bytecode |
| `BytecodeFile`, `Bytes.hpp` | bytecode to bytes and back |
| `Script` | the interface for hosts: compile, run, save and load |
| `library/CoreLibrary`, `library/FileLibrary`, `library/ProcessLibrary` | the standard library |
| `library/Files`, `library/ScriptFile`, `library/FileStatements` | open files, and what the file statements do |
| `library/DirSearch`, `library/Glob`, `library/FolderGuard`, `library/System`, `library/Process` | parts of the library that don't know the engine, or only `Call` |
| `ScriptCommand` | `fbide script` |

```cpp
auto env = std::make_shared<Environment>();
addCoreLibrary(*env);
addFileLibrary(*env);
addProcessLibrary(*env);

auto script = Script::compile({ .text = source, .origin = file }, env);  // expected<Script, vector<Diagnostic>>
auto result = script->run({ .folder = root, .print = sink, .cancelled = &flag });
```

`Script` is immutable after `compile` and holds a `shared_ptr<const Environment>`. All state of a run is in the `Machine` that `run` creates.

*Alternatives:* embedding Lua with a FreeBASIC front end would save the machine, but not the parser and checker, and its integers, arrays and strings would have to be bent to FreeBASIC's rules. Existing BASIC interpreters are dynamically typed dialects of their own.

### D2: Standard types only

The engine uses UTF-8 `std::string` and `std::filesystem::path`, and no wx types except in `ScriptCommand`. Hosts convert at the boundary, as with `toFsPath`. This keeps the engine usable on any thread and in the console test runner.

### D3: Environment, the context that the host provides

```cpp
env.constant("App.Version", "0.6.0");
env.variable("Build.Profile", [&] { return profile; });                 // read-only
env.variable("Build.Output", getter, setter);                           // writable
env.function("Greeting", { "who" }, [](const std::string& who) { return "Hi " + who; });
env.function("Define", { "symbol", { "value", "" } },
    [&](const std::string& symbol, const std::string& value) { ... });
env.function("ReadText", { "path" },
    [](Call& call, const std::string& path) -> std::expected<std::string, std::string> { ... });
```

- **The signature is deduced from the C++ callable**, so it can't get out of step:

  | C++ | Script |
  |---|---|
  | `bool`, `std::int64_t`, `double`, `std::string` | `Boolean`, `Integer`, `Double`, `String` |
  | `std::vector<T>`, `std::map<Key, T>` of these | array, dictionary, see D29 |
  | parameter `T&` | `ByRef`; `T` and `const T&` are `ByVal` |
  | result `void` | `Sub` |
  | result `Status` | `Integer`, see D4 |
  | result `std::expected<T, std::string>` | `T`, or an error with that message |

  Other types don't compile. Records declared with `Type` can't be passed to the host. Parameter names and default values can't be deduced and are given in a list; names appear in error messages.
- **An optional first parameter `Call&`** gives access to the run: resolve a path against the script's folder, print, check for cancelling, and `state<T>()`, which gives the one `T` of this run. The library keeps its open files, the search of `Dir` and changed environment variables there. So `Call` doesn't know any of them, and a host can do the same.
- **Statements with a syntax of their own** (`Open`, `Print #`) are registered with `env.statement("Open", …)`, otherwise like a function. The parser knows how they are written, the library what they do, see D15.
- **Namespaces** are part of the name: `App.Editor.Open` is in `App.Editor`, which is in `App`. The environment keeps full names, and the checker finds them like those of a script, see D18. This is how FBIde will offer its parts later: a few namespaces, and nearly nothing outside of them.
- **Overloads:** several functions with one name, chosen by the checker: exact types first, then implicit conversions; a tie is an error. Procedures of a script can't be overloaded, as nothing needs it.
- **Wrong use by the host** (invalid name, same signature twice, too many defaults) throws `std::invalid_argument` when it is registered. That is a bug in the host, found by the first test that builds the environment.
- **The library has no other way in.** `Kill` is registered like `Greeting`. Only what needs special syntax or works on any array is part of the language: `Print`, `IIf`, `LBound`, `UBound`, `ReDim`, `Erase`, `End`.

An `Environment` holds declarations and values together, so a script is compiled for the environment it runs with. Compiling takes little time, and a host whose data changes provides variables or functions.

*Alternatives:* an interface such as `call(name, args)` is smaller, but moves type errors to run time, after a script has already changed files. A separate declaration file for host names would be a second source of the same facts.

Record types that the host declares, and values with methods, are left out. `RecordType` (D14) is the place to add them when a host needs them.

### D4: Status results

`Status` is a C++ result type with a code and a message. In a script it is an `Integer`. A call statement throws the value away, and the checker knows it: for such calls the machine stops the script with the message when the code isn't 0. An expression that uses the call gets the code only. `Status` also has `isFailure`, which is false for the exit code of a program.

This fits FreeBASIC, where `Kill`, `FileCopy`, `Name`, `MkDir` and `RmDir` return 0 for success and can be called as statements. There a failure goes unnoticed; here it can't.

### D5: Lexer and parser

- The lexer makes all tokens first. That allows the parser to go back, which FreeBASIC's call statements need: `Foo (1), 2` and `Foo (1) + 1, 2` are calls without parentheses, `Foo(1, 2)` is one with them, and `a(1) = 2` is an assignment. The parser tries a name with arguments, and parses again as a list without parentheses when neither an assignment nor the end of the statement follows.
- One table has all reserved words, including those that are only refused, each with its hint (`Long` → "use Integer"). Names of host functions aren't reserved, but words that start a statement of FreeBASIC are, such as `Open` and `Line`. After a dot, and as the name of a field, any word is accepted, as in FreeBASIC.
- Recursive descent for statements, precedence climbing for expressions. After an error the parser continues with the next statement, so several errors are reported. How errors that follow from an earlier one are avoided is in D9.
- Binary operators are in one table in `Operators`, with their level, spelling, tokens and which types they take. The blocks that end with `End …`, `Next`, `Wend` or `Loop` are in another in the parser. The parser, the checker and the messages all read these, so a new operator or block is one row.
- Every node stores its depth. A depth over 200 is an error, which protects the checker, the generator and the destructors of the tree. Counting nodes matters, as `a + b + c …` makes a deep tree without recursion in the parser. What makes the parser recursive, such as blocks, calls and parentheses, can have 100 levels, as it needs more of the stack for each.

Precedence, highest first; all levels group from the left. Taken from the behaviour of FreeBASIC 1.10.1:

| | |
|---|---|
| 1 | `^` |
| 2 | `-` `+` (sign) |
| 3 | `*` `/` |
| 4 | `\` |
| 5 | `Mod` |
| 6 | `Shl` `Shr` |
| 7 | `+` `-` |
| 8 | `&` |
| 9 | `=` `<>` `<` `>` `<=` `>=` |
| 10 | `Not` |
| 11 | `And` |
| 12 | `Or` |
| 13 | `Xor` `Eqv` `Imp` |
| 14 | `AndAlso` `OrElse` |

Level 14 is easy to get wrong: `1 OrElse 0 AndAlso 0` is 0.

### D6: Checker

Two passes: the first collects the namespaces, constants, types and procedures of the main program, in this order, so they are known in the whole script. The second checks the statements. `Names` keeps what a script has declared and knows the rules for finding it, see D18. The parser knows only names, members and arguments, as it can't tell `a(1)` from a call; the checker replaces these nodes. It stores in the tree: the type of each expression, explicit conversion nodes, the slot of each variable, and the procedure or host function of each call. So the generator looks up no names and decides nothing about types.

- Comparing numbers or strings gives an `Integer`, -1 or 0. Comparing two `Boolean` gives a `Boolean`.
- `\`, `Mod`, `Shl`, `Shr` and the bitwise operators round `Double` operands first.
- Operators on literals are calculated here. That is all `Const` needs: its value must be a literal afterwards. The same functions calculate for the machine. After an error in a literal its value isn't used any more.
- Each variable has its own slot in its procedure. `Dim` sets it again each time it runs, also in a loop.
- An array or dictionary is a value like a record, see D29. Only operators and `Print` refuse it, and an array with an index gives its element.

### D7: Bytecode and machine

A checked tree is translated to bytecode, which a stack machine executes. The tree is then discarded.

- `Generator` turns each procedure into a list of instructions of fixed size: an opcode and two numbers. Constants, types and functions of the host are in tables that the numbers refer to, each of them once. The position of each instruction is in a second list, which only errors need.
- `Machine` has a stack of values, with the variables of the active procedures and intermediate results, and a list of frames. Calls of a script only add a frame, so they don't use the stack of the thread.
- A reference (`ByRef`, or the target of an assignment) is a variable plus the steps to a part of it, such as "field 2, index 5", not a C++ pointer to that part. So `Foo a(1).name` stays valid when `Foo` changes the size of `a`: the steps are followed again at each use. References are on a stack of their own. Which parameters are references is known when the code is generated, so ordinary variables pay nothing for it. A part of a result, as in `Make().list(1)`, uses the same steps: the result is stored in a slot of its own first.
- The checker has inserted all conversions, so instructions never look at types. All calculate with the functions in `Operators` that the checker also uses for constants. Both can't differ. Which instructions there are is in D27.
- `Value` has one of the four types, a record, an array or a dictionary. Strings, records and arrays are shared by all copies of a value until one of them changes, so a `Value` has 16 bytes and copying one is always cheap. `as` looks at a value, and `change` makes a copy first when others have it too. The machine follows a reference with `look` or `change` for the same reason. Integer arithmetic wraps like FreeBASIC's, computed unsigned to avoid undefined behaviour. The smallest `Integer` divided by -1 is handled as well.
- `For` compares after each step and also notices when the step went past the largest `Integer`.
- Errors while running and cancelling are C++ exceptions inside the machine, caught in one place, where the frames still show the active procedures. `run` also catches `std::exception` from host functions, and never throws.
- The machine doesn't check bytecode again. It comes from the generator, or from a file that the generator's result was saved to, see D17.
- The tests list the instructions with `toText`, which is part of them. Debug builds assert that each procedure leaves the stacks as it found them.

*Alternative:* walking the tree needs one class less, and was the first version. It uses the stack of the thread for calls of the script, so recursion needed a measured limit and a thread with a large stack. It also can't stop in the middle of a script and go on later. Bytecode has neither problem, and it gives a base for addons: a machine can stay alive between calls from the host, be paused, and be stepped by a debugger. None of that is part of this change.

### D8: Threads, cancelling, limits

- The engine starts no threads. `run` returns when the script has ended, and can be called on any thread. The host's callbacks are called on that thread.
- Cancelling is a `const std::atomic<bool>*`, tested at each jump back, each call, and after each function of the host. Code without these ends by itself. Host functions see it through `Call`.
- At most 10,000 nested calls, and one million variables in all of them, which are 16 MB. They take only memory. The limits make an endless recursion end soon.
- Values of a `Script` are shared by all its runs, also on different threads. So the number of owners is atomic.
- Many scripts can run at the same time, each on its own thread. Each has its own machine, and they share only what never changes. The engine offers no threads or queues for this: a host knows better which scripts may wait, and where their output goes.
- Only one thread at a time can use an instance. A second one gets an exception, as this is an error in the host that would be hard to find otherwise.
- The parser, checker and generator, and making and freeing values, are recursive. The limits for nesting are chosen for a stack of 256 KB, or 512 KB in a debug build. Threads on macOS have 512 KB.
- `fbide script` runs the script on the main thread, as it has nothing else to do. The IDE will run scripts on a thread of its own.

### D9: Diagnostics

`Diagnostic` has an `ErrorCode`, a position and an English message. The engine has no access to translations, `fbide format` reports in English too, and no text of this change appears in the GUI. The code lets the GUI translate messages later, and lets tests check the kind of an error instead of its wording.

- **One type for all errors.** An error while running is a `Diagnostic` with the active procedures. So a host needs one function to show errors, and each has what a line of the output console needs: origin, line, code and message.
- **The origin is a text that the host chooses** and gives with the source: `Script::compile({ .text, .origin }, env)`. The engine only passes it on. Scripts won't always be files: a project will have fields for them. The parts that find errors don't know the origin; `Script` adds it at the end. It isn't saved with the bytecode, as it is no part of what a script means.
- **Messages are valid UTF-8.** Strings of a script can have any bytes, and `Fail` or the name of a missing file bring them into a message. wxWidgets turns a text with one wrong byte into an empty one, so `Script` replaces such bytes.
- **One mistake, one error.** A field in the GUI is checked while somebody writes in it, so follow-on errors would be there all the time. They are avoided like this:
  - An expression with an error has a type that is accepted everywhere.
  - Names in lines that couldn't be read aren't reported as unknown.
  - After such a line, the end of a block without its start isn't reported, nor the missing end of a block that the line is in.
  - Calls of a procedure whose first line couldn't be read aren't checked, nor is a call that has something wrong behind it.

  Whatever is left out comes after a reported error, so a script with a mistake never looks correct. Removing one word from the scripts of the tests, or its last letter, gives one error in 87% of all cases, and the first error is in the right line in 96%.

### D10: Numbers and text

- `Double` to text is `%.16g` with a dot, exponents as in `1e+16`, and `inf`, `-inf`, `nan`. FreeBASIC prints exponents with three digits on Windows only; scripts are the same everywhere.
- The C locale can be changed by wx, which affects `printf` and `strtod`. Conversions use streams with the classic locale.
- `CInt` and implicit conversions round halves to even with `std::nearbyint`. A `Double` that doesn't fit into an `Integer` stops the script.
- `LCase` and `UCase` change ASCII letters only.

### D11: File library

- Built on `std::filesystem` with `std::error_code`. Paths are converted from UTF-8 with `char8_t` strings, never with `path(std::string)`, which uses the system code page on Windows.
- Relative paths are resolved with `Call`, never with the current folder of the process. `ChDir` changes the folder of the run.
- Statuses have the codes of FreeBASIC 1.10.1 where it has the function: 2 for a missing file, 1 for a wrong file number, -1 for folders and `Name`.
- `Dir` reads the whole folder at the first call and sorts it. Like `Glob`, it leaves out names that aren't valid Unicode, which Windows allows, as a script can't have them. The attributes come from the system on Windows; elsewhere they follow from the name and the permissions, as in FreeBASIC.
- `Name` checks for the target first, as `rename` replaces it on Linux and macOS but not on Windows. Another program can create the file between the two steps; that is accepted.
- `CopyIfChanged` compares size and time. On Windows a copy keeps the time of the source, elsewhere it gets the current time. "Older than the source" is right for both.
- `Glob` splits the pattern into names, lists one folder per name, and sorts the final list by bytes. It never enters a link to a folder for `**`.
- `DeleteFolder` first asks `whyKeepFolder`, which only answers and changes nothing. It walks up from each folder that is needed and asks the file system whether that is the folder to delete, so other names for it (links, another case, short names) don't matter. Then `remove_all` deletes, which doesn't follow links. Tests use roots and the home folder only with `whyKeepFolder`, never with `DeleteFolder`.
- Reasons of failures are our own English texts for the usual error codes. The system's texts can be in any language and encoding.

### D12: `fbide script`

`ScriptCommand` is built like `FormatCommand`. It loads the file with `DocumentIO::load`, builds an environment with all libraries and `Command`, runs the script, and returns the exit code. `App::parseCli` treats everything after the file name as arguments of the script. As with `format`, wxGTK needs a display on Linux to start at all.

### D13: Tests

- Unit tests per class: `ScriptLexerTests`, `ScriptParserTests`, `ScriptCheckerTests`, `ScriptEnvironmentTests`, `ScriptRunTests`, `ScriptLibraryTests`, `ScriptFileLibraryTests`.
- Sample scripts in `tests/data/script/` with their expected output next to them. One test runs all of them. Expected outputs of shared syntax come from the scenarios in the specs, which were checked against FreeBASIC 1.10.1 while writing them. The tests don't need FreeBASIC. Those that use only shared syntax also compile with it, which was checked by hand with a small header for the functions it lacks.

### D14: Records and arrays

- `RecordType` has a name and a list of fields, each with a type and, for an array, its bounds. The program owns these; `Type` and `Record` refer to them. A `Record` is a list of values in the order of the fields.
- A field can only use types declared above it. So a type can't contain itself, and its default value is finite. FreeBASIC has the same rule.
- Arrays and records behave like plain C++ values: after assigning, both are independent at every level. The copy is only made when one of them changes, and only of the parts on the way to the change (D7). They can't contain themselves, so counting owners is enough to free them. Functions of the host get an array as a `std::vector`, and what they change is copied back. Strings that they only look at (`const std::string&`) aren't copied.
- All arrays are dynamic. FreeBASIC distinguishes fixed arrays, which `ReDim` refuses and `Erase` only resets. Scripts have one kind, so `Erase` always empties. This is the one place where shared syntax differs on purpose.
- An array can have 16 million values, counting those inside its records. This turns a mistake in a bound into an error instead of using up the memory.
- Values for a whole record (`Type<Asset>("a", 1)`) and default values of fields are left out. They can be added without changing anything here.

### D15: File statements

- The parser translates each statement to calls. `Open a For Input As #1` becomes the statement `Open` with the path, the mode as text, the access, the encoding and the number. `Print #1, a; b` becomes one call of `Print #` for each value, with what follows it. `Input #1, a, b` becomes one call for each variable. The number is evaluated once and kept in a slot.
- So the checker, the generator and the machine have no code for files. Overloads by the type of the value (`Print #`, `Input #`, `Get`, `Put`) and arguments by reference are those of any host function. Only one rule is added: what a statement reads into has to be a variable.
- Words such as `Output`, `Binary` and `Pipe` are recognized by the parser where they belong and aren't reserved.
- `ScriptFile` reads and writes bytes with a stream in binary mode, and knows its position, size and column itself. So `Eof` costs nothing, and line ends don't depend on the C++ library.
- `Files` has the open files of a run by number. It is a `RunState`: when a script ends without an error, the machine calls `finish`, which closes the files and reports what couldn't be written. After an error or when cancelled, files are only closed.

### D16: Programs

- `runProcess` is one function with an implementation for Windows (`CreateProcessW`) and one for POSIX systems (`fork`, `execve`). It starts a program with a folder, an environment and a text as its input, passes on output while it arrives, and returns the exit code. It uses no threads: it asks both pipes for data and the process whether it ended, and waits 10 ms in between when nothing happened.
- `Shell` passes the command to `cmd.exe /c` or `/bin/sh -c` exactly as FreeBASIC does, so the same quoting works.
- Cancelling ends the whole tree of processes, with a job on Windows and a process group elsewhere. On Windows it waits for all of them, as they keep their folder and files until they have ended. Programs that a script leaves running in the background are not ended when the script ends normally.
- Input comes from a temporary file that the system deletes, not from a pipe. So a program that writes while it reads can't block the script.
- `Open Pipe` for reading runs the command to its end and keeps the output, and for writing keeps the text and runs the command at `Close`. A real pipe in both directions would need a thread or non-blocking writes, and gives a build script nothing. The difference shows only with commands that never end.
- Output of programs is passed on as bytes. A program that writes in the code page of the console gives that text.

*Alternatives:* `wxProcess` needs the main thread and an event loop. `std::system` can't capture output, uses the process-wide folder and environment, and can't be cancelled.

### D17: Saved scripts

`Script::save` gives the bytecode as bytes, and `Script::load` makes a script from them without reading the source again. A host uses this for a cache.

```cpp
auto script = Script::load(cached, { .text = source, .origin = origin }, env); // expected<Script, LoadError>
if (!script) { /* compile, then store script->save() */ }
```

- `load` answers one question: would `compile` give the same? This depends on three things, so the file has a mark of each: the version (of FBIde and of the bytecode), a hash of the source, and a hash of what the environment provides. The latter covers names, signatures, default values and the values of constants, as constants are calculated into the bytecode. When one differs, `load` refuses with the reason, and the host compiles.
- So a host needs no rules for when a cached script is out of date, and no times of files.
- Functions of the host are saved by name and number of the overload, not by address.
- Numbers are written with 7 bits in each byte, the lowest first. The bytes are the same on every platform.
- A checksum finds files that were damaged or cut off. It doesn't make a file from somebody else safe: whoever makes one on purpose can also make the checksum, and the machine trusts its bytecode. So a cache belongs in the user's own folder, never in the folder of a project, which can come from somebody else. Distributing compiled scripts, for example as addons, needs a real check of the bytecode first.
- The engine writes no files. Where the cache is, and when it is cleaned up, is decided by the host.
- Loading takes a tenth to a third of the time of compiling. In a release build, a script of 84 lines compiles in 0.12 ms and loads in 0.02 ms, and one of 3,500 lines in 6 ms and 0.6 ms. Reading a small file takes at least 0.03 ms. So for scripts of usual size a host gains more by keeping the `Script` in memory, and files are worth it for large ones.

*Alternatives:* saving the checked tree is larger, and still needs the generator. Checking the time of the source file is quicker than reading it, but wrong after `git checkout` or copying.

### D18: Namespaces

The rules are those of FreeBASIC 1.10.1, tried out with small programs, as the manual leaves some open.

- `Names` stores each declaration under its full name in lower case, such as `log.count`. A namespace is only a name that others start with. So blocks with the same name join without any work, and `A.B` in the head needs no node for `A`.
- **Order for a name without a prefix:** blocks of the procedure; the script's names in the namespaces around, innermost first, and outside; the host's names in the same places; names through `Using`, the script's first. The first hit wins, only within `Using` two hits are an error. The host comes after the whole script and not at each level, or a new host name `App.Log` would replace the script's global `Log` in its `Namespace App`.
- **The first part of a dotted name decides.** When `A` in `A.x` is found, `x` has to be in it. There is no second try further out, as in FreeBASIC.
- The parser can't tell `log.count` from a field, so it makes the same nodes. The checker reads as many names as belong to namespaces, and treats the rest as fields. `Dim`, `Using`, `For` and types keep a dotted name as text, and `.Name` for one outside of all namespaces.
- **`Using` counts from its line on.** The checker goes through the declarations several times, and each time forgets and adds the `Using` in the order of the text. In a procedure or block it belongs to that scope.
- **Variables of a namespace are slots of the main program**, like `Dim Shared`. Their values are constant, and are set before the program starts. So the block itself does nothing when the program gets to it, and a procedure can be called above it.
- The bytecode doesn't know namespaces.

Different from FreeBASIC. A script that both accept still means the same in both:

- Types, constants and procedures of a namespace can be used above it. `Using` can name a namespace that comes later.
- `Dim text As String = "abc"` is allowed in a namespace, as with `Dim Shared`.
- `C.x`, where `C` has `Using A, B` and both have an `x`, is ambiguous. FreeBASIC takes the first.
- `Declare` in the namespace with the procedure outside, `Alias`, and namespaces without a name are refused.

*Alternative:* a tree of namespace objects. It needs a parent and children for each, and a second structure for the host's names, and finds the same.

### D19: Labels and error handlers

The rules are those of FreeBASIC 1.10.1 with `-exx`, tried out with small programs.

- **Labels belong to a procedure.** The parser notes the targets of all jumps of a procedure, so the checker knows whether `name:` is a label or a call. The generator fills in the targets when it has the whole procedure, as for `Exit`.
- **What a jump can pass.** The checker keeps the variables and `For` loops that are open at each point as a chain, where each points to the one before it. The part of the chain at the label that isn't in the chain at the `Goto` is what the jump passes. FreeBASIC refuses this for texts, arrays and records with these, and leaves numbers undefined, which are 0 here. For the latter, a procedure with jumps gives all its variables their first values when it starts. An error handler can be anywhere, except in a `For` that the `On Error` isn't in.
- **A jump into a `For`** works in FreeBASIC when the limits are constant, and counts to a random number otherwise. Here it is refused, as the machine would find no limit.
- **The machine has one active handler:** the number of its frame and an instruction. An error throws in C++, as before. `run` catches it, removes the frames above that of the handler and all intermediate values, and continues there. So scripts without errors pay nothing, and there is no table for each instruction.
- `On Error` notes the handler from before when a procedure uses it for the first time, and the end of the procedure gives it back: always after `On Local Error`, and otherwise only when the active handler would be one of the procedure that ends.
- An error in a handler goes to the same handler, as in FreeBASIC. So it can go on forever, and each round checks whether the script was cancelled.
- `Fail` isn't caught, so that a handler can use it to stop the script with a message.
- `Err`, `Erl` and `ErrorMessage` are ordinary functions of the library, which read `Call::lastError`. `Err = n` is a statement of the library with a syntax of its own, like `Open`. The list of what sets `Err` follows FreeBASIC, also where it is surprising, such as `Print`.

FreeBASIC crashes when a procedure without a handler has an error and its caller has one, and when a handler was set in a procedure that has ended. Here the first goes to the caller, and the second to the handler from before.

*Alternatives:* `Try … Catch` isn't FreeBASIC. `On Error Resume Next` isn't in `-lang fb` either, and a script gets the same by looking at the result.

### D20: Enumerations

- An `Enum` is a namespace of constants, a `Using` that belongs to the place of the `Enum`, and a name for the type `Integer`. This gives FreeBASIC's rules for free: `Mode.Fast` always works, `Fast` only when nothing else has the name, and two enumerations with the same member are fine until a script uses it alone.
- Members are calculated together with the constants outside of procedures, in the order of the text, as they can use each other.
- As a `Type`, an `Enum` can't be in a procedure or block. FreeBASIC allows both.
- A parameter or variable of a procedure can have the name of an `Enum`, as in `mode As Mode`. FreeBASIC allows this only for parameters.
- An `Enum` without a name has ordinary constants.
- `Select Case As Const` is checked as in FreeBASIC, but makes the same bytecode as without `As Const`. A table of jumps would gain little, as calls and file operations take most of the time of a script.

### D21: Dates and Format

- A date is a `Double` in FreeBASIC, not a type. So the engine needs nothing new, and `FileDateTime(a) > FileDateTime(b)` just works.
- `Format` follows the results of FreeBASIC, compared for some 200,000 pairs of a number and a mask. Halves go towards zero, and so does what is up to 1e-15 above a half.
- It is different where FreeBASIC gives a wrong number: digits in the wrong place when a mask with `,` has a `0` before the comma and the number has more digits than the mask, `0.0` for 0.09, noise after the 16th digit, and nothing for a large number without a mask. With an exponent, FreeBASIC rounds halves up or down depending on the number, here they go towards zero as well. `+` prints a space for 0, and not the character 0.
- FreeBASIC returns an empty text for a mask that it can't read. Here it is an error, as a script would otherwise write files with empty names.
- `ddddd`, `ttttt`, `/`, `:`, names of days and months, and the point don't depend on the settings of the system: they are `mm/dd/yyyy`, `hh:mm:ss` and English. A script makes the same file on every computer.
- `FileDateTime` gives the time that the file manager shows. FreeBASIC on Windows is an hour off for files from the other half of the year, as it uses the offset of today.

### D22: Dictionaries and functions for collections

FreeBASIC has no dictionary, so this is the one place where scripts have syntax of their own. `Dim ages(String) As Integer` says that the index is a `String` where an array says what its bounds are. fbc refuses this line, so nothing changes its meaning. Everything else is what arrays already have: `ages("Ann")` for an entry, `ages()` as an argument, `Erase`. Types of whole arrays came later, see D29.

- A `Dictionary` is a `std::map` from `Value` to `Value`, shared until it changes like an array. Its keys are simple values of one type, so `Before` compares them without a conversion. A key shares its text with the variable that it came from.
- A reference gets a third kind of step, to an entry. Its key is in a list of its own, so that steps to elements and fields stay small.
- Reading a missing entry is an error, as an index outside of the bounds is, and doesn't create anything. Writing goes through `Machine::change`, which creates it. For `count(word) += 1`, `PeekReference` does that too. An argument by reference of a procedure needs an entry that is there, as an element of an array has to be. Only functions of the host create one, as they say in C++ which arguments they change, and `ArrayAdd groups(key), value` would otherwise need a test before it. The alternative, zero for a missing entry, hides wrong keys.
- The order of keys is that of the numbers, or of the bytes of texts, so results are the same everywhere. The order in which they were added would need a second structure, and a script can keep an array for that.
- `ArrayKeys` fills an array, as `Split` and `Glob` do. A loop over a dictionary is then a loop over an array, without new syntax.
- Any simple type can be a key, and so can an enumeration, which is an `Integer`. `Double` is possible as well: `nan` is ordered after all numbers and equal to itself, so it can't break the order. A `std::map<double, T>` of the host has no such rule, so it doesn't compile there.
- `Dim a(Name)` can be a bound or the type of the keys. The parser keeps it as a bound, and the checker decides: a constant or variable wins over a type.

Functions for collections have to accept arrays of every type, also records of the script. The type `Any`, which exists only in signatures of the host, stands for one type in each call. The checker takes it from the first array or dictionary among the arguments, or from the first value when there is none, and then checks the call as if the signature had this type. In C++ these are parameters of the types `Array&`, `Dictionary&` and `const Value&`.

`ArrayAdd` in a loop has to be cheap, so it has to work on the array itself. `callHost` puts an empty value in place of the only argument by reference while the function runs, which makes the argument the only owner. Other functions, with `std::vector<T>&`, still work on a copy.

Names start with `Array`, as FreeBASIC's own functions for files start with `File`. `Sort`, `Add` or `Keys` alone would hide behind variables and procedures with these names. `ArrayLen` is from FreeBASIC, where it is in the namespace `FB`.

*Alternatives:* A type `Dictionary` with functions needs no syntax, but values of any type, which contradicts static types, or one type for each type of value. `Dim ages As Dictionary Of Integer` looks like another language. `ages!Ann` and `ages["Ann"]` mean something else in FreeBASIC.

### D23: Types of the host

- A host describes a C++ type by specializing `HostRecord` with a name and a list of fields, once for the program. The description never changes, so types can be compared by their address as before, and `Environment` needs no table to convert values.
- An environment knows the records that its functions and variables use without being told. `Environment::record` adds others.
- Records are copied in both directions, as arrays are. A script that changes a record of the host changes its copy, and gives it back with a function. References into the host would need rules for how long they live.
- An enumeration is a type name for `Integer` and constants in a namespace, as in D20. The members always need the name of the enumeration, so a host can add some without taking names from scripts.
- A saved script refers to types of the host by name. Their fields count for the fingerprint.

### D24: Scripts that stay loaded

- `Script::start` gives an `Instance`, which owns a `Machine`. `Script::run` is the same with one call and `finish` at the end, so there is one way through the code.
- The frame of the main program stays when it ends, as shared variables are its slots. `Finish` ends the main program or a call, and `End` ends the script.
- A call from the host puts a frame below that of the procedure. It has the arguments by reference as its slots, and `Finish` as its only instruction. So the machine needs no special case for the end of such a call.
- `Environment::procedure` declares what a host calls, and gives a `ScriptProcedure`, which is a function for C++. Its types come from the C++ signature, as with functions of the host, and the checker compares them with the script. So a call can't have wrong types, and an author sees a mistake in the signature while writing the script, and not when the event happens.
- After an error in a call, all frames of the call are gone and the variables stay as they are. The next call works.
- An error handler of the main program ends with it. FreeBASIC has no such case.
- A function of the host that calls the script that is calling it gets an exception, which stops the script. The machine is in the middle of an instruction then.

### D25: Limits for time and memory

- The time is checked where cancelling is: at each jump back and each call, and after each function of the host. The clock is only read at every 64th of the first two, and never without a limit. `Call::isCancelled` also reads it, so waiting for a program or for `Sleep` ends in time.
- A counting allocator would find every byte, but texts are `std::string` in all functions of the host. So the machine adds up what its instructions are about to allocate. When this could exceed the limit, it walks through all values and counts what they really use. Each walk pays for at least an eighth of the limit in new memory, so walks are rare. That is also how much a script can exceed the limit.
- A function of the host is only counted when it is done. `Space`, `Replace`, `Split`, `Join`, `ReadText` and others can make a large value from a small one, so they ask before, with `Call::reserve`. What the containers and texts need around their content counts too: a short text takes several times its length.
- Both limits are final errors, which no handler gets. A handler that goes on would exceed them again.

- The limit is 512 MB when the host sets none. Many scripts can run in one process, and a mistake in one shouldn't take what all others need.
- `Script::compile` has no limit to set, but calculates constants. A chain of `Const b = a & a` doubles a text with each line, so calculated texts can have 16 MB together.
- Without enough memory in the computer, the machine frees the variables first and then makes the error. `run` never throws.

### D26: More of FreeBASIC's functions

- Chosen for tasks around a program: maths, dates, and what is missing for text. Left out are functions for pointers, threads, the console, graphics and single bits, `FileAttr`, `FileFlush`, `FileSetEof`, `SetDate` and `SetTime`.
- `Any` before an argument isn't a value. The parser notes it at the argument, and a parameter of a function either needs it or refuses it. A host asks for it with the name of the parameter, `"Any remove"`.
- `Mid(...) = value` is a statement of the library like `Open`. The checker makes a call of an assignment when `Mid` is the function and not a variable of the script.
- `Rnd` is FreeBASIC's Mersenne Twister. It fills its state in its own way, so `std::mt19937` with the same seed gives other numbers.
- FreeBASIC reads the order of day and month in `DateValue` from the system, and doesn't know `yyyy-mm-dd` there. Scripts use one order everywhere. A year with two digits is refused, as FreeBASIC takes 26 for 1926.
- FreeBASIC gives 0 or an empty text and sets `Err` when a date function can't do its work. Here these are errors, as with `Format`.
- `Zip` uses wxWidgets, so it is in `ArchiveLibrary` next to `ScriptCommand`, and not in the library of the engine.

### D27: Instructions for types and places

The first bytecode had one instruction for all operators and types, and used references for each part of a variable. A loop with `a(k) = a(k) + i` spent most of its time on looking at types and on making and removing references. Types are known before, so the generator can choose:

- `AddInteger`, `SubtractInteger` and `MultiplyInteger`, one instruction for each other kind of calculation with `Integer` and with `Double`, and one that compares and jumps. `ForNext` does all of a round of a loop with an `Integer`. More of them, such as adding a constant to a variable, gained little when measured.
- `AndAlso`, `OrElse` and `Not` in a condition become jumps, without values in between.
- A part of a variable in a single statement is a *place*: the indexes are on the stack, and `PlaceLocal`, `PlaceElement`, `PlaceEntry` and `PlaceField` go to it one after the other. The machine keeps a pointer for this, which is safe because nothing else happens in between. References stay for what lives longer.
- Comparing `Double` isn't turned around for the opposite jump, as `nan < 1` and `nan >= 1` are both false.

Simple loops are between two and ten times as fast as before.

### D28: Values in memory

- A `Value` has a kind and 8 bytes for a number or a pointer, 16 bytes in total. `std::variant` had the same size, but took about 1.5 times as long. A stack that stores numbers without their kind would halve it, but then freeing the stack after an error would need a table of types for each instruction.
- An array of numbers is a `std::vector` of numbers, so an `Integer` takes 8 bytes and a `Boolean` one bit. An element is then no `Value` in memory, so a place is either a pointer to a `Value`, or an array and the number of an element.
- There are no pools. Measured with the best that a pool could do, compiling 170 lines would take 0.21 instead of 0.27 ms, and running gains nothing: numbers need no memory of their own, and texts belong to `std::string`.

### D29: Arrays and dictionaries as values

Arrays could only be used through their elements first, as in FreeBASIC. That made two common things awkward: a function had to fill a parameter instead of returning its result, and an array of arrays needed a record in between. FreeBASIC has no syntax for either, so scripts add some. It only allows what fbc refuses.

- **Types.** `Integer()` is an array and `Integer(String)` a dictionary, also in each other. The parentheses are in the order of the indexes, as in C: with `Dim d As Integer(String)()`, `d("x")` is an array and `d("x")(0)` a number. Those after a name are the first indexes, so `Dim d(String) As Integer()` is the same.
- **`Type` stays small.** The containers are 4 bits each in one number, the outermost in the lowest bits. So a `Type` is compared and copied like before, needs no memory of its own, and there can be 8 levels.
- **Copy on write** was already there for texts, records and arrays (D7), so assigning an array needed no new instruction: it is one more owner. The first change by one of several owners copies one level, whose elements are shared again. Counting owners is enough, as no value can contain itself.
- **Results are moved.** The result of a function already moved from its slot to the caller. But `Return list` first copied the variable into this slot, so two had it until the function ended. `TakeLocal` moves the variable instead, as nothing can use it any more. It is only used for variables of the procedure itself: not for shared ones, not for parameters by reference, and not for `Function = list`, after which the function goes on. There the second owner ends with the function, so nothing is copied either.
- **Arrays are always passed by reference**, as before. A result or another value that isn't a variable gets a slot of its own first.
- **`ReDim` stays.** Growing with `ArrayAdd` is often enough, but `ReDim` sets a size or a lower bound at once, and it is what FreeBASIC has.
- **Not added:** list values such as `{1, 2}` outside of `Dim`, comparing arrays, and forms of `Split` or `Glob` that return the array. Nothing here stands in their way.

## Risks / Trade-offs

- [Reading like FreeBASIC raises the expectation of all of FreeBASIC] → Refused features have their own message, and `docs/scripting.md` starts with what is missing.
- [Looping over files needs an index, as there is no `For Each`] → `Glob` fills an array and returns the count, and `Dir` works as in FreeBASIC. No syntax is invented for it.
- [A command that never ends blocks `Open Pipe`] → The host can cancel, and the guide says it.
- [The POSIX part of `runProcess` can't be tested on Windows] → It is small and kept in a file of its own. The unit tests run on all platforms in CI.
- [Scripts can delete files] → Checking before running, stopping at ignored failures, and the guard of `DeleteFolder` prevent accidents. They are no protection against a harmful script. The host has to ask the user before it runs scripts of others.
- [`std::expected` isn't used on `develop` yet] → GCC 13, current MSVC and Xcode have it. `value()` is avoided, as it needs an exception type from the system library on macOS.
- [`Integer` is 64-bit in the 32-bit build of FBIde] → `std::int64_t` everywhere, never `long` or `size_t` in values.
