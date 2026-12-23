# Scripts

FBIde can run scripts in a small language that reads like FreeBASIC. It is meant for the tasks around a program: copy and rename files, generate a source file, run a tool, prepare a folder for a release.

```
fbide script pack.txt release
```

A script is checked completely before it runs. An error in the last line is reported before the first line has done anything.

- [Differences to FreeBASIC](#differences-to-freebasic)
- [The language](#the-language)
- [Functions](#functions)
- [Command line](#command-line)

## Differences to FreeBASIC

Scripts have no syntax of their own. What they share with FreeBASIC means the same in both (64-bit FreeBASIC, `-lang fb`).

**Not in scripts:** classes, methods, inheritance, operators for types, `Enum`, `Union`, pointers, the preprocessor (`#include`, `#define`, ...), `Goto`, `Gosub` and labels, `Static`, `With`, `Asm`, input from the keyboard, `Random` files, `Lock`, and all number and string types except the four below. A script that uses one of these is refused with a message that names it.

**Different:**

- Every array can change its size. `Erase` empties every array.
- Using an array outside of its bounds stops the script, as does an integer division by zero.
- `And` and `Or` work on bits, as in FreeBASIC. For conditions there are also `AndAlso` and `OrElse`, which only look at the second part when it matters.
- There are no unsigned numbers. `Asc` returns an `Integer`, so `Print` puts a space before it.
- When a statement such as `Open` or a function such as `FileCopy` fails and the script ignores it, the script stops. See [When something fails](#when-something-fails).
- `Print #` and `Input #` stop the script when the file isn't open for them.
- What other programs write goes to the output of the script. `Open Pipe` runs the command when the pipe is opened for reading, or closed after writing. See [Programs](#programs).
- `Dir` returns names in sorted order.
- Procedures need no `Declare`, and those of a namespace are written inside of it. A script can use names of functions such as `Name` for its own variables.

**Added:** functions such as `Split`, `Glob` and `MakeFolders`. The tables below mark them with **+**.

## The language

### Types and variables

| Type | Values |
|---|---|
| `Boolean` | `True`, `False` |
| `Integer` | whole numbers with 64 bits, on every system |
| `Double` | numbers with a fraction |
| `String` | text in UTF-8. Lengths and positions count bytes |

Variables are declared before they are used. `Var` takes the type from the value.

```freebasic
Dim count As Integer = 3
Dim title As String, ratio As Double
Var product = "FBIde"
Const kVersion = "1." & 5

ratio = count / 2
title = product & " " & kVersion
Print title, ratio
```
```text
FBIde 1.5      1.5
```

Numbers and `Boolean` convert to each other. Text and numbers don't, except with `&`, which joins everything as text. Use `Str` and `Val` for the rest.

A variable is known until the end of the block that it is declared in. Procedures see variables of the main program only when these are declared with `Dim Shared`.

### Arrays

The bounds are inclusive, and the lower one is 0 unless it is given.

```freebasic
Dim numbers(3) As Integer             ' 0 to 3, so four of them
Dim months(1 To 12) As String
Dim names() As String                 ' empty
Dim files(...) As String = {"a.bas", "b.bas"}

ReDim names(1)
names(1) = "x"
ReDim Preserve names(5)               ' keeps the values
Print UBound(numbers); LBound(months); names(1); UBound(names); UBound(files)
Erase names
Print UBound(names)
```
```text
 3 1x 5 1
-1
```

An array is used through its elements. As in FreeBASIC, a procedure gets a whole array with `()` after its name, and can fill it. A function can't return one.

```freebasic
Dim parts() As String
Print Split("red,green,blue", ",", parts())
For i As Integer = 0 To UBound(parts)
    Print "["; parts(i); "]";
Next
Print
```
```text
 3
[red][green][blue]
```

### Records

`Type` declares a record. Its fields can have any type, also other records and arrays. Records are values: assigning one copies everything in it.

```freebasic
Type Asset
    source As String
    size As Integer
    tags(Any) As String               ' an array without elements yet
End Type

Type Pack
    icon As Asset
    files(Any) As Asset
End Type

Dim pack As Pack
ReDim pack.files(1)
pack.files(1).source = "a.png"
ReDim (pack.files(1).tags)(0)         ' parentheses, as the array has an index before it
pack.files(1).tags(0) = "image"

Dim copy As Pack = pack
copy.files(1).source = "b.png"
Print pack.files(1).source; " "; copy.files(1).source; " "; copy.files(1).tags(0)
```
```text
a.png b.png image
```

### Conditions and loops

```freebasic
For i As Integer = 1 To 5
    If i = 2 Then Continue For

    If i = 1 Then
        Print "first"
    ElseIf i = 5 Then
        Print "last"
    Else
        Print i
    End If
Next

Select Case 7
Case 1, 3
    Print "one or three"
Case 5 To 9
    Print "five to nine"
Case Is > 9
    Print "more"
Case Else
    Print "something else"
End Select

Dim n As Integer = 1
While n < 100
    n *= 3
Wend
Do
    n -= 50
Loop Until n < 0
Print n
```
```text
first
 3
 4
last
five to nine
-7
```

`Exit` and `Continue` name the loop that they mean, as in `Exit For`.

### Procedures

A procedure can be used before the place where it is declared.

```freebasic
Greet "Ann"
Greet "Bob", 2

Dim text As String = "x"
Double_ text
Print text; Sum(3)

Dim list() As Integer
Fill list(), 3
Print list(1); list(3); UBound(list)

Sub Greet(who As String, times As Integer = 1)
    For i As Integer = 1 To times
        Print "Hello "; who
    Next
End Sub

Sub Double_(s As String)
    s = s & s                         ' changes the variable of the caller
End Sub

Function Sum(count As Integer) As Integer
    Dim result As Integer
    For i As Integer = 1 To count
        result += i
    Next
    Return result
End Function

Sub Fill(list() As Integer, count As Integer)
    ReDim list(1 To count)
    For i As Integer = 1 To count
        list(i) = i * 10
    Next
End Sub
```
```text
Hello Ann
Hello Bob
Hello Bob
xx 6
 10 30 3
```

As in FreeBASIC, text, records and arrays are passed by reference, and numbers by value. `ByRef` and `ByVal` choose another way.

### Namespaces

`Namespace` keeps names together that belong together. Outside of it, they are used with its name in front. So two namespaces can have the same names, and a longer script stays easy to read.

```freebasic
Dim Shared count As Integer = 10

Namespace Assets
    Const Folder = "assets"
    Dim count As Integer = 0

    Sub Add(file As String)
        count += 1                    ' the closest one: Assets.count
        ..count += 1                  ' the one outside of all namespaces
        Print Folder & "/" & file
    End Sub
End Namespace

Namespace Assets.Icons
    Sub Add(size As Integer)
        Assets.Add("icon" & size & ".png")
    End Sub
End Namespace

Assets.Add("logo.png")
Assets.Icons.Add 32
Print Assets.count; count
```
```text
assets/logo.png
assets/icon32.png
 2 12
```

- A namespace has only declarations: `Dim`, `Const`, `Type`, `Sub`, `Function`, `Using` and other namespaces. It can't be inside of a procedure or block.
- Its variables are visible in all procedures, as with `Dim Shared`. They have their first values before the script starts, so these have to be constant.
- Several blocks with the same name add to the same namespace.

`Using` makes the names of a namespace available without its name in front, until the end of the procedure, block or namespace.

```freebasic
Namespace Debug
    Const Folder = "bin/debug"
End Namespace

Namespace Release
    Const Folder = "bin/release"
    Const Level = 3
End Namespace

Sub Show()
    Using Release
    Print Folder; Level
End Sub

Show
Using Debug, Release
Print Level; " "; Debug.Folder
```
```text
bin/release 3
 3 bin/debug
```

Names that are found without `Using` win, such as those of the procedure or of the script. Here `Print Folder` in the last line would be an error, as both namespaces have one.

### Output and the end

`Print` puts a space before numbers that aren't negative. `;` joins, `,` goes to the next column, and either at the end keeps the line open. `Write` puts commas between values and quotes around text. `End` stops the script with an exit code from 0 to 255.

```freebasic
Print "a"; 1; -1, "b";
Print "c"
Write "a b", 5
If 1 + 1 <> 2 Then End 3
```
```text
a 1-1         bc
"a b",5
```

## Functions

A **+** marks what FreeBASIC doesn't have.

### Text

Positions count from 1. Searching compares exactly, also the case.

| Function | Result |
|---|---|
| `Len(text)` | number of bytes |
| `Left(text, count)`, `Right(text, count)` | the start, the end |
| `Mid(text, start)`, `Mid(text, start, count)` | a part |
| `InStr(text, find)`, `InStr(start, text, find)` | first position of `find`, or 0 |
| `InStrRev(text, find)`, `InStrRev(text, find, start)` | last position, or 0 |
| **+** `StartsWith(text, start)`, `EndsWith(text, end)`, `Contains(text, find)` | `Boolean` |
| **+** `Replace(text, find, with)` | the text with every `find` replaced |
| **+** `Split(text, separator, parts())` | puts the parts into the array. The result is their number |
| **+** `Join(parts(), separator)` | the reverse of `Split` |
| `LCase(text)`, `UCase(text)` | A to Z in the other case |
| `Trim(text)`, `LTrim(text)`, `RTrim(text)` | without spaces at both ends, the start, the end |
| `Trim(text, remove)`, ... | without repetitions of `remove` |
| `Space(count)`, `String(count, text)`, `String(count, code)` | a repeated character |
| `Chr(code)`, `Chr(code1, code2)`, ... | text of characters from 0 to 255, up to three |
| `Asc(text)`, `Asc(text, position)` | code of a character, or 0 |

### Conversion

| Function | Result |
|---|---|
| `Str(value)` | text of a value, a number without a space before it |
| `Val(text)` | `Double` at the start of the text, or 0. Also `&HFF` |
| `ValInt(text)`, `ValLng(text)` | `Integer` at the start of the text, or 0 |
| `CInt(value)`, `CDbl(value)`, `CBool(value)` | the value in another type. `CInt` rounds halves to the even number |
| `Hex(number)`, `Oct(number)`, `Bin(number)` | digits in base 16, 8 and 2 |
| `Hex(number, digits)`, ... | exactly that many digits |

### Numbers

| Function | Result |
|---|---|
| `Abs(number)`, `Sgn(number)` | without the sign, and the sign as -1, 0 or 1 |
| `Int(number)`, `Fix(number)` | rounded down, and rounded towards 0 |
| `Sqr(number)` | square root |

### System

| Function | Result |
|---|---|
| **+** `OsName()` | `windows`, `macos` or `linux` |
| `Environ(name)` | an environment variable, or an empty text |
| `SetEnviron("NAME=value")` | sets a variable for this script and the programs it starts. Returns 0, or -1 for a wrong text |
| `Date()`, `Time()` | now, as `mm-dd-yyyy` and `hh:mm:ss` |
| `Timer()` | seconds from some moment on, to measure time |
| `Sleep(milliseconds)` | waits |
| **+** `Fail(message)` | stops the script with an error |

### When something fails

Statements and functions that can fail have a result, as in FreeBASIC: 0 for success. The tables mark them with **S**. A script can look at the result. When it doesn't, a failure stops the script with the reason. So a script needs no checks to be safe.

```freebasic
FileCopy "readme.txt", "dist/readme.txt"            ' stops the script when it fails
If FileCopy("notes.txt", "dist/notes.txt") <> 0 Then Print "no notes"
If Open("notes.txt" For Input As #1) <> 0 Then Print "still no notes"
```

### Reading and writing files

Paths can use `/` on every system, and results always do. Relative paths start at the current folder of the script.

```freebasic
Dim f As Integer = FreeFile
Open "list.txt" For Output As #f
Print #f, "first line"
Write #f, "a, b", 5
Close #f

Dim text As String, number As Integer
Open "list.txt" For Input As #f
Line Input #f, text
Print text
Input #f, text, number
Print text; number; Eof(f)
Close #f
```
```text
first line
a, b 5-1
```

| Statement | |
|---|---|
| `Open path For mode As #n` | **S** `mode` is `Input` to read, `Output` to replace a file, `Append` to add to it, or `Binary` to read and write bytes |
| `... For Binary Access Read As #n` | only reads. `Access Write` starts with an empty file, as in FreeBASIC |
| `... For Input Encoding "utf8" As #n` | with a byte order mark at the start of the file |
| `Close #n`, `Close` | **S** Closes one file or all. The end of the script does it as well |
| `Print #n, values`, `Write #n, values` | write a line like `Print` and `Write` |
| `Line Input #n, text` | reads a line |
| `Input #n, variable, ...` | reads values that are separated by commas, as `Write` makes them |
| `Get #n, position, variable`, `Put #n, position, value` | **S** Bytes of a value. Without a position they go on where they are: `Get #n, , variable` |
| `Seek #n, position` | **S** The next position to read or write |

With `Get`, a text is filled up to its length. `Get #n, , numbers()` reads a whole array, and `Get #n, , text, , count` also gives the number of bytes. `Open`, `Close`, `Get` and `Put` have a form with a result, such as `Open("a.txt" For Input As #1)`.

| Function | |
|---|---|
| `FreeFile()` | a number that no open file has |
| `Eof(n)` | -1 at the end of the file, otherwise 0 |
| `Lof(n)` | size in bytes |
| `Seek(n)`, `Loc(n)` | the next position, which counts from 1, and the last one |
| `Input(count, #n)` | text with that many bytes |
| `Reset()` | closes all files |

Whole files are simpler:

| Function | |
|---|---|
| **+** `ReadText(path)` | the contents of a file. Stops the script when it can't be read |
| **+** `WriteText(path, text)`, `AppendText(path, text)` | **S** Replaces the contents of a file, or adds to them |

### Files

| Function | |
|---|---|
| `FileExists(path)`, `FileLen(path)` | -1 when there is a file, otherwise 0, and its size |
| `FileCopy(source, target)` | **S** Copies, also over an existing file |
| **+** `CopyIfChanged(source, target)` | **S** Copies only when the target is missing, older or has another size |
| `Name(path, newPath)` | **S** Renames or moves a file or folder. Fails when `newPath` exists |
| `Kill(path)` | **S** Deletes a file |

### Folders

| Function | |
|---|---|
| `Dir(pattern)`, `Dir(pattern, attributes)` | name of the first file in a folder that matches, or an empty text |
| `Dir()` | the next one |
| **+** `Glob(pattern, files())` | puts the paths of all files that match into the array, sorted. The result is their number |
| **+** `FolderExists(path)` | -1 when there is a folder, otherwise 0 |
| `MkDir(path)`, `RmDir(path)` | **S** Creates one folder, deletes an empty one |
| **+** `MakeFolders(path)` | **S** Creates a folder and those around it. Fine when it exists |
| **+** `DeleteFolder(path)` | **S** Deletes a folder with everything in it. Fine when it doesn't exist |
| `CurDir()`, `ChDir(path)` | the current folder of the script, and **S** changing it |

```freebasic
Dim file As String = Dir("src/*.bas")
While Len(file) > 0
    Print file
    file = Dir()
Wend
```

`Dir` finds normal files, also read-only ones. Add attributes to find others: `fbDirectory`, `fbHidden`, `fbSystem`, `fbReadOnly`, `fbArchive`, and `fbNormal`, which is the usual choice. `Dir("*", fbDirectory)` finds only folders, also `.` and `..`. A third argument gets the attributes of what was found.

In a pattern for `Glob`, `*` stands for any part of a name, `?` for one character, and `**` for any number of folders. Hidden files, whose names start with a dot, need a pattern that starts with a dot.

`DeleteFolder` refuses the root of a drive, your home folder, the current folder, and folders that contain one of these. There is no way to get a deleted folder back.

### Programs

| Function | |
|---|---|
| `Shell(command)` | runs a command in the shell of the system: `cmd.exe` on Windows, `/bin/sh` elsewhere |
| `Exec(program, arguments)` | runs a program without a shell |
| `Chain(program)` | the same without arguments |
| `Open Pipe command For Input As #n` | runs a command, and lets the script read what it writes |
| `Open Pipe command For Output As #n` | gives the command what the script writes |

The script waits until the program ends. The result is the exit code of the program, or -1 when it can't be started. Only the latter stops a script that ignores the result, so look at the exit code when it matters:

```freebasic
If Shell("git --version") <> 0 Then Fail "git is missing"

Dim commit As String
Open Pipe "git rev-parse --short HEAD" For Input As #1
Line Input #1, commit
Close #1
Print "commit "; commit
```

`Exec` finds a program by its path, by its name in the current folder, or in the folders of `PATH`. Programs start in the current folder of the script and with the variables of `SetEnviron`. They can't ask for input.

### Paths

All of these are **+**.

| Function | For `a/b.tar.gz` |
|---|---|
| `FileName(path)` | `b.tar.gz` |
| `FileStem(path)` | `b.tar` |
| `FileExt(path)` | `.gz` |
| `FolderName(path)` | `a` |
| `PathJoin(path1, path2)`, up to four | paths joined with `/` |

### Example

Copies all pictures into one folder, with new names, and writes a list of them.

```freebasic
Const kTarget = "dist/images"
MakeFolders kTarget

Dim pictures() As String
If Glob("assets/**/*.png", pictures()) = 0 Then Fail "no pictures found"

Open "dist/images.txt" For Output As #1
For i As Integer = 0 To UBound(pictures)
    Dim target As String = PathJoin(kTarget, "image" & i + 1 & ".png")
    CopyIfChanged pictures(i), target
    Print #1, target; " = "; pictures(i)
Next
Close #1
Print UBound(pictures) + 1; " pictures"
```

## Command line

```
fbide script [--check] <file> [arguments]
```

`--check` only reports the errors in the script. The exit code is the one of `End`, and 1 after an error. The current folder is the one where the command was started.

`Command(1)` is the first argument after the name of the script, `Command(2)` the next, and `Command(0)` the script itself. Without an argument it is an empty text. `Command()` has all arguments, with spaces between them.

A script can do everything with your files that you can. Read scripts of others before you run them.
