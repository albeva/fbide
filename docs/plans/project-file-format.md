# Project File Format — Specification

## Goal

Persist a Persistent project's tree to disk so it survives a restart and
travels between machines via `git clone`. Two sibling files at the project
root: one **committed** (`.fbp`) and one **per-user** (the session file).

## File layout

```
project-root/
├── snake.fbp                  # committed: project structure
├── .fbide/                    # IDE-state directory (users own their .gitignore)
│   └── snake.session.ini      # auto: per-user UI state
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
session=.fbide/snake.session.ini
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
  inside it, with `/` as separator. New projects use
  `.fbide/<name of the .fbp>.session.ini`, so projects in one folder don't share a
  session. `.fbide/session.ini` when missing or empty.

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

### `[options/<id>]`

Settings of one file or folder. Written only for values that differ from the
default, so most items have no section. The defaults are part of the format, not
taken from the user's editor settings, so everyone reads and writes the same.

| Key | For | Values |
|---|---|---|
| `encoding` | file | as in `TextEncoding`, e.g. `UTF-16-LE`; `UTF-8` when missing |
| `eolMode` | file | as in `EolMode`, e.g. `CRLF`; `LF` when missing |
| `type` | file | document type, when the user overrode the detected one |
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
and folds — lives in the session file instead. The compiler
configuration selection is not persisted for project files.

### Saving

There is no command to save a project. Each change to its name or tree writes
the file at once, and saving a member writes a changed option of it. The file is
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
moves the open project along.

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
| `InvalidEntry` | malformed id, id used twice, name that is not a single path component, file and folder with the same path, `session` that is outside the project or the `.fbp` itself |
| `UnknownFolder` | entries under a folder id that is not in the project |

Two branches may add the same folder or file, each with its own id. After a merge
the folders are joined into one and the file is listed once; the first id read is
kept. An `[options/<id>]` section without its file is ignored and dropped on the
next save.

### Reserved (future) — `[build]` section

Deferred for a separate design pass. Will cover: output kind
(Executable / Library / StaticLib), build directory, artefact paths,
executable to launch on Run, compile/run command overrides,
pre/post hooks.

## Disk path composition

An item's on-disk path is **derived**, not stored: the project root, then the
names of its parent folders, then its own name. All folders are real folders on
disk.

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
expanded=aZ3kP9q,c1Qf8Lp   ; expanded folder nodes

[files/d4Rb9nW]
scroll=10
cursor=250
folds=12,34                ; collapsed lines, only when the fold margin is on
```

Per-file content here is **only** per-user runtime UI state (scroll, caret,
folds). Project-meaningful state — encoding, line endings, type override —
lives in the `.fbp`, and the compiler configuration selection isn't
persisted for project files. So deleting (or gitignoring) `.fbide/` loses
only window/cursor positions; the project still builds correctly.

- Keyed by `Project::Node::Id` (a short base-62 string). No paths; the
  project file is the source of truth for tree structure.
- On load the listed `open` documents are reopened (each restoring its
  editor state), the `activeDocument` tab is focused, and the tree's
  expanded folders + selected node are restored.
- Untitled or non-project files are never in this file (they belong to
  the standalone `.fbs` session flow).

## Open questions

- With git's `core.autocrlf` the same file has `CRLF` on Windows and `LF` elsewhere,
  so `eolMode` changes with whoever saves the project.
- `.fbide/` may host more than session state over time (build cache,
  per-user notes, etc.). Convention is established now; specific
  files come as needed.
- `[build]` section needs its own design pass — at minimum:
  output kind, build path, artefact path, executable path,
  pre/post-build/run hooks, compile/run command overrides.
