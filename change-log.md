# Changes since 0.5.3

- Added projects (`.fbp`): a tree in the sidebar to add, move, rename and delete files and folders. Each project remembers its open tabs.
- Added building a project: only what changed is compiled, several files at once, in the background. A progress bar in the status bar shows how far it is.
- Added a dialog for new projects: console or GUI app, static or dynamic library, built by FBIde, `fbc` or GNU make. It also creates projects for another one to use. Folders in `templates` add more kinds of projects.
- Added project settings: main file, program or library, targets such as Debug and Release, compiler flags, defines, include folders and libraries.
- Added other ways to build a project: one call of `fbc` with all files or with the main file only, where FBIde follows the `#cmdline` options in the source, or GNU make with a makefile.
- Added projects that use other projects. They are built first, and the toolbar lets you choose which one to build.
- Added commands that run before and after a build, and resource scripts (`.rc`) on Windows.
- Added "Rebuild", "Clean" and "Compile file" for projects to the Run menu.
- Added `fbide build`, `fbide run` and `fbide clean` for a project file on the command line. They use the settings of FBIde and the project, and write to the console.
- Added messages of gcc and the assembler to the list of errors.
- Changed the compiler log from a window to a tab next to the messages, with one line for each step, colours and a summary.
- Changed the names of "Compile" and "Compile & run" to "Build" and "Build & Run".
- Changed saving a configuration file of FBIde in the editor: it now offers a restart, as not every option was applied without one.
- Fixed the Tab key inserting spaces in makefiles, which `make` can't read.
- Fixed high processor use while the cursor is on a block keyword (e.g. `Sub`, `If`, `Return`).
- Fixed files of a session not being opened with the encoding that they were saved with.
- Fixed a crash on Windows when opening a file whose path has characters outside the system code page (e.g. Japanese on a Western system).
- Fixed the log file not being written on Windows when its path has such characters.

# Changes since 0.5.2

- Added current line highlight, with an option in General settings and a "Current line" colour in themes; existing themes get a matching default (#139).
- Added a "Type aliases" group to the symbol browser for `Type NAME As ...` declarations, which were listed as types before (#139).
- Updated wxWidgets to 3.4.0.
- Changed the General settings tab layout: editor options are grouped by editing and display, and application options (splash screen, update check, status bar) moved to the FBIde section.
- Fixed FBIde hanging when pressing F1 on a keyword with several help topics (e.g. `function`, `sub`, `for`) on Windows.
- Fixed formatter and auto-indent not indenting the body of a `Const`, `Static` or `Virtual` sub/function (#139).
- Fixed the formatter splitting `#define` lines at a `:` (e.g. `#define MAX(a, b) (a) > (b) ? (a) : (b)`) (#139).
- Fixed `Select Case` blocks not folding as a whole when `Case` lines are at the same indent as `Select` (#139).
- Fixed the symbol browser not opening types declared in an included file (#139).

# Changes since 0.5.1

- Added theme selector (system, dark, light) on systems that support it.
- Added `--encoding` option to `fbide format`; file encoding is otherwise detected like in the editor.
- Updated wxWidgets to 3.3.4.
- Fixed various formatting issues (#136).
- Fixed duplicate sub/function entries in the symbol browser when a symbol is both declared and defined.

# Changes since 0.5.0

- Updated wxWidgets to 3.3.3 (#130)
- Added fbide now remembers formatting options (#132).
- Added a "Reformat" that formats the whole document, or just the selected lines (#132).
- Added a "Save Session As…" command to save the active session to a new file (#129).
- Added FreeBASIC syntax highlighting for `.inc` include files (#128).
- Fixed the formatter inserting stray spaces in `#n` file numbers, `=>`, and unary `*`/`@` before a parenthesis (#128).
- Fixed a crash when pasting or dragging text over the last line of a FreeBASIC file (#131, #128).
- Fixed `!"…"` / `$"…"` string-literal prefixes being split from their string (#128).
- Fixed the Windows build being DPI-unaware, causing a blurry UI on high-DPI displays (#128).
- Fixed FBIde sometimes closing or freezing after the first launch on Windows (#127).

# Changes since 0.5.0-rc.6

- Added a Windows installer with bundled FreeBASIC (x86).
- Added an arm64 Windows build and an arm64 Linux AppImage.
- Added file associations (.bas, .bi, .fbs).
- Statistically linked the CRT into the Windows builds so they run without the VC++ redistributable.

- Added auto-reload of externally modified files.
- Added auto-refresh, context menus and a folder focus mode to the sidebar File Browser.
- Changed sessions to stay active and auto-save on close or quit, restoring file-browser state.
- Added a `fbide format <file>` command-line subcommand.
- Added a new app icon, splash and distinct file icons for .bas, .bi and .fbs files.
- Redesigned the About dialogue.
- Fixed an operator before a `&h`/`&o`/`&b` number swallowing its prefix and mis-highlighting the number (#111).
- Fixed source commands (Compile/Run/Format) staying disabled when FBIDE is launched by opening a file (#122).
- Fixed Compile & Run / Quick Run on a configuration that builds no executable, now showing a clear alert (#116).
- Fixed `_` in a `##_##` preprocessor token-paste being mis-lexed as a line continuation (#115).
- Added opening common extensionless files (Makefile, README, LICENSE, …) from the file browser (#114).
- Changed the Open dialogue to default to the FBIde filter (`*.bas`, `*.bi`, `*.fbs`); removed "Load Session".
- Added native file/folder icons to the macOS file browser.
- Fixed Comment/Uncomment changing the text selection (#113).
- Fixed a keyword after `.`/`->` followed by a non-identifier losing its highlighting (#112).
- Added an editor notification bar when a file fails to save.
- Added highlighting of every occurrence of the identifier under the caret.
- Added highlighting of matching scope keywords under the caret (For/Next, Sub/End Sub, If/Else/End If, …).
- Added code completion as you type, including symbols from `#include`d files (Ctrl+Space).
- Added Go to Definition / Go to Declaration, jumping across `#include`d files.
- Added imported (`#include`d) symbols to the symbol browser, nested under each include.
- Added preprocessor-aware intellisense — `#if` branches resolved against compiler defines; inactive code dimmed.
- Fixed right-clicking a document tab closing it instead of showing the context menu on Linux.

# Changes since 0.5.0-rc.5

- Fixed status bar getting stuck on a stale compile message (#106).
- Fixed crash when quitting from the macOS dock menu (#107).
- Fixed minimap not using the theme's change-marker colours until the Settings dialogue was opened.
- Fixed BOM-marked files with invalid bytes being reinterpreted as Latin-1 and losing their BOM on save.
- Fixed on-type case conversion, occasionally altering a keyword just past a pasted block.
- Optimised single-line lexing (e.g. auto-indent on Enter) to not allocate whole-document capacity in large files.
- Fixed compiler log mangling output that contains square-bracket markup (e.g. `[b]`).
- Fixed potential crash when quitting during an in-flight update check.
- Fixed Find/Replace dialogues stacking up when reopened; the open one is now raised instead.
- Fixed crash when a second instance forwards a file during the splash screen.
- Fixed Settings partially applying (and restarting for a language change) when another tab had an invalid value.
- Fixed crash when re-selecting a newly saved theme in Settings.
- Fixed potential crash on multi-line edits.
- Fixed properly to clean up async tasks when fbide quits.
- Optimised multi-line edits to avoid re-lexing the document from the beginning.

# Changes since 0.5.0-rc.4

- Fixed crash on linux and macOS after compiling a file (#104)

# Changes since 0.5.0-rc.3

- Added multiple compiler configurations.
- Added configuration selector to toolbar or statusbar (configurable).
- Added compiler auto detection.
- Added include file resolution to include "-i" from compile command.
- Added run command to the log.
- Added version checker, which shows a message box if there is a new version of fbide.
- Fixed indent issue with indenting when "operator" and "property" are used as expressions (#94).
- Fixed console min height (#95).

# Changes since 0.5.0-rc.2

- Added change tracking (#1)
- Added a confirm-and-close prompt when Save As targets a file already open in another tab
- Added basic Markdown syntax highlighting for `.md` / `.markdown` files
- Added basic Windows batch syntax highlighting for `.bat` / `.cmd` files
- Added basic shell script syntax highlighting for `.sh` / `.bash` files
- Added basic Makefile syntax highlighting (`Makefile`, `GNUmakefile`, `.mk`, `.make`)
- Added basic JSON syntax highlighting for `.json` / `.json5` files
- Added basic CSS syntax highlighting for `.css` files
- Added a document type indicator to the status bar
- Added option to override document type (right click on type indicator in the status bar)
- Changed fbide now stores config changes in `.local.`, keeping original base files immutable.
- Fixed `#include` opening the same file in multiple tabs on case-insensitive filesystems (#87)
- Fixed issue with folding where the opener was followed by empty lines.

# Changes since 0.5.0-rc.1

- Added editor minimap — toggle via View → Minimap (F6)
- Fixed perfomance issues with multiline edits (undo/redo/index, etc.)
- Fixed unsaved FBIDETEMP location to be fbide cwd (#70)
- Fixed "Cmd prompt" command, which messed with fbide cwd
- Fixed symbol browser not listing Sub/Function declarations with `Private`/`Public`/`Protected` modifiers (#74)
- Changed symbol browser to show the qualified name for methods (`Type.Method`)
- Added constructors, destructors, operators and properties to the symbol browser
- Changed symbol browser to group UDT methods (subs, functions, constructors, …) under their owning type
- Added a search box to the symbol browser to filter results live by name, symbol type or UDT
- Added auto-indent and closer insertion for preprocessor blocks (#72)
- Changed symbol browser to list symbols declared inside `#if`/`#ifdef`/`#ifndef` blocks (#73)
- Fixed several issues around folding (#55)

# Changes since 0.5.0-beta.3

- Added new cobalt theme (Gothon)
- New styles for preprocessor identifier, number, operator and strings
- Changed theme settings to use a tree layout for an easier overview
- Fixed wstring and zstring classification, moved them to type keywords (#47)
- Fixed detection when a compound statement closer is not needed (#50)
- Fixed avoid de-indenting compound statement closers beyond opener level (#48)
- Fixed single-line `asm` statements no longer treated as multi-line block openers (#46)
- Fixed auto-indent and code formatter no longer add `End Asm` closer / indent body for single-line `asm` (#46)
- Fixed preprocessor lexing of `"_"` which would cause `_` to be treated as a line continuation (#54)
- Changed IDE resource directory carrying a `READONLY` sentinel file is now mirrored to `<user-data-dir>/ide` on launch and loaded/saved from there. (#39)
- Added Linux AppImage to the release pipeline; `-DBUILD_APPIMAGE=ON` switches the install layout to FHS and points the resource resolver at `share/fbide/ide/` (#66)
- Changed log now writes to the per-user data directory by default and flushes after each record, so crash diagnostics survive; added `--log-path` to override the location
- Changed `<$terminal>` placeholder is now read from `compiler.terminal` config(#45)
- Added run and compile command placeholder table.

# Changes since 0.5.0-beta.2

- Fixed issue with auto-indent not working when keyword case transform was disabled (#24)
- Fixed issue with REM comment followed by newline, which caused next line to be a comment (#28)
- Fixed various spelling errors (#26)
- Fixed bug with console not being properly updated after compile-generated output (#32)
- Fixed bug with indenting #defines containing IF keyword, which was counted as ppIF (#34)
- Fixed toolbar tooltip to show long help string (#36)
- Fixed case transform behaviour when moving cursor
- Changed auto indenter actions are now undoable (#37)
- Added show current document path in the title bar (#38)
- Renamed "Sub/Function browser" to "Symbol browser" across all locales
- Added Spanish translation (Joseba Epalza)

# Change since 0.5.0-beta.1

- Improved dark mode support on Windows. Can be enabled manually by editing the config file
- Toolbar now uses a new method to render, allowing it to be moved around, docked to the sides, etc. (#11)
- Remember the configured layout between FBIDE restarts
- Encode correct platform values in Windows manifest files
- The font now falls back to the system default monospace when the configured face isn't installed (#12)
- Pressing `F2` now toggles the Browser pane; `Shift+F2` opens the Sub/Function browser (#9)
- Removed old version from splash image (pauldoe)
- Session files are now persisted in the "Recent Files" menu, allowing quick access. (#16)
- Sessions now persist code folding state (#10)
- Fix issue with compile log not populating properly (#6, #7)
- Right-clicking on the console now opens the compile log (#5)
- Fixed issue with default background colour for margins, and fixed classic theme (#4)
- Support drag & drop files, only files supported by fbide are opened (#21)

# Changes since fbide 0.4.5.

### Project changes
- FBIde is completely rewritten from scratch, to match the feature set of fbide 0.4.6.
- Updated to wxWidgets 3.3.
- Adopted C++23 as baseline.
- Adopted the CMake build system.
- Relicensed under MIT

### General
- Added option to start the editor with a custom config file via `--config` option, or setting ide path with `--ide`
- Line numbers margin now zooms with font size changes
- FBIde validates chm files, if they are locked, show a dialogue with instructions and a link for more info
- If no local CHM file is found, or when on a non-Windows platform, open the FreeBASIC wiki page instead
- Added More keyword groups in settings
- Added ASM syntax highlighting
- Simplified Theme settings
- Added config file for shortcuts
- Added Config file for menu and toolbar layouts
- Added useful links in the Help menu
- Added support for INI (and other fbide config files) files
- Added support for different file encodings and line endings
- Updated session files to store some file properties like encoding and line endings
- Changed session to store relative paths when possible
- Added support for case transform of keywords
- Improved auto-indent by automatically adding closing keywords. After DO, add LOOP automatically.
- Reorganised keyword groups.
- Sub/Function browser now also shows included files, clicking on which opens the file
- Sub/Function browser now also shows macros
- Added dropdown menu option for reloading file from disk

### Removed options
- `ActivePath` option has been removed. FBIde now always sets the working directory to the source file location when compiling or running.
- `floatbars` option has been removed. FBIde now always uses wxAUI for layout.

### Layout
- FBIde uses wxAUI layout for tabs and panels. They can be moved around, docked in various positions, etc.

### Compiler
- Compilation is now asynchronous in a separate process.
- Compiler log is now a single persistent window that updates automatically after each compilation.
- Compile command paths are quoted by default: `"<$fbc>" "<$file>"`.
- Run command paths are quoted by default: `<$terminal> "<$file>" <$param>`.
- Added toolbar button to kill running process
