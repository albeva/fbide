# Spec Delta

## Purpose

Defines how an application, the host, runs scripts: the context of functions, constants, variables and data that it provides to them, and how checking, output, errors, cancelling and limits work.

## ADDED Requirements

### Requirement: The host provides the context of a script
The host SHALL define what a script can use besides the language itself: functions, constants, variables, types, and arrays and dictionaries as data. A name that neither the script nor the host defines is an error before the script runs. Nothing is available that the host didn't provide.

#### Scenario: Function of the host
- **WHEN** the host provides a function `Greeting` that takes a `String` and returns a `String`, and a script runs `Print Greeting("Ann")`
- **THEN** the host's function is called with `Ann`, and its result is printed

#### Scenario: Name that isn't provided
- **WHEN** the host doesn't provide `FileCopy` and a script uses it
- **THEN** the script is refused, and the message names `FileCopy`

### Requirement: What the host provides is typed
Everything that the host provides SHALL have types of the script language, and uses of it are checked before the script runs, like those of the script's own names. This includes the number and types of arguments, and default values. A function can change arguments passed by reference, also arrays and dictionaries. It can't return one of these.

#### Scenario: Wrong type for a host function
- **WHEN** the host provides `Greeting(who As String)` and a script contains `Greeting(5)`
- **THEN** the script is refused at that argument, and nothing runs

#### Scenario: Default value
- **WHEN** the host provides `Define(symbol As String, value As String = "")` and a script runs `Define "DEBUG"`
- **THEN** the host's function gets `DEBUG` and an empty string

#### Scenario: Array from the host
- **WHEN** the host provides the variable `Project.Files`, an array of three strings
- **THEN** a script can use `UBound(Project.Files)` and `Project.Files(0)`

#### Scenario: Array filled by the host
- **WHEN** a script passes an array to a function of the host that fills it with three strings
- **THEN** the array has these three elements, and keeps its lower bound

### Requirement: Types of the host
The host SHALL be able to provide records and enumerations. A record is described by the fields of a type in the host, and a script uses it like its own: in variables, arrays, dictionaries and records. Functions and variables of the host can take and give records, arrays and dictionaries, also in each other. An enumeration gives names to numbers, as `Enum … Explicit` does, and is a type name for `Integer`.

#### Scenario: Array of records
- **WHEN** the host provides the variable `Project.Files`, an array of `Project.File` with the fields `path` and `size`, and a script runs `Print Project.Files(0).path`
- **THEN** it prints the path of the first file

#### Scenario: Record for the host
- **WHEN** a script runs `Dim f As Project.File : f.path = "a.bas" : Add(f)` and the host's `Add` takes this record
- **THEN** the host gets a record with the path `a.bas`

#### Scenario: Result of a function
- **WHEN** the host provides the function `Rows`, which returns a `std::vector` of `std::vector<double>`, and a script runs `Print Rows()(1)(0)`
- **THEN** it prints the first number of the second row

#### Scenario: Unknown field
- **WHEN** a script uses `Project.Files(0).name` and the record has no such field
- **THEN** it is refused before it runs

#### Scenario: Enumeration
- **WHEN** the host provides the enumeration `Build.Mode` with `Debug` and `Release`, and a script contains `Dim m As Build.Mode = Build.Mode.Release`
- **THEN** a function of the host that takes the mode gets `Release`

### Requirement: Functions for any type
The host SHALL be able to provide functions that take arrays, dictionaries and values of any type. In each call, all of these have the same type of element, which is checked before the script runs. Such a function works on the array of the script itself, without copying it.

#### Scenario: Element of another type
- **WHEN** `ArrayAdd` takes an array and a value of any type, and a script passes an array of records and a number
- **THEN** it is refused, and the message names the type of the record

### Requirement: Host functions can be overloaded
The host SHALL be able to provide several functions with the same name that differ in the number or types of their parameters. An exact match wins over one that needs a conversion. A call that fits several equally well is an error.

#### Scenario: Optional first argument
- **WHEN** a script runs `Print InStr("hello", "l"); InStr(4, "hello", "l")`
- **THEN** it prints ` 3 4`

### Requirement: Constants and variables of the host
The host SHALL be able to provide constants, whose value is known when the script is checked, and variables, which are read from the host each time the script uses them. A variable can be read-only. Assigning to a constant or a read-only variable is an error before the script runs.

#### Scenario: Variable that changes
- **WHEN** the host changes the value behind a variable while the script runs
- **THEN** the script sees the new value at its next use

#### Scenario: Writing to the host
- **WHEN** the host provides a writable variable and the script assigns to it
- **THEN** the host receives the new value

#### Scenario: Read-only variable
- **WHEN** a script assigns to a read-only variable of the host
- **THEN** it is refused, and nothing runs

### Requirement: Names in namespaces
The host SHALL be able to put names in namespaces, also in each other, which a script uses as `App.Name` or `App.Editor.Name`. They work like the namespaces of a script: `Using App` makes their names available without the prefix. A script can add names to a namespace of the host, for itself.

#### Scenario: Value in a namespace
- **WHEN** the host provides the constant `App.Version`
- **THEN** a script can use `App.Version`, and `Version` alone is an unknown name

#### Scenario: Unknown name in a namespace
- **WHEN** a script uses `App.Nothing`
- **THEN** it is refused, and the message names both the namespace and `Nothing`

#### Scenario: Namespaces in each other
- **WHEN** the host provides a function `App.Editor.Open`, and a script runs `Using App` and `Editor.Open("a.bas")`
- **THEN** the function is called

#### Scenario: Script adds to a namespace of the host
- **WHEN** the host provides `App.Version` and a script declares a constant `Title` in `Namespace App`
- **THEN** the script can use both `App.Version` and `App.Title`

### Requirement: Names of a script win over names of the host
A variable, constant or procedure of a script SHALL hide a host name or namespace with the same name. So a script keeps working when a later version of the host provides more names. Only names that a script gets through `Using` come after those of the host, as in FreeBASIC.

#### Scenario: Variable named like a host function
- **WHEN** the host provides a function `FileName` and a script runs `Dim fileName As String = "a"`
- **THEN** `fileName` is the script's variable in that scope

### Requirement: Errors from the host
A host function SHALL be able to fail with a message. The script then stops at the call, with that message and the position. An unexpected error inside a host function also stops the script, and never ends the application.

#### Scenario: Failing function
- **WHEN** a host function called in line 12 fails with `no such target`
- **THEN** the script stops, and the error has line 12 and the text `no such target`

### Requirement: An ignored failure stops the script
The host SHALL be able to mark the result of a function as a status, an `Integer` where 0 means success. When a script calls such a function as a statement and the status is a failure, the script stops with the reason. When the script uses the result, it continues. A status can also be a number that isn't a failure, such as the exit code of a program.

#### Scenario: Ignored result
- **WHEN** a script runs `FileCopy "missing.txt", "b.txt"`
- **THEN** it stops with an error that names the files and the reason

#### Scenario: Used result
- **WHEN** a script runs `If FileCopy("missing.txt", "b.txt") <> 0 Then Print "skipped"`
- **THEN** it prints `skipped` and continues

### Requirement: A script is checked before it runs
The whole script SHALL be checked before any of it runs. All errors are reported together, in the order of the source, each with line, column, a message, and a stable code that doesn't depend on the text. A script with errors doesn't run at all.

#### Scenario: Error at the end
- **WHEN** the first line of a script deletes a file and its last line has a type error
- **THEN** the error is reported, and the file isn't deleted

#### Scenario: Several errors
- **WHEN** lines 3 and 9 of a script each have an error
- **THEN** both are reported

### Requirement: Errors say where they are from
A host SHALL name the origin of a script when it checks or loads it, such as the path of a file or a field in a project. Every error has this origin, whether it is found before the script runs or while it runs, and both kinds have the same form. A message SHALL always be valid UTF-8, whatever texts a script puts in it.

#### Scenario: Script from a field
- **WHEN** a script with the origin `Game: before compile` has an unknown name in line 2, and another with the origin `Game: after compile` stops in line 5 with an index outside the bounds
- **THEN** both errors have the origin of their script, the line, a message and a code

#### Scenario: Bytes that aren't text
- **WHEN** a script calls `Fail "a" & Chr(255) & "b"`
- **THEN** the message has a replacement character between `a` and `b`

### Requirement: One mistake is reported once
The usual errors that only follow from another one SHALL be left out, so that a script can be checked while somebody is still writing it. At least one error is reported for a script that can't run. Mistakes that have nothing to do with each other are all reported.

#### Scenario: Start of a block with an error
- **WHEN** a script has `If a = 1` without `Then`, some lines, and `End If`
- **THEN** only the missing `Then` is reported, and not the `End If`

#### Scenario: Procedure with an error in its first line
- **WHEN** a parameter in `Sub Pack(source As, count As Integer)` has no type, and the script calls `Pack "a", 1`
- **THEN** only the missing type is reported, and not the call

### Requirement: A checked script can be saved and loaded
A host SHALL be able to save a checked script as bytes, and to load it later without checking the source again. The loaded script behaves like the original, also in its error messages. The bytes don't depend on the platform. Loading SHALL refuse with a reason when the source, what the environment provides, or the version differs from when the script was saved, or when the bytes are damaged.

#### Scenario: Loading
- **WHEN** a script is saved, loaded with the same source and an equal environment, and run
- **THEN** its output, exit code and errors, with their positions, are those of the original

#### Scenario: Changed source
- **WHEN** a saved script is loaded with a source that differs in one character
- **THEN** it is refused because of the source

#### Scenario: Changed constant of the host
- **WHEN** a script that prints the constant `App.Version` is saved, and loaded with an environment where it has another value
- **THEN** it is refused because of the environment

#### Scenario: Damaged file
- **WHEN** any byte of a saved script is changed, or its end is missing
- **THEN** it is refused, and the host keeps running

### Requirement: Errors while running
An error while a script runs SHALL stop it, with a message, line and column, and the procedures that were active with their line. This covers an index outside the bounds, integer division by zero, errors from the host, and exceeded limits.

#### Scenario: Error in a procedure
- **WHEN** line 5 in `Sub Pack`, called from line 20, divides an integer by zero
- **THEN** the error names line 5, `Pack`, and line 20

### Requirement: Output goes to the host
Text that a script prints SHALL go to the host in the order in which it is printed, while the script runs. The engine itself writes nothing to the console or to files.

#### Scenario: Output before an error
- **WHEN** a script prints `a` and then stops with an error
- **THEN** the host has received `a`, and the error separately

### Requirement: The host can cancel a script
The host SHALL be able to cancel a running script from another thread. The script stops soon, also in an endless loop, and the result says that it was cancelled. Host functions that take long can see that the script was cancelled.

#### Scenario: Endless loop
- **WHEN** a script runs `Do : Loop` and the host cancels it
- **THEN** the script stops within 100 ms and is reported as cancelled, not as failed

### Requirement: Limits protect the host
A script SHALL NOT be able to crash the host with deep recursion or nesting, on any thread with a stack of 256 KB. A script can have at least 5,000 nested calls. Calls, expressions, blocks or records nested beyond the limits are reported as an error of the script.

#### Scenario: Endless recursion
- **WHEN** a script calls a procedure that always calls itself
- **THEN** the script stops with an error about too many nested calls, and the host keeps running

#### Scenario: Endless recursion with many variables
- **WHEN** a procedure with 2,000 variables always calls itself
- **THEN** the script stops with the same error, before it needs 50 MB

#### Scenario: Extreme nesting
- **WHEN** a script contains an expression with 100,000 opening parentheses
- **THEN** the script is refused, and the host keeps running

### Requirement: Limits for time and memory
The host SHALL be able to limit how long a script runs, and how much memory its values use, without another thread. A script that exceeds a limit stops with an error that names the limit and the line. No error handler of the script gets it. The time counts for each run and each call from the host. The memory is checked before large values are made, and can exceed the limit by about an eighth.

#### Scenario: Endless loop without another thread
- **WHEN** a script runs `Do : Loop` with a limit of 50 ms
- **THEN** it stops soon after 50 ms with an error about the time

#### Scenario: Growing text
- **WHEN** a script runs `Dim s As String = "x" : Do : s &= s : Loop` with a limit of 64 MB
- **THEN** it stops with an error about the memory, and the process never uses much more

### Requirement: Memory is always limited
A script SHALL have a limit for its memory of 512 MB when the host doesn't set one. Without enough memory in the computer, compiling and running give an error and no exception.

#### Scenario: Constants made of each other
- **WHEN** a script has 40 constants, each made of the one before twice, such as `Const a2 = a1 & a1`
- **THEN** it is refused with an error at the constant that makes them too long

#### Scenario: Function of the library that makes many values
- **WHEN** a script splits a text of a million commas with a limit of 8 MB
- **THEN** it stops with an error about the memory, and the process never uses much more

### Requirement: Many scripts at the same time
The host SHALL be able to run any number of scripts at the same time, each on its own thread, also the same compiled script. They have nothing in common but the environment. Programs that they start don't get anything of another script. Using one loaded script from two threads at once is refused with an exception.

#### Scenario: One script on several threads
- **WHEN** eight threads run the same compiled script
- **THEN** each run has its own variables, and prints the same as alone

#### Scenario: Two threads use one loaded script
- **WHEN** a second thread calls a loaded script while it runs
- **THEN** the second thread gets `std::invalid_argument`, and the script goes on

### Requirement: A script can stay loaded
The host SHALL be able to keep a script after its main program has ended, and to call its procedures. Variables of the main program keep their values between calls, and files stay open. A call can have arguments, which the script can change when they are passed by reference, and gives the result of a function. The script is over when it uses `End`, when an error or the host stops its main program, or when the host ends it.

#### Scenario: Counting calls
- **WHEN** a script has `Dim Shared n As Integer` and `Sub OnSave(path As String)` with `n += 1 : Print path; n`, and the host calls `OnSave` for `a.bas` and `b.bas`
- **THEN** the output is `a.bas 1` and `b.bas 2`

#### Scenario: Result
- **WHEN** a script has `Function CanClose() As Boolean` with `Return False`, and the host calls it
- **THEN** the host gets `false`

#### Scenario: Error in a call
- **WHEN** a call stops with an error
- **THEN** the host gets the error with its line and the active procedures, and can call the script again

#### Scenario: Call during a call
- **WHEN** a function of the host, called by a script, calls the same script
- **THEN** this is refused, and the host keeps running

### Requirement: Procedures that the host calls
The host SHALL name the procedures that it calls, with their parameters and result. A script doesn't need to have them. When it has one with another signature, the script is refused before it runs, and the message shows the right one.

#### Scenario: Procedure that is missing
- **WHEN** the host calls `OnSave` for scripts, and a script has no such procedure
- **THEN** the host can see that before the call, and it isn't an error

#### Scenario: Wrong parameter
- **WHEN** the host names `OnSave(path As String)`, and a script has `Sub OnSave(count As Integer)`
- **THEN** the script is refused at that line, and the message has `Sub OnSave(path As String)`

### Requirement: Runs are independent
Running a script SHALL NOT affect other runs, except through what the host provides. A checked script can run several times, each time with fresh variables. Each run has its own current folder, environment variables and open files; those of the application never change.

#### Scenario: Second run
- **WHEN** a script increments a variable declared with `Dim Shared n As Integer`, prints it, and runs twice
- **THEN** it prints ` 1` both times

#### Scenario: Changing the folder
- **WHEN** a script runs `ChDir "sub"` and then reads `a.txt`
- **THEN** it reads `sub/a.txt`, and the current folder of the application is unchanged
