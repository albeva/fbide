# Project templates

What File > New Project offers are templates. Each one is a folder with a few text files, so a
new kind of project needs no change in the code of FBIde.

The ones that come with FBIde are in `resources/ide/templates/` (`ide/templates/` once
installed). Your own go to `templates/` in the folder for user data, next to the settings that
FBIde saves there. One with the same folder name replaces the one of FBIde. A portable FBIde has
only `ide/templates/`. The list is read each time the dialog opens, so there is no need to
restart.

## Folder

    templates/my-game/
        template.ini
        template.ico                 icon for the list
        files/                       what goes into the new project
            main.bas
            src/___identifier___.bas
        files.method.makefile/       only when the user chooses Makefile
            Makefile

Only `template.ini` must exist. The `.fbp` file isn't part of a template, FBIde writes that
itself.

## template.ini

    [template]
    name=My game
    order=10

    [build]
    type=executable
    main=main.bas
    methods=steps makefile

    [targets/Debug]
    output=bin/<$target>
    flags=-g -exx

    [targets/Release]
    output=bin/<$target>
    flags=-O 2

    [options/sdk]
    type=folder
    label=SDK folder
    required=yes

| Key | Meaning |
| --- | --- |
| `[template]` `name` | Shown in the list. For the ones of FBIde, `[project/templates]` in the language files comes first, with the folder name as the key. |
| `[template]` `order` | Lower ones come first. 1000 when missing. |
| `[build]` `type` | `executable`, `staticLibrary` or `dynamicLibrary`. |
| `[build]` `main` | The main file. When missing, FBIde finds it as in any other project. |
| `[build]` `methods` | What the user can choose for "Build with", the first one is selected: `steps`, `oneCall`, `mainFile`, `makefile`. All of them when missing. |
| `[targets/<name>]` | A build target, with the same keys as in the `.fbp`; see `plans/project-file-format.md`. Without any, the project gets the usual Debug and Release. Keys that start with `make` count only for the method Makefile. |

### Asking for more

Each section `[options/<key>]` adds a field to the second page of the dialog. The answer
replaces `___<key>___`.

| Key | Meaning |
| --- | --- |
| `type` | `text` (when missing), `folder` or `choice`. |
| `label` | Text in front of the field, without a colon. |
| `value` | What is in the field at first. |
| `choices` | For `choice`: the entries, with a space between them. Entries with spaces are quoted: `"Two players"`. |
| `required` | `yes` when the project can't be created without it. |

A folder is given to the template relative to the project if possible, with `/`.

For a `choice`, the files in `files.<key>.<value>/` are added when that entry is chosen, and
replace those with the same name in `files/`. The way to build works like a choice with the key
`method`.

## Placeholders

They are replaced in the names of files and folders, in the contents of text files, in the
settings of the targets and in `main`.

| Placeholder | Value |
| --- | --- |
| `___name___` | Name of the project, as entered. |
| `___identifier___` | The same for use in code: `my game` becomes `my_game`. |
| `___year___` | The current year. |
| `___<key>___` | Answer to `[options/<key>]`. |

Others stay as they are. Files with a zero byte in them, such as images, are copied without
changes.

GNU make can't cope with spaces in the names of source files. Use `___identifier___` for these,
not `___name___`.

## Icon

`template.ico` should have at least 48, 72 and 96 pixels, for displays with 100, 150 and 200 %.
Without it the list shows a blank page.

Those of FBIde are drawn in `resources/svg/fbide-template-icons.svg`, one group for each
template, with the folder name as its id. To make the `.ico` files (needs Inkscape and Pillow):

    python resources/scripts/make-doc-icons.py --templates

## Adding one to FBIde

1. Add the folder to `resources/ide/templates/`.
2. Draw the icon and run the script above.
3. Add the name to `[project/templates]` in `resources/ide/locales/*.ini`;
   `resources/scripts/check_locales.py` shows where it is missing.
4. Run the tests `NewProjectTests.*`. They create a project from each template in all the ways it
   can be built, and compile these when `FBIDE_TEST_FBC` has the path of a compiler.

Code that FBIde creates from its templates belongs to the user, without any conditions. Don't add
code to a template that needs a licence notice.
