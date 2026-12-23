# Spec Delta

## Purpose

Defines the FBIde scripting language: which FreeBASIC syntax a script can use, what it means, and which FreeBASIC features it refuses.

## ADDED Requirements

### Requirement: Shared syntax means the same as in FreeBASIC
A construct that is valid both in a script and in FreeBASIC (64-bit, `-lang fb`) SHALL have the same meaning in both. The exceptions are the text of non-finite and very large or small `Double` values, which is the same on every platform, `Erase`, which empties every array, commands started by a script, whose input and output go through the host, and errors that FreeBASIC ignores or leaves undefined, which stop the script.

#### Scenario: Rounding to Integer
- **WHEN** a script runs `Print CInt(0.5); CInt(1.5); CInt(2.5)`
- **THEN** it prints ` 0 2 2`, rounding halves to the even number

#### Scenario: Operator precedence
- **WHEN** a script runs `Print -2^2; 2^3^2; 7 Mod 3*2; 1+2 & 3+4`
- **THEN** it prints `-4 64 137`

#### Scenario: Comparison result
- **WHEN** a script runs `Print 1 = 1; 1 = 2; True <> False`
- **THEN** it prints `-1 0true`, because comparing two `Boolean` values gives a `Boolean`

### Requirement: The syntax is that of FreeBASIC
A script SHALL use only syntax that FreeBASIC (64-bit, `-lang fb`) has. A few rules are relaxed: a procedure can be called before its definition without `Declare`, a name can be a word that only some FreeBASIC statements reserve, such as `Output`, and host names can be in a group. What the host provides are ordinary functions, constants and variables.

#### Scenario: Syntax of other dialects
- **WHEN** a script contains `For Each file In files`
- **THEN** it is refused with a syntax error in that line

### Requirement: Unsupported FreeBASIC features are refused by name
A script that uses a FreeBASIC feature which the language lacks SHALL be refused before it runs, with a message that names the feature. This covers `Class`, `Enum`, `Union`, methods, inheritance and default values in a `Type`, type aliases, `Namespace`, pointers, preprocessor directives, `Goto`, `Gosub`, labels, `Static`, `With`, `Asm`, `Err`, `Input` from the keyboard, `Random` files, `Lock`, `Open Com`, `Cons`, `Err`, `Lpt` and `Scrn`, and other numeric and string types.

#### Scenario: Preprocessor line
- **WHEN** a script contains `#include "file.bi"`
- **THEN** it is refused with a message that scripts have no preprocessor, at that line

#### Scenario: Method in a record
- **WHEN** a `Type` contains `Declare Sub Save()`
- **THEN** the script is refused with a message that types have only fields

#### Scenario: Other integer type
- **WHEN** a script contains `Dim n As Long`
- **THEN** it is refused with a message that suggests `Integer`

#### Scenario: Random file
- **WHEN** a script contains `Open "a.dat" For Random As #1`
- **THEN** it is refused with a message that suggests `Binary`

### Requirement: Source text
Keywords and names SHALL ignore case. A statement SHALL end at the end of the line or at `:`, and continue on the next line after ` _`. Comments are `'`, `Rem`, and `/' … '/`, which can be nested. LF, CRLF and CR line ends are accepted.

#### Scenario: Continued line with comments
- **WHEN** a script contains `Print 1 + _ ' first`, a line break, and `2 /' a /' b '/ c '/ : Print 4`
- **THEN** it prints ` 3` and ` 4` on two lines

#### Scenario: Same name in another case
- **WHEN** a script declares `Dim count As Integer` and `Dim Count As Integer` in the same scope
- **THEN** it is refused because the name is already used

### Requirement: Literals
The language SHALL accept decimal, `&H`, `&O` and `&B` integers, decimal numbers with an optional exponent, `True`, `False`, strings in quotes with `""` for a quote, and strings with a `!` prefix that support FreeBASIC's escape sequences. An integer that doesn't fit into 64 bits is an error.

#### Scenario: Escape sequences
- **WHEN** a script runs `Print !"a\tb\\ \65\&h42 \u00e9"; "c""d"`
- **THEN** it prints `a`, a tab, `b\ AB é` in UTF-8, and `c"d`

#### Scenario: Integer literal too large
- **WHEN** a script contains `Print 9999999999999999999`
- **THEN** it is refused at that number

### Requirement: Types
The language SHALL have the types `Boolean`, `Integer` (64-bit signed on every platform), `Double` and `String` (a sequence of bytes, holding UTF-8), records declared with `Type`, and one-dimensional arrays of all of these. Every expression has a type that is known before the script runs.

#### Scenario: Integer size
- **WHEN** a script runs `Print 9223372036854775807` on any platform
- **THEN** it prints ` 9223372036854775807`

#### Scenario: Length counts bytes
- **WHEN** a script in UTF-8 runs `Print Len("õ")`
- **THEN** it prints ` 2`

### Requirement: Conversion between types
`Boolean`, `Integer` and `Double` SHALL convert to each other implicitly, but arithmetic and `<`, `>`, `<=`, `>=` with a `Boolean` are errors. Nothing converts implicitly between `String` and another type, except with the operator `&`, which accepts every simple type.

#### Scenario: Text and number with +
- **WHEN** a script contains `Print "a" + 1`
- **THEN** it is refused with a type error at that expression

#### Scenario: Text and number with &
- **WHEN** a script runs `Print 5 & "x" & 1.5 & True`
- **THEN** it prints `5x1.5true`

#### Scenario: Truth of a number
- **WHEN** a script runs `If 5 Then Print "yes"`
- **THEN** it prints `yes`

### Requirement: Records
`Type Name … End Type` SHALL declare a record with fields of any type, including `String`, records declared above it, and arrays, written as `tags(Any) As String` or with bounds. Records are values: assigning or returning one copies all of it, also its arrays. `=` and `Print` don't accept records. Types are declared outside of procedures, and can have the name of a variable.

#### Scenario: Copy of a record
- **WHEN** a record `a` has the field `tags(Any) As String`, and a script runs `b = a` and then changes `b.tags(0)`
- **THEN** `a.tags(0)` is unchanged

#### Scenario: Nested records and arrays
- **WHEN** a script declares `Dim packs(2) As Pack`, where `Pack` has the field `files(Any) As Asset`, and runs `ReDim (packs(1).files)(3)` and `packs(1).files(3).source = "a.png"`
- **THEN** `packs(1).files(3).source` is `a.png`, and the arrays of the other elements are still empty

#### Scenario: Unknown field
- **WHEN** a script uses `asset.sorce` and the type of `asset` has no such field
- **THEN** it is refused, and the message names `sorce` and the type

#### Scenario: Record that contains itself
- **WHEN** a field of a `Type` has the type that is being declared
- **THEN** the script is refused

### Requirement: Variables and constants are declared
Variables SHALL be declared with `Dim` or `Var` before they are used, and are visible until the end of their block. Constants are declared with `Const`. Constants, types and procedures of the main program are known in the whole script. Procedures see variables of the main program only when these are declared with `Dim Shared`. `Var` takes the type of its value. A variable without a value starts as zero, `False` or an empty string.

#### Scenario: Undeclared variable
- **WHEN** a script uses `total` without declaring it
- **THEN** it is refused, and the message names `total`

#### Scenario: End of the block
- **WHEN** a variable is declared inside `If … End If` and used after it
- **THEN** the script is refused

#### Scenario: Main program variable in a procedure
- **WHEN** a `Sub` uses a variable that the main program declared without `Shared`
- **THEN** the script is refused, and the message mentions `Dim Shared`

#### Scenario: Assigning to a constant
- **WHEN** a script assigns to a name declared with `Const`
- **THEN** it is refused

### Requirement: Expressions
The language SHALL support FreeBASIC's operators `^ * / \ Mod + - & Shl Shr = <> < > <= >= Not And Or Xor Eqv Imp AndAlso OrElse`, with FreeBASIC's precedence, and `IIf`. `AndAlso`, `OrElse` and `IIf` evaluate only the operands that are needed. The assignment operators `+= -= *= /= \= ^= &=` are supported.

#### Scenario: Short circuit
- **WHEN** a script runs `If n <> 0 AndAlso 10 \ n > 1 Then …` with `n = 0`
- **THEN** the division isn't evaluated, and the script continues

#### Scenario: AndAlso and OrElse are equal
- **WHEN** a script runs `Print 1 OrElse 0 AndAlso 0`
- **THEN** it prints ` 0`, because FreeBASIC evaluates the two from left to right

#### Scenario: Two divisions
- **WHEN** a script runs `Print 7 / 2; 7 \ 2; -7 \ 2; -7 Mod 3`
- **THEN** it prints ` 3.5 3-3-1`

### Requirement: Conditional statements
The language SHALL support `If`, `ElseIf`, `Else`, `End If`, the form of `If` on one line, and `Select Case` with values, `a To b`, `Is` with a comparison, several of these separated by commas, and `Case Else`. Only the first matching `Case` runs.

#### Scenario: One line
- **WHEN** a script runs `If 1 Then Print 1 : Print 2 Else Print 3 : Print 4`
- **THEN** it prints ` 1` and ` 2`

#### Scenario: Overlapping cases
- **WHEN** a script runs `Select Case 5` with `Case 1 To 5` followed by `Case 5`
- **THEN** only the first of them runs

### Requirement: Loops
The language SHALL support `For … To … Step … Next`, `While … Wend`, and `Do … Loop` with `While` or `Until` at either end, with `Exit` and `Continue` for each. `For` evaluates its limit and step once, and can declare its variable with `As`.

#### Scenario: Changed limit
- **WHEN** the body of `For i = 1 To limit` changes `limit`
- **THEN** the number of rounds stays the same

#### Scenario: No rounds
- **WHEN** a script runs `For i As Integer = 5 To 1`
- **THEN** the body doesn't run

#### Scenario: Leaving an outer loop
- **WHEN** `Exit For` runs in a `While` inside a `For`
- **THEN** the script continues after the `For`

### Requirement: Arrays
Every array SHALL be dynamic. It can be declared with an upper bound, with `lower To upper`, without bounds, or with a list of values. `ReDim` and `ReDim Preserve` change the bounds of any array, also of one in a record, and `Erase` empties it. Bounds are inclusive, and the lower bound is 0 by default. Using an element outside the bounds stops the script.

#### Scenario: Bounds
- **WHEN** a script runs `Dim a(3) As Integer : Dim b() As String : Print LBound(a); UBound(a); LBound(b); UBound(b)`
- **THEN** it prints ` 0 3 0-1`

#### Scenario: Array declared with bounds
- **WHEN** a script runs `Dim a(1) As Integer = {5, 6} : ReDim Preserve a(3) : Print a(1); UBound(a) : Erase a : Print UBound(a)`
- **THEN** it prints ` 6 3` and `-1`

#### Scenario: Index outside the bounds
- **WHEN** a script reads `a(4)` of an array declared as `a(3)`
- **THEN** it stops with an error that names the index and the bounds

#### Scenario: List of values
- **WHEN** a script runs `Dim names(...) As String = {"a", "b"} : Print UBound(names)`
- **THEN** it prints ` 1`

### Requirement: Arrays are used through their elements
An array SHALL NOT be a value: it can't be assigned as a whole, except as part of a record, and a function can't return one. As an argument it is written with `()`, as in `Sort names()`.

#### Scenario: Assigning an array
- **WHEN** a script assigns the array `a` to the array `b` with `b = a`
- **THEN** it is refused at that line

#### Scenario: Array as an argument
- **WHEN** a script calls `Sort names` where `Sort` has the parameter `list() As String` and `names` is an array
- **THEN** it is refused, and the message suggests `names()`

### Requirement: Procedures
The language SHALL support `Sub` and `Function` with typed parameters, default values, `Return`, `Function =`, `Exit Sub`, `Exit Function` and recursion. A procedure can be called before its definition, and parentheses around the arguments of a call statement are optional. A function that ends without setting its result returns zero, `False`, an empty string, or a record of these.

#### Scenario: Call before the definition
- **WHEN** a script calls `Greet "Ann"` and defines `Sub Greet(who As String)` below
- **THEN** the call runs the procedure

#### Scenario: Wrong argument
- **WHEN** a script passes a `String` to a parameter declared `As Integer`
- **THEN** it is refused, and the message names the parameter and the procedure

### Requirement: Passing arguments
Without `ByVal` or `ByRef`, numbers and `Boolean` SHALL be passed by value, and `String`, records and arrays by reference, as in FreeBASIC. A variable passed by reference must have exactly the type of the parameter. Other expressions passed by reference are passed as a temporary copy.

#### Scenario: String parameter
- **WHEN** a `Sub` assigns to its parameter `s As String`, and is called with a variable
- **THEN** the variable of the caller has changed

#### Scenario: Integer parameter
- **WHEN** a `Sub` assigns to its parameter `n As Integer`, and is called with a variable
- **THEN** the variable of the caller is unchanged

### Requirement: Print and Write
`Print`, or `?`, SHALL write its values as FreeBASIC does: a number that isn't negative starts with a space, `;` joins values, `,` moves to the next column of 14 characters, and the line ends unless the statement ends with `;` or `,`. `Write` separates its values with commas and puts text in quotes. Both write to the output of the script, or with `#number,` to a file.

#### Scenario: Separators
- **WHEN** a script runs `Print "a", 5; -5;` and then `Print "b"`
- **THEN** it writes one line: `a`, 13 spaces, ` 5-5b`

#### Scenario: Write
- **WHEN** a script runs `Write 1, "a b", -.5, True`
- **THEN** it prints `1,"a b",-0.5,true`

### Requirement: File statements
The language SHALL have FreeBASIC's statements for files: `Open … For Input`, `Output`, `Append` or `Binary`, with `Encoding`, `Access` and `As #number`, `Open Pipe`, `Close`, `Print #`, `Write #`, `Input #`, `Line Input #`, `Get #`, `Put #` and `Seek #`, and the forms of `Open`, `Open Pipe`, `Close`, `Get` and `Put` that return a result. What they do is part of the library, see `script-library`; a host that doesn't provide it has none of them.

#### Scenario: Reading lines
- **WHEN** a script runs `Open "a.txt" For Input As #1 : Do Until Eof(1) : Line Input #1, text : Print text : Loop : Close #1` for a file with two lines, and `text` is a `String`
- **THEN** it prints both lines

#### Scenario: Result of Open
- **WHEN** a script runs `If Open("missing.txt" For Input As #1) <> 0 Then Print "no file"` and the file doesn't exist
- **THEN** it prints `no file` and continues

#### Scenario: Value read into something that isn't a variable
- **WHEN** a script contains `Line Input #1, "a" & "b"`
- **THEN** it is refused at that expression

#### Scenario: Host without files
- **WHEN** the host doesn't provide the file library and a script uses `Open`
- **THEN** it is refused, and the message names `Open`

### Requirement: Ending a script
`End` SHALL end the script, also inside a procedure, with an optional exit code between 0 and 255. A script that reaches its last line has the exit code 0.

#### Scenario: Exit code
- **WHEN** a script runs `End 7`
- **THEN** nothing after it runs, and the exit code is 7
