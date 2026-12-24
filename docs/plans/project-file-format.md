# Project File Format — Specification

## Goal

Persist a project's tree and build settings to disk so they survive a restart and
travel between machines via `git clone`. One file is **committed** (`.fbp`). What
belongs to the user is in the **state folder**: `session.ini` and `options.ini`.

## File layout

```
project-root/
├── snake.fbp                  # committed: project structure
├── .fbide/                    # hidden: per-user state of all projects in this folder
│   ├── .gitignore             # contains "*"
│   └── snake/                 # state folder of snake.fbp
│       ├── session.ini        # auto: per-user UI state
│       ├── options.ini        # choices of the user for this computer
│       └── build/             # objects and records of builds, see project-build.md
├── src/
├── docs/
└── inc/
```

The **project root** is the directory containing `.fbp`. All file and
folder paths in the project tree must sit under the project root —
enforced by `Project::isUnderRoot()` and validated at every mutation
that takes a path (`addFile`, `addFolder`, `setFilePath`).

## `.fbp` — project structure

INI via `wxFileConfig`. Committed to git, so it is written to diff and merge
well: entries follow the order of the project tree, and one change in the tree
changes as few lines as possible. UTF-8 with `\n` line ends on every platform.
Read and written by `ProjectFile`
(`src/lib/workspace/ProjectFile.cpp`).

```ini
format=1
version=0.6.0
name=snake game
session=.fbide/snake/session.ini
[folders]
aZ3kP9q=src
b7Kt2mX=docs
[folders/aZ3kP9q]
c1Qf8Lp=net
[files]
g6Lc1Xs=README.md
[files/aZ3kP9q]
d4Rb9nW=main.bas
e8Tz3kP=util.bi
[files/c1Qf8Lp]
f2Yh7Qm=socket.bas
[build]
main=d4Rb9nW
output=bin/<$target>
includes=inc "third party/inc"
[targets]
a4Tn8Rw=Debug
q7Lm2Xc=Release
[targets/a4Tn8Rw]
flags=-g -exx
[targets/q7Lm2Xc]
flags=-O 2
subsystem=gui
[dependencies]
h3Vn5Qs=../engine/engine.fbp
[options]
[options/f2Yh7Qm]
encoding=UTF-16-LE
```

This is `README.md`, `src/main.bas`, `src/util.bi`, `src/net/socket.bas` and an
empty `docs` folder.

### Top-level

- `format` — layout version. Always present. Bumped only for a change that
  older versions can't load.
- `version` — FBIde version that last wrote the file. Informational.
- `name` — project's display name. Distinct from the root folder's
  display name (which mirrors the on-disk dir basename).
- `session` — file with the per-user state, relative to the project root and
  inside it, with `/` as separator. The folder it is in is the project's *state
  folder*, which also has `options.ini`. New projects use
  `.fbide/<name of the .fbp>/session.ini`, so projects in one folder don't share
  their state. `.fbide/session.ini` when missing or empty. It can't be called
  `options.ini`.

### Ids

Every folder and file has a `Node::Id`: up to 11 base-62 digits (`0-9A-Za-z`)
without leading zeros, see `utils/Identifier.hpp`. The first one may be a digit or
a letter. The id stays the same when the item is renamed or moved, so options and
the session keep pointing at it. wxFileConfig
ignores the case of keys, so ids in one project must differ in more than case.

### `[folders]` and `[files]`

`<id>=<name>`, one line per item, in a section named after the **parent** folder:

- `[folders]`, `[files]` — items directly in the project root.
- `[folders/<id>]`, `[files/<id>]` — items in the folder with that id.

wxFileConfig writes the line of a parent section even when that section is empty,
like `[options]` above. Empty sections have no meaning when read.

A name is a single path component, never a path. It is taken literally: `$` and
`%` do not expand environment variables. Files and folders without children have
no section. The tree is rebuilt from the root down with one lookup per folder.

Files added from disk get the name they have there. Where file names ignore case,
as on Windows, items whose names differ in case only are read as one item.

| Change in the tree | Lines changed |
|---|---|
| Rename a file or folder | its own line |
| Move a file | its line moves to another section |
| Move a folder | its line moves; its contents stay as they are |

### `[build]`, `[targets]` and `[targets/<id>]`

How to build the project. What the settings mean is described in
[project-build.md](./project-build.md#build-settings). Only values that differ from
the default are written, in the order of this table. A project with default settings
has no `[build]`, and one without targets no `[targets]`.

| Key | Value | Default |
|---|---|---|
| `main` | id of the main file | none |
| `type` | `executable`, `staticLibrary`, `dynamicLibrary` | `executable` |
| `method` | what builds the project: `steps`, `oneCall`, `mainFile`, `makefile` | `steps` |
| `cmdline` | `no`: `fbc` ignores `#cmdline` in the source | yes |
| `name`, `output` | text | empty |
| `subsystem` | `console`, `gui` | not set |
| `includes`, `defines` | list | empty |
| `flags` | text | empty |
| `flagsOff` | text: flags of `[build]` that the target turns off. Only in a target | empty |
| `libraries`, `libraryPaths` | list | empty |
| `linkerFlags`, `assemblerFlags`, `cFlags`, `runDir`, `before`, `after` | text | empty |
| `publicIncludes`, `publicDefines` | list | empty |
| `makefile` | text | empty |
| `makeArguments` | list | empty |
| `makeBuild`, `makeRun`, `makeClean` | text | empty |

- `[targets]` has the name of each target by its id, in the order in which the user sees them. An
  id is made like that of a file, and can't be `default`. Two targets never have the same name,
  ignoring case; of those that do in a file, the later one is ignored. So is one with the name
  `Default`.
- A `[targets/<id>]` whose id is not in `[targets]` is ignored. So are other sections below
  `[build]`.
- `main`, `type`, `method` and `cmdline` are only in `[build]`. The others can also be in a target.
- Older files have `oneCall=yes`. It is read as `method=oneCall` when there is no `method`, and saved as that.
- An empty text is the same as none: a target has then what `[build]` has.
- `before` and `after` are command lines for the shell, see
  [the design](./project-build.md#commands-before-and-after-the-build).
- **Lists** are separated by spaces. An item with a space, a tab or a quote is in double
  quotes, and a quote inside of these is doubled: `"TITLE=My app" "SAY=""hi"""`.
- wxFileConfig writes a backslash as `\\`. A value that starts with a quote or a space is
  put in quotes as a whole, with `\"` for those inside. This matters for editing the file
  by hand: a single backslash is dropped, so use `/` in paths.
- Unknown keys and values are ignored and gone with the next save. So is `main`
  when the id is not a file of the project.

Read and written into `BuildSettings` (`src/lib/workspace/BuildSettings.hpp`).

### `[dependencies]`

`<id>=<path of a .fbp>`, one line per project that must be built first. The path is
relative to the project root, with `/`, and may lead out of it. It is absolute only for a project on another
drive. One that starts with two slashes or backslashes, in any mix, is on another computer: it is kept, but
FBIde never looks there and can't build the project. The id is made like that of a file. Lines are ordered by path, and FBIde always uses the projects in that order, whatever their ids are. The same path is listed once, and the
first one read is kept.

### `[options/<id>]`

Settings of one file or folder. Written only for values that differ from the
default, so most items have no section. The defaults are part of the format, not
taken from the user's editor settings, so everyone reads and writes the same.

| Key | For | Values |
|---|---|---|
| `encoding` | file | as in `TextEncoding`, e.g. `UTF-16-LE`; `UTF-8` when missing |
| `eolMode` | file | as in `EolMode`, e.g. `CRLF`; `LF` when missing |
| `type` | file | document type, when the user overrode the detected one |
| `build` | file, folder | `no`: excluded from the build, with everything in it |
| `sort` | folder | reserved: order of the folder's children |

`sort` is not written or read yet, because sorting by name is the only order.

Files read and write their options with `Document::loadSessionAttributes` and
`setSessionAttributes`, the same code that the `.fbs` session uses. The options
are loaded before the file is opened, because they decide how it is read:

- A byte order mark, or text that is clearly UTF-8, wins over the stored
  `encoding`. The file may have been converted outside of FBIde.
- The line endings found in the file win over the stored `eolMode`.
- Both describe the file on disk. A change made in the editor is stored once the
  file is saved.

A file's **encoding**, **line endings**, and **type override** are stored
here (not in the session) because they affect how the file builds and must
be versioned with the project. Per-user runtime UI state — caret, scroll,
and folds — lives in the session file instead. The compiler configuration is in
`options.ini`.

### Saving

There is no command to save a project. Each change to its name, tree or build settings
writes the file at once, and saving a member writes a changed option of it. The file is
left alone when its text would stay the same, so opening a project never
modifies it.

The file is replaced as a whole, through a temporary file in the same folder, so an
interrupted save leaves the old one. Before that it is compared with what FBIde
last read or wrote, ignoring how the lines end. When another program changed it,
such as `git pull`, nothing is written and the user chooses:

- *Load from Disk* closes the project and opens it again. The latest change made in
  FBIde is lost from the project; files on disk stay. A file that can't be loaded,
  for example because of merge conflicts, leaves the project open as it is. When the
  project is being closed anyway, the file is just left alone.
- *Overwrite* drops the changes made outside.

A file that can't be written is reported once per change, and tried again with each
later save.

Renaming the `.fbp`, the project folder or a folder above it in FBIde's file browser
moves the open project along. The paths in `[dependencies]` follow what is renamed, moved or
deleted in FBIde.

The projects that the open one uses can be edited in the tree, and are saved in the same way, each to
its own `.fbp`. For them *Load from Disk* loads only that project again.

### Loading

A project that can't be read completely is not opened at all. Opening a part of
it would remove the rest from the file on the next save. `ProjectFile::Error`
says what is wrong and names the line or section:

| Error | When |
|---|---|
| `Unreadable` | the file can't be opened |
| `NotAProject` | `format` is missing |
| `NewerFormat` | `format` is higher than this FBIde knows |
| `MergeConflict` | conflict markers are left in the file |
| `InvalidEntry` | malformed id, id used twice, name that is not a single path component, file and folder with the same path, dependency without a path, target without a name or with the id `default`, `session` that is outside the project or the `.fbp` itself |
| `UnknownFolder` | entries under a folder id that is not in the project |
| `NetworkPath` | only for a dependency: its path starts with two slashes, so it isn't read |

Two branches may add the same folder or file, each with its own id. After a merge
the folders are joined into one and the file is listed once; the first id read is
kept. An `[options/<id>]` section without its file is ignored and dropped on the
next save.

## Disk path composition

An item's on-disk path is **derived**, not stored: the project root, then the
names of its parent folders, then its own name. All folders are real folders on
disk.

## State folder

Created with the first file written to it. If that creates `.fbide`, it gets a
`.gitignore` with `*`. On Windows it is also hidden, and has the attribute that keeps the content of
its files out of the search index, which all that is created in there takes over. On other
systems the dot is enough for both. An existing `.fbide` is left as it is, so the user can
change all of this, and other folders never get any of it.

### `options.ini` — choices of the user

```ini
project=h3Vn5Qs
target=q7Lm2Xc
parameters=--level 3
[configurations]
default=cfg-1
q7Lm2Xc=cfg-2
```

- `project` — which of the projects that this one uses is built instead of it: its id in `[dependencies]`, which
  can also be that of a used project. Missing for this one, which also takes the place of one that isn't there.
- `target` — id of the chosen target; missing for *Default*. An id that the project doesn't have
  means *Default* too, and is kept.
- `parameters` — command line parameters for the program.
- `[configurations]` — slug of the compiler configuration by the id of the target. A target
  that isn't there has that of `default`, and without that it is the active one of FBIde.

Written at once when a value changes, never otherwise. Read when the project is opened.
Missing or invalid values have their default. That of a project which another one uses counts only
while it is the one to build. The file is written as a whole, so the
session file should be in a folder that FBIde has for itself. Read and written by
`ProjectOptions` (`src/lib/workspace/ProjectOptions.cpp`).

## Session file — per-user runtime state

Auto-managed sidecar to the `.fbp`, which says where it is (`session`).
Loaded when the project is opened. Saved half a second after a tab, the tree or
a file on disk changed, and when the project is closed (manual Close Project,
switching to another project, or app exit). Moving the caret or scrolling alone
doesn't save it. Distinct from the standalone `.fbs` session — `.fbs` is
user-driven and standalone-meaningful, this file is meaningless without its
sibling `.fbp`.

Per-document runtime state is written / read by
`Document::setSessionAttributes` / `loadSessionAttributes` with the
`SessionScope::Session` slice — the same code the `.fbs` session uses (which
uses `SessionScope::Ephemeral` to capture everything).

```ini
[session]
version=1
open=d4Rb9nW,e8Tz3kP       ; open documents, in tab order (Node::Ids)
activeDocument=d4Rb9nW     ; focused editor tab; empty if none
selectedNode=c1Qf8Lp       ; project-tree selection (file or folder); empty if none
expanded=aZ3kP9q,c1Qf8Lp   ; expanded folders, and used projects by the id of the dependency

[files/d4Rb9nW]
scroll=10
cursor=250
folds=12,34                ; collapsed lines, only when the fold margin is on
```

Per-file content here is **only** per-user runtime UI state (scroll, caret,
folds). Project-meaningful state — encoding, line endings, type override —
lives in the `.fbp`. So deleting `session.ini` loses only tabs and cursor
positions. Without `options.ini` the user has to choose the target and the
compiler configurations again.

- Keyed by `Project::Node::Id` (a short base-62 string). No paths; the
  project file is the source of truth for tree structure.
- The session of the open project also has the files and folders of the projects that it uses,
  in the same lists and sections. These never read or write a session of their own. As ids are random,
  they differ, except in a copied project folder: then only the first project with an id has a session for it,
  in the order of the tree.
- While a used project can't be loaded, ids in `open` and `expanded` that no project has are kept. So its tabs are there again when the open project is opened after it has come back.
- The top item of a used project is in `expanded` with the id of its line in `[dependencies]`, as a
  root has no id in the file. That of the open project isn't listed, as it is always expanded on load.
  When two projects have the same id for different dependencies, as in a copied project, both are expanded.
- On load the listed `open` documents are reopened (each restoring its
  editor state), the `activeDocument` tab is focused, and the tree's
  expanded folders + selected node are restored.
- Untitled or non-project files are never in this file (they belong to
  the standalone `.fbs` session flow).

## Open questions

- With git's `core.autocrlf` the same file has `CRLF` on Windows and `LF` elsewhere,
  so `eolMode` changes with whoever saves the project.
