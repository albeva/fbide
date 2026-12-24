# Spec Delta

## Purpose

Defines the FBIde scripting language: which FreeBASIC syntax a script can use, what it means, and which FreeBASIC features it refuses.

## ADDED Requirements

### Requirement: Shared syntax means the same as in FreeBASIC
A construct that is valid both in a script and in FreeBASIC (64-bit, `-lang fb`) SHALL have the same meaning in both. The exceptions are the text of non-finite and very large or small `Double` values, which is the same on every platform, `Erase`, which empties every array, commands started by a script, whose input and output go through the host, and errors that FreeBASIC ignores or leaves undefined, which stop the script or go to its error handler.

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
A script SHALL use only syntax that FreeBASIC (64-bit, `-lang fb`) has, with two additions: dictionaries, which are written like arrays, and arrays as values, with types such as `Integer()` and several indexes in a row.

#### Scenario: Syntax of other dialects
- **WHEN** a script contains `For Each file In files`
- **THEN** it is refused with a syntax error in that line

### Requirement: Relaxed rules
A procedure SHALL be callable before its definition without `Declare`. A name can be a word that only some FreeBASIC statements reserve, such as `Output`. Names in a namespace, types and constants can be used before their declaration. What the host provides are ordinary functions, constants and variables.

#### Scenario: Call before the definition
- **WHEN** a script runs `Greet : Sub Greet : Print "hello" : End Sub`
- **THEN** it prints `hello`

### Requirement: Unsupported FreeBASIC features are refused by name
A script that uses a FreeBASIC feature which the language lacks SHALL be refused before it runs, with a message that names the feature. This covers `Class`, `Union`, methods, inheritance and default values in a `Type`, type aliases, pointers, preprocessor directives, `Gosub`, `Resume`, `On … Goto` with a number, line numbers, `Static`, `With`, `Asm`, `Input` from the keyboard, `Random` files, `Lock`, `Open Com`, `Cons`, `Err`, `Lpt` and `Scrn`, and other numeric and string types.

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
The language SHALL have the types `Boolean`, `Integer` (64-bit signed on every platform), `Double` and `String` (a sequence of bytes, holding UTF-8), records declared with `Type`, and arrays and dictionaries of all of these, also of each other. A `String` has any length, and `String * 10` is refused. Every expression has a type that is known before the script runs.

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
`Type Name … End Type` SHALL declare a record with fields of any type, including `String`, records declared above it, arrays, written as `tags(Any) As String`, `tags As String()` or with bounds, and dictionaries. Records are values: assigning or returning one copies all of it, also its arrays. `=` and `Print` don't accept records. Types are declared outside of procedures, and can have the name of a variable.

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

### Requirement: Enumerations
`Enum Name … End Enum` SHALL declare names for whole numbers, outside of procedures and blocks. A member without a value is one more than the one before it, and the first is 0. A value has to be constant, and can use earlier members. Members stand on lines of their own, or have a comma or `:` between them. The name of an `Enum` is a type that is the same as `Integer`.

#### Scenario: Values
- **WHEN** a script declares `Enum Mode : Fast : Safe = 5 : Slow : End Enum` and runs `Print Fast; Safe; Mode.Slow`
- **THEN** it prints ` 0 5 6`

#### Scenario: As a type
- **WHEN** a script declares `Sub Build(mode As Mode = Fast)`, a field `mode As Mode`, or `Dim modes(2) As Mode`
- **THEN** each of them holds an `Integer`

### Requirement: Names of members
A member SHALL be used as `Name.Member`, and also without the name of the `Enum` when nothing else that is visible has this name. After `Enum Name Explicit` only `Name.Member` works. An `Enum` without a name has constants.

#### Scenario: Same member in two enumerations
- **WHEN** `Enum Color` and `Enum Fruit` both have a member `Orange`, and a script uses `Orange`
- **THEN** it is refused at that use, and the message names `Color.Orange` and `Fruit.Orange`

#### Scenario: Changing a member
- **WHEN** a script assigns to a member of an `Enum`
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
The language SHALL support `If`, `ElseIf`, `Else`, `End If`, the form of `If` on one line, and `Select Case` with values, `a To b`, `Is` with a comparison, several of these separated by commas, and `Case Else`. Only the first matching `Case` runs. The values can be of any simple type, and members of an `Enum`. `Select Case As Const` takes only whole numbers: its cases have to be constant, without `Is`, and no value can be in two of them.

#### Scenario: One line
- **WHEN** a script runs `If 1 Then Print 1 : Print 2 Else Print 3 : Print 4`
- **THEN** it prints ` 1` and ` 2`

#### Scenario: Overlapping cases
- **WHEN** a script runs `Select Case 5` with `Case 1 To 5` followed by `Case 5`
- **THEN** only the first of them runs

#### Scenario: Members of an enumeration
- **WHEN** a script runs `Select Case mode` with `Case Fast, Safe` and `Case Mode.Slow`
- **THEN** the case with the member that has the value of `mode` runs

#### Scenario: Value in two constant cases
- **WHEN** a script has `Select Case As Const n` with `Case 1 To 5` and `Case 4`
- **THEN** it is refused at the second one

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

### Requirement: Labels and Goto
`name:` at the start of a line SHALL be a label, unless `name` is a procedure and nothing jumps to it: then it is a call, as in FreeBASIC. `Goto name` continues there. `If condition Goto name` needs no `Then`. A label belongs to its procedure or to the main program, and a jump can't leave these.

#### Scenario: Repeating
- **WHEN** a script has the label `again:`, then `n += 1`, and `If n < 3 Goto again`
- **THEN** `n` is 3 after it

#### Scenario: Label of another procedure
- **WHEN** a `Sub` contains `Goto done`, and only the main program has the label `done:`
- **THEN** the script is refused, and the message says that the label is in another procedure

#### Scenario: Unknown label
- **WHEN** a script contains `Goto nowhere` and no such label
- **THEN** it is refused at that line

### Requirement: What a jump can pass
`Goto` SHALL be able to go into and out of blocks, but not into a `For` from outside, and not past the declaration of a text, an array, or a record that contains one. A number that a jump leaves undeclared is 0.

#### Scenario: Past a declaration
- **WHEN** `Dim s As String` stands between `Goto done` and `done:` in the same block
- **THEN** the script is refused, and the message names `s`

### Requirement: Error handlers
After `On Error Goto label`, an error that would stop the script SHALL continue it at the label instead. `On Error Goto 0` ends this. The label has to be in the same procedure. The handler stays active in its own code, until the script changes it. `Fail` and the host that cancels a script always stop it.

#### Scenario: Failure of a statement
- **WHEN** a script runs `On Error Goto failed`, then `Open "missing.txt" For Input As #1`, and there is no such file
- **THEN** it continues at `failed:`, and `Err` is 2

#### Scenario: Cancelled in a handler
- **WHEN** a handler causes an error itself, so that it runs again and again, and the host cancels the script
- **THEN** the script ends as cancelled

### Requirement: Error handlers and procedures
A handler SHALL also get errors in procedures that are called while it is active, and these are left. `On Local Error Goto`, only in procedures, gives back the handler from before when the procedure ends. Without `Local`, `On Error Goto 0` in a procedure also ends the handler of its callers. A handler of a procedure that has ended is never used.

#### Scenario: Error in a called procedure
- **WHEN** the main program has a handler and calls a `Sub` that divides by zero
- **THEN** the `Sub` ends, and the main program continues at its label, where `Err` is 11

#### Scenario: Handler of one procedure
- **WHEN** a `Sub` with `On Local Error Goto failed` ends, and the main program then has an error
- **THEN** the handler of the main program gets it, or the script stops when there is none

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

### Requirement: Arrays are values
A whole array or dictionary SHALL be a value: a script can assign it, start a variable with it, pass it and exchange it with `Swap`. Afterwards both are independent. The type of an array is written with `()` after that of its elements, so `Dim a As Integer()` is the same as `Dim a() As Integer`. The whole array is `a` or `a()`. `=` as a comparison and `Print` don't accept arrays.

#### Scenario: Assigning an array
- **WHEN** a script runs `Dim a(1 To 3) As Integer = {1, 2, 3}, b() As Integer : b = a : b(2) = 7 : Print a(2); b(2); LBound(b)`
- **THEN** it prints ` 2 7 1`

#### Scenario: Array as an argument
- **WHEN** a script calls `Sort names` where `Sort` has the parameter `list() As String` and `names` is an array
- **THEN** `Sort` gets the array by reference, as with `Sort names()`

#### Scenario: Array of another type
- **WHEN** a script assigns an array of `Integer` to an array of `String`
- **THEN** it is refused, and the message names both types

### Requirement: Arrays and dictionaries in each other
Elements and entries SHALL be able to be arrays and dictionaries, up to 8 levels. The parentheses of a type are in the order of the indexes: `Integer(String)()` is a dictionary of arrays, whose elements are written as `d("x")(0)`. Those after a name come before those of the type. Each inner array has its own bounds.

#### Scenario: Array of arrays
- **WHEN** a script runs `Dim m As Integer()(), row As Integer() = {1, 2, 3} : ArrayAdd m, row : ArrayAdd m, row : m(1)(2) = 9 : Print m(0)(2); m(1)(2); UBound(m)`
- **THEN** it prints ` 3 9 1`

#### Scenario: Too many indexes
- **WHEN** a script contains `a(0)(1)` and `a` is an array of `Integer`
- **THEN** it is refused, and the message says that `a` gives an `Integer` there

### Requirement: Functions return arrays
A `Function` SHALL be able to return an array or dictionary, and the result can be used directly, as in `Files()(1)`. Its elements aren't copied when the function returns a variable of its own, and also not when the caller changes them afterwards.

#### Scenario: Result with an index
- **WHEN** the function `Files() As String()` returns an array with `a` and `b`, and a script runs `Print Files()(1); UBound(Files())`
- **THEN** it prints `b 1`

#### Scenario: Large result
- **WHEN** a function returns an array that needs more than half of the memory that the script can have, and the caller changes an element of it
- **THEN** the script goes on, as there is only one array

#### Scenario: Shared variable
- **WHEN** a function returns an array that is declared with `Dim Shared`, and the caller changes the result
- **THEN** the shared array keeps its elements

### Requirement: Dictionaries
A variable, parameter or field SHALL be able to have keys as its index, declared with their type in place of the bounds, as in `Dim ages(String) As Integer`. Such a dictionary has one value for each key, of any type that an array can have. It is written like an array: `ages("Ann")` is an entry. Texts are different when a byte differs, also in the case of letters. Copies of a record have their own dictionaries.

#### Scenario: Entries
- **WHEN** a script runs `Dim ages(String) As Integer : ages("Ann") = 30 : ages("Bob") = 41 : ages("Ann") += 1 : Print ages("Ann"); ages("Bob"); ArrayLen(ages())`
- **THEN** it prints ` 31 41 2`

#### Scenario: Wrong index
- **WHEN** a script contains `ages(1) = 5`
- **THEN** it is refused, because the index has to be a `String`

#### Scenario: Dictionary in a record
- **WHEN** a script changes `b.options("x")` after `Dim b As Config = a`, where `options` is a dictionary in `Config`
- **THEN** `a.options("x")` keeps its value

### Requirement: Keys of a dictionary
The keys SHALL have the type `String`, `Integer`, `Double`, `Boolean` or an enumeration. The type can be written after that of the values, as in `Dim ages As Integer(String)`. In `Dim a(Name)`, `Name` is the type of the keys when it is an enumeration, and a bound when it is a constant or variable. As keys, `0.0` and `-0.0` are the same, and so are all results that aren't a number.

#### Scenario: Numbers
- **WHEN** a script runs `Dim d(Integer) As String : d(3) = "c" : d(-1) = "a" : Dim k() As Integer : Print ArrayKeys(d, k); k(0); d(k(1))`
- **THEN** it prints ` 2-1c`

#### Scenario: Enumeration
- **WHEN** a script runs `Dim names(Color) As String : names(Color.Green) = "g" : Print names(1)`, where `Green` is 1
- **THEN** it prints `g`

#### Scenario: Record as a key
- **WHEN** a script contains `Dim d(Item) As Integer`, where `Item` is a record
- **THEN** it is refused, and the message lists the types that are possible

### Requirement: Missing entries of a dictionary
Assigning to an entry that doesn't exist SHALL create it, also with `+=` and other operators, by assigning to a part of it, and with functions such as `ArrayAdd` that change it. It starts with the value that a variable of its type starts with. Reading an entry that doesn't exist is an error, like an index outside of the bounds of an array. `Erase ages("Ann")` removes an entry, and `Erase ages` all of them.

#### Scenario: Counting
- **WHEN** a script runs `Dim count(String) As Integer : count("a") += 1 : count("b") += 1 : count("a") += 1 : Print count("a"); count("b")`
- **THEN** it prints ` 2 1`

#### Scenario: Reading what isn't there
- **WHEN** a script runs `Print ages("Eve")` and there is no such entry
- **THEN** it stops with an error that names `Eve`

#### Scenario: Removing
- **WHEN** a script runs `Erase ages("Ann") : Print KeyExists(ages(), "Ann")`
- **THEN** it prints `false`, whether there was an entry or not

### Requirement: Swap
`Swap a, b` SHALL exchange the values of two variables, elements, entries or fields of the same type, also records and arrays.

#### Scenario: Elements
- **WHEN** a script runs `Dim a(1) As String = {"x", "y"} : Swap a(0), a(1) : Print a(0); a(1)`
- **THEN** it prints `yx`

#### Scenario: Value
- **WHEN** a script contains `Swap a, 5`
- **THEN** it is refused, because `5` isn't a variable

### Requirement: Replacing a part of a text
`Mid(text, start, count) = value` SHALL replace characters of a variable without changing its length, as in FreeBASIC. `count` can be left out.

#### Scenario: Within the text
- **WHEN** a script runs `Dim s As String = "abcdef" : Mid(s, 2, 3) = "12" : Mid(s, 6) = "XYZ" : Print s`
- **THEN** it prints `a12deX`

### Requirement: Procedures
The language SHALL support `Sub` and `Function` with typed parameters, default values, `Return`, `Function =`, `Exit Sub`, `Exit Function` and recursion. A procedure can be called before its definition, and parentheses around the arguments of a call statement are optional. A function that ends without setting its result returns zero, `False`, an empty string, or a record of these.

#### Scenario: Call before the definition
- **WHEN** a script calls `Greet "Ann"` and defines `Sub Greet(who As String)` below
- **THEN** the call runs the procedure

#### Scenario: Wrong argument
- **WHEN** a script passes a `String` to a parameter declared `As Integer`
- **THEN** it is refused, and the message names the parameter and the procedure

### Requirement: Namespaces
A script SHALL be able to group variables, constants, types, procedures and other namespaces with `Namespace Name` and `End Namespace`, outside of procedures and blocks. `Namespace A.B` is the same as `B` in `A`. Several blocks with one name add to the same namespace. Outside, its names are used with the name of the namespace in front, as in `A.B.Name`. In a namespace only declarations are allowed.

#### Scenario: Same name in two namespaces
- **WHEN** the namespaces `Debug` and `Release` both have a function `Folder`
- **THEN** `Debug.Folder()` and `Release.Folder()` call their own function

#### Scenario: Namespace in several parts
- **WHEN** a script has two blocks `Namespace Log`, the first with a variable and the second with a procedure that uses it
- **THEN** the procedure finds the variable without a prefix

#### Scenario: Statement that isn't a declaration
- **WHEN** a namespace contains `Print "x"`
- **THEN** the script is refused with a message that a namespace has only declarations

#### Scenario: Declaration outside of its namespace
- **WHEN** a script contains `Sub Log.Show()` or `Dim Log.count As Integer`
- **THEN** it is refused with a message that names are declared inside of their namespace

### Requirement: Variables of a namespace
A variable of a namespace SHALL exist for the whole run and be visible in all procedures, as with `Dim Shared`. Its initial value and the bounds of an array have to be constant. It has this value before the first line of the script runs.

#### Scenario: Change in a procedure
- **WHEN** a procedure of the namespace `Log` changes its variable `count`
- **THEN** the main program sees the new value as `Log.count`

#### Scenario: Procedure called above the namespace
- **WHEN** a script calls `Log.Show()`, which prints a variable, above the namespace that has `Dim count As Integer = 5`
- **THEN** it prints ` 5`

### Requirement: Names are found from the inside out
A name without a prefix SHALL be looked up first in the blocks of the procedure, then in the namespaces around it, the innermost first, then outside of all namespaces. So the closest declaration hides the others. `..Name`, or `.Name`, is the one outside of all namespaces. A namespace can't have the name of a variable, constant, type or procedure of the script in the same place.

#### Scenario: Name of a namespace hides a global one
- **WHEN** a script and its namespace `A` both have a variable `x`, and a procedure in `A` prints `x` and `..x`
- **THEN** it prints first the variable of `A`, then the global one

#### Scenario: Variable with the name of a namespace
- **WHEN** a script has a namespace `Log` and a variable `log`
- **THEN** it is refused, as the name is already used

### Requirement: Using
`Using A, B` SHALL make the names of namespaces available without a prefix: from its line to the end of the procedure, block or namespace that contains it. A namespace that has a `Using` offers these names from outside too. Every other name with the same spelling that can be found without it wins, also one of the host such as `Left`. A name that several namespaces offer is an error where a script uses it, not where `Using` stands.

#### Scenario: Using in a procedure
- **WHEN** a procedure runs `Using Log` and then `Show()`
- **THEN** it calls `Log.Show`, and `Show()` after the procedure is an unknown name

#### Scenario: Ambiguous name
- **WHEN** a script has `Using A, B`, both have a constant `Size`, and it uses `Size`
- **THEN** it is refused at that use, and the message names `A.Size` and `B.Size`

#### Scenario: Closer names win
- **WHEN** a script has a global variable `x`, a namespace `A` with an `x`, and `Using A`
- **THEN** `x` is the global variable, and `A.x` the other one

### Requirement: Passing arguments
Without `ByVal` or `ByRef`, numbers and `Boolean` SHALL be passed by value, and `String`, records, arrays and dictionaries by reference, as in FreeBASIC. Arrays and dictionaries can't be passed by value. A variable passed by reference must have exactly the type of the parameter. Other expressions passed by reference are passed as a temporary copy.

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
