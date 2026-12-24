# Spec Delta

## Purpose

Defines the functions that come with the script engine and that a host can provide to its scripts: text, conversion, maths, time and system, files, folders and paths, and starting other programs.

## ADDED Requirements

### Requirement: The library comes in parts
The library SHALL consist of a core part (text, conversion, maths, time, system), a file part (files, folders, paths) and a process part (starting programs). A host chooses which parts a script gets.

#### Scenario: Core part only
- **WHEN** a host provides only the core part and a script uses `Kill`
- **THEN** the script is refused, because `Kill` is an unknown name

#### Scenario: No programs
- **WHEN** a host provides the core and file parts and a script uses `Shell`
- **THEN** the script is refused, because `Shell` is an unknown name

### Requirement: Functions known from FreeBASIC
The core part SHALL provide `Len`, `Left`, `Right`, `Mid`, `InStr`, `InStrRev`, `LCase`, `UCase`, `Trim`, `LTrim`, `RTrim`, `Space`, `String`, `Chr`, `Asc`, `LSet`, `RSet`, `Str`, `Val`, `ValInt`, `ValLng`, `Hex`, `Oct`, `Bin`, `CInt`, `CDbl`, `CBool`, `Timer`, `Date` and `Time`, with FreeBASIC's behaviour. Positions in text count bytes from 1. `Asc` returns an ordinary `Integer`, as there are no unsigned types.

#### Scenario: Parts of a text
- **WHEN** a script runs `Print Mid("hello", 2, 3); "|"; Mid("hello", 9); "|"; Left("ab", 5)`
- **THEN** it prints `ell||ab`

#### Scenario: Searching
- **WHEN** a script runs `Print InStr("hello", "l"); InStr("hello", "z"); InStrRev("hello", "l")`
- **THEN** it prints ` 3 0 4`

#### Scenario: Text to number
- **WHEN** a script runs `Print Val("12abc"); Val("abc"); Val("&HFF")`
- **THEN** it prints ` 12 0 255`

### Requirement: Any of several characters
`InStr`, `InStrRev`, `Trim`, `LTrim` and `RTrim` SHALL have the form with `Any` before the last text, as in FreeBASIC. It looks for each character of this text, and not for the whole.

#### Scenario: Characters to remove
- **WHEN** a script runs `Print "[" & Trim(!"\r\n x \t\n", Any !" \t\r\n") & "]"`
- **THEN** it prints `[x]`

### Requirement: Mathematical functions
The core part SHALL provide `Abs`, `Sgn`, `Int`, `Fix`, `Frac`, `Sqr`, `Sin`, `Cos`, `Tan`, `Asin`, `Acos`, `Atn`, `Atan2`, `Exp`, `Log`, `Rnd` and `Randomize` as in FreeBASIC, and `Min` and `Max` of two numbers. `Rnd` gives the numbers of FreeBASIC's default generator, also after `Randomize` with a number. Each run has its own.

#### Scenario: Same numbers as FreeBASIC
- **WHEN** a script runs `Randomize 5 : Print Rnd()`
- **THEN** it prints ` 0.7433072300627828`, on every platform

### Requirement: Functions for arrays
The core part SHALL provide functions for arrays of any type, also of records: `ArrayLen`, `ArrayAdd`, `ArrayInsert`, `ArrayRemove`, `ArrayCopy` and `ArrayReverse`. `ArrayFind` looks for a simple value, and gives one less than the lower bound when there is none. Lower bounds stay as they are. The types of arrays and values are checked before the script runs.

#### Scenario: Adding to an array
- **WHEN** a script runs `Dim a() As Integer : For i As Integer = 1 To 100000 : ArrayAdd(a(), i) : Next`
- **THEN** each call takes about the same time, however many elements there are

#### Scenario: Wrong type
- **WHEN** a script adds a `String` to an array of `Integer` with `ArrayAdd`
- **THEN** it is refused before it runs

### Requirement: Sorting
`ArraySort` SHALL sort an array of numbers or texts in ascending order, texts by their bytes. With a second array, it brings the elements of this one into the same order. Equal elements keep their order.

#### Scenario: Texts
- **WHEN** a script runs `Dim a(...) As String = {"pear", "apple", "fig"} : ArraySort(a()) : Print a(0); " "; a(1); " "; a(2)`
- **THEN** it prints `apple fig pear`

#### Scenario: Records by one of their fields
- **WHEN** a script puts the sizes of its records into an array `sizes`, and runs `ArraySort(sizes(), files())`
- **THEN** `files()` is in ascending order of the sizes

### Requirement: Functions for dictionaries
The core part SHALL provide `KeyExists`, `ArrayLen`, `ArrayCopy` and `ArrayKeys` for dictionaries with any type of key and value. `ArrayKeys` fills an array of the type of the keys, and gives their number. Numbers are in ascending order, and texts in the order of their bytes.

#### Scenario: Going through a dictionary
- **WHEN** a script fills `names()` with `ArrayKeys(ages(), names())` after setting `ages("Bob")` and `ages("Ann")`
- **THEN** the result is 2, and `names()` has `Ann` and `Bob` in this order

### Requirement: Date and time as a number
The core part SHALL provide `Now` and `Format`, and the file part `FileDateTime`, with FreeBASIC's date serials: a `Double` that counts days from 1899-12-30, with the time as a fraction, in local time. `FileDateTime(path)` is the time of the last change of a file, or 0 when there is none.

#### Scenario: Name with the date
- **WHEN** a script runs `Print Format(46379.75, "yyyy-mm-dd hh:nn:ss")`
- **THEN** it prints `2026-12-23 18:00:00`

#### Scenario: Newer file
- **WHEN** a script runs `If FileDateTime("a.txt") > FileDateTime("b.txt") Then Print "newer"` and `a.txt` was changed a minute after `b.txt`
- **THEN** it prints `newer`

### Requirement: Calculating with dates
The core part SHALL provide `Year`, `Month`, `Day`, `Weekday`, `Hour`, `Minute`, `Second`, `DateSerial`, `TimeSerial`, `DateValue`, `TimeValue`, `IsDate`, `DateAdd`, `DateDiff`, `DatePart`, `MonthName` and `WeekdayName` with FreeBASIC's behaviour, and its constants such as `fbMonday`. An interval, number or text that makes no sense is an error.

#### Scenario: End of the month
- **WHEN** a script runs `Print Format(DateAdd("m", 1, DateSerial(2026, 1, 31)), "yyyy-mm-dd")`
- **THEN** it prints `2026-02-28`

### Requirement: Dates are the same on every system
The functions for dates SHALL NOT depend on the settings of the system. A week starts on Sunday unless a call says otherwise, names are English, and a text is a date when it is written as `yyyy-mm-dd`, `mm/dd/yyyy`, `mm-dd-yyyy`, or with the name of the month.

#### Scenario: Reading a date
- **WHEN** a script runs `Print DateDiff("d", DateValue("2026-12-23"), DateValue("Jan 2, 2027"))`
- **THEN** it prints ` 10`

#### Scenario: Text that isn't a date
- **WHEN** a script runs `Print IsDate("2026-02-30")` and then `Print DateValue("2026-02-30")`
- **THEN** it prints ` 0`, and stops with an error that names the text

### Requirement: Format
`Format(number, mask)` SHALL give a number or a date serial as text, with the masks of FreeBASIC: `0`, `#`, `.`, `,`, `%`, `E+`, `E-`, `+` and `-` for numbers, `d`, `m`, `y`, `h`, `n`, `s`, `t` and `AM/PM` in their different lengths for dates, and `\` or quotes for text. Without a mask it gives all digits. The result doesn't depend on the settings of the system. A mask that can't be read is an error. A half is rounded towards zero, as in FreeBASIC.

#### Scenario: Numbers
- **WHEN** a script runs `Print Format(1234567.891, "#,##0.00"); "|"; Format(5, "000"); "|"; Format(0.256, "0.0%")`
- **THEN** it prints `1,234,567.89|005|25.6%`

#### Scenario: Wrong mask
- **WHEN** a script runs `Print Format(5, "0 bytes")`, where the `e` isn't part of an exponent
- **THEN** it stops with an error that suggests quotes around the text

### Requirement: Environment variables and waiting
The core part SHALL provide `Environ`, `SetEnviron` and `Sleep`. `SetEnviron` changes the variables of this run and of the programs it starts, and never those of the application. `Sleep` needs a time in milliseconds, and ends early when the host cancels the script.

#### Scenario: Own variable
- **WHEN** a script runs `SetEnviron "MODE=fast" : Print Environ("MODE")`
- **THEN** it prints `fast`, and the application has no such variable

### Requirement: Additional text functions
The core part SHALL provide `Replace(text, find, with)`, `Split(text, separator, parts())`, which fills an array and returns the number of parts, `Join(parts(), separator)`, `StartsWith`, `EndsWith` and `Contains`. They compare bytes, so case matters.

#### Scenario: Split and join
- **WHEN** a script runs `Dim parts() As String : Print Split("a,b,,c", ",", parts()); " "; Join(parts(), "-")`
- **THEN** it prints ` 4 a-b--c`

#### Scenario: Replace with an empty search text
- **WHEN** a script runs `Print Replace("abc", "", "x")`
- **THEN** it prints `abc`

### Requirement: System name
`OsName` SHALL return `windows`, `macos` or `linux`, so a script can adapt to the platform.

#### Scenario: Platform check
- **WHEN** a script runs `If OsName = "windows" Then Print "exe"` on Windows
- **THEN** it prints `exe`

### Requirement: Errors in numbers and words
The core part SHALL provide `Err`, the number of the last error, with FreeBASIC's numbers, such as 2 for a file that doesn't exist, 6 for an index outside the bounds, and 11 for a division by zero. What sets it in FreeBASIC sets it here too, to 0 after a success. So a handler has to read it before it prints. `Err = n` changes it. `Erl` is the line of the last error that went to a handler, and `ErrorMessage` the reason of the last failure or error as text.

#### Scenario: In a handler
- **WHEN** an error handler runs `Var number = Err`, and then `Print number; Erl; " "; ErrorMessage()` after `Open "missing.txt" For Input As #1` failed in line 3
- **THEN** it prints ` 2 3` and a text that names the file

#### Scenario: Reset by a success
- **WHEN** a script runs `Err = 5 : Print Err; Err`
- **THEN** it prints ` 5 0`, because `Print` sets it after each value

### Requirement: Causing an error
`Error n` SHALL cause the error with that number, which goes to the handler, or stops the script when there is none.

#### Scenario: Own error
- **WHEN** a script runs `Error 5` without a handler
- **THEN** it stops with a message that has the number 5 and `illegal resume`

### Requirement: Stopping with a message
`Fail(message)` SHALL stop the script as an error with that message and the position of the call. An error handler of the script doesn't get it.

#### Scenario: Own check
- **WHEN** a script runs `Fail "no assets found"` in line 4
- **THEN** it stops with `no assets found` at line 4

### Requirement: Open files
The file part SHALL provide the file statements of the language with FreeBASIC's behaviour, and `FreeFile`, `Eof`, `Lof`, `Loc`, `Seek`, `Input(count, #number)` and `Reset`. File numbers are 1 to 255. Positions count bytes from 1. `Print #` and `Write #` end lines with CRLF on Windows and LF elsewhere, and `Input #` and `Line Input #` accept both.

#### Scenario: Values in a file
- **WHEN** a script writes `Write #1, 5, "a, b"` to a file and reads it with `Input #1, number, text`
- **THEN** `number` is 5 and `text` is `a, b`

#### Scenario: Binary values
- **WHEN** a script opens a new file `For Binary`, runs `Put #1, , number` with an `Integer` that is 258, and then `Get #1, 1, first` with a `String` of 2 bytes
- **THEN** `first` has the bytes 2 and 1, and `Lof(1)` is 8

#### Scenario: End of the file
- **WHEN** a script runs `Line Input #1, text` at the end of the file
- **THEN** `text` is empty, and the script continues

### Requirement: Failures with open files
`Open`, `Close`, `Seek #`, `Get` and `Put` SHALL return a status with FreeBASIC's codes, such as 2 for a file that doesn't exist. The other file statements stop the script when they fail. Files that are still open at the end of a script are closed.

#### Scenario: File that doesn't exist
- **WHEN** a script runs `Open "missing.txt" For Input As #1` as a statement and there is no such file
- **THEN** it stops with an error that names the file

#### Scenario: Number that isn't open
- **WHEN** a script runs `Print #5, "a"` and no file has the number 5
- **THEN** it stops with an error that names the number

#### Scenario: Script that ends early
- **WHEN** a script writes to a file and ends without `Close`
- **THEN** everything it wrote is in the file

### Requirement: File functions
The file part SHALL provide `FileExists`, `FileLen`, `FileCopy`, `Name` and `Kill`, which FreeBASIC has, some of them in `file.bi`. `FileCopy` replaces an existing file. `Name` renames or moves a file or folder, and fails on every platform when the new name exists. `FileCopy`, `Name` and `Kill` return a status. `FileExists` returns -1 or 0.

#### Scenario: Rename onto an existing file
- **WHEN** a script runs `Name("a.txt", "b.txt")` and `b.txt` exists
- **THEN** the result isn't 0, and both files are unchanged, on Windows, macOS and Linux

### Requirement: Copying only what changed
`CopyIfChanged(source, target)` SHALL copy a file when the target is missing, has another size, or is older than the source. Otherwise it does nothing and succeeds. It returns a status.

#### Scenario: Second run
- **WHEN** a script copies a file with `CopyIfChanged` twice and nothing changed in between
- **THEN** the second call doesn't write to the target

### Requirement: Folder functions
The file part SHALL provide `FolderExists`, `MkDir`, `RmDir`, `CurDir`, `ChDir`, `MakeFolders`, which creates missing parent folders and succeeds when the folder exists, and `DeleteFolder`, which deletes a folder with its contents and succeeds when it doesn't exist. All except `FolderExists` and `CurDir` return a status.

#### Scenario: Nested folder
- **WHEN** a script runs `MakeFolders "dist/img/icons"` twice
- **THEN** all three folders exist, and both calls succeed

### Requirement: Deleting folders is guarded
`DeleteFolder` SHALL refuse to delete the root of a drive or file system, the user's home folder, and the current folder of the script or a folder that contains one of these. It deletes symbolic links and never what they point to.

#### Scenario: Current folder
- **WHEN** a script runs `DeleteFolder "."` or `DeleteFolder ".."`
- **THEN** it fails, and nothing is deleted

#### Scenario: Link inside the folder
- **WHEN** a deleted folder contains a link to a folder elsewhere
- **THEN** the link is gone, and the other folder is unchanged

### Requirement: Listing a folder with Dir
`Dir(pattern, attributes, found)` SHALL return the name of the first file in a folder that matches, and `Dir()` the next one, until it returns an empty string. The pattern can have `*` and `?` in its last part. The attributes are FreeBASIC's `fbReadOnly`, `fbHidden`, `fbSystem`, `fbDirectory`, `fbArchive` and `fbNormal`, which are provided as constants. Names are returned in sorted order on every platform. Names that aren't valid Unicode are left out.

#### Scenario: Files of a folder
- **WHEN** a script calls `Dir("src/*.bas")` and then `Dir()` until the result is empty, and `src` has `b.bas`, `a.bas`, `c.txt` and a folder `d.bas`
- **THEN** the results are `a.bas` and `b.bas`

#### Scenario: Subfolders
- **WHEN** a script calls `Dir("*", fbDirectory)` in a folder that has a folder `sub` and a file
- **THEN** the results are `.`, `..` and `sub`

### Requirement: Finding files
`Glob(pattern, files())` SHALL fill an array with the files that match a pattern, and return their number. `*` and `?` match within a name and `**` matches any number of folders. The result is sorted, and equal on every platform for the same files. In names with wildcards, the case of the letters A to Z is ignored. Names that start with a dot are found only when the pattern names the dot. No match gives an empty array.

#### Scenario: Files in subfolders
- **WHEN** `assets` contains `b.png`, `img/a.PNG` and `.cache/c.png`, and a script runs `Glob("assets/**/*.png", files())`
- **THEN** the result is 2, and `files` has `assets/b.png` and `assets/img/a.PNG`

#### Scenario: Missing folder
- **WHEN** a script runs `Glob("nothing/*.png", files())` and there is no such folder
- **THEN** the result is 0, and `files` is empty

#### Scenario: Link that points to its parent
- **WHEN** a folder contains a symbolic link to a folder above it
- **THEN** `**` doesn't follow the link, and `Glob` returns

### Requirement: Reading and writing whole files
`ReadText(path)` SHALL return the bytes of a file, and stop the script when it can't be read. `WriteText(path, text)` replaces a file, `AppendText(path, text)` adds to it, and both return a status. Neither changes line ends or encoding.

#### Scenario: Round trip
- **WHEN** a script writes the result of `ReadText` for a file with CRLF line ends to another file
- **THEN** both files have the same bytes

### Requirement: Path functions
The file part SHALL provide `PathJoin`, `FileName`, `FileStem`, `FileExt` and `FolderName`. All functions accept `/` on every platform, and return paths with `/`. Relative paths start at the current folder of the script. Names can contain any character that the file system allows.

#### Scenario: Parts of a path
- **WHEN** a script runs `Print FileName("a/b.tar.gz"); "|"; FileStem("a/b.tar.gz"); "|"; FileExt("a/b.tar.gz"); "|"; FolderName("a/b.tar.gz")`
- **THEN** it prints `b.tar.gz|b.tar|.gz|a`

#### Scenario: Name outside the system code page
- **WHEN** a script on Windows copies `日本.png`
- **THEN** the copy has the same name and contents

### Requirement: Starting programs
The process part SHALL provide `Shell(command)`, which runs a command in the shell of the system, `Exec(program, arguments)` and `Chain(program)`, which run a program without a shell. They wait until the program ends and return its exit code, or -1 when it can't be started. An exit code never stops the script. A program that can't be started does when the script ignores the result. `Exec` finds a program by its path, or by its name in the current folder of the script or in `PATH`.

#### Scenario: Exit code
- **WHEN** a script runs `Print Shell("exit 3")`
- **THEN** it prints ` 3`

#### Scenario: Ignored exit code
- **WHEN** a script runs `Shell "exit 3" : Print "next"`
- **THEN** it prints `next`

#### Scenario: Missing program
- **WHEN** a script runs `Exec "no-such-program", ""` as a statement
- **THEN** it stops with an error that names the program

### Requirement: Programs run in the context of the script
What a program writes SHALL go to the output of the script while the program runs. The program starts in the current folder of the script, with the variables set by `SetEnviron`, and has no input. When the host cancels the script, the program and those it started are ended.

#### Scenario: Output of a program
- **WHEN** a script runs `Print "a" : Shell "echo b" : Print "c"`
- **THEN** the host receives `a`, `b` and `c` in this order

#### Scenario: Current folder
- **WHEN** a script runs `ChDir "sub"` and then starts a program
- **THEN** the program starts in `sub`

#### Scenario: Cancelled program
- **WHEN** a script runs a program that takes a minute, and the host cancels the script
- **THEN** the script stops within a second, and the program has ended

### Requirement: Pipes
`Open Pipe command For Input As #number` SHALL run a command and let the script read its output like a file. `For Output` gives everything that the script writes to the command as its input. `For Binary Access Read` and `Access Write` do the same for `Get` and `Put`. The command runs to its end when the pipe is opened for reading, and when it is closed for writing.

#### Scenario: Reading the output of a command
- **WHEN** a script opens a pipe to `echo hi` for input and runs `Line Input #1, text`
- **THEN** `text` is `hi`, and nothing is printed

#### Scenario: Writing to a command
- **WHEN** a script opens a pipe to `sort` for output, prints the lines `b` and `a` to it, and closes it
- **THEN** the output of the script has `a` before `b`

### Requirement: Archives
A host SHALL be able to provide `Zip` and `Unzip` as a part of its own, as they need a library that the engine doesn't have. `Zip(source, archive)` puts a file, or the contents of a folder, into a new archive, and `Zip(files(), archive)` the files of an array with their relative paths. `Unzip(archive, folder)` writes the files of an archive into a folder. An archive that couldn't be finished is deleted. Names are UTF-8, and dates are kept.

#### Scenario: Folder
- **WHEN** a script runs `Zip("dist", "game.zip")` and `dist` has `readme.txt` and `data/a.png`
- **THEN** the archive has the files `readme.txt` and `data/a.png`

#### Scenario: Archive that points outside
- **WHEN** a script unpacks an archive that has a file `../a.txt`
- **THEN** the call fails, and nothing is written outside of the folder
