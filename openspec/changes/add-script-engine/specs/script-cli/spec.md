# Spec Delta

## Purpose

Defines the `fbide script` command, which checks and runs a script from the command line without opening the IDE.

## ADDED Requirements

### Requirement: Running a script
`fbide script <file> [arguments]` SHALL check and run the script without opening a window, and end with the script's exit code. The script has the whole library, and its current folder is the one where the command was started. The file can have any extension, and its encoding is detected like in the editor.

#### Scenario: Script that prints
- **WHEN** `fbide script hello.txt` is run, and the file contains `Print "hi"`
- **THEN** `hi` is written to stdout, and the exit code is 0

#### Scenario: Exit code of the script
- **WHEN** the script runs `End 3`
- **THEN** the exit code of the command is 3

#### Scenario: File that can't be read
- **WHEN** the file doesn't exist
- **THEN** an error that names it is written to stderr, and the exit code is 1

#### Scenario: FBIde's configuration file is missing
- **WHEN** a script is run by an FBIde whose `ide` folder has no configuration file
- **THEN** the error is written to stderr, no dialog opens, and the exit code is 1

### Requirement: Arguments for the script
Everything after the script's name SHALL be passed to the script, also when it starts with `-`. `Command(0)` returns the path of the script, `Command(1)` the first argument, and so on. A number without an argument gives an empty string. `Command` alone returns all arguments, separated by spaces, as in FreeBASIC.

#### Scenario: Argument that looks like an option
- **WHEN** `fbide script pack.txt --version 1.2` is run
- **THEN** `Command(1)` is `--version`, `Command(2)` is `1.2`, and `Command(3)` is empty

### Requirement: Checking without running
`fbide script --check <file>` SHALL report the errors in a script without running it. The exit code is 0 when there are none, and 1 otherwise.

#### Scenario: Script that deletes a file
- **WHEN** a correct script that deletes a file is checked with `--check`
- **THEN** the file still exists, and the exit code is 0

### Requirement: Reporting errors
Errors SHALL be written to stderr as `<file>(<line>,<column>): error: <message>`, one line for each error in the script, and followed by the active procedures for an error while running. The exit code is 1.

#### Scenario: Type error
- **WHEN** the script `a.txt` has a type error in line 2, column 7
- **THEN** stderr has a line that starts with `a.txt(2,7): error: `, stdout is empty, and the exit code is 1

### Requirement: Help lists the command
`fbide --help` SHALL list the `script` command with `--check`.

#### Scenario: Help text
- **WHEN** `fbide --help` is run
- **THEN** the text includes `script [--check] <file> [arguments]`
