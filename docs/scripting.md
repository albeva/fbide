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

Scripts have no syntax of their own, except for [dictionaries](#dictionaries) and for [arrays as values](#arrays-as-values). What they share with FreeBASIC means the same in both (64-bit FreeBASIC, `-lang fb`).

**Not in scripts:** classes, methods, inheritance, operators for types, `Union`, pointers, the preprocessor (`#include`, `#define`, ...), `Gosub`, `Resume`, `Static`, `With`, `Asm`, input from the keyboard, `Random` files, `Lock`, and all number and string types except the four below. A script that uses one of these is refused with a message that names it.

**Different:**

- Every array can change its size. `Erase` empties every array.
- Using an array outside of its bounds stops the script, as does an integer division by zero.
- `And` and `Or` work on bits, as in FreeBASIC. For conditions there are also `AndAlso` and `OrElse`, which only look at the second part when it matters.
- There are no unsigned numbers. `Asc` returns an `Integer`, so `Print` puts a space before it.
- When a statement such as `Open` or a function such as `FileCopy` fails and the script ignores it, the script stops. See [When something fails](#when-something-fails).
- `Print #` and `Input #` stop the script when the file isn't open for them.
- What other programs write goes to the output of the script. `Open Pipe` runs the command when the pipe is opened for reading, or closed after writing. See [Programs](#programs).
- An error handler also gets the errors of the procedures that are called, and one that was set in a procedure ends with it. See [Error handlers](#error-handlers).
- An `Enum` is declared outside of procedures.
- `Format` refuses a mask that makes no sense, and writes `ddddd` as `mm/dd/yyyy` in every country.
- Dates don't depend on the country: a week starts on Sunday unless you say otherwise, and `DateValue` reads the forms that are [listed below](#dates).
- `DateDiff` counts quarters and weeks correctly, where FreeBASIC is sometimes off by one. Times and days of the week are also right for dates before 1900.
- A date, interval or month that makes no sense is an error, and not a result of 0.
- `Randomize` always uses the default generator of FreeBASIC.
- `Dir` returns names in sorted order.
- Procedures need no `Declare`, and those of a namespace are written inside of it. A script can use names of functions such as `Name` for its own variables.

**Added:** dictionaries, arrays that can be assigned and returned, and functions such as `Split`, `Glob` and `ArraySort`. The tables below mark them with **+**.

**Functions that aren't there:** those for the screen and the console (`Locate`, `Color`, `Tab`, `Spc`, `Beep`, ...), for bits and memory (`Bit`, `Peek`, `Allocate`, ...), for threads, and `FileAttr`, `FileFlush`, `FileSetEof`, `ExePath`, `SetDate` and `SetTime`.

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

`Swap a, b` exchanges the values of two variables of the same type. They can also be elements of arrays, or whole records.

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

A procedure gets a whole array with `()` after its name, and can fill it.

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

Functions such as `ArrayAdd` and `ArraySort` work with arrays of any type. See [Arrays and dictionaries](#arrays-and-dictionaries).

### Arrays as values

FreeBASIC doesn't have this: an array can be assigned, and a function can return one. The type of an array of `Integer` is `Integer()`, so `Dim a As Integer()` is the same as `Dim a() As Integer`. The `()` after the name of a whole array can be left out.

```freebasic
Function Squares(count As Integer) As Integer()
    Dim result As Integer()
    For i As Integer = 1 To count
        ArrayAdd result, i * i
    Next
    Return result
End Function

Dim a As Integer() = Squares(4)
Dim b As Integer() = a                ' a copy
b(0) = 100
Print a(0); b(0); UBound(a); Squares(3)(2)
```
```text
 1 100 3 9
```

A copy costs nearly nothing, however long the array is. Both share the elements, and only when one of them changes, it gets its own. The same is true for texts, records and dictionaries. What a function returns isn't copied at all.

Arrays can be in arrays. Each has its own size:

```freebasic
Dim rows As String()(), row As String()
Split("a b c", " ", row)
ArrayAdd rows, row
Split("d e", " ", row)
ArrayAdd rows, row
rows(1)(0) = "D"
ReDim Preserve (rows(1))(2)           ' parentheses, as the array has an index before it

For i As Integer = 0 To UBound(rows)
    Print Join(rows(i), "-"); UBound(rows(i))
Next
```
```text
a-b-c 2
D-e- 2
```

### Records

`Type` declares a record. Its fields can have any type, also other records, arrays and dictionaries. An array without elements is `tags(Any) As String`, as in FreeBASIC, or `tags As String()`. Records are values: assigning one copies everything in it.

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

### Dictionaries

A dictionary is like an array, but its index is a text or another key. The type of the keys is in place of the bounds. FreeBASIC doesn't have this.

```freebasic
Dim ages(String) As Integer
ages("Bob") = 41
ages("Ann") = 30
ages("Ann") += 1
Print ages("Ann"); ages("Bob"); ArrayLen(ages)

If KeyExists(ages, "Eve") = False Then Print "no Eve"

Dim names() As String
For i As Integer = 0 To ArrayKeys(ages, names) - 1
    Print names(i); ages(names(i))
Next

Erase ages("Ann")
Print KeyExists(ages, "Ann")
```
```text
 31 41 2
no Eve
Ann 31
Bob 41
false
```

- Assigning to an entry creates it, also with `+=`. A new one starts with 0 or an empty text, so counting needs no preparation.
- Reading an entry that doesn't exist stops the script, like an index outside of an array. `KeyExists` tells whether it is there.
- `Erase ages("Ann")` removes an entry, and `Erase ages` all of them.
- Functions such as `ArrayAdd` that change an entry create it as well. For a procedure of the script it has to be there.
- Keys are `String`, `Integer`, `Double`, `Boolean` or an [enumeration](#enumerations), as in `Dim names(Level) As String`. `A` and `a` are different texts.
- Values can have any type, also a record or an array.
- The type of a whole dictionary is written with its base first: `Integer(String)`. It can be a field, a parameter and the result of a function.

```freebasic
Function Group(words As String()) As String(Integer)()
    Dim result As String(Integer)()   ' for each number an array of texts
    For i As Integer = 0 To UBound(words)
        ArrayAdd result(Len(words(i))), words(i)
    Next
    Return result
End Function

Dim words(...) As String = {"red", "blue", "tan", "grey"}
Dim groups As String(Integer)() = Group(words)
Print Join(groups(3), ","); " "; groups(4)(1); " "; KeyExists(groups, 5)
```
```text
red,tan grey false
```

The parentheses of a type are in the order of the indexes. `String(Integer)()` is a dictionary of arrays, and `String()(Integer)` an array of dictionaries.

### Enumerations

`Enum` gives names to numbers. The first is 0 and each of the others one more than that before it, unless a value is given.

```freebasic
Enum Level
    Info
    Warning
    Failure = 10
End Enum

Enum Target Explicit
    Debug, Release
End Enum

Dim current As Level = Warning
Print current; Level.Failure; Target.Release

Select Case current
Case Info
    Print "fine"
Case Warning, Failure
    Print "look at it"
End Select
```
```text
 1 10 1
look at it
```

A variable of an enumeration is an `Integer`, and can have any value. The names can be used with the name of the enumeration in front or without it. After `Explicit` they always need it.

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

`Select Case` compares numbers and text, and a `Case` can have any expression. `Select Case As Const` is for whole numbers and constant cases only. It reports a value that is there twice.

```freebasic
Select Case LCase("Release")
Case "debug", "test"
    Print "with checks"
Case "release"
    Print "fast"
End Select
```
```text
fast
```

`Goto` continues at a label, a name with `:` at the start of a line. The label has to be in the same procedure, or in the main program for a `Goto` there. A jump can leave blocks and loops, but it can't pass the `Dim` of a variable that is known at the label.

```freebasic
Dim tries As Integer
Again:
tries += 1
If tries < 3 Then Goto Again
Print tries
```
```text
 3
```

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

As in FreeBASIC, text, records and arrays are passed by reference, and numbers by value. `ByRef` and `ByVal` choose another way, except for arrays and dictionaries.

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

### Error handlers

`On Error Goto` names a label where the script continues after an error, instead of stopping. There, `Err` is the number of the error, `Erl` its line, and `ErrorMessage` the reason in words.

```freebasic
On Error Goto Failed
Open "missing.txt" For Input As #1
Print "open"
End

Failed:
Var number = Err                      ' before Print, which sets it to 0
Print "Error"; number; " in line"; Erl
Print ErrorMessage()
End 1
```
```text
Error 2 in line 2
Can't open 'missing.txt': no such file or folder
```

- The handler gets all errors that would stop the script: of statements, of functions such as `ReadText`, a division by zero, an index out of bounds, and those in procedures that are called. Only `Fail` and `End` always stop the script.
- `On Error Goto 0` ends the handler. Without that it stays, also for errors in the handler itself.
- In a procedure, the label has to be in the same procedure, and the handler ends with it. Then the one from before is there again. `On Local Error Goto` means the same.
- `Error n` causes an error with a number.

```freebasic
Function SizeOf_(path As String) As Integer
    On Error Goto Missing
    Return Len(ReadText(path))
Missing:
    Return -1
End Function

Print SizeOf_("missing.txt")
```
```text
-1
```

`Err` also has the result of the last statement or function that could fail, 0 for success. So a script can use it after a function that has no result of its own, such as `FileLen`. As in FreeBASIC, a `Print` that works sets it to 0 as well, so keep it in a variable first.

The numbers are those of FreeBASIC:

| Number | Error |
|---|---|
| 1 | illegal function call, and everything without another number |
| 2 | a file can't be opened or deleted |
| 3 | a file can't be read or written |
| 4 | out of memory, or too many calls inside of each other |
| 6 | index out of bounds |
| 11 | integer division by zero, which FreeBASIC can't handle |
| -1 | a file can't be renamed, a folder can't be created, or a program can't be started |

### Limits

A script that never ends by itself, or that needs more and more memory, stops with an error. No error handler gets the one about memory.

- 512 MB for all values. An array needs 8 bytes for each `Integer` or `Double`, one bit for each `Boolean`, and 16 bytes for each `String` and its text.
- 10,000 calls inside each other, fewer when their procedures have hundreds of variables.
- 16 million values in one array.
- 8 arrays or dictionaries inside each other, as in `Integer()()`.
- 100 blocks, calls or parentheses inside each other, and 200 operators in a row, such as `a & b & c`.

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
| `Trim(text, Any characters)`, ... | without any of these characters |
| `InStr(text, Any characters)`, `InStrRev(text, Any characters)`, ... | position of any of these characters |
| `Mid(text, start, count) = value` | puts a value over a part of a variable, which keeps its length. `count` can be left out |
| `LSet(variable, value)`, `RSet(variable, value)` | gives a variable a value at the left or right. It keeps its length, filled with spaces |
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
| `Format(number, mask)` | a number or date as the mask shows it. See [Format](#format) |

### Numbers

| Function | Result |
|---|---|
| `Abs(number)`, `Sgn(number)` | without the sign, and the sign as -1, 0 or 1 |
| `Int(number)`, `Fix(number)` | rounded down, and rounded towards 0 |
| `Frac(number)` | what `Fix` takes away |
| `Sqr(number)` | square root |
| `Exp(number)`, `Log(number)` | power of e, and natural logarithm |
| `Sin(angle)`, `Cos(angle)`, `Tan(angle)` | with the angle in radians |
| `Asin(number)`, `Acos(number)`, `Atn(number)`, `Atan2(y, x)` | the angle |
| **+** `Min(a, b)`, `Max(a, b)` | the smaller and the larger number |
| `Rnd()` | a random number from 0 up to, but not including, 1. `Rnd(0)` repeats the last one |
| `Randomize()`, `Randomize(seed)` | starts other random numbers. The same seed gives the same ones, on every system |

Without `Randomize`, each run of a script gets the same random numbers.

### Arrays and dictionaries

These are all **+**. They take arrays of any type, also of your own records. The `()` can be left out.

| Function | |
|---|---|
| `ArrayLen(list())` | number of elements, or of the entries of a dictionary |
| `ArrayAdd(list(), value)` | adds an element at the end. Fast, also for large arrays |
| `ArrayInsert(list(), index, value)` | puts an element before the one with this index |
| `ArrayRemove(list(), index)` | removes an element |
| `ArrayCopy(source(), target())` | makes the target a copy of an array or dictionary |
| `ArrayReverse(list())` | turns the order around |
| `ArraySort(list())` | sorts numbers or texts, the smallest first. Texts are compared by their bytes |
| `ArraySort(keys(), others())` | sorts the first array, and brings the second into the same order |
| `ArrayFind(list(), value)` | index of a number or text. When there is none, one less than the lower bound |
| `Contains(list(), value)` | whether a number or text is in the array |
| `KeyExists(entries(), key)` | whether a dictionary has an entry |
| `ArrayKeys(entries(), keys())` | puts all keys of a dictionary into the array, sorted. The result is their number |

To sort records, put what matters into an array of its own:

```freebasic
Type Asset
    name As String
    size As Integer
End Type

Dim files() As Asset, sizes() As Integer
Dim names(...) As String = {"music.ogg", "logo.png", "readme.txt"}
For i As Integer = 0 To UBound(names)
    Dim file As Asset
    file.name = names(i)
    file.size = Len(names(i)) * 100
    ArrayAdd(files(), file)
    ArrayAdd(sizes(), file.size)
Next

ArraySort(sizes(), files())
For i As Integer = 0 To UBound(files)
    Print files(i).name; files(i).size
Next
```
```text
logo.png 800
music.ogg 900
readme.txt 1000
```

### Format

`Format` writes a number in the form of a mask.

| Mask | |
|---|---|
| `0`, `#` | a digit. `0` also shows zeros at the start and the end |
| `.` | the decimal point |
| `,` | between digits: separates thousands. After the last digit before the point: leaves out three digits |
| `%` | the number times 100, and the character |
| `E+0`, `E-0` | with an exponent. `E+` also shows a `+` |
| `-`, `+` | the place of the sign. `+` also shows it for positive numbers |
| `"text"`, `\x` | text as it is. Other characters mostly need no quotes |

A date is a number too, see [Dates](#dates).

| Mask | |
|---|---|
| `d`, `dd`, `ddd`, `dddd` | day as `5`, `05`, `Tue`, `Tuesday` |
| `m`, `mm`, `mmm`, `mmmm` | month as `1`, `01`, `Jan`, `January` |
| `y`, `yy`, `yyyy` | year with one, two or four digits |
| `h`, `hh` | hour |
| `n`, `nn` | minute. `m` and `mm` mean it as well right after an hour |
| `s`, `ss` | second |
| `AM/PM`, `a/p`, `tt` | half of the day, in the same letters. `h` counts to 12 then, `H` doesn't |
| `ddddd`, `ttttt` | the date as `mm/dd/yyyy`, the time as `hh:mm:ss` |

```freebasic
Print Format(1234567.891, "#,##0.00")
Print Format(7, "000"); " "; Format(0.256, "0.0%"); " "; Format(3, "0 \f\i\l\es")
Print Format(46379.75, "yyyy-mm-dd hh:nn"); " "; Format(46379.75, "dddd, h AM/PM")
```
```text
1,234,567.89
007 25.6% 3 files
2026-12-23 18:00 Wednesday, 6 PM
```

Halves are rounded towards zero, so `Format(2.5, "0")` is `2`. Names of days and months are English on every system.

### Dates

A date is a number: the days since 1899-12-30, with the time as its fraction. So `Now() - 7` is a week ago, and `Format` shows it as text.

| Function | Result |
|---|---|
| `Now()` | the current date and time |
| `Date()`, `Time()` | the same as text: `mm-dd-yyyy` and `hh:mm:ss` |
| `DateSerial(year, month, day)`, `TimeSerial(hour, minute, second)` | a date, and a time. Month 13 is January of the next year, and day 0 the last one of the month before |
| `DateValue(text)`, `TimeValue(text)` | reads a date, and a time such as `18:30` or `6:30 PM` |
| `IsDate(text)` | -1 when `DateValue` can read it, otherwise 0 |
| `Year(date)`, `Month(date)`, `Day(date)` | the parts of a date |
| `Hour(date)`, `Minute(date)`, `Second(date)` | the parts of its time |
| `Weekday(date)`, `Weekday(date, firstDay)` | 1 to 7, from Sunday or another day on |
| `DateAdd(interval, number, date)` | a date before or after another one |
| `DateDiff(interval, from, to)` | how many intervals start between two dates |
| `DatePart(interval, date)` | one part of a date |
| `MonthName(month)`, `WeekdayName(day)` | the English name. `MonthName(month, True)` is short |

An interval is `yyyy` for years, `q` for quarters, `m` for months, `d` for days, `ww` for weeks, `h`, `n` and `s` for hours, minutes and seconds. `y` is the day of the year, and `w` the day of the week.

```freebasic
Dim start As Double = DateValue("2026-01-31")
Print Format(DateAdd("m", 1, start), "yyyy-mm-dd")
Print DateDiff("d", start, DateSerial(2026, 12, 24)); " days"
Print WeekdayName(Weekday(start)); DatePart("ww", start)
```
```text
2026-02-28
 327 days
Saturday 5
```

`DateValue` reads `2026-12-23`, `12/23/2026`, `12-23-2026`, `Dec 23, 2026` and `23 December 2026`.

`WeekdayName(day, short, firstDay)`, `DateDiff` and `DatePart` can have the first day of the week as a further argument: `fbSunday`, `fbMonday`, `fbTuesday`, `fbWednesday`, `fbThursday`, `fbFriday` or `fbSaturday`. After it, `DatePart` takes what the first week of a year is: `fbFirstJan1`, `fbFirstFourDays` or `fbFirstFullWeek`. `fbUseSystem` is the usual one for both. The week that calendars in Europe show is `DatePart("ww", date, fbMonday, fbFirstFourDays)`.

### System

| Function | Result |
|---|---|
| **+** `OsName()` | `windows`, `macos` or `linux` |
| `Environ(name)` | an environment variable, or an empty text |
| `SetEnviron("NAME=value")` | sets a variable for this script and the programs it starts. Returns 0, or -1 for a wrong text |
| `Timer()` | seconds from some moment on, to measure time |
| `Sleep(milliseconds)` | waits |
| **+** `Fail(message)` | stops the script with an error. No handler gets it |
| `Error(number)` | causes an error for the handler |
| `Err()`, `Erl()` | number of the last error and its line, or 0. `Err = 0` forgets the error |
| **+** `ErrorMessage()` | the last error in words, or an empty text |

### When something fails

Statements and functions that can fail have a result, as in FreeBASIC: 0 for success. The tables mark them with **S**. A script can look at the result. When it doesn't, a failure stops the script with the reason. So a script needs no checks to be safe.

```freebasic
FileCopy "readme.txt", "dist/readme.txt"            ' stops the script when it fails
If FileCopy("notes.txt", "dist/notes.txt") <> 0 Then Print "no notes"
If Open("notes.txt" For Input As #1) <> 0 Then Print "still no notes"
```

`On Error Goto` handles failures in one place. See [Error handlers](#error-handlers).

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
| `FileDateTime(path)` | when a file or folder was changed, as a number for `Format`, or 0 |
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

### Archives

| Function | |
|---|---|
| **+** `Zip(source, archive)` | **S** Puts a file, or everything in a folder, into a new zip archive |
| **+** `Zip(files(), archive)` | **S** The same for the files of an array. They keep their paths, which have to be inside of the current folder |
| **+** `Unzip(archive, folder)` | **S** Unpacks an archive, also over existing files |

```freebasic
Dim files() As String
Glob("bin/*.exe", files())
ArrayAdd(files(), "readme.txt")
Zip(files(), "game-" & Format(Now(), "yyyy-mm-dd") & ".zip")
```

An existing archive is replaced. Links to folders are left out. An archive with a file that would end up outside of the folder isn't unpacked.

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
