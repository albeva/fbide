# Tasks

Write the tests of a task first, see them fail for the expected reason, then implement. Build: `cmake --build build/claude/debug` (configured with `-DBUILD_TESTING=ON`). Unit tests: `build/claude/debug/tests/tests --gtest_filter='Script*'`. New sources go into `src/lib/CMakeLists.txt`, new tests into `tests/CMakeLists.txt`.

## 1. Tokens (design D5, D9)

- [x] 1.1 Add `Diagnostic.hpp` and `Token.hpp` with positions (line and column from 1, column in bytes), and the table of reserved and refused words with their hints. Verify with a test that no word is in the table twice.
- [x] 1.2 Add `Lexer`: names, literals with range check, `!"…"` escapes, operators, nested comments, `Rem`, ` _`, `:`, and LF, CRLF and CR. Verify with `ScriptLexerTests` for the scenarios of *Source text* and *Literals*, and for an unterminated string and comment, a `_` at the end of the file, and a byte that is no valid character.

## 2. Tree (design D5)

- [x] 2.1 Add `Ast.hpp` and expressions in `Parser`. Verify with `ScriptParserTests`, which print the tree with parentheses, for each pair of neighbouring levels in the precedence table, `-2^2`, `2^-1` and `1 OrElse 0 AndAlso 0`.
- [x] 2.2 Add statements: declarations, assignments, `If` in both forms, `Select Case`, loops, `Exit`, `Continue`, `Print`, `ReDim`, `Erase`, `End`. Verify with a test for each statement and for a missing `End If`, `Next`, `Loop` and `End Select`, whose message names the line of the opening.
- [x] 2.3 Add `Type`, and members in names (`a.b(1).c`). Verify each form of a field, fields named like keywords, and that methods, `Extends`, default values and aliases are refused.
- [x] 2.4 Add procedures and call statements with and without parentheses. Verify the four forms from D5 (`Foo (1), 2`, `Foo (1) + 1, 2`, `Foo(1, 2)`, `a(1) = 2`).
- [x] 2.5 Continue after an error, refuse unsupported features by name, and limit the depth. Verify that errors in lines 3 and 9 are both reported, that each refused word has its hint, and that 100,000 parentheses and a sum of 100,000 terms are errors instead of a crash.

## 3. Context of the host (design D3, D4)

- [x] 3.1 Add `Value` with `Type`, `RecordType`, `Array` and `Record`, and `Operators`. Verify with tests that copies are independent, also of nested arrays, that bounds and default values match the spec, and each operator with each pair of types.
- [x] 3.2 Add `Environment` with `constant`, `variable` and `function`, signatures deduced from the callable, default values, groups, overloads, `Call` and `Status`. Verify with `ScriptEnvironmentTests` that each row of the table in D3 gives the expected signature, that a function can be called through its type-erased form, and that each kind of wrong use throws.

## 4. Checker (design D6)

- [x] 4.1 Add scopes, `Dim Shared`, constants, and the order of names: script before host. Verify with `ScriptCheckerTests` for the scenarios of *Variables and constants are declared* and *Names of a script win over names of the host*.
- [x] 4.2 Add types of expressions, conversions and `Const` values. Verify a wrong type for each kind of statement and operator.
- [x] 4.3 Add records: types, fields, members of variables, elements and results. Verify the refused scenarios of *Records*, and a field of a type declared below.
- [x] 4.4 Add calls: arguments, default values, `ByRef`, overloads and groups. Verify the scenarios of *Passing arguments*, *What the host provides is typed*, *Host functions can be overloaded* and *Names in groups*.

## 5. Running (design D7, D8, D10)

The scenarios are tested with whole scripts, from the source to the output. `ScriptBytecodeTests` test the translation alone.

- [x] 5.1 Add `Script`, `Bytecode`, `Generator` and `Machine` with expressions, variables, `Print` and conversion of numbers to text. Verify with `ScriptRunTests` for the scenarios of *Shared syntax*, *Conversion between types*, *Expressions* and *Print*, for wrapping arithmetic, the smallest `Integer` divided by -1, and with a C locale that uses a decimal comma, if the system has one.
- [x] 5.2 Add control flow, arrays, `Exit`, `Continue` and `End`. Verify the scenarios of *Conditional statements*, *Loops*, *Arrays* and *Ending a script*, and a `For` up to the largest `Integer`.
- [x] 5.3 Add records. Verify the scenarios of *Records*, and `ReDim` and `Erase` of an array in a record in an array.
- [x] 5.4 Add procedures, references, host calls and statuses. Verify the scenarios of *Procedures*, *Errors from the host* and *An ignored failure stops the script*, and `ReDim` of an array while one of its elements, or a field of it, is passed by reference.
- [x] 5.5 Add errors with active procedures, cancelling, and the limits for calls and nesting. Verify *Errors while running*, *The host can cancel a script* (from a second thread), *Limits protect the host* and *Runs are independent*. Assert in debug builds that statements leave nothing on the stacks.
- [x] 5.6 Add the runner for `tests/data/script/*.txt` with expected outputs, and scripts for the examples in the specs. Verify that a wrong expected output makes it fail and names the script.
- [x] 5.7 Write `docs/scripting.md`, the language part: what is missing compared to FreeBASIC, then types and statements. Verify with a test that each example in it is correct, and prints what the block after it says. Examples that use files are only checked.

## 6. Core library

- [x] 6.1 Add `CoreLibrary` with the functions known from FreeBASIC. Verify with `ScriptLibraryTests` for the scenarios, and for negative lengths, positions outside the text and empty strings, as in FreeBASIC.
- [x] 6.2 Add `Replace`, `Split`, `Join`, `StartsWith`, `EndsWith`, `Contains`, `OsName` and `Fail`. Verify the scenarios of *Additional text functions*, *System name* and *Stopping with a message*.
- [x] 6.3 Add the core library to `docs/scripting.md`. Verify with a test that each registered name is in the document.

## 7. File library (design D11)

Tests use a temporary folder of their own and delete only that.

- [x] 7.1 Add the path functions, `CurDir` and `ChDir`. Verify with `ScriptFileLibraryTests` for the scenarios, drive and network paths on Windows, and that the current folder of the process stays the same.
- [x] 7.2 Add `FileExists`, `FileLen`, `FileCopy`, `CopyIfChanged`, `Name`, `Kill`, `ReadText`, `WriteText` and `AppendText`. Verify the scenarios, a name outside the system code page, and bytes that aren't valid UTF-8.
- [x] 7.3 Add `FolderExists`, `MkDir`, `RmDir`, `MakeFolders` and `DeleteFolder` with its guard. Verify each refused folder with a test of the guard alone, which deletes nothing, and the scenario with a link where the system allows creating one.
- [x] 7.4 Add `Glob`. Verify the scenarios, `?`, a pattern without wildcards, an absolute pattern, and the order of the result.
- [x] 7.5 Add the file library to `docs/scripting.md`. Verify with the test from 6.3.

## 8. Syntax of FreeBASIC only

- [x] 8.1 Remove `For Each`, functions that return arrays, assigning whole arrays, and array arguments without `()`, from the language, the host interface and the tests. `Split` and `Glob` fill an array. Verify the scenarios of *The syntax is that of FreeBASIC* and *Arrays*, and that a filled array keeps its lower bound.
- [x] 8.2 Check all sample scripts and the examples in the guide with FreeBASIC 1.10.1 and a header for the functions it lacks. Verify that they compile, except where the guide says that scripts differ: fixed arrays that change their size, and procedures without `Declare`.

## 9. File statements (design D15)

- [x] 9.1 Add `Environment::statement` and `Call::state`. Verify that statements aren't names of a script, that a state is new for each run, and that `finish` is called only after a run without an error.
- [x] 9.2 Parse `Open`, `Open Pipe`, `Close`, `Print #`, `Write`, `Write #`, `Input #`, `Line Input #`, `Get`, `Put`, `Seek` and the forms with a result. Verify with `ScriptParserTests` for each form, and that `Random`, `Lock`, devices and input from the keyboard are refused by name.
- [x] 9.3 Add `ScriptFile`, `Files` and the statements. Verify with `ScriptFileStatementTests` for the scenarios of *Open files*, each mode, a wrong number, reading and writing in the wrong mode, `utf8`, and all types in `Get` and `Put`.
- [x] 9.4 Add `Dir` with its constants. Verify the scenarios of *Listing a folder with Dir*.
- [x] 9.5 Compare a sample script that writes and reads files in each mode with the output of FreeBASIC 1.10.1.

## 10. Programs (design D16)

- [x] 10.1 Add `runProcess` for Windows and POSIX. Verify exit codes, both outputs, a text as input, the folder, the environment, a missing program, output of 10 MB, and cancelling with a child process.
- [x] 10.2 Add `Shell`, `Exec`, `Chain`, `Open Pipe`, `SetEnviron` and `Sleep`. Verify with `ScriptProcessTests` for the scenarios.

## 11. Command line (design D12)

- [x] 11.1 Add `ScriptCommand`: load, check, run, report errors, exit code. Verify by unit test for the format of the messages.
- [x] 11.2 Parse `script [--check] <file> [arguments]` in `App::parseCli`, and add it to the help text. Verify each scenario of `script-cli` with the built program, including a missing file name, and that `fbide format` and a normal start with a file work as before.
- [x] 11.3 Add an entry to `change-log.md`, a page `doxygen/scripting.md` on how to provide names to scripts, and its link in `doxygen/mainpage.md`. Verify that the example in it compiles as part of `ScriptEnvironmentTests`.

## 12. Integration

- [x] 12.1 Run a script that copies, renames and lists files in nested folders with `fbide script`, twice. Verify the result, and that the second run copies nothing.
- [ ] 12.2 Run `clang-format` and `clang-tidy` on the new files. Verify that there are no findings.
- [x] 12.3 Build and run all tests: `ctest --test-dir build/claude/debug --output-on-failure` (on macOS with `-LE gui`). Verify that all pass.

## 13. Saved scripts (design D17)

- [x] 13.1 Add `Environment::fingerprint`. Verify that it changes with each part of the environment, and not with the order of registration.
- [x] 13.2 Add `BytecodeFile` with `Script::save` and `Script::load`. Verify with `ScriptSaveTests` for the scenarios, and that all sample scripts have the same instructions and output after loading.
- [x] 13.3 Verify that each changed byte and each length of a cut off file is refused.
- [x] 13.4 Describe it in `doxygen/scripting.md`, with where a cache belongs.

## 14. Namespaces (design D18)

- [x] 14.1 Parse `Namespace`, `Using`, `..Name` and dotted names in types and `For`. Verify with `ScriptParserTests`, including misplaced and unfinished blocks and `Print Using`.
- [x] 14.2 Add `Names` and use it in the checker. Verify the scenarios of *Namespaces*, *Names are found from the inside out* and *Using* with `ScriptNamespaceTests`.
- [x] 14.3 Let `Environment` take names in several namespaces, and refuse a name that is also a namespace. Verify the scenarios of *Names in namespaces*.
- [x] 14.4 Set the variables of namespaces before the program starts. Verify with a procedure that is called above its namespace.
- [x] 14.5 Compare the tests that both accept with FreeBASIC 1.10.1, and add a sample script with namespaces.
- [x] 14.6 Describe namespaces in `docs/scripting.md` and `doxygen/scripting.md`. Verify that all examples in the guide compile with both.

## 15. Memory and cleanup (design D7)

- [x] 15.1 Share strings, arrays and records between copies of a `Value` until one changes. Verify with `ScriptValueTests` and `ScriptRunTests` that copies stay independent at every level, also in procedures and on several threads.
- [x] 15.2 Pass strings to functions of the host without copying, and append with `&` in place. Verify that a function sees the text of the script itself.
- [x] 15.3 Refuse a text as the bound of an array, also `"any"`. Verify with `ScriptParserTests` and `ScriptCheckerTests`.
- [x] 15.4 Leave out names that aren't valid Unicode in `Dir`. Verify with `ScriptFileLibraryTests` on Windows.
- [x] 15.5 Store each constant once, and free the memory of an array with `Erase`. Verify with `ScriptBytecodeTests` that 0 and -0 stay different.
- [x] 15.6 Use what the listing of a folder tells in `Glob`, instead of asking for each file.
- [x] 15.7 Move `Signature` out of `Ast.hpp`, so that hosts and the library don't include the tree, and `toText` for bytecode to the tests.

## 16. Less code (design D5 to D7)

- [x] 16.1 Put the binary operators, the blocks and the refused words into tables, and shorten the parser, the checker and the generator. Verify with all script tests, and by comparing messages and output with those of the earlier version for changed copies of the scripts in the tests.
- [x] 16.2 Use references for parts of results instead of separate instructions. Verify with `ScriptRunTests`, and that saved scripts with the old instructions are refused.
- [x] 16.3 Don't calculate with a literal after an error in it, which stopped the program for `IIf("a", 1, 2)` and `1e300 \ 2`. Verify with `ScriptCheckerTests`.

## 17. Errors for the GUI (design D9)

- [x] 17.1 Give `Script::compile` and `Script::load` the origin of a script, and use `Diagnostic` with origin and active procedures for all errors. Verify the scenarios of *Errors say where they are from* with `ScriptDiagnosticTests`.
- [x] 17.2 Replace bytes in messages that aren't UTF-8. Verify with `Fail` and all kinds of wrong bytes.
- [x] 17.3 Leave out errors that follow from another one. Verify the scenarios of *One mistake is reported once*, and that no script with an error is accepted, by comparing with the earlier version for changed copies of the scripts in the tests.
- [x] 17.4 Move the text of an error from `ScriptCommand` to the engine, and describe in `doxygen/scripting.md` how a host shows errors.

## 18. Error handlers, enumerations and dates (design D19 to D21)

- [x] 18.1 Add labels, `Goto` and `If … Goto`. Verify the scenarios of *Labels and Goto* with `ScriptJumpTests`, including jumps into and out of all blocks, and past declarations of all types.
- [x] 18.2 Add `On Error Goto`, `On Local Error Goto`, `Err`, `Erl`, `Error` and `ErrorMessage`. Verify the scenarios of *Error handlers* and *Errors in numbers and words* with `ScriptErrorHandlerTests`, including errors in expressions, arguments, loops and nested calls, and that saved scripts behave the same.
- [x] 18.3 Add `Enum`, also as a type and in namespaces, and `Select Case As Const`. Verify the scenarios of *Enumerations* and *Conditional statements* with `ScriptEnumTests`.
- [x] 18.4 Add `Now`, `FileDateTime` and `Format`. Verify the scenarios of *Date and time as a number* and *Format* with `ScriptFormatTests`, and by comparing with FreeBASIC for many masks and numbers.
- [x] 18.5 Compare the tests that both accept with FreeBASIC 1.10.1, and add a sample script.
- [x] 18.6 Describe all of it in `docs/scripting.md` and `doxygen/scripting.md`. Verify that all examples in the guide compile with both.

## 19. More functions, dictionaries and calls from the host (design D22 to D26)

- [x] 19.1 Add the mathematical functions, `Rnd`, `LSet`, `RSet`, the forms with `Any`, `Swap` and `Mid(...) =`. Verify the scenarios of *Any of several characters*, *Mathematical functions*, *Swap* and *Replacing a part of a text* with `ScriptLibraryTests` and `ScriptRunTests`, and by comparing with FreeBASIC 1.10.1.
- [x] 19.2 Add the functions for dates. Verify the scenarios of *Calculating with dates* and *Dates are the same on every system* with `ScriptDateTests`, and by comparing with FreeBASIC for many dates and intervals.
- [x] 19.3 Add dictionaries. Verify the scenarios of *Dictionaries* and *Missing entries of a dictionary* with `ScriptDictionaryTests`, also in records, as parameters, with error handlers and in saved scripts.
- [x] 19.4 Add functions of the host for any type, and those for arrays and dictionaries. Verify the scenarios of *Functions for any type*, *Functions for arrays*, *Sorting* and *Functions for dictionaries* with `ScriptCollectionTests`, and that adding to a large array takes as long as to a small one.
- [x] 19.5 Add records and enumerations of the host. Verify the scenarios of *Types of the host* with `ScriptHostTypeTests`, and that a saved script is refused when a field of the host changes.
- [x] 19.6 Add scripts that stay loaded, and procedures that the host calls. Verify the scenarios of *A script can stay loaded* and *Procedures that the host calls* with `ScriptInstanceTests`.
- [x] 19.7 Add limits for time and memory. Verify the scenarios of *Limits for time and memory* with `ScriptLimitTests`, and that scripts without limits are as fast as before.
- [x] 19.8 Add `Zip` and `Unzip` to the script command. Verify the scenarios of *Archives* with `ScriptArchiveTests`, and by opening the archives with another program.
- [x] 19.9 Describe all of it in `docs/scripting.md` and `doxygen/scripting.md`, and add samples. Verify that examples without additions compile with FreeBASIC and print the same.

## 20. Speed, memory and many scripts (design D8, D25, D27 and D28)

- [x] 20.1 Add instructions for one type, for conditions and for places. Verify with `ScriptBytecodeTests`, by comparing the output of random scripts with that of the earlier version and of FreeBASIC, and by measuring loops, elements, fields and calls.
- [x] 20.2 Store numbers in arrays without a `Value` for each. Verify with `ScriptValueTests` and `ScriptRunTests`, also for elements passed by reference, `Swap`, `ReDim Preserve` and the functions for arrays.
- [x] 20.3 Count memory before it is used in all functions of the library, and limit it when the host doesn't. Verify the scenarios of *Limits for time and memory* and *Memory is always limited* with `ScriptLimitTests`, and by measuring the memory of the process.
- [x] 20.4 Limit the variables of all calls, constants made of each other, and nesting. Verify the scenarios of *Limits protect the host* with `ScriptRunTests` and `ScriptParserTests`, and on threads with a small stack.
- [x] 20.5 Refuse to use an instance from two threads, and keep the pipes of a program from others that start at the same time. Verify the scenarios of *Many scripts at the same time* with `ScriptInstanceTests` and `ScriptProcessTests`.
- [x] 20.6 Describe the limits and the use on several threads in `docs/scripting.md` and `doxygen/scripting.md`.

## 21. Arrays and dictionaries as values (design D22 and D29)

- [x] 21.1 Let types have several containers, and dictionaries keys of any simple type. Verify the scenarios of *Keys of a dictionary* with `ScriptDictionaryTests`.
- [x] 21.2 Read and check types such as `Integer(String)()`, and several indexes in a row. Verify the scenarios of *Arrays are values* and *Arrays and dictionaries in each other* with `ScriptContainerTests` and `ScriptCheckerTests`.
- [x] 21.3 Return arrays and dictionaries without copying their elements. Verify the scenarios of *Functions return arrays* with `ScriptContainerTests`, in memory that has only room for one array.
- [x] 21.4 Let functions, variables and procedures of the host use nested types and return them. Verify the scenarios of *Types of the host* with `ScriptContainerTests`.
- [x] 21.5 Compare random programs that nest, copy, return and exchange containers with a model that always copies, and the output of random scripts with that of the earlier version. Measure that loops, calls and dictionaries stay as fast.
- [x] 21.6 Describe it in `docs/scripting.md` and `doxygen/scripting.md`.
