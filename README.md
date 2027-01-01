# tine

A modal text editor for the terminal, inspired by Helix and written in
[Tenor](docs/SPEC.md#1-decisions).

As in Helix and Kakoune, you **select first, then act**: `w` selects a word, `d` deletes it.
Multiple selections are at the heart of editing. tine works without any configuration and takes
the keys, themes, grammars and language table of Helix.

![tine on its own code: file explorer with its icons, diagnostics from tenor-lsp](docs/screenshots/editor.png)

## What it does

- **Modal editing** with the keys of Helix (normal, select and insert modes), with no shortcut
  on Alt: those commands are under `space` or on `C-…`.
  See [docs/KEYBINDINGS.md](docs/KEYBINDINGS.md).
- **Tree-sitter**: highlighting, indentation, folds, sticky context at the top of the window,
  text objects (function, class, argument…) and moves in the syntax tree. The tree-sitter
  runtime is ported to Tenor; only the lexers of the grammars stay in C.
- **LSP**: diagnostics, completion, documentation on hover, signature help, go to definition or
  references, rename, code actions, symbols.
- **File explorer** (`space e`): create, rename, move, copy, delete.
- **Search**: file and buffer pickers, search in all the files (`space /`), as text or regex.
- **jj and git**: the changed lines in the gutter, `] g` / `[ g` to go from one change to the
  next; `space g` narrows the explorer to the changed files and shows the diff of the one chosen,
  unified or side by side (`[editor.diff] layout`).
- **Windows** split horizontally or vertically, registers with history, mouse.
- **Images**: a PNG, JPEG, GIF, BMP or SVG file is shown in the view, with the graphics protocol
  of the terminal (kitty, sixel, iTerm2) or in colored characters elsewhere; an animated GIF is
  played.
- **Blame** at the end of the line (`space G`): who changed the line last, from jj or git.
- **Bufferline** of tabs (`bufferline = "multiple"`): a click goes to a buffer, the middle click closes it.
- **Breadcrumb** (`[editor.breadcrumb]`): `src › store.go › (*Store).Get`, symbols from the language server or tree-sitter, a click goes there.
- **Visible whitespace** (`[editor.whitespace]`), including `render = "trailing"`: only the spaces left at the end of a line, in red.
- **Icons** of files, folders and kinds of symbols (Nerd Font, `[icons]` table).
- A file changed outside the editor is reloaded or reported.
- **In a window**: `tine --gui` opens an IDE interface (project, tabs, menus, pickers of files and symbols), with the keys of Helix or classic editing without modes (`[gui] editing`).

Multiple selections: `x` five times selects the five assignments of the constructor, then
`s this\.[a-z]+` selects each field in them. The next command (`c`, `d`, `~`…) acts on the five
at once.

![Five selections, one per line](docs/screenshots/multi-selection.png)

Completion from the language server (`C-x` in insert mode), here the methods of `String` offered
by tenor-lsp, with the documentation of the one chosen:

![Completion list of tenor-lsp](docs/screenshots/completion.png)

The changes of a jj repository (`space g`), side by side: on the left the version of `@-`, on
the right the file itself, which can be edited, with its language server. Ribbons join each block
changed, added or removed to its place on the other side:

![Side-by-side diff: changed lines, a line removed and one added, ribbons between the two sides](docs/screenshots/changes.png)

An image opened in tine (here `examples/images/tine.svg`, in kitty):

![An SVG shown in the view, next to the explorer](docs/screenshots/images.png)

## Build

It needs only the Tenor SDK (2026.12.50) in `/opt/tenor-sdk`: tine is written in Tenor, with no C.
The compiled tree-sitter grammars are loaded and called from Tenor (`tine.syntax.ts.TsNative`,
`TsLexer`). The Tenor grammar comes compiled (`runtime/grammars/tenor.so`).

The build is a Tenor build program, `driver/Build.tenor`, run by `tenorc --build`; its command
comes after `--`, and the options of `tenorc` (`--fast`, `--opt-level`) apply to what it builds:

```sh
tenorc --build --backend=llvm --fast driver -- app          # build/tine
tenorc --build --backend=llvm --opt-level=2 driver -- app   # optimized build
tenorc --build --backend=llvm --opt-level=2 driver -- dist                  # Helix-style release archive in build/dist/
tenorc --build --backend=llvm --opt-level=2 driver -- dist --with-grammars  # same, fetching & compiling all tree-sitter grammars
tenorc --build --backend=llvm --opt-level=2 driver -- test  # builds and runs the tests (optimized, 4 processes)
tenorc --build --backend=llvm --opt-level=2 driver -- all   # both
```

Other commands: `version` (prints the automatic CalVer `YYYY.0M.PATCH` version), `dist` (builds `tine`/`tine.exe` and packages a self-contained `tine-VERSION-ARCH-OS.tar.xz` on Linux/macOS or `.zip` on Windows plus `.sha256`, containing the binary, `runtime/`, `examples/` and `LICENSE`), `bench`, `grammar` (generates the Tenor grammar again, needs the tree-sitter CLI and
a C compiler) and `lspcheck` (`build/lspcheck`, a proxy that checks what tine sends to a language server:
put it as the `command` of a server, `args = ["--log", FILE, "--", "SERVER"]`). The Tenor language server is the `tenor-lsp` of the SDK (`/opt/tenor-sdk/bin`, on the PATH). The development
tools `querycheck`, `tscheck`, `devtest` and `pgo` compare tine with libtree-sitter 0.27.1 (`dev/`,
with its own C); `--pgo` after a command optimizes with the profile of `pgo`. The top of
`driver/Build.tenor` describes them.

For macOS, built from Linux (the SDK has no macOS compiler: `dev/macos/TenorMacos.tenor`, built by the
driver, rewrites the C that `tenorc --fast` emits for Mach-O and arm64, compiled with `zig cc`; needs zig):

```sh
tenorc --build --backend=llvm --fast driver -- macos --opt 2                 # build/macos/tine-macos-arm64.tar.gz (Apple Silicon)
tenorc --build --backend=llvm --fast driver -- macos --arch x86_64 --opt 2   # build/macos/tine-macos-x86_64.tar.gz (Intel Macs)
```

On the Mac: `tar xzf tine-macos-arm64.tar.gz`, `xattr -dr com.apple.quarantine tine`, then
`tine/bin/tine --grammar fetch` and `tine/bin/tine --grammar build` once (git and cc: the command line
tools of Xcode). No `--gui` on macOS (tenor-ui exists for Linux only in the SDK).

## Run

```sh
build/tine                 # empty buffer
build/tine src/main.rs     # opens files
build/tine ~/project       # a folder becomes the working folder
build/tine --health        # grammars and servers found, by language
build/tine --health rust   # the details of one language
build/tine --version       # the version of tine (also -V)
build/tine --gui src/      # IDE interface ([gui] font-family, font-size, editing)
```

To start: `:tutor` opens a tutorial of about twenty minutes, done inside the editor; a check
mark in the gutter validates each exercise. Started without a file, tine shows the first keys
over the empty buffer (`[editor] welcome = false` hides them). The essentials: `i` to type, `esc`
to go back to normal mode, `:w` to save, `:q` to quit, `space f` to open a file. After `space`,
`g` or `]`, a box at the bottom right lists the keys that can follow.

## Configure

The configuration is read from `~/.config/tine/` (or `$XDG_CONFIG_HOME/tine/`), in the format of
Helix. To start from the examples:

```sh
mkdir -p ~/.config/tine && cp examples/config/*.toml ~/.config/tine/
```

- `config.toml`: theme, editor options, file explorer, keys (`[keys.normal]`…).
- `languages.toml`: languages and language servers, on top of `runtime/languages.toml`.

In the editor: `:config-open` opens the configuration, `:config-reload` reads it again,
`:config-log` lists what was ignored, `:theme` lists the themes. Besides those of Helix, tine has
`jetbrains-dark`, `jetbrains-light`, `vscode-dark`, `vscode-light`, `zed-dark`, `zed-light`,
`eclipse-dark` and `eclipse-light` (`runtime/themes/`), complete for the window.

The runtime (grammars, queries and themes) is looked for as Helix does: in `~/.config/tine/runtime`,
then `$TINE_RUNTIME`, then the folder given by `TINE_DEFAULT_RUNTIME` when tine was built, then
`runtime/` next to the executable (symbolic links resolved: a link to `build/tine` finds the
`runtime/` of the repository). `tine --health` lists these folders. To install tine elsewhere than the
repository, put the `runtime/` folder next to the executable, or build with
`TINE_DEFAULT_RUNTIME=/usr/local/share/tine/runtime` and copy `runtime/` there. tine needs no Helix: the
queries and themes of Helix are copied in `runtime/` (`runtime/HELIX.md`), and the grammars of the
other languages are fetched and compiled once, as `hx --grammar` does:

```sh
build/tine --grammar fetch      # git clone of each grammar of languages.toml, at its revision
build/tine --grammar build      # cc: ~/.config/tine/runtime/grammars/NAME.so
build/tine --grammar fetch go   # only some languages
```

Plugins are written in Tenor: `~/.config/tine/plugins/NAME.tenor` (or a folder `plugins/NAME/`),
with a class `Plugin` whose `load()` registers commands, hooks and keys through `tine.Editor`, and may
read the project (`tine.Workspace`) and run threads (`tine.Threads`) (guide: `docs/PLUGINS.md`). They are compiled once into `~/.cache/tine/plugins/` (the executable holds the compiler and the
standard library of Tenor: nothing else to install). `:plugins` lists
them, `:plugin-log` shows their output and errors, `:plugin-reload` reads them again. Examples in `examples/plugins/`: `stats` (`:stats`, lines, words
and changes of the document), `lorem` (`:lorem N`, placeholder text) and `todo` (the `TODO`, `FIXME`
and `XXX` marked, `:todo` or `space t` lists those of the project, `:todo-done`, `:todo-toggle` (`DONE(FIXME)` and back), `:todo-hide`; a key
of yours instead of `space t`: `F7 = ":todo"` in `[keys.normal]`):

```sh
mkdir -p ~/.config/tine/plugins && cp -r examples/plugins/* ~/.config/tine/plugins/
```

Environment variables:

| Variable | Role |
|---|---|
| `TINE_CONFIG_DIR` | another configuration folder |
| `TINE_RUNTIME` | another runtime folder |
| `TINE_DEFAULT_RUNTIME` | when building: the runtime folder of an installation |
| `TINE_VERSION` | when building: overrides the automatic CalVer version (`YYYY.0M.PATCH`) |

## Layout of the code

```
src/tine/core     text (rope), selections, history, moves, text objects
src/tine/syntax   tree-sitter (Tenor port in syntax/ts), queries, languages
src/tine/view     the editor without display: documents, views, keymap, commands, LSP, explorer
src/tine/lsp      LSP client
src/tine/vcs      jj and git differences
src/tine/config   TOML reader
src/tine/script   plugins in Tenor (script engine of the SDK)
src/tine/term     the terminal interface (tenor-tui) and the entry point
driver/           the build program (tenorc --build driver)
runtime/          language table, grammars and queries of tine, tutorial (tutor.txt)
grammar/tenor/    tree-sitter grammar of Tenor
test/             tests (driver -- test)
bench/            performance measures
dev/              development tools that compare tine with libtree-sitter (C of their own)
```

The core does not depend on the interface: `view` exposes the state of the editor, and only
`term` knows the terminal. All the logic is therefore tested without a terminal.

## Documentation

- [docs/KEYBINDINGS.md](docs/KEYBINDINGS.md): every key.
- [docs/SPEC.md](docs/SPEC.md): the specification, with the decisions, the architecture and the
  details of each feature.
- [examples/config/](examples/config/): commented configuration.
- [examples/images/](examples/images/): an SVG and an animated GIF to try the display of images
  (`tine examples/images/tine.svg`).

## Artificial intelligence

tine was written entirely by an artificial intelligence: 100% of the code, the tests and the
documentation were produced by an AI, under the direction of a human who set the goals, reviewed
the result and made the design decisions.

## License

tine is under the [LGPL-3.0](LICENSE) license (`LICENSE` holds the LGPL-3.0, then the GPL-3.0 that it
completes). `runtime/` holds the language table, the queries and the themes of Helix, under the MPL-2.0
license, and some files under licenses of their own: `runtime/HELIX.md` lists them.
