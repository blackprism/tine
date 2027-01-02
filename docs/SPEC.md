# Specification — a modal editor in the style of Helix

> Status: **draft v0.1** — written collaboratively.
> Convention: `[DECIDED]` = decided; `[PROPOSED]` = default proposal, to be confirmed; `[OPEN]` = question to settle.

---

## 0. Vision

A modal text editor for the terminal, aimed at code, whose editing model is
**selection → action** (as in Kakoune/Helix), with native multiple selections, syntax
highlighting and navigation through tree-sitter, LSP integration, and an embedded scripting
language.

Principles:
1. **The core does not depend on the UI.** All the editing logic can be tested without a terminal.
2. **Everything is a command.** Each key triggers a named command, which can also be called from `:` and from scripts.
3. **Works by default.** Usable without configuration; the config adjusts, it does not build.
4. **The UI never blocks.** LSP, disk I/O and heavy parsing are asynchronous.

## 1. Decisions

| # | Subject | Status | Decision |
|---|-------|--------|----------|
| D1 | Implementation language | [DECIDED] | **Tenor** (SDK 2026.12.50, `/opt/tenor-sdk`), compiled to native code. See §2.2. |
| D2 | Editing model | [DECIDED] | Selection → action, multiple selections at the core. |
| D3 | MVP scope | [DECIDED] | Modal editing + tree-sitter + LSP. |
| D4 | Extensibility | [DECIDED] | Scripts and plugins in **Tenor**, compiled to bytecode and run in the process by the script engine of the SDK, isolated by default (§13). |
| D5 | Display target | [DECIDED] | Terminal (TUI). A clean core/UI boundary to allow a GUI later if needed. |
| D6 | Config format | [PROPOSED] | TOML. |
| D7 | Position unit | [DECIDED] | **Absolute byte** offset in the UTF‑8 buffer. Invariant: every position is on a code point boundary; the cursor (`head`) and the bounds of selections are on a *grapheme* boundary. Conversion to UTF‑16/32 only for LSP if negotiated. See §3.1. |
| D8 | Keys | [DECIDED] | **Helix's default keymap** as the base. Deviations listed in §7.1. |
| D9 | Text structure | [DECIDED] | **Home-made rope** in `core` (positions in bytes, D7; undo tree, §5). `tenor.tui.model.TextDocument` serves as a performance reference (§14.3), not as storage. |
| D10 | Interface library | [DECIDED] | **`tenor-tui`** (Tenor SDK). Editing area = home-made component; the rest reuses the components of the library (§11). |

## 2. Architecture

Split into modules (packages/crates/…) with one-way dependencies:

```
core      ← text, selections, transactions, history, moves, text objects, syntax
  ↑
view      ← editor: documents, views (windows), registers, modes, keymap, commands
  ↑            ↑
lsp        script   ← LSP clients; scripting runtime
  ↑            ↑
term (app)          ← event loop, terminal rendering, UI components (picker, popups…)
```

- `core`: no I/O, no UI dependency. 100% unit-testable.
- `view`: state of the editor, without rendering. Exposes `Editor` + a command API.
- `term`: the only module that knows the terminal.

**Contract of the core/UI boundary** (consequence of D5):
- Inputs arrive as **abstract events** (`Key{code, modifiers}`, `Mouse{…}`, `Resize{w, h}`, `Paste(text)`, `Focus(bool)`), defined in `view` and not in `term`. The frontend translates its native events into these types.
- `view` produces **no rendering**: it exposes the state (documents, views, selections, mode, messages, popups, pickers) and **styled spans** (range + highlight scope + diagnostics), without terminal colors.
- Resolving scope → style (theme) and laying out cells are done by the frontend.
- UI components (picker, prompt, completion popup): their **state and logic** (filtering, current selection) live in `view`; only their drawing is in `term`.
- The coordinates exchanged are positions **in the document** (line / visual column), never screen cells, except for mouse events, which the frontend converts.
- Validation criterion: it must be possible to write a "headless" test frontend that drives the whole editor without depending on `term`.

### 2.1 Main loop [DECIDED]

A single loop is the **only owner** of the state of the editor (`Editor`). This loop is the one
of `tenor.tui.Application` (the interface thread), written by `tine.term.Main` with
`Application.start`, `step` and `stop`: the other threads (language servers, grammars, disk
watch, pictures, failures) wake it through `tine.term.Mailbox`, a flag and the terminal
(`TerminalBackend.wake` ends the read of the loop), and the loop then runs a tick of the editor;
timers go through `startTimer`. The threads hold nothing of the editor, not even the
`Application` that contains it: in Tenor, what another thread can reach is shared, and the shared
objects are about twice as slow (§9.5). No timer: the CPU at rest stays at 0%. It consumes a queue of events:
inputs (keys, mouse, resize, paste), LSP messages, task results, timers, signals. **No lock** on
the state of the editor: nothing but the loop accesses it. (Same principle as Neovim —
`vim.schedule` — and Helix — `FnOnce(&mut Editor)` callbacks.)

The ticks of background work have **a single** `startTimer`, set for the nearest deadline
(`Editor.tickDelayMillis`): at once while there is parsing or reading left; at the time of a
deferred request (semantic tokens, completion, occurrences), with no tick in between; every
15 ms while a jj or git command runs; none when there is nothing to do.

Rules:

1. **Return of background tasks.** A background task never touches the state. It produces either
   a typed *message* or a *callback* `fn(&mut Editor)`, run by the main loop.
2. **Versioned snapshots.** A task that reads a document receives an immutable snapshot
   (rope clone, O(1) cost) + the `version` of the document. When it returns, a result whose
   version is outdated is ignored or remapped through the ChangeSets in between.
3. **Rendering on demand, coalesced.**
   - A `needs_redraw` flag is raised by anything that changes the display.
   - The loop **drains all the events already waiting** (in particular all the keyboard input
     available), then does **a single render** if `needs_redraw`.
   - Rendering by **double buffer of cells + diff**: only the changed cells are written.
   - Writing wrapped in *synchronized output* (`CSI ? 2026 h` / `CSI ? 2026 l`) if the terminal
     supports it.
   - Redraw requests from background sources (LSP progress, picker filling up…) are limited to
     ~30 Hz.
   - v1: no fine damage tracking (the whole screen is computed, then diffed). To be added only if
     measures justify it.
4. **Debounce.** Frequent triggers (auto completion, auto hover, signature help, heavy reparse,
   incremental search in a big file) go through debounce timers handled by the loop.
   Configurable delays [PROPOSED: completion 100 ms].
5. **Cancellation.** Every background task carries a cancellation token. Examples: an LSP request
   no longer needed (`$/cancelRequest`), a picker closed, a search started again, a reparse
   replaced by a more recent one.
6. **Budget of the loop.** No synchronous work in the loop may take more than ~5 ms. Beyond that,
   it is moved to a background task. Exception: incremental tree-sitter parsing, run with a
   timeout, and started again in the background if it goes over (see §9).
7. **Clean shutdown.** On close: wait for the saves in progress, then `shutdown`/`exit` to the LSP
   servers, with a maximum delay [PROPOSED: 2 s] after which the processes are killed. The
   terminal is always restored, including on panic/crash.
8. **Shared registries, copy on write.** The documents, the views and the servers started are
   never changed in place.
   - Adding or removing installs a new list: `Editor.addDocument`, `removeDocument`, `addView`,
     `removeView`, `keepOnlyView`, and the `LspSupport.running` array.
   - A loop over a registry therefore sees the one of its start, whatever the code it calls
     does.
   - The LSP handlers do not attach a server while messages are being handled: the document is
     attached after the loop (`attachDue`).
   - `SafetyTest` reads the sources and fails on any change in place, because the compiler does
     not check it.
   - Origin: a `ConcurrentModificationException` crash on a "go to definition" into the standard
     library of Go (see `reports/tenor-concurrent-modification/`).
9. **No exception stops tine.** Everything that leaves the code of tine is caught (`Throwable`,
   because `tenor.lang.Error` is not an `Exception`), shown as an error message, and the feature
   goes on.
   - The entry points of the loop (keys, mouse, drawing, timers, focus, start) catch everything
     in `EditorComponent` and `Main`. A key that fails drops the keys waiting
     (`Editor.internalError`).
   - Each thread goes through `Failures.guard` (`tine.core.Failures`). An exception is kept
     there, then shown at the next tick. `SafetyTest` fails on a thread created without it.
   - Each thread also catches its own errors, so that its feature does not stop:
     - a server whose reader or writer fails goes to FAILED;
     - a server that fails while it was ready is started again;
     - the grammar loader goes on, or starts again if it dies;
     - a dead disk watch is replaced.
   - Restarts are limited to `Editor.MAX_RESTARTS` (3).
   - An SDK call that can fail has a fallback: `tine.view.Fuzzy` for `FuzzyMatcher`, which throws
     an exception when the letters of the query are far apart (see
     `reports/tenor-fuzzymatcher-underflow/`).
   - Limits:
     - an exception in the code of tenor-tui itself, outside our calls, still stops tine;
     - so does a crash of native code (a tree-sitter grammar in C).

### 2.2 Implementation language: Tenor (D1) [DECIDED]

SDK: Tenor 2026.12.50 (`/opt/tenor-sdk`). The `tenorc` compiler produces native code (LLVM or C
backend, clang or gcc), WASM target possible. The build is a Tenor build program, `driver/Build.tenor`:
`tenorc --build [--fast | --opt-level=2] driver -- COMMAND` (README, Build).

What the language brings, checked in the SDK:

| Need of the spec | What Tenor brings |
|-------------------|-----------------|
| Positions in bytes (D7) | `String` always valid UTF‑8; `byteLength()` in bytes, `length()` in scalars; `BreakIterator.graphemes` |
| tree-sitter (§9) | Direct C interop: a `native` method = a C function, bindings file, `NativeBuffer` / `Span` without copy, calls only inside an `unsafe` block |
| Main loop + background tasks (§2.1) | Threads, virtual threads, atomics, locks |
| LSP, configuration | `tenor.json`, `tenor.util.regex`, `tenor.io.file`, `tenor.net` |
| Start < 15 ms (§14) | Native hello world: 1.3 ms measured |
| No unpredictable pause | Reference counting + cycle collector (`--gc=full`) |

Points to check during M1:
- Cost and pauses of the cycle collector on a 100 MB rope and a deep undo history.
- C → Tenor callbacks (`callbacks` column of the bindings): useful if an embedded C library must call the editor back.
- Signals (`SIGTSTP`/suspend with `C-z`) with `tenor-tui`: to check. Raw mode, resize, paste, focus: provided by `tenor-tui` (§11).
- Build time of the project (~3 s for a hello world; `--fast` and `--daemon` for development).
- Rope: home-made implementation in `core` (D9).

## 3. Text model

- Storage: **home-made rope** (D9), a balanced tree of UTF‑8 chunks, for insert/delete in O(log n) and snapshots at almost no cost (persistent/shared structure). Each node keeps the byte / line metrics (§3.1). Must do at least as well as `TextDocument` (§14.3).
- Internal encoding: UTF‑8. Non‑UTF‑8 files: [OPEN] (refused in v1? detection + conversion?).
- Line endings: detected on open (LF / CRLF), kept on write.
- A line = text up to the `\n`, included.
### 3.1 Positions (D7)

- `Pos` = unsigned integer = offset in bytes from the start of the document, in `[0, len_bytes]`.
- **Invariant P1**: every `Pos` stored is on a UTF‑8 code point boundary.
- **Invariant P2**: the bounds of a `Range` (anchor, head) are on a grapheme boundary (Unicode segmentation UAX #29).
- The operations that compute a position (moves, `map_pos`, regex results, tree-sitter nodes, incoming LSP positions) **normalize** their result: rounded to the previous grapheme boundary (or the next one, depending on the direction of the move).
- The rope keeps in its nodes the byte / line metrics (and UTF‑16 as an option) for `Pos ↔ (line, column)` conversions in O(log n).
- Columns: three distinct notions, never to be mixed:
  - **byte** column (internal API, tree-sitter),
  - **grapheme** column (shown to the user in the status bar),
  - **visual** column (screen cells: tabs and CJK/emoji widths; computed by the rendering).
- Tree-sitter, regex, LSP `utf-8`: no conversion. LSP `utf-16`/`utf-32`: conversion line by line at the boundaries of `lsp`.
- Property tests required: after every operation of `core`, P1 and P2 are checked (assertion in debug builds).

### 3.2 Document

- A `Document` = rope + path + language + history + save state + diagnostics + syntax tree + version (counter incremented at each change, used by LSP) + load state.
- **Load state** (§14.2 rule 3): `Loading { bytes_read, total } | Loaded | Failed(error)`. **[DONE]**
  - Files up to 8 MiB (`Document.PROGRESSIVE`) are read at once.
  - Beyond that, the first MiB is read and shown at once, cut at the end of a line. A thread (`Loader`) reads the rest in blocks of 4 MiB and builds their ropes; the loop adds them at the end of the text, which only costs concatenations. Each block is cut at the end of a line, otherwise between two code points.
  - During `Loading`: display and navigation in the part already read; `[reading N %]` in the status bar.
  - **Editing blocked** during `Loading` (default choice, question 8): insert, undo and `:reload` answer "read-only until the file is read (N %)", and `:w` is refused, otherwise the file would be truncated. A read that fails leaves the document unsavable.
  - **Tree-sitter starts at once** on the part read, by window (§9.3). The LSP starts at `Loaded`.

## 4. Selections

```
Range     { anchor: Pos, head: Pos }      // head = cursor side
Selection { ranges: [Range] (not empty), primary: index }
```

Invariants (checked after each operation):
1. At least one `Range`.
2. Ranges sorted by start position.
3. Overlapping or adjacent ranges **merged** (the primary survives).
4. A range always has a width ≥ 1 character in normal mode (the cursor *is* a selection of 1 char).

The cursor shown is `head`. A "forward" selection has `head > anchor`, a "backward" one otherwise.

### 4.1 Jump by labels (`g w`) [DONE]

As `goto_word` in Helix. Each visible word of at least two characters (lines not folded, start within the columns of the view) gets a label of two letters (`aa`, `ab`… `zz`, 676 at most), the words nearest to the cursor first. The labels cover the start of the words, as badges so they are not read as code: the color of `ui.virtual.jump-label` (otherwise that of errors) as background, the letters in the background color of the text, in bold. The first letter typed keeps only the labels that start with it (only the letter left to type stays shown); the second selects the word (in select mode, the selection is extended to the word, its anchor kept) and records the jump (`C-o` comes back). `esc`, or a letter of no label, removes the labels without moving anything. Code: `JumpLabels` (the model), `EditorComponent.paintJumpLabels` (placed on the cells of the text drawn, so right with tabs and inlay hints).

## 5. Transactions and history

- **ChangeSet**: a sequence of operations `Retain(n) | Delete(n) | Insert(text)` covering the whole document.
  - `apply(rope)`, `invert(original) -> ChangeSet`, `compose(a, b)`, `map_pos(pos, assoc)`.
  - The lengths `n` of `Retain`/`Delete` are in **bytes** (D7) and never cut a code point.
- **Transaction** = ChangeSet + optional new selection.
- After each transaction: the selections of *all* the views on that document are remapped through `map_pos`.
- **History** [PROPOSED]: undo tree (not a stack), each node = transaction + inverse + timestamp + selection before/after. Commands: `u`/`U` (undo/redo), `:earlier`/`:later` (moves in time).
- An insert session (entering insert → leaving it) = **a single** undo step.

## 6. Modes

| Mode | Role |
|------|------|
| Normal | Moves *replace* the selection; actions act on it. |
| Select (extend) | Moves *extend* the selection. Switched by `v`. |
| Insert | Text typed at each cursor. |
| Command | `:` line for typed commands. |

Minor modes (prefixes, they show a contextual "which-key" help): `g` (goto), `m` (match/surround), `z` (view), `Space` (pickers/LSP), `[` `]` (previous/next navigation).

Key boxes (minor modes, objects of `mi`/`ma`, registers of `"`), a style of tine's own: at the bottom right, an accent bar on the left in the color of the current mode (that of the status bar), the title in bold in that color, a discreet rule, each key in a pill (`ui.selection` background), the submenus in the accent color with `›`, the notes ("tree-sitter", "+2" lines of a register) in italics, in the color of the text, in their column. Always a single column, never more: cut at the bottom on a screen too short (without a "+N more" line), its descriptions shortened ("…") on a screen too narrow.

Pickers (files, buffers, symbols, diagnostics, references…), of the same family: accent bar of the mode, title in bold and a `shown/total` counter on the right, the query after a `›`, a rule, then the items. In a path, the file name is in bold and the folder in the normal color. The letters of the query are in the accent color, in bold, not underlined (the tightest window, the one the score keeps). The item chosen has a discreet background, readable with every theme (`ui.cursorline`, otherwise `ui.selection`), and a `▸`. A path too long is cut on the left (`…`), to keep the file name. With no result: "no match".

## 7. Keymap

- Tree of keys: node = command | subtree (minor mode).
- Defined per mode; overridden by the user config, then by scripts.
- Numeric count (`3w`) passed to the command.
- Registers: `"x` selects the register; special registers [PROPOSED]: `"` default, `/` search, `_` black hole, `+` system clipboard, `#` selection index.
- The system clipboard: `+` and `*` (§7.3). The paste of the terminal (Ctrl+Shift+V, bracketed paste) comes as one piece: typed in the prompt or the picker (on one line), inserted at each cursor in insert mode, put before each selection (as `P`) in normal and select mode.
- Mapping to: a command name, a list of commands, a text `:` command, or a script function.

### 7.1 Deviations from the Helix keymap (D8)

| # | Subject | Status | Decision |
|---|-------|--------|----------|
| K1 | `d`/`c` overwrite the default register | [DECIDED] | Helix behavior kept (`d`/`c` write into `"`). **`"` opens a menu** of the registers and of their history (see §7.2). |
| K2 | Combinations with Alt | [DECIDED] | **No default key uses Alt.** Each command Helix puts on `A-…` gets another key; a minor mode under `Space` considered, to be adjusted with use. |
| K3 | Extend the line selection upward | [DECIDED] | A default key added (`extend_line_above`), key to set in §8. |
| K4 | Selection kept after moves, `a`, `w` | [DECIDED] | Helix behavior kept for now; to be reassessed with use. |
| K5 | Scope of `.` | [DECIDED] | `.` repeats the last complete "selection/move + action" sequence (and the last insert, as Helix). |
| K6 | Search/replace | [DECIDED] | `:substitute` added (file or selections) and a replace in several files from the global search picker. |
| K7 | Text objects `mi`/`ma` | [DECIDED] | Kept as they are (`miw` then action). Repeating goes through `.` (K5). |
| K8 | `ge`, `%`, `Q`/`q`… | [DECIDED] | Helix behavior kept. |
| K9 | Select mode (`v`) | [DECIDED] | Kept. Visible mode: `SEL` in the status bar + a distinct cursor shape [PROPOSED: bar]. Automatic return to normal mode after an action (`d`, `c`, `y`…). |

### 7.1.1 Multiple selections without Alt (K2)

| Command (Helix) | Helix | tine |
|---|---|---|
| `copy_selection_on_prev_line`: copies each selection to the line above | `A-C` | `Space v` |
| `split_selection_on_newline`: splits the selections at the ends of lines | `A-s` | `Space l` |
| `remove_selections`: removes the selections that contain the regex (the opposite of `K`) | `A-K` | `Space K` |
| `merge_selections`: a single selection, from the start of the first to the end of the last | `A--` | `Space -` |
| `merge_consecutive_selections`: merges the selections that touch or overlap | `A-_` | `Space _` |
| `join_selections_space`: joins the lines, then selects the spaces put between them | `A-J` | `Space J` |
| `shell_pipe_to`: gives each selection to a shell command, its output ignored | `A-\|` | `Space \|` |
| `shell_append_output`: puts the output of a shell command after each selection | `A-!` | `Space !` |

### 7.2 Menu of the registers (K1)

- `"` opens a **menu** listing the non-empty registers and, for each, its **history** (most
  recent entries first, preview cut to one line, number of selections if the entry holds
  several).
- Direct choice by the key of the register (`"a`, `"+`…: Helix behavior unchanged, the menu is a
  visual help); choice of an older entry by navigation (`j`/`k`, `Enter`) or fuzzy filter by
  typing.
- The entry chosen becomes the register of the **next** action (`p`, `P`, `R`…).
- History per register: [PROPOSED: 10 entries], configurable. The black hole register `_` has no
  history; nor do the read-only registers (`%` file name, `#` index…).
- An entry keeps all the values of a copy with multiple selections, so that pasting gives back
  one value per selection, as in Helix.

### 7.3 Clipboard of the system

- `+` is the clipboard of the system, `*` its primary selection (the middle click; the
  clipboard where there is none). `space y`, `space p`, `space P`, `space R` go through `+`. By default
  (`[editor] yank-to-clipboard = true`, as `clipboard=unnamedplus` in Vim) `y`, `d`, `c` also copy
  to the clipboard, and `p` takes what the clipboard holds when another program copied since;
  `yank-to-clipboard = false` keeps `"` inside tine, as in Helix.
- How, by `[editor] clipboard-provider`:
  - `auto` (default): in a terminal, a copy goes to the terminal (OSC 52: also through ssh and
    tmux with `set-clipboard on`) and to the first tool found (`wl-copy` under Wayland, `xclip`
    then `xsel` under X11, `pbcopy`); in the window, the clipboard of the window for `+`, the
    tool for `*`. A paste asks the window or the tool.
  - `termcode`: OSC 52 only (a remote machine); the terminals do not let a program read their
    clipboard, so a paste gives the last copy of tine (to paste a text of another program: the
    paste of the terminal, `Ctrl+Shift+V`).
  - `wayland`, `x-clip`, `x-sel`, `pasteboard`, `tmux`: that tool only.
  - `[editor.clipboard-provider.custom]` with `copy`, `paste`, `primary-copy`, `primary-paste`,
    each `{ command = "...", args = [...] }`: `copy` receives the text, `paste` prints it.
  - `none`: `+` and `*` stay inside tine.
- A copy runs its tool on a thread (a newer copy ends an older one); a paste waits for its tool
  two seconds at most, then takes the last copy of tine. A paste that gives back the last copy
  of tine keeps its values, one per selection.

## 8. Catalog of MVP commands

*(To be detailed command by command — next working section.)*

- **Moves**: char, word/WORD (start/end), line, start/end of line, first non‑blank, start/end of file, `f/t/F/T`, go to line, column (`g |`), paragraph (`] p`, `[ p`), last change (`g .`), last accessed and last modified buffer (`g a`, `g m`), file under the cursor (`g f`, with `:line:column`).
- **Selection**: line (`x`), all (`%`), split on regex (`S`), select regex inside the selection (`s`), keep/remove by regex, flip anchor/head, collapse, copy the selection to the next line (`C`), remove primary, rotate primary.
- **Text objects** (`mi`/`ma`): word, paragraph, pairs `()[]{}<>""''`, nearest pair (`m`), jj/git change (`g`, §11.4), any other ASCII character as a pair (`mi*`, `ma|`), and through tree-sitter: function, class, argument, comment, test, entry, XML element. While `mi`/`ma` waits for its character, a "Match inside" / "Match around" box lists the objects, with the labels of Helix (as the box of the registers during `"`).
- **Editing**: `d c y p P r R`, indent/dedent, join, toggle case, insert before/after/at start/at end of line, open line, surround (`m s`, `m r`, `m d`: the pairs `() [] {} <>` and quotes, `m` the closest, any other ASCII character for itself; `tine.view.Surround`), empty lines below or above (`] space`, `[ space`).
- **Alignment**: `&` aligns the selections in columns (the n-th selection of each line at the column of the widest, by spaces put before it), `_` leaves the blanks out of their ends.
- **Shell** (`tine.view.Shell`): `|` replaces each selection by the output of a command it is given, `space |` only gives it, `!` and `space !` put the output of a command before or after each selection, `$` keeps the selections for which the command succeeds; `:pipe`, `:pipe-to`, `:insert-output`, `:append-output`, `:sh`. `/bin/sh -c` in the working folder, the editor waiting (30 s at most, then the command is stopped). A selection reaches the command through a temporary file, not a pipe: a command that stops reading cannot break a pipe of tine (SIGPIPE would end it). A failure (exit code other than 0) changes nothing; the output next to a text that does not end with a line end loses its last line end.
- **Search**: `/ ? n N *`, regex.
- **Files/buffers**: `:open :write :quit :buffer-next :buffer-close :reload`, file picker, buffer picker.
- **Command line completion** (`tine.view.PromptCompletion`, as Helix): above the `:` line, from the column of the word before the cursor, a menu (10 rows in the terminal, 12 in the window, the count when more) of what can take its place: the name of a command (`TypedCommands.NAMES`, then the commands of the plugins); its first argument: files and folders (a final `/`, in the color of functions, the accent in the window) for `:open :o :edit :e :write :w :wq :x :write-quit :vsplit :vs :hsplit :sp :diff` (and `all`), folders for `:cd`, themes for `:theme`; the option of `:set` then its values. Paths from the working folder, `~/` the home folder; hidden names only when the name typed starts with `.`. The item equal to the word first, then those that start with it in their order (folders, then files, each by name), then the other matches of `FuzzyMatcher` by score. Its keys are those of the completion in the text (§10): `tab` chooses the next item (around), `S-tab` the previous one, without changing the line; once an item is chosen, `↓` `C-n` and `↑` `C-p` move too (before, they are the history), `ret` puts it in place of the word (the menu then follows the line, nothing chosen: a folder, its files) and `C-e` closes the menu; `ret` with nothing chosen runs the line. No menu on an empty line (`tab` lists all the commands), while `↑` `↓` show the history, or during `C-r`.
- **Windows**: horizontal/vertical split, navigation, close.
- **Syntax**: grow/shrink the selection to the parent/child node, next/previous sibling node.
- **LSP**: see §10.

## 9. Tree-sitter

- Grammars loaded dynamically from `runtime/grammars/` (shared libraries). [OPEN] building/fetching the grammars (a built-in command such as `--grammar fetch/build`?).
- **Loading in the background** (§14.2 rules 1 and 2): the grammar and its queries load on a thread of their own. A file above 16 KiB is first parsed around what its first frame shows (`Syntax.first`: the window of the big files, 4 KiB on each side, around the cursor when the view has not followed it yet), which colors it in a few milliseconds (CodePainter.tenor, 82 KiB: about 7 ms with the grammar, against 40 ms for its whole tree); the whole tree follows in slices and takes over once it has its own colors (the same ones). A file just shown is not painted without colors: the terminal parses that window before painting it (`Editor.awaitColors`, 50 ms at most); a window (`--gui`, §11.15) keeps the previous frame (without blocking: parsing goes on in slices) until its colors arrive, 150 ms at most; at start, its grammar loads while the window opens. The compiled queries are kept in memory for the session.
- Queries per language in `runtime/queries/<lang>/`: `highlights.scm`, `injections.scm`, `locals.scm`, `textobjects.scm`, `indents.scm`, `tags.scm`, `folds.scm`, `context.scm`, `rainbows.scm` (§9.2).
- **Incremental** parsing: each ChangeSet is translated into an `InputEdit`; the byte offsets are taken as they are (D7), only the points (line, byte column) are computed through the rope.
- Incremental parsing run in the loop with a timeout (§2.1 rule 6) [PROPOSED: 5 ms]; if it goes over, it is cancelled and started again in the background on a snapshot; meanwhile, the old tree (remapped) is still used for highlighting.
- Language injections (markdown → code blocks, HTML → JS/CSS).
- Highlights mapped to *scopes* (`keyword`, `function.method`…) resolved by the theme, with a hierarchical fallback (`function.method` → `function`).

### 9.1 M4 implementation [DONE]

- **Native layer** (until 2026-12-28; replaced by Tenor, §9.6) `native/syntax.c` (+ `native/syntax.bindings`): `libtree-sitter` and the grammars are loaded with `dlopen`. Without them, the editor works without highlighting. The C keeps its own copy of the text (gap buffer), read by the parser through a callback; each ChangeSet is sent to it with the **exact points** (line, byte column) computed on the rope.
- **Runtime**: tine's own, searched as Helix does (`~/.config/tine/runtime`, `$TINE_RUNTIME`, `TINE_DEFAULT_RUNTIME` of the build, `runtime/` next to the executable or, for `build/tine`, in its parent folder; listed by `tine --health`), with the queries and themes of Helix copied (no installation of Helix is used); `tine --grammar fetch` and `build` get and compile the other grammars as `hx --grammar` does; `.so` grammars and `highlights.scm` with `; inherits:`. The predicates (`eq?`, `not-eq?`, `any-of?`, `match?`) are evaluated in C (POSIX regex).
- **Precedence** as Helix: for the same node, the last pattern wins; inner nodes paint over outer ones.
- **Loop**: the grammar and the query are loaded at the first tick, **after** the first display. The initial copy of the text (in batches of 256 KB) and the parsing are cut into slices of 5 ms (`progress_callback` + deadline, resumed at the next call). Visible documents go first.
- **Measures**: a synthetic file of 837 KB parsed in ~55 slices, longest slice 4–6 ms. A key typed in the middle of a valid Rust file of 175 KB: 2.9 ms for edit + reparse + display.
  - Known limit 1: the last slice of a reparse balances the tree. It is an atomic step of tree-sitter that takes 6–7 ms on a file of 20,000 top-level items.
  - Loading a grammar and compiling its queries are done on a background thread (`Grammar`), which wakes the loop at the end (§9.2).
- Beyond 8 MiB, a document has no LSP server. It has no whole tree either: it is parsed by window (§9.3).
- **Home-made Tenor grammar**:
  - source: `grammar/tenor/grammar.js`; the generated `parser.c` is not versioned (the command below generates it again);
  - `tenorc --build driver -- grammar` generates the parser again with the tree-sitter CLI, then `runtime/grammars/tenor.so`;
  - highlighting query: `runtime/queries/tenor/highlights.scm`;
  - it accepts more than the compiler, on purpose: checking the program is the job of tenor-lsp;
  - 338 of the 339 Tenor files (SDK examples and tine) parse without an error node; the last one is an edge case of a `code { }` block of code generation.
- **Runtime**: tine's is looked for first (`~/.config/tine/runtime`, `$TINE_RUNTIME`, `TINE_DEFAULT_RUNTIME` of the build, `runtime/` next to the executable), then Helix's for the other languages.
- **Order of the colors**: tree-sitter first (~20 ms after opening), then the **semantic tokens** of the server (§10.1) painted over.
- The tokens only **refine**:
  - only what the server knows better than tree-sitter is kept: what a name refers to (type, field, parameter, constant, method);
  - keywords, operators, literals, comments and `variable` without a modifier stay with tree-sitter;
  - the names are those of the Tenor query, so a color only changes if the server knows more;
  - measured on `Editor.tenor`: without trust, no change at all any more; in trusted mode, only the fields used without `this.`, the parameters and the constants change.

### 9.2 Full tree-sitter [DONE]

We do not stop at the minimum of the spec: everything Helix and nvim-treesitter do for the best supported languages is covered.

- **Language table**: `runtime/languages.toml` is the default table of Helix (277 languages, 156 servers, MPL-2.0), plus Tenor. From it we read:
  - `file-types`: extensions and `{ glob = ... }` (`*`, `**`, `?`, `[..]`, `{a,b}`);
  - `shebangs` (the 1st `#!` line of a file without a known extension);
  - `injection-regex`;
  - `comment-token(s)`, `block-comment-tokens`, `language-id`, `indent`.
  - Detection priority: the longest glob, then the file name, then the longest extension, then the shebang.
- **Queries** per **language** (`queries/<language>/`, as Helix: `git-commit` uses the `gitcommit` grammar, `erb` and `ejs` share `embedded-template`). Each accepts `; inherits:`.
  - Kinds read: `highlights`, `injections`, `locals`, `textobjects`, `indents`, `tags`, `folds`, `context`, `rainbows`.
  - The `.so` is loaded only once per grammar.
  - Measure: 247 grammars, 272 languages ready, 780 queries compiled. The 2 refused are Helix queries that Helix does not use (tags of gdscript, folds of latex).
- **Predicates** evaluated in C: `eq?`, `match?`, `any-of?`, `kind-eq?` (Helix), `same-line?`, `one-line?`, and their `not-` forms.
- **Directives and predicates read in Tenor**: `#set!` (pattern properties) and `#is?`/`#is-not? local`.
- **Injections** (layers):
  - one layer per injected language;
  - `@injection.content`, with the language given by `@injection.language`, `#set! injection.language`, `@injection.filename` or `@injection.shebang`;
  - `injection.combined` (one layer for all the ranges), `injection.include-children`, `injection.include-unnamed-children`; otherwise the children of the node are excluded;
  - `injection.self` and `injection.parent`;
  - up to 3 levels (markdown → html → js);
  - the layers are reused from one parse to the next (incremental parse);
  - an injected grammar still loading starts the computation again when it is ready;
  - **window**: beyond 8 KB, the injections are computed around the area shown (± 4 KB), as nvim. Without this, a file made of one comment per line (`comment` injection) went over the slice budget (§2.1).
- **Highlighting**: the root, then each injection over it.
- **Locals**:
  - a resolved reference takes the color of its definition (`@local.definition.variable.parameter` → `variable.parameter`);
  - `#is-not? local` skips a pattern for a local reference;
  - `local.scope-inherits` is respected.
- **Navigation** (no Alt, K2):

  | Keys | Command |
  |---|---|
  | `space o` or `C-up` | expand_selection |
  | `space i` or `C-down` | shrink_selection (with history) |
  | `space n` or `C-right` | select_next_sibling |
  | `space N` or `C-left` | select_prev_sibling |
  | `space A` | select_all_siblings |
  | `space I` | select_all_children |
  | `space B` | move_parent_node_start |
  | `space E` | move_parent_node_end |

  - Outside an injection, the expansion goes on in the parent layer.
  - `mm` uses the tree first: a parenthesis in a string does not count.
- **Textobjects** (`textobjects.scm`):
  - `mi`/`ma` + `f` function, `t` type, `a` parameter, `c` comment, `T` test, `e` entry, `x` XML element (count = level);
  - `]f [f ]t [t ]a [a ]c [c ]T [T ]e [e ]x [x` (captures `.movement` then `.around`, with count);
  - the usual text objects (`w`, `(`, `"`…) stay.
- **Indentation** (`indents.scm`, Helix semantics):
  - `@indent`, `@outdent`, `.always`, scope `tail`/`all`, `@align` + `@anchor`, `@extend`, `@extend.prevent-once` (Python);
  - `editor.indent-heuristic`: `hybrid` by default (the tree gives the difference with the line above, an indentation made by hand is kept), `tree-sitter` or `simple`;
  - used on Enter in insert mode (each cursor), `o`, `O`;
  - a `}`, `]` or `)` typed at the start of a line reindents the line;
  - `:reindent` reindents the selected lines;
  - without a query: the indentation of the line is copied.
- **Comments**:
  - `C-c` / `space c`: lines; the block if the language only has blocks;
  - `space C`: block;
  - the language is the one **of the cursor**, so injections included (a rust block in markdown takes `//`);
  - empty lines ignored, inserted at the smallest indentation, uncomments if all the lines are commented.
- **Without a server**:
  - `gd` goes to the definition of a local;
  - `space h` selects its uses;
  - `space s` lists the symbols of `tags.scm`.
- **Folds** (vim): `z c` close, `z o` open, `z a` toggle, `z R` open all, `z M` close all.
  - Ranges: `folds.scm`, otherwise the functions, classes, tests and comments of `textobjects.scm`, otherwise the indentation.
  - A folded line shows `⋯ N lines`; `j`/`k` skip it.
  - A search or a jump into a fold opens it; folds follow the edits.
- **Sticky context** (`[editor.sticky-context] enable, max-lines`, off by default):
  - the first lines of the functions and blocks that start above the view (`context.scm`, otherwise functions and classes);
  - never over the cursor.
- **Rainbow brackets** (`editor.rainbow-brackets`, off by default):
  - depth given by the tree (in C), in all the layers;
  - those of strings and comments are ignored;
  - colors `rainbow.0`–`rainbow.5` of the theme, otherwise those of `keyword`, `function`, `type`, `string`, `constant` and `variable.parameter`.
- **Matching brackets** (`editor.match-brackets`: `cursor` by default, `surrounding`, or `none`; also `:set match-brackets`):
  - `cursor` highlights the matching bracket when the cursor is on one (or immediately after one in insert mode);
  - `surrounding` also highlights the closest enclosing pair (`()`, `[]`, `{}`) around the cursor;
  - uses the syntax tree when available, otherwise a bounded text scan, styled with `ui.cursor.match`.
- **Debugging**: `:tree-sitter-subtree` (`:ts-subtree`), `:tree-sitter-scopes`, `:tree-sitter-highlight-name`, `:tree-sitter-layers`, `:tree-sitter-log` (state of the grammars and refused queries).
- **Tenor queries**: `highlights`, `injections` (comments), `locals`, `textobjects`, `indents` (including `switch`), `tags`, `folds`.

### 9.3 Big files: parsing by window [DONE]

This is the principle of progressive loading applied to highlighting: the visible part first. Beyond 1 MiB (`Syntax.WINDOW_FROM`), and while a big file is being read, the highlighting comes from a **window** of the text around what is shown.

Why from 1 MiB: reparsing a whole tree after a key costs in proportion to the number of top-level nodes (§9.1, known limit 1). On 2 MB of Rust parsed whole, a key took up to 60 ms and a slice 20 ms. By window, on the same file: 0.9 ms and 2.6 ms.

**Whole tree on the side, from 1 to 8 MiB** (`Syntax.whole`):
- the commands that may look at the whole file use a whole tree kept next to the window: folds (`z M`), `tags.scm` symbols, `]f`/`[f`…, `mm`, local `gd`, node selections, `:reindent`, `:tree-sitter-*`;
- its first parse runs in the background, after a pause of one second in typing: an edit stops a parse in progress, and tree-sitter takes several milliseconds to free what it had done (7 ms for 7 MB, at each key);
- it then receives each edit (`ts_tree_edit`, almost free), but it is brought up to date only when a command asks for it (35 ms for 2 MB after 50 keys), never while typing;
- if its parse is not done within 1.5 s, the command uses the window and says so;
- indentation, comments and reindenting while typing use the window, to stay fast.

Beyond 8 MiB, there is no whole tree (memory): the commands see the window.

- **Memory**: the native copy holds only the bytes of the window (`Doc.base` in C), and the tree covers only it. A copy and a tree of the whole file would go over the limit of 1.5 × the size of the file (§14.1).
- **Positions**: the root parses the window as an included range (`included_ranges`), from its start to "the end of the text", that is the end of the copy. All the positions stay those of the whole file: highlighting, injections, locals and commands work without conversion. An edit in the window does not change the range, and reparsing stays incremental.
- **Shape**: 64 KiB on each side of what is shown (128 KiB in all). The window starts at the start of a line in column 0, a declaration most of the time, so that the parse starts from a sane state. It ends at the end of a line.
- **Following the view**:
  - when the display comes within 32 KiB of an edge, the next window is parsed on the side, on a second native document;
  - the old one keeps painting until the new one is ready, so no flicker;
  - after a jump far from the window, a small window (± 16 KiB) is parsed first, colored in ~15 ms, then the big one replaces it;
  - the window shown keeps priority for its own reparses (typing); the next one takes the rest of the slice.
- **Edits**: an edit before the window shifts it, an edit after it costs nothing. An edit across an edge (global replace, deleting a big block) makes the tree wrong: the window is no longer painted and a new one is parsed.
- **Limits**: beyond 8 MiB, the commands of the tree (folds, `tags.scm` symbols, objects) see only the window. The sticky context and the rainbow brackets always come from the window. The maximum size is 3.75 GiB, because the positions of tree-sitter are 32-bit.
- **Queries on a whole file**: they are run in chunks of 256 KiB, deduplicated, instead of being cut at 65,536 results (`z M` folded only 10,923 of the 16,000 functions). The folds are kept sorted, with a binary search: `z M` on 25,000 functions took 2.6 s just to add them one by one.
- **Grammars**: a grammar is ready as soon as `highlights.scm` is compiled. The other queries (injections, locals, textobjects, indents…: ~55 ms for Rust) are compiled just after on the same thread (`Grammar.isComplete`). The injections are then computed again, and the commands wait until they are ready.
- **Test**: `WindowTest` compares byte by byte the colors of a parse by window and of a whole parse, at the start, far into the file, after 40 edits (in the window, before it, across its start), then back at the start.

### 9.4 Compact tree and query engine in Tenor [DONE: step 1]

**The problem.** A tree-sitter tree costs about 100 bytes per node. On real files, that makes 8 to 27 MB of tree per MB of text, and 57 on the test Rust file. The whole tree of a 7 MB file (§9.3) therefore weighs about 390 MB. nvim keeps the same tree (401 MB on that file).

**The plan, in five steps** (each one is useful on its own):
1. a compact tree and a query engine in Tenor;
2. a prototype parser in Tenor: this is the decision point;
3. error recovery and incremental parsing;
4. resume points;
5. replacing tree-sitter.

Only step 1 is done.

**Compact tree** (`CompactTree`):
- the visible nodes are stored in preorder in arrays: start, end, number of descendants, parent, symbol, field and flags, that is **21 bytes per node**;
- a table of line starts is shared by all the layers of a text;
- it is copied from the tree-sitter tree by `tsx_export_*` (a `TSTreeCursor` in C), in slices: 3.8 M nodes take 600 ms, cut into pieces of 5 ms;
- it provides navigation (children, siblings, parent, `descendantFor` with the rule of `ts_node_descendant_for_byte_range`), the paths and children in the format of `Native.path`/`Native.children`, and the S-expression.

**Query engine** (`TreeQuery`, compiled on demand by `Query.compact()`):
- it reads the `.scm` files of Helix and returns the same records as `tsx_matches` (`Native.MATCH`);
- it reproduces the semantics of tree-sitter:
  - siblings skipped between two children of a pattern;
  - `.` anchors;
  - `_` and `(_)`;
  - `MISSING`;
  - fields, including inside an alternation;
  - negated fields `!field`;
  - repetitions limited to siblings that directly follow each other;
  - captures on an alternation;
  - supertypes;
  - a pattern without a single root does not start inside an ERROR node;
  - deduplication;
  - predicates of the C code;
- it sorts the rules by root symbol (a table of 65,536 slots), and tries a sequence of siblings only at the possible start of that sequence.

**Use**: the whole tree next to the window (§9.3) becomes compact once it is parsed and the text has not changed for 10 s (`COMPACT_IDLE`):
- each layer (root and injections) is copied, and its tree-sitter tree is freed by a C thread (135 ms for 3.8 M nodes), which then gives the memory back to the system (`malloc_trim`);
- the commands (`matches`, `path`, `children`, `parent`, `sexp`, `layerAt`) and the computation of injections then go through the compact tree and `TreeQuery`, with no cap on results;
- the next edit drops the compact trees: the whole tree is parsed again, whole, in the background after a pause of one second, then it becomes compact again after 10 s without an edit;
- a layer with a query refused by `TreeQuery` keeps its tree-sitter tree;
- `Syntax.compactWhole = false` turns the mechanism off (`BENCH_COMPACT=0` in the bench).

**Measures** (`OPT=1`, without LSP):

| File | tree-sitter tree | After compaction | `z M` | `]f` |
|---|---:|---:|---:|---:|
| 2 MB | 145 MB | 54 MB | 466 → 326 ms | 19 → 2 ms |
| 7 MB | 441 MB | 128 MB | 3,081 → 1,112 ms | 73 → 3 ms |

- The longest slice during compaction lasts 7.8 ms.
- The peak is not reduced (516 MB for 7 MB): the tree-sitter tree still exists during parsing, and the compact tree is built while it still exists. Reducing the peak needs steps 2 to 5.
- Cost per query on 7 MB, tree-sitter then compact:
  - highlights 1.6 s → 5.7 s;
  - indents 1.1 s → 2.7 s;
  - injections 0.8 s → 0.2 s;
  - locals 0.9 s → 0.7 s;
  - textobjects 1.0 s → 0.9 s.
- The highlights never come from the whole tree, but always from the window and tree-sitter.

**Differential check** (`tenorc --build driver -- querycheck`, then `build/querycheck FILES…`): each query of the language is run with both engines, and the multisets of matches are compared; paths, children and S-expressions are also compared at 2,000 positions.
- On 99 real files in 30 languages (including vmlinux.h, the 4 MB `parser.c` of the Tenor grammar, a 15 MB JSON file and a minified JS file), **487 queries out of 503 are identical**.
- The only query that differs is a Go query: tree-sitter loses injections there because of its cap of 256 matches in progress (`match_limit`). The difference goes away when that cap is lifted.
- The 15 other differences are node comparisons, and come from **hidden** nodes, which the public API of tree-sitter does not show:
  1. for an **empty** range placed exactly on a zero-width external token (descendant operator in CSS, words in Bash), tree-sitter stops at the parent;
  2. in `(UNEXPECTED 'x')`, `x` is the character tree-sitter had in lookahead, which cannot be known; this only affects the `:tree-sitter-subtree` window.
- `TreeQueryTest` repeats the comparison on six small difficult files and two files of the project. It also checks, on 1.25 MB, the compaction, the same paths and objects, then the drop on edit.

**Bugs found on the way**:
- in `posix_regex` (C), `\d`, `\w` and `\s` were not translated inside brackets: `[A-Z\d_]` broke the highlighting of C constants;
- `(?i)` and `(?:…)` were not understood, which affected CMake.

**Known limit**: tree-sitter itself corrupts the heap ("corrupted size vs. prev_size") when parsing `/usr/share/wireguard-tools/examples/external-tests/haskell/src/Main.hs` with the Haskell grammar of Helix. The crash reproduces in pure C, without the code of tine, with `ts_parser_parse_string` at `-O2`. It does not happen under ASan. The editor can therefore crash on that file, with or without the compact tree.

### 9.5 Tree-sitter runtime in Tenor [DONE: default parser since 2026-12-25, the only one since 2026-12-28 (§9.6); performance to improve]

The tree-sitter runtime (0.27.1) is rewritten in Tenor in the `tine.syntax.ts` package, so that the syntax tree takes less memory than the one of C. The lexer of the grammars (`lex_fn`, `keyword_lex_fn`) and their external scanners are the C of the grammars: `TsLexer` calls them through their function pointers (see §9.6).

**What is ported** (parser.c, stack.c, subtree.c, reusable_node.h, lexer.c on the bridge side):
- the full GLR: versions, merging, `condense`, selection, balancing of repetitions;
- error recovery: `recover`, missing tokens, `skip_token`, costs;
- incremental parsing: `ts_subtree_edit` (`Subtrees.edit`) and the reuse of the nodes of the old tree (`TsParser.parse(text, old)`);
- a log in the format of `ts_parser_set_logger` (`TsParser.log`), comparable line by line with the one of C.

Since then, included ranges, parsing in slices, reading the document directly and injections have been ported (below). Only `get_changed_ranges` is not: the editor does not use it.

**Storage** (`Subtrees`): an int32 identifier per subtree and the same reference counting as C. There are three kinds of subtrees, each in its own columns; the two low bits of the identifier give the kind, the others the index.
- **Leaf** (a token): 18 bytes.
- **Node with a single child** (the hidden rules on one symbol, that is two thirds of the nodes): 13 bytes, that is symbol, flags, state, references, production and child. Its padding, size and lookahead are those of its child, and its counters are read on the child. `ts_subtree_edit` always applies to the only child the same edit as to the parent, so nothing diverges.
- **Other node**: 47 bytes, plus 4 bytes per child in the `kids` pool.

Each field has the narrowest column that holds its usual values. The rare larger values go into a side table, flagged by a sentinel: large paddings or sizes, lookahead of at least 255 bytes, more than 254 references, more than 65,534 children.

Also only in side tables:
- the error cost and the dynamic precedence, almost always zero;
- the state of an external token;
- the character of an error leaf.

The columns are reserved before parsing, from the size of the text and the ratios learned at the previous parse, then adjusted at the end. Growing them by copying left about 33 MB of freed memory that the allocator keeps.

**Measures** (Rust, full parse, LLVM backend `--opt-level=2`, RSS before and after parsing):

| File | C: time, RSS | Tenor: time | Tenor with PGO | Tenor: RSS | Tenor columns |
|---|---|---|---|---|---|
| 256 KiB | 75 ms, 13 → 27 MB | 171 ms | 114 ms | 14 → 23 MB | 5 MB |
| 2 MB | 542 ms, 19 → 127 MB | 1.32 s | 0.89 s | 16 → 65 MB | 43 MB |
| 7 MB | 1.9 s, 34 → 411 MB | 4.5 s | 3.0 s | 21 → 190 MB | 152 MB |

On 7 MB, the tree adds 169 MB to the process, against 377 MB in C (−55%). One column per field, without the three kinds, gave 266 MB; the wide columns of the first port, 168 MB for 2 MB.

**Speed.** The first port was 3.7 to 4.3 times slower than C. With SDK 2026.12.48 it was still about 3 times slower; it is now 1.2 to 1.8 times for a full parse, and 1.3 to 2 times for the reparse after 30 random edits (`tscheck` at -O2, best of 3, in ms; a busy machine, ±5%):

| File | C | Tenor, SDK 48 before | Tenor now |
|---|---|---|---|
| Rust 256 KiB | 64 | 187 | 87 |
| Rust 2 MB | 451 | 1,429 | 673 |
| Rust 7 MB | 1,740 | 5,003 | 2,344 |
| C++ `qopenglext.h` (1.1 MB) | 224 | 629 | 297 |
| Python `pefile.py` (300 KiB) | 27 | 88 | 44 |
| YAML (400 KiB) | 98 | 294 | 141 |
| JSON 2.2 MB | 232 | 887 | 418 |
| Markdown (`SPEC.md`, 140 KiB) | 48 | 140 | 76 |
| Rust 256 KiB, 30 edits | 112 | 318 | 162 |
| Markdown, 30 edits | 42 | 181 | 85 |
| C++ `qopenglext.h`, 30 edits (error recovery) | 173 | 563 | 257 |

In instructions (callgrind, Rust 256 KiB): 1,545 M per parse before, 1,017 M now, against 478 M for C. The lexer of the grammar costs the same in both; the rest is the price of each access in Tenor: about 9 instructions for an element of an array held in a field, about 30 for writing a reference (its counts), 29 for entering a `@NativeCallback` (against 4 for `eof` in C), a stack check and an `istate` check for each `NativeMemory` operation. What brought the last gains, beyond the list below:
- **Each column written once**: `newLeaf`, `newNode` of `Subtrees` and of the stack take a slot without clearing it, then write each column one time; the free lists only link the slots.
- **Hot helpers written out**: the fast paths of `TsLexer.advance`, `gotoPosition` (one range, inside it), `start` (an ASCII lookahead), `retain` and `release`, and the lengths at the end of `summarizeChildren`: these small methods stayed calls.
- **Fewer side structures**: the spare lists and slices of `pop` are arrays with a count, `Slices` replaces `ArrayList<Slice>` (50 to 90 instructions an operation), the summaries of the versions are kept only once recorded, and a pool slot is not written again when it already holds the same object.
- **The lexer block**: the fields read together are next to each other and read as one 64-bit word; `FAST_END` (end of the range and of the chunk) makes the test of `advance` one comparison.
- **The state of the external scanner** is loaded again only when the last external token changes.
- One `pushFacts` gives the stack node its cost, count, precedence and position in one walk.
- **Error recovery** (`qopenglext.h` parsed as C, 30 edits: 2 times C, now 1.5; 10.0 G instructions, now 7.7 G):
  - the hash table of the small states (`TsLanguage.lookup`) used a plain multiplication on keys that are consecutive for one state, filled to 3/4: the absent keys, nearly all those that `handleError` asks for, probed ~60 slots. Murmur3's finalizer and a table half full bring a lookup back to ~2 probes (lookup: 1.7 G → 0.09 G);
  - the candidates of `handleError` for a missing token (the terminals that lead to another state) and the reductions of `doAllPotentialReductions` without a lookahead (gathered, then sorted) depend on the state only: they are computed once per state and kept;
  - the summary of a version (`recordSummary`) is a set of columns filled by its own walk, without iterator objects, `SummaryEntry` and `Len`; the summaries of the versions are an array column instead of an `ArrayList`;
  - `versionStatus` fills reused `Status` objects; the reductions are read in place, not copied;
  - the side tables of `Subtrees` with integer values (costs, precedences, large counts) are an `IntMap` (open addressing, ints) instead of `HashMap<uint64, int32>`: ~185 instructions a remove before;
  - the tables of a grammar are read from native memory in one bulk copy (`getUInt16Native` per entry: 50 ms for the C grammar at each load).

An access to a Tenor array costs about 2.5 times a C access (compressed references, null check, bounds, exception check after each call). The gain therefore comes from fewer accesses and fewer objects:
- **GLR stack in columns**: the stack nodes are integers in columns (`nState`, `nPos*`, `nRefs`…). Their first link is inline, links 2 to 8 are in blocks of 7. The versions (heads) are in columns too.
- **Linear path of `popCount`**: when the stack does not fork, the reduction reads the subtrees directly, without `iterate`. The lists and slices of `pop` are recycled.
- **Lexer**: `TsLexer.lexFast` receives the state as arguments and returns most tokens in a single `uint64` (symbol, flags, padding, size, lookahead); the exchange buffer only serves external tokens, errors and large lengths.
- **`summarizeChildren`** reads each child once, by kind (leaf, unary, n-ary), instead of calling a dozen accessors. `pushFacts` gives the stack node cost, count and precedence in one call. The reference counters are specialized by kind.
- **Intrusive free lists**: they are chained inside the columns, instead of `IntList`.
- **`condenseStack`**: when there is only one active version (almost always), the computation is done without the `Status` objects.

**The floor of array accesses** (`dev/arraybench`, `./run.sh`): in Tenor, reading an array stored in a field of an object costs 2.1 to 2.4 times C. At each access, Tenor reloads the compressed reference, checks it, decompresses it and reloads the length. In a local, the same array is read as fast as in C.
- A `final` field is read without the opaque call `tn_ir_peek`: 524 → 292 ps per access, against 229 with a local and 250 in C. The tables of `TsLanguage` are therefore `final`, with no measurable gain on parsing.
- The columns of `Subtrees` and of the stack grow, so they cannot be `final`. I tried them in holder objects with `final` fields, replaced at each growth: it is slower (1.38 s on Rust 2 MB, 1.69 s when copying the holders into locals, against 1.24 s). An access then costs two loads, and the accessors that switch on the three kinds load the three holders.
- A report for the author of Tenor draws the measures, the assembly and the possible fixes from it (hoisting these loads out of loops, treating `final` fields as invariant).

`tenorc --build driver -- pgo` builds an instrumented `tscheck`, runs it on files of the repository (`PGO_FILES`: Rust, C, JSON, Markdown, Tenor, shell) and writes `build/tenor.profdata`. `tenorc --build --opt-level=2 driver -- app|tscheck --pgo` uses it (`PlanBuilder.profileUse`). A profile learned on other files (`.h`, Python, YAML) does no better: the gain comes from the code of the parser, not from the grammar. `-O3` and `--gc=refcount` bring nothing usable.

What is left (callgrind on an unstripped -O2 build: the Tenor profiler hides the quiet loops and inlines less):
- `summarizeChildren` (about 12%, 3 times C: some sixty column accesses for two children), the most of the reparse of Markdown, where `compress` summarizes three nodes for each rotation;
- the push and the pop of the stack and the counters of the subtrees, spread without a dominant hot spot;
- in error recovery, what is left is the ordinary cost of the reductions and of the versions (`reduce`, `renumberVersion`, the pops of `recoverToState`), as in the rest of the parse.

**Check** (`tenorc --build driver -- tscheck`, with `LD_LIBRARY_PATH` pointing to a libtree-sitter 0.27.1): each file is parsed by C and by Tenor, and the visible nodes are compared (bounds, public symbol, field, depth, flags).
- `--edits=N` then applies N random edits. Each edit goes through `ts_tree_edit` and an incremental reparse in C, and through `Subtrees.edit` and `TsParser.parse(text, old)` in Tenor; the trees must stay identical and nothing must stay allocated.
- `--log=FILE` writes the Tenor log.
- `--only=c|tenor` measures time and memory.
- On 93 real files in 30 languages, including files with errors (Prolog applied to Perl, Java with Bison templates), **the 93 trees are identical**, on the full parse as after 100 edits each. No subtree stays allocated.

**Bug found**: `recoverToState` read the slices of `popCount` after a `popError` had reused them. C only reads again slices already handled. The parser then diverged on some files with errors, leaked subtrees and could loop forever.

**M5: replacing the C runtime in `Syntax`.** Done:
1. **Reading the text of the document**: `TsParser.useDoc(doc)`, with `tsp_set_doc` which reads the gap buffer of `syntax.c` (`tsx_doc_chunk`) without copy.
2. **Parsing in slices**: `start(length, old)`, `step(deadline)` (checked between two tokens), `result()`, `cancel()`. `parse(text, old)` chains them.
3. **Included ranges** (`setRanges`), as tree-sitter:
   - the ranges of the tree are kept, and `editRanges` shifts them at each edit (`ts_range_edit`);
   - an incremental parse computes the ranges that changed (`ts_range_array_get_changed_ranges`), moves along the list during parsing, and does not reuse a node that overlaps one of them.
   - Deliberate difference: tree-sitter forgets these differences when a parse resumes after a slice; the port keeps them.
4. **Compact tree from a Tenor tree**: `CompactTree.ofTenor(trees, root, lineStarts)` fills the arrays in a single walk over the subtrees, as the tree-sitter cursor does (aliases, fields across hidden nodes). The size of each node comes from `visibleDescendantCount`. There is only one tree for queries: `CompactTree`. A view placed directly on `Subtrees` was tried, then dropped. It was more complicated, and 2 to 8 times slower for queries, because the walk over the children of the root is done again for each window.

Check:
- `tscheck --doc --slice=300 --edits=60` (reading the native document, slices of 300 µs): 93 files out of 93 identical;
- the same with `--ranges` (1 to 4 ranges drawn at random, again before each reparse): 93 out of 93;
- `querycheck --tenor` (compact tree from the Tenor parser, tree-sitter queries in C as the reference) gives exactly the same verdicts as with the tree from C, on the 469 queries of the corpus (447 identical; the 22 differences come from the query engine, §9.4).

To do:
- **Export**: `ofTenor` takes 29 ms for 141,000 nodes, and 230 ms for 1.08 M nodes. That is the cost of the C export (28 ms), against 209 ms for the former `records` + `ofRecords`. `querycheck --tenor` gives the same 447/469 verdicts as the tree-sitter tree in C, on the corpus of 96 files. The 22 differences are limits of `TreeQuery`, the same with both trees. `TsExport.records` now only serves `tscheck`, to compare with C.
- **Tenor layer in `Syntax`** [DONE, by default; `TINE_C_PARSER=1` goes back to libtree-sitter, to compare]:
  - per layer, a `TsParser` reads the native document (`useDoc`) with the ranges of the layer. Edits go through `Subtrees.edit` and `editRanges`. Parsing is done in slices the size of the budget;
  - the final balancing (`balance_subtree`) is also done in slices in `step`;
  - the compact tree is rebuilt in slices after each parse (`CompactTree.TenorBuilder`). Until the end, queries read the previous tree;
  - highlighting (`captures`) and rainbow brackets (`CompactTree.bracketDepths`) are read on the compact tree. The rest already went through it;
  - a grammar with a query not taken by `TreeQuery` would keep libtree-sitter: there are none left. The 5 refused queries (qml, prql, markdoc, cylc) used `_?` written together (taken for a name, because of the `?` of predicates) and a field in front of a top-level pattern (`alias: (identifier)`). The 271 languages compile all their queries, with the same results as tree-sitter on files of these 4 languages;
  - the windows of big files (more than 1 MiB) also go through Tenor: the root receives the range of the window, and the compact tree has only the lines of the window (`CompactTree.firstRow`), so as not to read the line table of the whole file again at each edit;
  - tests (optimized): 568/568 without the option. With the option, 557/558: the 4 `syntax.compact` tests are skipped, because they test the deferred copy of C trees. The failure ("medium: one line per function shown") comes from the 1.5 s budget of the commands on the whole medium file of `LoadTest` (1.4 MiB): the whole tree is not ready in time (about 2 s in shared mode, see below, against 0.55 s for C), and `z M` falls back to folds by indentation.
- **Copy**: `TenorBuilder` receives the previous compact tree. Each node there keeps the identifier of its subtree (`sub` column, 4 bytes per node). A visible subtree already present is copied as a block, shifted. Only its new nodes are read again.
  - Why it is safe: the previous tree stays held until the end of parsing, and its subtrees changed in place by the edit are never reused. An edit that interrupts a copy makes it impossible until the next parse.
  - Gain: 97% of the nodes copied for an edit in bench-256k. On 40 random edits (`tscheck --compact`), 258 ms instead of 1073 ms for bench-256k, 18 ms instead of 306 ms for SPEC.md.
  - Check: `tscheck --compact` compares the copied tree with a tree read whole. They are identical on the 93 files of the corpus, with 30 edits, `--doc` and slices of 300 µs.
- **Memory of `Subtrees`**, two fixes:
  - the blocks of children of more than 256 slots also serve smaller requests, the rest being given back; a block freed at the end of the pool shortens it. Before, the root, whose number of children changes at each edit, left a lost block each time;
  - the minimum capacity of the columns goes from 1024 to 32 slots: the editor has a tree per injection, and 37 comments of `os.py` took 3.5 MiB.
- **Memory of libtree-sitter**: with `TINE_TS_MEMORY=1`, a counting allocator (`ts_set_allocator`) gives the live bytes (`Native.tsMemory`). `tscheck` shows the memory on both sides: C 41 MiB, Tenor 21 MiB + 8 MiB of compact trees, on the corpus after one parse.
- **Measures in the editor** (optimized build, 20 inserts in the middle of the file). Per file: time per edit, longest slice of 5 ms, memory of the trees (C: live bytes of libtree-sitter; Tenor: columns of `Subtrees` + compact trees) and growth of the RSS of the process:

| File | C | Tenor |
|---|---|---|
| os.py (38 KiB) | 0.9 ms (1.6); 1.1 MiB; RSS +5 MiB | 2.3 ms (6.1); 0.7 + 0.2 MiB; RSS +7 MiB |
| Syntax.tenor (68 KiB) | 2.7 ms (3.2); 2.3 MiB; RSS +7 MiB | 9.6 ms (6.2); 1.5 + 0.5 MiB; RSS +9 MiB |
| SPEC.md (75 KiB) | 3.8 ms (3.0); 4.9 MiB; RSS +10 MiB | 10 ms (5.4); 5.0 + 0.3 MiB; RSS +13 MiB |
| bench-256k.rs | 7.4 ms (3.1); 13.5 MiB; RSS +21 MiB | 20 ms (6.0); 7.1 + 3.5 MiB; RSS +36 MiB |
| 20,000 functions (837 KiB) | 49 to 56 ms (10 to 15); 36 MiB; RSS +55 MiB | 190 to 225 ms (8 to 10); 28 + 10 MiB; RSS +77 MiB |

  The Tenor trees, compact tree included, take less memory than those of libtree-sitter. The RSS still grows faster, because of the Tenor heap (tables of the grammars, columns kept from one parse to the next).
- **Slices** [DONE]: no long step outside a slice any more. The longest Tenor slice stays close to the 5 ms budget, and goes below the C one on the file of 20,000 functions (C does not cut a compression):
  - `advance` looks at the deadline every 100 actions, as `ts_parser__check_progress`. But when it stops, it keeps everything (lookahead held, state, version, positions) and starts again from there: the tree does not depend on the slices. C, instead, reads the lookahead again in the state left by the reductions already done and starts again from the first version, which can give another tree in error recovery;
  - a compression (`ts_subtree_compress`, 10,000 nodes and 10 to 14 ms for 20,000 functions, at each edit) is done in slices (`Subtrees.compressSome`), and the n/2, n/4… sequence resumes where it was;
  - the columns of `Subtrees` are reserved in the first slices (`reserveSome`, one kind of subtree at a time: tens of new MiB); an injection reserves according to the bytes of its ranges, not according to the whole document;
  - the previous tree is freed in slices after parsing (`releaseLater`, `releaseSome`), and whole before the next parse, whose balancing depends on the counters;
  - the columns are now shortened only if more than half is empty: before, they were shortened after each parse and grew again before the next one;
  - the tables of a grammar (5 ms for Rust, once) go into their own slice;
  - `CompactTree` keeps the children of the widest nodes (`wideKids`, 64 children or more, 8 nodes at most): `childCount` and `descendantFor` walked the 20,000 children of the root at each call, and looking for injections took 17 ms at each edit.
  - Check: `tscheck --compact --doc --edits=30` gives 93/93 with slices of 300 µs then of 50 µs. It also gives 93/93 when forcing a pause at every possible point (temporary trial).
- **Speed of parsing**:
  - `TsLanguage.lookup` looked for the entry of a small state by walking its groups of symbols, as C does. A hash table, built once per grammar, replaces it (filled to 1/2 since 2026-12-29, see above: 690 KiB for Rust, 860 KiB for Python, against 460 and 570 at 3/4; the groups stay for the iteration of error recovery). Reparses go from 1.9 to 1.55-1.7 times C. The initial parse does not change.
  - `pgo` now trains the profile with `--doc --compact --edits=10`: parse, reparses and copy of the compact trees. With `--opt-level=2` and `--pgo`, the initial parse goes to 1.35-1.4 times C and reparses to 1.5 times; the copy gains 25 to 30%.
  - Without a measurable effect, so removed: numbers instead of `Len` in `summarizeChildren`. The allocations there cost nothing visible.
  - What is left is spread out (flat profile: `lex`, `summarizeChildren`, `reduce`, the stack, `lastExternalToken`). These are the same algorithms as in C, where each access costs more.
  - Measures of the editor (time per edit, without then with PGO): bench-256k 7.4 ms in C, 17.5 then 16.5 ms in Tenor; SPEC.md 4.2 ms in C, 9.0 then 7.3 ms; 20,000 functions 45 ms in C, 191 then 166 ms.
  - Careful: `tscheck` and `querycheck` only compare with the 0.27.1 reference when run with the reference library (`LD_LIBRARY_PATH`). With the libtree-sitter of the system, trees differ and `querycheck --tenor` falls to 435/469. With the right library: 447/469 in both modes.
- **Optimized tests**: the tests are built with `--opt-level=2` (38 s): the time limits of the tests are those of the real program. With Tenor (default): 792/796; with `TINE_C_PARSER=1`: 803/806 (the 3 `lsp.tenor` tests wait for a fix of tenor-lsp, §10) (with `VcsTest`).
- **Tests in parallel**: `driver -- test` runs the tests in 4 processes at once (`TestMain` parts): `main` (every group but `gui.partial`, 37 s) and `gui.partial` at each of its scales 1, 1.5 and 2 (83, 273 and 329 s with SDK 2026.12.48), then shows the outputs in order and the sum; about 7 minutes with the build, against some 21 minutes in one process (`driver -- test all`; `driver -- test PART` runs one part). `gui.partial` paints the whole window after each of its 41 steps, which depend on one another: the scale 2 is the floor. `GuiTest` reads the pixels of its shots from the raster (`DataBufferInt`): `getRGB` costs about a microsecond a pixel in tenor-ui, even for a whole rectangle. A scale that starts in its own process takes its reference after a first frame: the first frame draws the glyphs and icons directly, the next ones copy them from the atlases, and at 1.5 and 2 their edges differ by a few units. `TINE_TEST_TIMES=1` prints the time of each group on the error output. `TINE_GUI_TRACE=file` makes `tine --gui` write to the file a line for each event of the mouse, frame of the scroll, tick and paint: the time it took, the time of its event, the layouts a paint built (`GuiTrace`).
- **Shared objects (Tenor runtime)**: an object reachable from a static field or from another thread goes into a shared mode. The objects stored into it afterwards become shared too. In this mode, storing a reference into a field or an array costs about 7 times more (15 ns against 2). Tenor parsing takes 2 times longer there (medium file: 1.55 s instead of 0.75 s), without the profile pointing at a function: the extra cost is in the runtime (22% not attributed). C is not affected.
  - In the editor, the LSP reader thread holds `LspSupport.forward`, which leads to the whole editor. The `waker` of `Main` also goes through a static field of `Grammar`. The whole editor is therefore shared as soon as a language server starts, and probably always in the application. The measures outside the editor (`tscheck`, SyntaxProf) therefore underestimate the real time of Tenor parsing.
  - This is the cause of the last failure: without a language server, the whole tree of the medium file is ready in 1.0 s; with one, in 1.9 to 2.1 s, beyond the 1.5 s delay.
  - **Fixed (2026-12-28)**: the threads reach nothing of the editor any more (`tine.term.Mailbox`, §2.1). Three paths led to it: `LspSupport.forward`, an anonymous class (it kept its `LspSupport`), now the static class `Relay`; the default `waker` of `LspSupport`, an anonymous class made in an instance, so it kept its `LspSupport` too; the `Runnable` that `Editor.setWaker` gives to `Grammar`, made in a method of the editor, so it kept the editor (now `Editor.runnableOf`, static). An anonymous or inner class made in an instance keeps that instance even when it does not use it: whatever is given to a thread or to a static field is made in a static method, or is a static class.
- **Decision (2026-12-25)**: we go on with this level of performance, and it will have to be improved later. The extra cost of the shared mode is reported to the author of Tenor: report "Tenor shared object cost" (private artifact, with a one-file reproduction). Storing a reference into a shared object costs 7 times more there; reading an array, calling a method or creating an object in a local variable costs no more.
- **State of performance (2026-12-25)**: optimized build, best of 3 runs, machine loaded by another program.
  - Full parse, outside the editor (private objects): 2 to 2.5 times C, 1.4 to 1.8 times with PGO.

| File | C | Tenor | Tenor PGO |
|---|---|---|---|
| os.py (41 KiB) | 4 ms | 10 ms | 7 ms |
| SPEC.md (85 KiB) | 31 ms | 78 ms | 57 ms |
| bench-256k.rs | 74 ms | 150 ms | 108 ms |
| medium file (1.4 MiB) | 358 ms | 718 ms | 508 ms |
| bench-2mb.rs | 562 ms | 1,153 ms | 848 ms |

  - Reparse after 30 edits (`tscheck --edits=30`): 1.5 to 3 times C, 1.1 to 2.1 times with PGO (bench-256k: 1,074 ms in C, 1,712 ms in Tenor, 1,272 ms with PGO).
  - In the real editor (shared objects until 2026-12-28, highlighting included), per edit: os.py 1.5 ms in C against 7.3 ms; SPEC.md 5.0 against 20.6 ms; bench-256k 7.5 against 39.3 ms, that is 4 to 5 times C. PGO gains almost nothing there (19.0 ms for SPEC.md). Beyond 1 MiB, only a window is parsed: 1.7 ms in C against 1.9 ms. The whole tree of the medium file takes 0.55 s in C against 2.1 s.
  - Longest slice: 5 to 8 ms in Tenor against 2 to 3 ms in C. The editor stays fluid; only the whole tree of big files (folds, jumps between functions) arrives noticeably later.
  - Memory of the trees: 40 to 55% less in Tenor (os.py 864 KiB against 425 KiB; medium file 65 MiB against 30 MiB; bench-2mb 99 MiB against 52 MiB, plus the compact tree in both cases). But the RSS of the process grows faster in Tenor below 1 MiB (bench-256k +35 MiB against +21, SPEC.md +18 against +11): tables of the grammars and heap kept by the runtime. On the medium file (window), 67 MiB against 81.
- **Shared mode in the real application** (measured in a terminal, under tmux, whole tree of the medium file, language server off): 1.03 to 1.14 s without a wake-up from a thread; 2.14 to 2.16 s with the wake-up of `Main` (through the static field of `Grammar`); 1.90 to 2.05 s with a thread that holds only the `Application`. tenor-tui therefore does not share the editor by itself, but any wake-up of the interface from another thread (`invokeLater`) shares it, since the application contains the editor. The workaround would be an interface timer that reads what the threads have left: refused on 2026-12-25 (rule "CPU at rest 0%", §14.1).
  - **Fixed (2026-12-28), without a timer**: `Main` writes the loop of `Application.run` itself (`start`, `step`, `stop`), and the threads wake it through `tine.term.Mailbox`: an `AtomicBoolean` and the `TerminalBackend`, whose `wake` ends the read of `step`. The loop takes the mail and runs the tick. The mailbox and the terminal are shared; the `Application`, the component and the editor are not. Whole tree of the medium file with the wiring of `Main` (memory terminal, rust-analyzer running): 1.19 to 1.28 s, against 1.94 to 2.10 s with the waker from before. In the tests, with rust-analyzer: 1.26 s against 2.1 s; `z M` 1.48 s (the test "medium: one line per function shown" passes).
  - The cost in shared mode: the accessors of the columns (`Subtrees.flags`, `summarizeChildren`, `TsStack.popCountLinear`, `reduce`) take 1.6 to 3.3 times longer, the lexer (native memory and locals) no longer: a column read through a field of a shared object is a counted load (atomic retain and release). The parse tables shared through `Grammar.tenorLanguage` cost nothing measurable (0.96 s against 0.97 s). The cycle collector of shared objects is not the cause: 2 collections of 58 entries, pauses under 0.1 ms.
  - The GUI (`tine.gui`) still wakes the editor through `invokeLater` (§11.15): its editor stays shared.
- **Fixed by SDK 2026.12.47**: reading an array through a field costs as much as in C (198 ps against 217 ps; 2.1 to 2.4 times before): nothing to move to local variables.
- **The classes of the parser are acyclic** (2026-12-28): no `Span` in a field (`TsText` keeps its `NativeAddress`, `TsLexer` its `NativeBuffer` and `NativeAddress`), `TsParser.Reusable` is a static class. A token is read from the fields of `TsLexer`, no longer from words of an exchange buffer. Same trees (`tscheck` 57/57 with edits, `--doc`, `--compact` and `--ranges`) and same speed (705 to 716 ms against 708 to 739 ms).
- **To improve later**:
  - the RSS of the process in Tenor, for files below 1 MiB (bench-256k +35 MiB against +21 in C, SPEC.md +18 against +11). Measured outside the editor on bench-256k: 4.5 MB at the start, +5.6 MB to load the grammar (library, queries), +2.6 MB for the copy of the tables into `TsLanguage` (0.5 MB for Markdown), +7.6 MB for the first parse (7 MB of columns, kept for the next parse), then stable;
  - the whole tree of the medium file takes 1.26 s, close to the delay of 1.5 s (`TreeCommands.WHOLE_SETTLE`): 0.88 s for the parse alone, the rest in the compact tree and the slices.
- **Open point**: `tscheck --ranges` (included ranges drawn at random) gives 91/93. The 2 differences are on the bounds of the C root: [0, 3591) for a text of 3587 bytes, and a start at 1101 instead of 1100 (opensuse-42.1.xml). They are the same with the code of the port from before the slices.
- **Speed**: the slices of `pop` are still objects (`Slice`, `IntList`).

### 9.6 No C in tine [DONE: 2026-12-28]

**Goal**: whoever builds tine compiles only Tenor. The grammars stay the compiled shared objects of tree-sitter (`.so`), so that a grammar of another editor (Helix, nvim…) can be dropped into tine as it is.

**The grammars**: a grammar is machine code that the program calls through function pointers (`tree_sitter_NAME()`, `lex_fn`, `keyword_lex_fn`, the five functions of the external scanner), giving it a `TSLexer`, a struct of function pointers (`advance`, `mark_end`, `get_column`…) that call the program back. Until SDK 2026.12.44 Tenor could not do it, and a C bridge (`native/tsport.c`) did. Since SDK 2026.12.47 it is Tenor (`tenor.interop`):
- `TsNative` loads a grammar (`NativeLibrary.open`, `findSymbol`, then its function through `@NativeIndirect`) and copies its parse tables and its names (symbols, fields, supertypes) out of its `TSLanguage` (`NativeMemory`, fixed offsets of `parser.h`, the same for ABI 13 to 15). The library stays loaded. A grammar is still known by the address of its `TSLanguage` as an `uint64`: `NativeAddress` has no conversion to an integer, so it goes through 8 bytes of native memory (at load time only).
- `TsLexer` is the port of `lexer.c` and of `ts_parser__lex` (§9.5). Its state is in native memory, one block that starts with the `TSLexer` of C: the callbacks (`advance`, `mark_end`, `get_column`, `is_at_included_range_start`, `eof`) are `@NativeCallback @NativeLeaf` static methods that receive only the address of the `TSLexer`, and read and write the lexer there. `log` is `NativeMemory.noopVariadic()`. The calls of `lex_fn`, `keyword_lex_fn` and of `scan`, `serialize`, `deserialize` are `@NativeIndirect @NativeLeaf` (no change of state of the thread); `create` and `destroy` are not leaves. The text is a gap buffer of Tenor (`tine.syntax.ts.TsText`, in native memory owned by Tenor) lent at each call of the lexer, without a copy.

The trees are the same as with the C bridge (`tscheck` with edits, ranges, `--doc` and `--compact`, line for line), and so is the speed of a parse.

**What moved to Tenor** (all of `native/syntax.c`):
- the text of a document: `TsText`, a gap buffer, with the windows of big files (`base`, edit across an end of the window: 3);
- the names of a grammar: `TsSymbols` (`ts_language_symbol_name`, `symbol_type`, `symbol_for_name`, `field_name_for_id`, `subtypes`);
- the compilation of the queries: `TreeQuery.compile` reads them as `ts_query_new`: the captures are numbered in the order they first appear, each pattern keeps the text of its predicates and directives (what `Query` reads: `#set!`, `#is?`…), and a query is refused for a syntax error, an unknown node type, field or capture. Not reproduced: the error "structure" (an impossible pattern, found by an analysis of the parse tables, about 600 lines of `query.c`). The only such query of Helix (`gdscript/tags.scm`) is therefore taken, and its impossible pattern matches nothing;
- the predicates (`match?` with the regexes of Tenor), already in `TreeQuery`;
- the layers, their ranges, the queries, paths, children, S-expressions and rainbow brackets: only through the Tenor parser and the compact trees. `TINE_C_PARSER` and the copy of the trees of tree-sitter into compact trees (`compactWhole`, `BENCH_COMPACT`) are gone; the counting allocator (`TINE_TS_MEMORY`) stays in the development tools;
- `SIGPIPE` ignored: `signal` of the C library (`tine.core.Signals`), looked up in `libc.so.6` with `NativeLibrary` and called with `@NativeIndirect`, like the grammars: no C code and no binding in tine.

Before the change, `TreeQuery` already took the 780 queries of the 240 languages of the runtime that load; libtree-sitter refused 2 of them (`latex/folds.scm`: unknown node type, refused by `TreeQuery` too; `gdscript/tags.scm`, see above).

**The Tenor grammar** comes compiled: `runtime/grammars/tenor.so` is versioned. `tenorc --build driver -- grammar` (tree-sitter CLI and a C compiler) generates `parser.c` and the `.so` again; `test`, `app` and `bench` never call a C compiler.

**Development tools** (`dev/`, never in the program): `tscheck`, `querycheck`, `devtest` (`TreeQueryTest`) and `pgo` compare tine with libtree-sitter 0.27.1 through their own C (`dev/native/tsref.c`, the former `syntax.c`). The build program declares it (`NativeLibrary.local`, digest computed from the file) and binds the native methods of `tine.syntax.Native` to its functions (`driver/DevNatives.tenor`: `nativeSignature`, `bindNative`). `querycheck` now also compiles each query with libtree-sitter and checks that `TreeQuery` gives the same captures (names, order), the same number of patterns and the same text of predicates; it also compares the names of the grammar (`TsSymbols`) with those of libtree-sitter. `tscheck --doc` reads a `TsText` that gets the same edits as the C document.

## 10. LSP

- One client per (server, workspace root): two languages of the same server (gopls for go and gomod) in one root share the client. Root detected through markers (`.git`, `Cargo.toml`, …) configurable per language (`roots`). As Helix, it is the nearest folder, going up from the file, that contains one of the markers, whichever it is: the `Build.tenor` of a sub-project comes before the `.git` of the repository. Without a marker, it is the folder of the file. `tine --health LANGUAGE` shows the rule and the root found from the current folder.
- Transport: stdio JSON-RPC. Position encoding negotiated (`utf-8` preferred, `utf-16` fallback).
- Synchronization: `didOpen/didChange` **incremental**/`didSave/didClose`; the whole text only when the server asks for it (`textDocumentSync` Full). tenor-lsp is treated as the other servers: `build/lspbench` shows the same completion times with incremental changes and with the whole text (SDK 2026.12.54).
- MVP features:
  - diagnostics (gutter + underline + picker list)
  - completion (popup, automatic + manual trigger, snippets [OPEN: v1 or later])
    - menu [DONE]: the name followed by its parameters (more discreet), the kind, the type on the right (`labelDetails`, otherwise a `detail` written `type Class.name(parameters)` split up, otherwise the `detail` as it is); an item identical to another one is shown only once; the discreet texts are the color of the text of the menu brought closer to its background (`ui.virtual` can be lost in the background).
    - panel of the item chosen (`C-n`/`C-p`) [DONE], only when it says more than the line of the menu (the server gives documentation, or the line is cut by a `…`), on the right of the menu, otherwise on the left: the full signature, the class of origin, the documentation, asked for with `completionItem/resolve` when the server allows it; a code block that only repeats the signature is left out.
  - hover, signature help
  - goto definition / declaration / type definition / implementation / references
  - rename, code actions, format (document and selection)
  - document symbols / workspace symbols (pickers)
- **Several servers per language [DONE]**, as Helix: **all** the servers of `language-servers` that are installed start together (Go: gopls and golangci-lint-lsp). A missing server is noted in `:lsp-log` and ignored.
  - Diagnostics and completion come from **all** of them: the diagnostics of a server replace only its own; the completion items of each are added to the same menu as they arrive, and `Enter` applies an item with the positions of its server.
  - The other requests (go to…, hover, signature, rename, code actions, format, symbols, inlay hints, occurrences, semantic tokens) go to the **first** ready server that offers the feature.
  - `{ name = "x", only-features = [...] }` or `except-features = [...]` filters the features of a server, with the names of Helix (`completion`, `diagnostics`, `hover`, `format`, `goto-definition`, `inlay-hints`, `document-highlight`…), plus `semantic-tokens`.
  - Each server receives the changes in its position encoding (utf-8 or utf-16). The status line names all the servers of the document.
  - Tests: `LspTest` (group lsp.servers), with two fake servers (`build/tests fake-lsp` and `fake-lsp second`, the second taking the whole text: `textDocumentSync` Full).
- Cancellable requests; an outdated answer (document version passed) is ignored.

### 10.1 M5 implementation [DONE]

- `tine.lsp.LspClient`: a reader thread (`Content-Length` frames) and a thread that drains stderr, both *daemon*. They only fill an inbox and **wake** the loop (§2.1 rule 1). Everything else (responses, notifications, server requests) is handled in the loop by `Editor.tick()`. SIGPIPE is ignored: a server that dies goes to the FAILED state without killing the editor.
- `Document.change(ChangeSet)` is the **only** point where the text changes. It increments the version, edits the syntax tree, remaps diagnostics and tokens, and accumulates the incremental `contentChanges`. These are sent in a single `didChange` after each key; the sync becomes full beyond 2000 edits.
- Positions converted utf-8 ↔ utf-16 according to the negotiated encoding.
- Debounce: completion 100 ms after 2 word characters (or at once on a trigger character); semantic tokens, inlay hints and breadcrumb symbols 300 ms after the last change, 1 s in insert mode (tree-sitter colors the typed text at once).
- **The completion first**: tenor-lsp answers in order and analyzes the project again for each request on a new text (1 to 4 s for tine with its libraries); it drops a request started only when told. So:
  - each `didChange` cancels (`$/cancelRequest`) the tokens, hints, symbols and occurrences in flight on the document: they are asked again after the pause (a stale semantic tokens request put a completion 30 s late);
  - the occurrences (`documentHighlight`) are not asked while typing in insert mode, only once it ends or when the cursor moves without an edit;
  - while a completion is due or awaited (10 s at most), the requests of the background wait.
  - Measured in the terminal, `o`, `g`, `.` after line 251 of `CodePainter.tenor`: the menu after 6.0 s before, 2.6 s after (the analysis of the server itself).
- **Semantic tokens by range** (`semanticTokens/range`): the visible lines plus one screen of margin are asked for, on open, after a change or a scroll; tokens outside the range are kept. `full` is only a fallback if the server does not handle `range`.
  - Reason: tenor-lsp takes ~1.5 s for `full` on a file of 760 lines (its cost grows faster than the size of the file), against 6 to 300 ms for a screen range.
  - And it handles requests one at a time: during a `full` computation, hover and completion wait.
- Shutdown: `shutdown`/`exit` then kill after 2 s (§2.1 rule 7).
- A server that fails while it was ready (crash of the server, or of a thread of tine that talks to
  it) restarts the servers, as `:lsp-restart`, at most 3 times per session (§2.1 rule 9).
  A server that fails at its start is not restarted.
- Commands and keys:

  | Command | Key |
  |---|---|
  | go to definition | `gd` |
  | go to declaration | `gD` |
  | go to type definition | `gy` |
  | go to implementation | `gi` |
  | go to references | `gr` |
  | next / previous diagnostic | `]d` / `[d` |
  | last / first diagnostic | `]D` / `[D` |
  | jump list | `C-o` / `C-i` |
  | hover | `Space k` |
  | rename | `Space r` |
  | code actions | `Space a` |
  | symbols | `Space s` |
  | diagnostics | `Space d` |
  | select the references of the symbol | `Space h` |
  | completion (insert) | `C-x` |
  | signature help (insert) | `C-s` |

  Typed commands: `:format` (the formatter of the language first, §12), `:wa`, `:lsp-restart`, `:lsp-trust`, `:lsp-log`.
- Display:
  - a dot colored by severity in the gutter;
  - text underlined under the diagnostic;
  - message as virtual text at the end of the line, and the diagnostic under the cursor in the bottom line;
  - counters ● errors / ▲ warnings and the state of the server in the status bar;
  - hover/signature popup under the cursor, completion menu (label, kind, detail);
  - **inlay hints** (`textDocument/inlayHint`): the types and parameter names of the server, as virtual text in the line, before the character where the server places them. The text that follows is shifted on the screen, not in the document; a click after a hint aims at the right character, a click on a hint at the character that follows. Asked for the visible lines plus one screen of margin, with the semantic tokens (on open, 300 ms after a change, after a scroll); in between they follow the changes. Color: `ui.virtual.inlay-hint` (`.type`, `.parameter`), otherwise `ui.virtual` in italics. `[editor.lsp] display-inlay-hints = false` hides them. Some servers only send them when asked: for gopls, the `[language-server.gopls.config.hints]` table (in `examples/config/languages.toml`, checked by `GoplsTest`);
  - **occurrences of the symbol under the cursor** (`textDocument/documentHighlight`): highlighted with the background of `ui.highlight` of the theme, underlined if the theme has none. Asked for 120 ms after the cursor stops (a key held asks for nothing); a cursor that leaves the occurrences clears them at once. `[editor.lsp] highlight-references = false` turns them off;
  - **progress of the server** (`$/progress`) in the status bar: "server: title message 40%". The title of the `begin` is kept for the `report`s; the task that spoke last is shown, and at its end the one before if any is left.

#### tenor-lsp

- A command of the PATH, as any server (or the path given by `command` in `languages.toml`); nowhere else, never in the extensions of an editor. The SDK installs it in its `bin` folder (`/opt/tenor-sdk/bin`, since SDK 2026.12.50), beside `tenorc`.
- Root of the project: `driver/Build.tenor`, `Build.tenor`, `build/Build.tenor` or `.git`.
- **Trust**: the "trusted" mode of tenor-lsp runs the build program of the project. It is turned on only for the roots approved by `:lsp-trust`, listed in `$XDG_CONFIG_HOME/tine/trusted-roots`. A trusted root is sent with `automaticExecution` (since SDK 2026.12.49 the server runs no build program without it, and then knows neither the libraries the program declares nor its generated sources) and, when its build program is `driver/Build.tenor` or `build/Build.tenor`, with that folder as `driver` (else the server compiles `Build.tenor` without the other files of its folder). Without trust, each file is analyzed alone, and a message says so.
- tenor-lsp keeps the description of the project in a cache (per build program). A file added to the project stays unknown until a reload. The editor therefore sends `tenor.reloadProject` at start for an approved root, and `workspace/didChangeWatchedFiles` when `:w` creates a file.
- The build program of tine (`driver/Build.tenor`) declares every source of `src/` and `test/` and the libraries of the SDK (`LibraryArchive.sdk`: `tenor-tui`, `tenor-ui`, `tenor-svg`), which a build program can name since SDK 2026.12.47: tenor-lsp analyzes the whole project, `term/` included, and opens the sources of the libraries read-only.
- **Sources without a file**: since SDK 2026.12.50 tenor-lsp answers a definition in the standard library or a library archive with an address of its own (`tenor-stdlib:/stdlib/tenor/util/Equalities.tenor`, `tenor-library:`, `tenor-generated:`), whose text it gives through `workspace/textDocumentContent` (LSP 3.18; the schemes in `capabilities.workspace.textDocumentContent`). tine asks for it and shows it in a document of its own, named by that address, read-only (`Document.serverUri`: no edit, no `:w`), opened with that server only, once (a second jump goes to the same document). Navigation inside these sources is up to the server: tenor-lsp .50 answers no definition there, and fails on their semantic tokens (asked once per version: `Document.tokensFailedVersion`; a failed request was asked again at each tick, hundreds a second).
- It is also the only build (SDK 2026.12.48): `tenorc --build driver -- app|test|bench|all|…` (§2.2). The `@NativeIndirect` methods need no declaration of binding, the runtime of `NativeLibrary` is linked without any binding, and the plan takes the profile of PGO (`profileUse`, `profileGenerate`). `build.sh` and `native/tine.bindings` are gone.

## 11. Interface

### 11.1 Library: `tenor-tui` (D10) [DECIDED]

`lib/tenor-tui.folio` of the Tenor SDK provides the application, the event loop, the rendering and
the components. Features checked (SDK 2026.12.44):

| Need | Provided by `tenor-tui` |
|--------|------------------------|
| Main loop (§2.1) | `Application.start`, `step`, `stop`, `TerminalBackend.wake`, `startTimer`, `ValueTask` |
| Inputs | `KeyEvent` (key, character, modifiers, release), `PasteEvent`, `ResizeEvent`, `FocusEvent`, mouse |
| Terminal protocols | kitty keyboard protocol, bracketed paste (`?2004`), alternate screen (`?1049`), synchronized output (`?2026`, with `?2026$p` detection) |
| Rendering on demand (§2.1 rule 3) | dirty areas (`Screen.addDirty` / `paintDirty`), `Component.repaint()` |
| Drawing | `Component.paint(Surface)`, `Surface.drawText(x, y, text, Style)`, `fill`, borders |
| Cursor | `Component.getCursorPosition`, `getCursorShape` |
| Layout | `Split`, `Row`, `Column`, `Stack`, `Dock`, `TabbedPane` |
| Pickers, popups, dialogs | `CommandPalette`, `ListView`, `Dialog`, `Prompt`, `Toast`, `FileTree`, `DiffView` |
| Themes | `Theme`, `Themes`, `Style`, `Color` |
| Tests without a terminal (§15) | `tenor.tui.testing.Pilot`, `MemoryTerminal` |

### 11.2 Editing area: home-made component [DECIDED]

`TextArea` is **not** used: a modeless editor in the style of VS Code, with moves and
highlighting of its own, and the editing logic in the component (incompatible with D2, D8 and D5).

The editing area is a **thin** `Component`:
1. `processKey(KeyEvent)` / `interceptKey` → translated into an abstract event (§2) → keymap of
   the `view` module.
2. `paint(Surface)` → reads the state of the view (visible lines, selections, styled spans,
   diagnostics, gutter) and draws it. No editing logic.
3. `getCursorPosition` / `getCursorShape` → cursor of the primary selection, shape according to
   the mode (K9).

Measured: a component that redraws the whole screen (200 × 50) at each key takes **0.18 ms per
key** in `Pilot` (`-O2` build, without the cost of the real terminal).

### 11.3 Content of the interface

- Layout: a tree of splits holding views; a view = (document, selection, scroll).
- Items: status bar (mode, file, modified, position, diagnostics, LSP), command/message line, gutter (relative/absolute numbers, diagnostics, VCS diff [DONE, below]), popups (hover, completion), full-screen pickers with fuzzy search + preview.
- **Fuzzy search** (pickers and completion): `FuzzyMatcher` of tenor-tui (starts of words, letters side by side, same case; the words of the query in any order), plus a bonus (`Picker.NAME_BONUS`) when the letters are all in the file name. Without a query, and at equal score, the order of the list is kept: files by path (ignoring case), symbols in the order of the file (sorted by position, each symbol before its children), folders of the tree in the order of the tree. In the completion, the items that start with the prefix go first. The colored letters are those found by `FuzzyMatcher`.
- Display: tabs, soft wrap [OPEN v1?], optional invisible characters, width of graphemes (CJK, emoji).
- Themes: TOML files scope → style (fg, bg, modifiers), inheritance from a parent theme, converted into `tenor.tui.Theme` / `Style`.

### 11.4 Version control diff in the gutter [DONE]

- Comparison with the version of the file in **jj** (the parent of the working copy, `@-`) or **git** (`HEAD`). jj is preferred when the folder is both (colocated repository). The repository is the first parent folder that has `.jj` or `.git`.
- Commands: `jj --ignore-working-copy file show -r @- -- root-file:"…"` (without a snapshot of the working copy, so without a lock nor a new operation) and `git cat-file blob HEAD:…`.
  - A file missing from `@-` is entirely added (jj tracks every file).
  - A file missing from `HEAD` (not tracked by git) is not compared, as in Helix.
- **git and jj never run on the main loop**: they can be slow (big repository, lock), and typing would freeze. One thread per lookup (`tine.vcs.BaseJob`) runs the command, reads its output and hashes the lines of the base. It wakes nothing: the loop checks at its ticks whether it has finished, while a lookup is in progress (§2.1). The thread therefore holds nothing of the editor (no shared mode, §9.5). Beyond 10 s, the loop stops waiting.
- The base is looked for on open, after `:w`, after `:reload` and when the terminal gets the focus back (§11.5): a commit made in another terminal (`jj commit`, `git commit`) is seen when coming back to the editor.
- The diff (`tine.vcs.LineDiff`) compares the lines by hash: common start and end set aside, then Myers in the middle. Beyond 2,000 changed lines or 2 million steps, the whole middle becomes a single change. CRLF and LF are equal. The text is hashed in slices of the loop, 100 ms after the last edit. Files of more than 32 MiB are not compared.
- Gutter: one more column, after the number, only for a compared file. A green `▍` (`diff.plus`) for added lines, a yellow `▍` (`diff.delta`) for changed lines, a red `▔` (`diff.minus`) on the line that follows removed lines. These are the signs and scopes of Helix.
- Commands: `]g` / `[g` next or previous change (selects its lines, without wrapping), `]G` / `[G` last or first, `:reset-diff-change` (alias `:diffget`, `:diffg`) puts back the text of the base for the change under the cursor.
- Tests: `VcsTest`, on real jj and git repositories created in `build/`. The `test` command of the build program gives them a configuration of their own (`test/vcs-jj.toml`, `GIT_CONFIG_GLOBAL=/dev/null`): a fixed identity, without the configuration of the user.

### 11.5 File changed outside the editor [DONE]

- Each document notes the modification date and the size of its file when it is read or written (open, `:w`, `:reload`).
- **When an open file changes on disk**, or **when the terminal gets the focus back**, the editor compares each document with its file:
  - a document without changes is **reloaded**. It is an undoable revision (`u`), as `:reload` in Helix. Only the changed parts are replaced: exact line diff (`LineDiff` on hashes that keep `\r`, kept lines checked byte by byte), then in each block the common bytes at the start and at the end are kept (cut on UTF-8 characters). The selections and the scroll therefore stay in place; `:reload` does the same. Documents that are not shown are reloaded too. The message says "reloaded f (changed on disk)";
  - a document with changes (or in an insert session) is **not touched**. An error says "f changed on disk: :reload takes it (your changes are lost), :w keeps yours", only once per change;
  - a file beyond 8 MiB (progressive reading, §14.2) is not reloaded by itself: same message;
  - a deleted file is not reported (the document stays, `:w` creates it again).
  - When the focus comes back, the jj or git bases are read again at the same time, on their threads (§11.4).
- **Watch** (`DiskWatch`): the `WatchService` of the standard library (inotify on Linux) follows the folders of the open files. A thread waits in the system, without a timer: the CPU at rest stays at 0%. When it is woken, it waits for 50 ms of calm (a tool that writes a file in several steps wakes it only once), then raises a flag and wakes the loop. It is the loop that compares the files. The thread holds only the flag and the wake-up, not the editor. A write by tine itself wakes the loop but reloads nothing (date and size already noted).
- The focus comes from tenor-tui (mode 1004 of the terminal, `Application.setTerminalFocusAction`), on the loop of the UI. Without a possible watch (no inotify), a terminal without focus reports does not reload by itself: `:reload` remains.
- Tests: `VcsTest` (groups disk and watch).

### 11.6 File tree [DONE]

- A column on the left: the files of the working folder (`:cd` changes it), folders first, sorted ignoring case. Hidden names (`.git`, `.jj`…) and those the `.gitignore` files ignore are not shown; `.` in the tree shows or hides them. The rules are those of git (`.git/info/exclude`, then each `.gitignore` from the top of the repository — the folder that contains `.git` or `.jj` — down to the folder shown and below; `!`, trailing `/`, anchored rule, `*`, `?`, `[…]`, `**`); they only apply under the folder shown: opened in an ignored folder (`build/`), the tree is not empty. When shown, these names (and everything a hidden or ignored folder contains) are dimmed: the color of the text halfway to the background, in italics. A folder is read only when it is opened; open folders are read again each time the tree is shown (or `R`).
- Configuration: `[editor.file-tree] open = false` (`true`: shown at start, the keys in the text), `hidden = false` (`true`: hidden and ignored names shown at first), `width = 30` (from 12 to 120, the border included; at most a third of a narrow screen). In `examples/config/config.toml`.
- `space e` shows the tree and gives it the keys. The tree is unfolded down to the current file, which is chosen. `space e` from a buffer always comes back to the tree on the current file; with the tree holding the keys, `space e` or `q` hides it. `space t` (`close_file_explorer`) hides it from anywhere, the keys in the text.
- In the tree: `j`/`k` (arrows), `g`/`G` start and end, `l`/`→` opens a folder or goes into it, `Enter` opens or closes a folder, `l`/`Enter` on a file opens it and gives the keys back to the text, `h`/`←` closes the folder or goes up to the parent folder, `R` reads again, `/` searches in the folder chosen (§11.7), `Esc` gives the keys back to the text, `q` hides the tree. Opening a file, from the tree, `space f` or `:open`, always gives the keys back to the text. In the tree, `space`, the `C-` keys and `:` (the command line) keep their usual role. The `space …` and `C-…` sequences stay those of the normal keymap (`space f`, `C-w`…).
- Operations (`tine.view.TreeActions`), the paths typed from the folder of the tree:
  - `a`: new file in the folder of the line chosen (prompt filled in with that folder). A name that ends with `/` creates a folder. The intermediate folders are created. A created file is opened, and the keys go back to the text. A name that exists is refused;
  - `r`: rename in the same folder (a name with `/` is refused: that is `m`);
  - `m`: move. Into a folder that exists: inside it, with its name. A folder does not go into itself, a destination that exists is refused;
  - `d` then `y`: delete for good, a folder with everything it contains (the message says how many files). Another key cancels. An open document stays open: `:w` writes the file again;
  - `y` copies, `x` cuts the line chosen (marked "copied" / "cut" after its name), `p` puts it into the folder of the line chosen (or the one of the file chosen). A copy to a name already taken becomes `name (copy).ext`, then `name (copy 2).ext`… A folder is copied with everything it contains. A cut item is moved (as `m`), then forgotten; a copied item can be pasted several times. A folder does not go into itself;
  - `m` and `a` start with a **folder picker** of the project (all of them, subfolders included, without the hidden ones), in the same style as `space f`: fuzzy search, arrows, `Enter`. Without typing anything, the list keeps the order of the tree.
    - `m` ("Move native/ to") offers neither the item itself, nor what it contains, nor its current folder; `./` is the root.
    - `a` ("New file in") puts the folder of the line chosen first: `a` then `Enter` keeps it. Choosing a folder opens the prompt for the name, in a small window whose title says what will be created: "New file  src/notes.md", or "New folder  src/x/" if the name ends with `/`.
    - If what is typed does not exist, a "+" line appears first. What is typed there is a path from the root, and a trailing `/` makes it a folder:
      - `m`: "+ new folder tools/  (moved into it)" with a trailing `/`; without `/`, "+ move to docs/intro.md  (renamed)" (moved and renamed);
      - `a`: "+ new folder tools/" creates the folder; "+ new file src/b.md" creates the file (and its folders) and opens it.
  - `r` opens a small window "Rename  a.md", with the name to change;
  - The prompts (these, `:`, `/`, and the query of the pickers) have a cursor: `←` `→` (`C-b` `C-f`), `Home` `End` (`C-a` `C-e`), `Del` (`C-d`), `C-u` deletes before the cursor, `C-k` after, `C-w` the word before; `↑` `↓` (`C-p` `C-n`) go through the **history** of the lines run (`:` with its own, `/` and `?` together, `s`, `S`, `K`, `|`… each their own; none for rename and the tree), only those that start with what was typed, `↓` after the newest gives it back; `C-r` searches back as bash (`(reverse-i-search)`…`: query` in front of the line, `C-r` again older, `ret` runs, `esc` keeps the line, `C-g` gives back the one before); `:` completes with `tab` `S-tab` then `ret` (§8). `tine.view.PromptHistory`: 500 lines per kind, a line run again moves last, kept in `$XDG_STATE_HOME/tine/history` (`~/.local/state/tine/history`, a line `kind<TAB>line` each);
  - Open documents follow a renamed or moved file: new path, and the LSP closes then reopens them. A document whose file is deleted stays open, `:w` writes it again. The LSP servers receive `workspace/didChangeWatchedFiles` (created, deleted).
- **Mouse** (`[editor] mouse = true`, as Helix; read at start; `false` leaves the mouse to the terminal, for its own text selection):
  - in the tree: a click chooses the line and gives the keys to the tree, opens or closes a folder, opens a file (the keys go back to the text). The wheel scrolls the tree without changing the line chosen;
  - in the text: a click gives the keys to the view under the mouse and puts the cursor there (on a line of sticky context: that line), two clicks select the word. The wheel scrolls by 3 lines (`scroll_down` / `scroll_up`, also `C-e` / `C-y` as Helix): the cursor moves only to stay in the view. A swipe to the side (or Shift and the wheel) does nothing: the first column shown follows the cursor.
  - **Natural scrolling** (`[editor] natural-scroll = false`): `true` turns the wheel the other way, in the text and the tree, in the terminal and the window: the text follows the fingers, as the natural scrolling of a touchpad. Ctrl and the wheel keep their zoom. Read again with the configuration.
- Style of the key boxes and pickers: the name of the folder in bold at the top (accent color when the tree has the keys), `▸`/`▾` (or the icon of the open or closed folder with `[icons]`) and folder names in bold, the file of the current view in the accent color, the line chosen on a discreet background with the accent bar, a thin border on the right.
- Tests: `FileTreeTest`.

### 11.7 Search in files [DONE]

- `space /` (`global_search`, as Helix) searches a regex in **all the files** of the working folder. In the tree, `/` searches **in the folder chosen** (the one of a file chosen). The title says so: "Search in all files" or "Search in folder/".
- **Text or regex**: by default, the query is searched as it is (`.`, `(`… are signs like any other). `C-r` goes to **regex mode**, then back to text, and starts the search again. The title shows the mode (`[text]` or `[regex]`), kept for the next search.
- **In real time**: the query of the picker is the text or regex searched, not a fuzzy filter. 150 ms after the last key, the search starts again (the previous one is cancelled) and its results replace the list. The title says "searching…", then "N in M files", "no match" or "invalid regex". Without a query: "type a text (C-r: regex)".
- "Smart" case in both modes, as `/`: all in lowercase ignores the case, an uppercase letter makes it count.
- The files are those of `space f` (without hidden names, `build/`, `target/`, `node_modules/`). Binary files (a null byte at the start) and those of more than 4 MiB are skipped. A single result per line (the first), 2,000 at most ("first 2000").
- The search runs on **a thread of its own** (`GlobalSearch`): a big folder does not freeze typing. As the jj and git tasks, the thread holds nothing of the editor, and the loop checks every 15 ms whether it has finished, only during a search. Closing the picker cancels it; at rest, nothing runs.
- One line per result: `path:line  text` (without the indentation, cut at 200 bytes), in the order of the files, the text found in the accent color. `Enter` opens the file and selects the text found (the jump is recorded, `C-o` comes back).
- In the pickers, only the file paths (`space f`) are cut on the left, to keep the file name; the other lines (results, symbols…) are cut on the right.
- Tests: `FileTreeTest` (group search-files).

### 11.8 Display of images [DONE]

tine shows images in the terminal. Opening a PNG, JPEG, GIF, BMP or SVG file (picker, explorer,
`:open`, command line) shows the image in the view instead of its bytes. An animated GIF is
played.

Everything comes from tenor-tui (`tenor.tui.image`):
- the decoders (`ImageDecoder`: PNG, JPEG, GIF, BMP);
- the protocols of the terminal (`KittyGraphic`, `ItermGraphic`, `SixelGraphic`), detected by
  `Application.getCapabilities()`: answer to the kitty query, sixel in the `ESC [ c` answer,
  `TERM_PROGRAM` for iTerm2 and WezTerm;
- the fallback in characters (`ImagePainter`: half blocks of two colors per cell);
- placing an image on an area of cells (`Surface.drawGraphic`), which the diff of the screen
  erases and emits again when needed.

In tine:
- **Recognition** (`ImageDoc.isImage`): an image extension (`.png`, `.jpg`, `.jpeg`, `.gif`,
  `.bmp`, `.svg`) **and** the first bytes of the format (for SVG: an `<svg` element in the first
  kilobyte). A `notes.png` that contains text opens as text.
- **Model** (`tine.view.ImageDoc`, field `Document.image`):
  - the document has no text nor language, so no LSP server nor jj/git marks;
  - the image is decoded on a thread (`Failures.guard`, §2.1 rule 9), which wakes the loop;
  - beyond 64 MiB, the file is not decoded and the reason is shown;
  - **SVG** (`tine.view.Svg`): tenor-svg (a port of JSVG) draws the file into a tenor-ui
    `BufferedImage` in memory, without a window nor a graphics card. The drawing is
    `ImageDoc.SVG_SIDE` (1024) pixels on its longest side, since vector graphics lose nothing and
    the view scales it down. The status bar gives the size of the file. Cost: tenor-ui and
    tenor-svg take the binary from 8 to 24 MB;
  - **Animated GIF**: all its frames are decoded (`ImageDecoder.decodeAnimation`).
    - While it is visible, `Editor.tick` moves it forward (`ImageDoc.advance`, the frame depends
      on the time elapsed), and `tickDelayMillis` plans the next tick at the next frame, without
      busy waiting.
    - A delay of less than 20 ms counts as 100 ms, as in image viewers (and the `ImageView` of
      tenor-tui).
    - The number of loops of the file is respected: at the end, the last frame stays.
    - The drawing keeps one prepared graphic per frame of the animation, then reuses them at each
      round.
- **Read only**:
  - every change is refused ("an image cannot be edited");
  - `Document.save` refuses too, since writing the empty text would erase the image;
  - a change on disk, or `:reload`, reads the image again.
- **Drawing** (`EditorComponent.paintImage`):
  - the protocol is the best one the terminal announces: kitty, then iTerm2, then sixel, otherwise
    characters;
  - the image is never enlarged (one image pixel for one screen pixel at most, from the size of
    the cells given by the terminal), but it is scaled down to the view if it is larger, and
    centered;
  - the prepared graphic is kept as long as the image, its place, the protocol and the background
    do not change;
  - beyond 160,000 screen pixels, it is prepared in a background task (`ValueTask`), and the old
    one stays shown meanwhile;
  - if the preparation fails, the image is drawn in characters and the reason is shown.
- **Status bar**: the format and the size ("PNG 800×600", "GIF 64×64, 3/12" for an animation) in
  place of the line and the column.

Not done yet:
- images in the preview of the picker, in Markdown and in LSP hovers;
- the choice of the protocol in the configuration, when the detection is wrong.

### 11.9 Changes and diffs [DONE]

- **List of changes** (`tine.vcs.Changes`, on a thread of its own, without blocking the interface): `jj diff
  --summary` (working copy against `@-`), or `git diff HEAD --name-status -M` plus the untracked files
  (`git ls-files --others --exclude-standard`) counted as added. Renames keep the old path.
- **Filtered explorer**: `space g` (`vcs_diff`) shows the explorer with only the changed files, their
  folders open, each with the color and the letter of its change (`diff.plus` A, `diff.delta` M/R,
  `diff.minus` D); `c` in the explorer switches between this filter and all the files; `R` reads the list again.
  The title becomes "folder · changes (n)". `space g` chooses the current file if it is changed, otherwise the
  first file.
- **Diff of the file chosen**: at each move in the filtered explorer, the diff of the file chosen
  (`jj diff --git -- file`, `git diff HEAD -- file`, `git diff --no-index /dev/null file` for an
  untracked file) is shown in the view; the explorer keeps the keys, `ret` gives them to the diff. Only one
  diff document is in the buffer list (the previous one is removed from it if it is shown nowhere).
  Speed: as soon as the list arrives, the diffs of its files (64 at most) are made in advance, one at a time,
  without a new snapshot of the working copy by jj (`--ignore-working-copy`: the list has just made
  one) and kept until the next list (`R`, `space g`); a file not done yet is asked for after
  60 ms without a key, so that a quick walk through the list starts nothing. Side by side, the colors of the
  syntax are asked for once per side for all the visible lines.
- **Diff document**: read only (every change is refused with a message), named "diff:
  file" or "diff: all changes". Unified view: highlighting by the `diff` grammar, added lines on a
  green background and removed ones on a red background (a mix of `diff.plus` / `diff.minus` with the background). `ret` opens the
  file at the line of the new version (computed from the header of the `@@` hunk), with a jump for `C-o`.
- **Side by side** (`tine.vcs.SplitDiff`, `[editor.diff] layout = "side-by-side"` or `:set diff-layout`),
  for the diff of one file (the one of the whole repository stays unified): the version of the base on the left
  (`jj file show -r @-`, `git show HEAD:`), the current file on the right, each one whole, with its line numbers
  and its syntax highlighting, **without filler lines**. Between the two, a gutter of S-shaped bands
  joins each block to its place on the other side; a block without lines on one side starts there from a point, between the
  two lines around it. When the terminal shows images (kitty, iTerm2, sixel), the gutter is
  an image (`Ribbons`): smoothed ribbons between two S curves, redone only when the lines shown,
  the place or the size of the cells change (≈ 3 ms with the PNG encoding); otherwise half cells `▀ ▄`. Colors: removed (`diff.minus`), added
  (`diff.plus`), changed (`diff.delta` on both sides, and the changed part of each paired line in a stronger red or
  green: between the common start and end); each band has exactly the background of the lines of its
  block, without an edge.
  Scrolling: both sides move together line by line; in a block, the shorter side
  stops at the end of its lines and waits for the other one to have passed its own. The document has one line
  per row (the text on the right, otherwise the one on the left): the keys move in it as in a text,
  the cursor is shown on the side that has the line; `ret` opens the file at the line on the right, at the same column.
- **Typed commands**: `:diff` (current file), `:diff all`, `:diff path`.

Not done yet: diff of a revision other than the working copy, highlighting of the changed words in
a line.

### 11.1 Working folder

- **Command line** declared with `tenor.cli`: `tine [OPTIONS] [FILE...]`. The Tenor runtime adds its standard options to it (`--help`, `--json`, `--build-info`, `--completion=SHELL`). An unknown option is an error (code 2, with the closest option suggested), not a file; `--` makes the following arguments be taken as files.
- **Versioning (CalVer)**: `YYYY.0M.PATCH` in UTC, computed automatically at build time (`driver/CalVer.tenor`) into `tine.core.BuildInfo.VERSION`, `--version`, `--build-info` and LSP `clientInfo.version`: uses `$TINE_VERSION` when set, otherwise the highest CalVer tag on `HEAD` when the working tree is clean, otherwise `max(patch in current UTC YYYY.0M) + 1` (starting at `0`). `tenorc --build driver -- version` prints it.
- `tine --health` (as `hx --health`): for each language, what tine uses, found or not: highlights, textobjects and indents queries, installed language servers. No formatter column: tine formats through the server. `tine --health LANGUAGE` gives the details: grammar, query files, rule for the root of the project and the root found from the current folder, path of each server and its filters. In color when the output is a terminal, unless `NO_COLOR` is set.

- `tine FOLDER` makes it the working folder and opens the file picker on it at once
  (as `hx FOLDER`). Without a folder, it is the current folder at launch. The files given
  as arguments are taken from the launch folder.
- The file picker (`space f`) lists the working folder. Relative paths
  (`:open`, `:write name`, `:cd`) start from it, and the names shown (status line, buffers,
  references) are relative to it.
- `:open FOLDER` opens the picker on that folder without changing the working folder.
- `:cd [folder]` (`:change-current-directory`, `~` by default) changes the working folder.
  `:pwd` (`:show-directory`) shows it.
- Documents keep absolute paths.

### 11.10 Blame [DONE]

Who changed each line last, as the inline blame proposed for Helix (PR #13133).

- **Source**: the blame of the version the margin compares the file with: `@-` for jj
  (`jj file annotate -r @- -T …`, the path relative to the root, not a fileset), `HEAD` for git
  (`git blame --porcelain HEAD`). On a thread (`tine.vcs.BlameJob`, as `BaseJob`), asked for
  for the files shown when the blame is displayed, then at each new base.
- **Lines**: a line of the buffer is brought back to its line of the base by the blocks of `VcsDiff`;
  an added or changed line is "not committed yet". Nothing is shown while the blocks are not
  those of the text (the pause after typing).
- **Display**: after the end of the line, in italics, color `ui.virtual.inline-blame` (otherwise
  the one of comments): `author, 3 days ago • description`. Not on a line that shows a
  diagnostic, nor on the right side of a side-by-side diff.
- **`space G`** (`toggle_inline_blame`) turns it on or off. Configuration:
  `[editor.inline-blame] enable = false` (on at start or not), `show = "cursor-line"` (default)
  or `"all-lines"`; `:set inline-blame cursor-line|all-lines|never`.
- **`:blame`**: the line of the cursor in full in the status bar: short identifier (change id of
  jj, sha of git), author, UTC date, description.
- Tests: `VcsTest` (reading the outputs of jj and git, dates; blame on real repositories).

### 11.11 Icons [DONE]

As the icons PR of Helix (#12369), in a single `[icons]` table (`tine.view.Icons`).

- **Where**: in front of the names of the files and folders of the explorer (in place of ▸/▾: an open folder has its icon), of the files and
  buffers of the pickers, of the file in the status bar; in front of the items of the completion
  (kind of the item, LSP `CompletionItemKind`) and of the symbols (`SymbolKind`). The signs of the
  diagnostics (margin, message at the end of the line, counters of the status bar) come from the same table.
- **Nerd Font**: the file and kind icons are glyphs of the private use area
  of Unicode; without a Nerd Font they are squares, hence `[icons] enable = false` by default (Ghostty
  ships these glyphs). The signs of the diagnostics are ordinary characters, always used
  (`●` by default; warnings stay `▲` in the counters as long as they have the sign of errors).
- **By default**: the glyphs and colors of nvim-web-devicons for common languages (by full
  name, then by extension, the longest first, ignoring case), folders of their own (`.git`, `.jj`,
  `node_modules`…); the glyphs of lspkind.nvim for kinds (a distinct glyph for method, function, constructor, field…).
- **Configuration**: `[icons] enable`; `[icons.fs] file`, `folder`, `folder-open` and the tables
  `[icons.fs.extension]`, `[icons.fs.name]`, `[icons.fs.directory]`; `[icons.kind]` by name
  (`function`, `method`, `variable`, `field`, `class`, `struct`, `enum-member`, `type-parameter`…, for
  completion and symbols); `[icons.diagnostic] error`, `warning`, `info`, `hint`. An icon is
  a glyph, or `{ glyph = "…", fg = "#rrggbb" }`; without a color, the one of the text around it.
- Tests: `ConfigTest` (`config.icons`).

### 11.12 Buffer line [DONE]

As `editor.bufferline` of Helix, with the click of PR #12173.

- **Option**: `[editor] bufferline = "never"` (default, as Helix), `"always"`, or `"multiple"` (from
  two buffers); also `:set bufferline never|always|multiple`.
- **Drawing**: the first line, on the right of the explorer; the views start one line lower.
  One tab per buffer, in the order of opening: ` icon name ● ` (the icon with `[icons]`, `●` when
  it has unsaved changes). The name is the one of the file, with its path when another
  buffer has the same name. The buffer of the view that has the keys is in `ui.bufferline.active` (bold), the
  others in `ui.bufferline`, on `ui.bufferline.background`; without these colors in the theme, those
  of the status bar (`ui.statusline`, `ui.statusline.inactive`). Too many tabs: the line starts
  far enough to show the current buffer, with a `‹` on the left.
- **Mouse**: a click on a tab shows that buffer in the view that has the keys (and takes the
  keys back from the explorer); the middle click closes it as `:bc`, and refuses if it has
  unsaved changes.
- Tests: `TermTest` (`term.bufferline`), `ConfigTest`.

### 11.13 Visible whitespace [DONE]

`[editor.whitespace]` of Helix, with the `"trailing"` value of PR #7215 (`tine.view.Whitespace`).

- **render**: `"none"` (default), `"all"` or `"trailing"` for all kinds, or a table per kind
  `{ space, nbsp, nnbsp, tab, newline }`. `all` draws each blank of that kind; `trailing`
  only those at the end of the line (spaces, tabs, U+00A0, U+202F left after the last
  character), and the newline only after such blanks. Also `:set whitespace all|none|trailing`.
- **characters**: `space = "·"`, `nbsp = "⍽"`, `nnbsp = "␣"`, `tab = "→"`, `newline = "⏎"`, `tabpad = " "`
  (the rest of the cells of a tab), as Helix; a one-cell character.
- **Colors**: `ui.virtual.whitespace`; in `trailing`, `ui.virtual.trailing_whitespace` (red in the
  default theme, which the other themes inherit when they do not have that color). The background stays
  the one of the cell (selection, diff…).
- **In insert mode**: the line of a cursor does not mark its trailing blanks (the space just
  typed before the next word is not an oversight).
- Tests: `ConfigTest` (`config.whitespace`), `TermTest` (`term.whitespace`).

### 11.14 Path bar (breadcrumb) [DONE]

As PR #15573 of Helix: a line at the top of each view says where the cursor is.

- **Option**: `[editor.breadcrumb] enable = false` (default), `path = "full"` (default), `"file"` or
  `"none"`: the path from the working folder, the file name alone, or nothing. Also
  `:set breadcrumb true|false|full|file|none` (a path turns it on).
- **Content**: the path (folders in `ui.text.directory`), then the symbols that contain the
  cursor, from the outermost to the innermost, in the color of their kind (`function`,
  `function.method`, `type`, `namespace`, `variable.other.member`…, as the PR), with the icon of the
  kind under `[icons]`. Separator ` › ` in `ui.breadcrumb.separator` (otherwise `ui.virtual`), background
  `ui.breadcrumb` (otherwise the one of the text). Too long: the start goes, replaced by `…`.
- **Symbols**: those of the server (`textDocument/documentSymbol`, asked for with the semantic tokens:
  on open then after a pause in typing); nested (`DocumentSymbol`) or flat
  (`SymbolInformation`) answer: a symbol contains the cursor when its range contains it. Without a server that
  gives them (none, not ready yet, stopped), or when it answers with an error or an empty list for
  this text, those of `tags.scm` (definitions of the tree-sitter tree), redone 300 ms after the last
  key; the server is asked again at the next change (`ContentModified`: asked again without
  waiting for a change). Between two answers, the ranges follow the changes.
- **Mouse**: a click on a symbol puts the cursor on its name (and keeps the position in the jump
  list).
- Tests: `ConfigTest` (`config.breadcrumb`), `TermTest` (`term.breadcrumb`).

### 11.15 tine in a window (`--gui`) [DONE]

`tine --gui [FILE…]` opens tine in its own window (tenor-ui), a modern IDE interface.
The model of the editor is the same as in the terminal
(`Editor`, `Commands`, LSP, jj/git); only the view changes. Phase 1 (done): window, project,
tabs, code, status bar, menus, floating windows of the editor, diffs side by side. Next: Problems panel,
global search, settings dialog.

- **Principle** (`tine.gui`): `Workbench`, a single panel drawn by hand, paints everything and receives keys and mouse; `Gui` holds the frame, the native menus
  (`PopupMenu`) and the clipboard. The editor runs on the event thread of tenor-ui: the
  language servers and the failures of the other threads wake it through `invokeLater`, a `Timer`
  does its `tick`s. The main thread waits for the window to close.
- **Layout**: top bar (☰ main menu; square with the initials and the name of the project;
  git branch or `jj`; file search; ⚙ settings), tool strip on the left (Project,
  Changes `space g`, Problems `space d`), Project panel (the tree of §11.3: chevrons, icons,
  jj/git status, movable separator), tabs (icon, name, modification dot, ×, accent line
  under the active tab; middle click closes), breadcrumb of the file and the symbols
  (clickable), views side by side or one under the other, status bar (mode in a pill, message or
  diagnostic under the cursor or path; on the right pending keys, selections, server, line:
  column, indentation, UTF-8, count of errors and warnings).
- **Code** (`CodePainter`): gutter (relative numbers or not, severity icon, jj/git bar of
  3 px, triangle of removed lines), current line, theme colors character by character,
  wavy underlines of diagnostics, inline hints and folds in rounded pills,
  message of the diagnostic at the end of the line, blame, visible whitespace, sticky context lines,
  jump labels, scroll bar with the marks of diagnostics (draggable). Cursor
  block, bar or underline according to `[editor.cursor-shape]`, hollow in a view without focus. Colors
  readable whatever the theme: a cursor without a background (`reversed`) takes the color of its
  text; a selection too close to the background or to the current line becomes a tint of the
  accent color, and the text keeps its color there. Images (§11.12) are drawn as real
  images, on a checkerboard (its tiles drawn in one batch; the frames of an animation update one
  image).
- **Side by side** (§11.9, `CodePainter.paintLiveSplit`, `paintSplit`): the view in three parts, the base on
  the left (read only, its numbers and colors), a gutter of ribbons (filled polygons between two S curves, of
  the ground of the lines of their block, a point on the side without lines) and the file on the right,
  painted as any view (editable, selections, diagnostics) on the grounds of its changes, without sticky
  context, bars of jj or git, diagnostics under the line or blame. The diff of a file removed (a read-only
  document) is painted the same way, the caret on the side that has the line of its row. One Area for the
  whole view: the rows of the two sides in its hashes, the blocks and the first lines of the two sides in
  its global hash (the ribbons move: the view painted whole).
- **Floating windows** (`Overlays`): pickers (title,
  count, field with a magnifier, lines with an icon, letters found in the accent color, name in bold
  then the folder dimmed; click on a line to open it, click elsewhere to close), completion
  with kind pills (`m`, `f`, `c`, `v`…) and documentation next to it, hover
  (code blocks in the code font), help for pending keys, command line at the bottom.
- **Font**: `[gui] font-family` (default: the monospaced font of tenor-ui), `font-size`
  (points, 6 to 72, default 13) and `font-features` for the code; the interface uses the font of
  tenor-ui. `font-features` is a table of OpenType features over those the font turns on itself,
  each a tag of four letters set to `true`, `false` or a number (an alternate):
  `font-features = { calt = false, liga = false }` without ligatures, `{ ss01 = true, cv02 = 3 }`
  for stylistic sets and variants; without it, the defaults of the font (its ligatures of `calt` on).
  The font is made again when the configuration read again changes one of the three. An
  installed family is looked up with `fc-match`; a path to a `.ttf`/`.otf` is read as it
  is; its bold and italic faces are looked up the same way (without them, tenor-ui makes them from the
  regular face). Each row of code is laid out by tenor-ui (`LineLayout`: a `TextLayout` of its
  text, a color and a face for each character, shaped with the features of the font, its ligatures
  included), kept while the row does not change (text, colors, the column it starts at), and drawn
  in one call from the glyph atlas of tenor-ui, at the exact size on the screen (sharp at any scale).
  The columns stay those of the editor (a character one or two, a tab up to the next stop); their
  places are the advances of the font, not a grid of whole pixels: grounds, selections, wavy
  underlines, the caret and the mouse go by the places of the row. The line numbers, the sticky
  context, the inlay hints, the diagnostics under a line, the labels of `g w`, the welcome screen, the
  icons of the tree and the tabs and the floating windows (command line, pickers, completion, hover, keys)
  are laid out the same way; their widths in columns are the advances of the font too. The icons and badges
  drawn by tine are drawn once at the scale of the screen into an atlas (`Sprites`), the rounded boxes by
  tenor-ui itself.
  A character the font does not have (icons of `[icons]`,
  visible whitespace symbols; beyond Latin-1 for the font of tenor-ui, whose engine
  draws less than what it announces) is drawn with a system font that has it
  (`fc-match monospace:charset=…`), a run of its own in the layout of the row; without any, nothing is drawn and the icons
  are those of tine. ⚙ › Increase / Decrease Font Size changes the size until the configuration
  is read again.
- **Zoom**: Ctrl and the wheel (a step a notch, up bigger; a touchpad: its fractions of notches add up),
  or View › Zoom In / Zoom Out, zoom the whole window: its bars, tabs, panels, popups,
  icons and text, from 50 % to 300 % by the steps of a browser (50, 67, 75, 80, 90, 100, 110, 125, 150,
  175, 200, 250, 300 %). The window is laid out at its size divided by the zoom and painted scaled;
  the menus (☰, ⚙, the code) take a font at the zoom, by which tenor-ui sizes their items; the arrow of a submenu, drawn by tenor-ui at one size, is drawn again at the zoom (`ZoomMenu`). View shows the zoom (`Zoom: 125 %`); Reset Zoom goes
  back to `[gui] zoom`, the zoom of the window when it opens (a percent from 50 to 300, default
  100; between two steps, the wheel goes on from the next one), applied again when the configuration
  read again changes it.
- **Smooth scrolling**: in a window, the wheel over the code scrolls by pixels: 3 lines a notch
  (a touchpad: its fractions of notches), spread over the frames of the screen
  (`requestAnimationFrame`, the time between two frames), the more of the way left the farther
  (some 100 ms a notch; notches that follow add up). The view keeps whole lines (`scroll_down` /
  `scroll_up` as each line is passed, the cursor with them); the rest is drawn as the rows going up by
  pixels, one more row below, under the sticky context. At rest the text stops on a whole line, at an
  end of the file at once; a key stops it. Without a window (the tests), by whole lines at once.
  `copyArea` is not used: tenor-ui clears the part of the window a frame paints, and a copy is held to
  that clip.
- **Partial drawing** (§2.1 rule 3): after a key or a tick, `Workbench.refresh` compares a
  fingerprint of each displayed line of code (text, colors, cursors, selections, diagnostics,
  hints…), of each view, of the scroll bar and of the bands (top bar, tabs,
  breadcrumb, status bar, Project panel) with the one of the previous frame, without drawing anything. The
  changed lines are drawn at once (only their numbers when only the number
  changes: relative numbers after a move); the floating windows (their place measured without
  drawing them), then the bands, in the following frames, one area per frame (tenor-ui draws
  a single rectangle per frame, erased: the typed line at the top and the status bar at the bottom would make
  the whole window). After an edit, the colors of the unchanged lines are moved with
  the text (`Document.quickHighlights`, the view that gains or loses a line at the bottom completed or
  cut) and the incremental parse comes before drawing (1.5 ms at most; no longer tried for 10
  keys when it has not finished); the trees of the injections after the edit are moved when
  they are read. The exact colors follow right after (`settle`). A view that scrolls is redrawn whole;
  the whole window when its layout changes, for the mouse and the jump labels. Target:
  a key shown in less than 5 ms, even built without optimization.
  A file just shown is painted only with its colors (`Editor.awaitingColors`, at
  most 150 ms; those of its first window, §9): without that, its text was shown without colors then with them (a flash).
- **Editing**: `[gui] editing = "modal"` (default) keeps the keys of tine (Helix);
  `"classic"` (or ⚙ › Classic Editing) edits without modes, as most editors do (`Classic`): always
  in insert, bar cursor between two characters; arrows, `Home` (first non-blank then
  start of line), `End`, pages, `Ctrl`+arrows by words, `Ctrl+Home`/`End`; with `Shift` they
  select; typing, `Enter`, `Backspace` or `Del` replace the selection;
  `Ctrl+C`/`X`/`V` (system clipboard), `Ctrl+Z`/`Ctrl+Shift+Z`, `Ctrl+A`, `Ctrl+S`,
  `Ctrl+F`/`Ctrl+Shift+F`, `Ctrl+P`/`Ctrl+N`, `Ctrl+E`, `Ctrl+B` (definition), `Alt+Enter`
  (actions), `Shift+F6`/`F2` (rename), `Ctrl+Q` (doc), `Ctrl+Space`, `Ctrl+F4`; `Esc` closes
  what is open and reduces the selection to the cursor. Click: the cursor; double click: the word;
  drag: select. A move, a deletion or a paste ends an undo step.
  The menus then show these shortcuts instead of those of Helix. The pickers, the command
  line and the Project panel keep their keys.
- **Menus**: ☰ File (new, open a file or a folder with the system picker,
  recent, save, save all, reload, close the tab, quit), Edit, View
  (panels, breadcrumb, blame, whitespace, splits), Navigate (files, symbols,
  definition, usages, back, next problems and changes), Code (completion, doc, actions,
  rename, format), VCS, Help; right click in the code: definition, usages, doc, actions,
  rename, format, copy, paste, cut. A command started from a menu in insert mode
  first goes back to normal mode (except in classic editing).
- **Mouse**: click in the code (cursor), drag (selection), wheel (code, tree), click in
  the tree, on a tab, on ×, on a symbol of the breadcrumb, on the scroll bar.
- **Clipboard**: the `+` register uses the one of the window (tenor-ui), `*` the primary selection by its tool (§7.3).
- **Closing** the window types `:quit-all`: refused, and said so, as long as a file is not saved
  (the changes of an insert in progress count). When quitting, the servers are stopped.
- **Without a display** (console, ssh without X): `tine: error: --gui: no window can be opened (…)`,
  code 2.
- No exception leaves a listener of the window (§2.1); a drawing that fails keeps the previous
  image and the error is shown in the status bar.
- Tests: `GuiTest` (`gui.keys`: keys of tenor-ui to the names of tine, AltGr included;
  `gui.paint`: the window painted on an image without a display, clicks on the code, a tab, the
  Project panel, a picker, small windows; `gui.partial`: the areas asked for after
  keys, drawn as tenor-ui does (erased, in screen pixels at scales 1, 1.5 and
  2), give the image of a full drawing,
  floating windows included, and a typed character only redraws its line; `gui.classic`:
  classic editing, onedark included).

### 11.16 Welcome and tutorial (`:tutor`) [DONE]

So that a newcomer knows what to type, as the intro of Vim and the `:Tutor` of Neovim.

- **Welcome** (`Editor.welcome`): started without a file (or with a folder), tine opens an empty
  buffer (`openStartScratch`) and draws over it, in the center, the keys to start with: `:tutor`,
  `i`, `esc`, `:w`, `:q`, `space f` and `:help`. It is not
  text of the buffer: nothing in the history. The welcome goes away for good as soon as this buffer has
  text or another one takes the view; it does not come back on a `:new`. Nothing is written to
  disk: it is shown at each start without a file, and `[editor] welcome = false` turns it off.
  In a window (`--gui`), the same drawing, except in classic editing; the screen without a view also offers
  `:tutor`.
- **Tutorial**: `:tutor` opens a copy of `runtime/tutor.txt`, without a file, named `tutor`. It
  can be edited freely: it is never written (`:w` refuses) nor counted as modified (`:q`
  quits it without a question). A second `:tutor` goes back to the copy already open. The files are
  looked for in the runtimes of tine, never in the one of Helix (which has its own `tutor`): both
  `tutor.txt` and `tutor.toml` are needed in the same folder.
- **Content**: 21 short lessons. The basics (moves, insert, select then act,
  lines, undo and repeat, select mode), then the **menus**: a lesson on the box that lists
  the next keys (`space`, `g`, `m`, `]`/`[`, `z`, `C-w`, and the keys that wait for a
  character), then one lesson per menu. Then search, multiple selections, jj/git,
  configuration (menus of your own in `[keys.normal]`, `welcome = false`).
- **Exercises**: a line that starts with `--> `. `runtime/tutor.toml` gives, in the same
  order, the expected line (`result`, without the arrow) and keys that solve it (`keys`). The
  margin shows ✗, then ✓ when the line is right (trailing blanks ignored): `Tutor.mark`, computed
  once per text (a rope never changes), in the column of the diagnostic signs, in the
  colors `diff.plus` and `diff.minus`. The exercises are found again by their order at each
  change: no position to follow, a line added elsewhere shifts nothing. The lessons
  avoid whole-line commands on an exercise line, which would take the arrow away.
- Tests: `TutorTest`. The welcome (shown, cleared, `welcome = false`, invalid value reported), `:tutor`
  (copy, `:w` refused, reopened, `:q`), as many results as `-->` lines, all ✗ at first,
  the `keys` of each exercise replayed until ✓ (and `u` that brings back ✗), and each key or
  command quoted in backquotes in the tutorial that exists in the default keymap.

## 12. Configuration

The format of Helix (TOML 1.0, home-made parser `tine.config.Toml`). The files of Helix can
be copied as they are; what tine does not have yet is reported and ignored. Commented examples:
`examples/config/config.toml` and `examples/config/languages.toml` (Tenor and Go), loaded without
any problem by `ConfigTest`.

```
$XDG_CONFIG_HOME/tine/  (otherwise ~/.config/tine/, or $TINE_CONFIG_DIR for the tests)
  config.toml      theme, [editor], [keys.normal|insert|select]
  languages.toml   [language-server.NAME], [[language]]
  themes/NAME.toml themes (looked for here, then in the runtime/ of tine, then in the one of Helix)
  trusted-roots    roots approved by :lsp-trust
```

- **Only the configuration of the user.** No per-project configuration is read
  (Helix reads `.helix/` in the project): a repository could otherwise start any program
  as a language server. Decision taken; the question is closed.
- Start: `Editor.loadConfig()`. `:config-reload` starts again from the default values, then reads
  the files again: a removed key is therefore forgotten. The servers already started go on.
- Errors: syntax (with the line number), invalid value, unknown or unsupported
  key. The first problem is shown in the status line, the full list with
  `:config-log`. The editor always starts.
- Commands: `:config-reload`, `:config-open`, `:config-log`, `:theme [name]` (without an argument,
  it lists the themes).

config.toml:

- `theme`: a name, or `{ dark, light, fallback }`. In that case, tine takes `dark`.
- Themes:
  - `inherits` (depth 8) and `palette` are merged;
  - colors `#rrggbb`, `#rrggbbaa` (alpha 00: no color), ANSI names, palette names;
  - `modifiers` and `underline { color, style }`;
  - a missing scope takes the longest defined prefix (`keyword.control.import` → `keyword`);
  - layering: syntax color, then `ui.selection(.primary)` / `ui.cursor`, then
    `diagnostic.<severity>`;
  - a `ui.*` scope missing from the theme takes the value of the built-in theme, except `ui.background` and
    `ui.text` (those of the terminal are kept);
  - the 173 themes of Helix load without errors;
  - `runtime/themes/` has eight themes of tine, four families each dark and light: `jetbrains`, `vscode`,
    `zed` and `eclipse` (`-dark`, `-light`). They define every scope the window reads (panels from
    `ui.background`, accent from `ui.statusline.normal`, popups, bufferline, breadcrumb, inlay
    hints, diagnostics), so none falls back on the built-in theme. `tools/themes.py` writes them from one template
    (same scopes, one palette each): `ConfigTest` checks that they load and are dark or light.
- `[editor]`:
  - `scrolloff`, `line-number` (absolute or relative), `cursor-shape {normal, insert, select}`;
  - `completion-timeout` (or `idle-timeout`), `completion-trigger-len`, `auto-completion`;
  - `welcome`: the welcome over the empty buffer at start (§11.16), `true` by default;
  - `auto-pairs` (`tine.core.AutoPairs`, as Helix): `true` by default, the pairs `() {} [] '' ""` and two backquotes; `false` turns them off everywhere; a table `{ '(' = ')', ... }` of single characters gives its own. In insert mode, an opening character typed gets its closing one after the cursor unless a letter or a digit follows (a quote: nor precedes); a closing character typed over the one after the cursor moves over it; backspace between the two deletes both; Enter between them puts the closing one on its own line, at the indentation of the line, and the cursor on a line between, one level deeper. Each cursor on its own; one undo step with what is typed. `:set auto-pairs true|false`;
  - `auto-format = true` (`tine.view.Formatting`, as Helix): `:w`, `:wq`, `:wa`, `:wqa` format a document first when its language also has `auto-format = true`; `:w --no-format` (and the others) writes it as it is. `:format` formats at any time. The formatter of the language (`formatter = { command = "prettier", args = ["--stdin-filepath", "%{buffer_name}"] }` in `languages.toml`: no shell, run in the working folder, the text on its standard input through a file, the text formatted on its standard output, at most 10 s, `%{buffer_name}` the path of the document from the working folder) comes first, else the language server (`textDocument/formatting`, `format` feature), waited for at most 3 s by a write. The text formatted replaces the document by its lines changed only, and in them what differs only (a cursor elsewhere stays on its character; one undo step). A formatter that fails (its exit code, its first line of errors, "not found"), a server that refuses, does not answer or answers for a text changed meanwhile: the document is written as it is, the reason on the status line ("…; written as it is"), and `:wq` does not quit.
  - `[editor.soft-wrap]` (`tine.core.SoftWrap`, as Helix): `enable = false`; on, a line longer than the view goes on over several rows. A row ends after the last blank within `max-wrap = 20` columns of the edge (not in the indentation), else at the edge; when the last row is full, its last word goes to a new row rather than the cell of the line end alone. The rows after the first start with the indentation of the line (none past `max-indent-retain = 40` columns) and `wrap-indicator = "↪ "` (style `ui.virtual.wrap`, else `ui.virtual`); the number of the line, its signs, the fold, the diagnostic at the end and the blame are on its first or last row only. `wrap-at-text-width = true` cuts at `text-width` (`[editor] text-width = 80`, or that of the language) when the view is wider. Inlay hints take their room. With soft-wrap nothing scrolls sideways; the view, `C-e`, `C-y`, `C-d`, `C-u`, the pages, the wheel, `zt` `zz` `zb`, `H` `M` `L` and the mouse count rows; `j`, `k` and the arrows (`move_visual_line_down`/`up`) go to the row below or above, the column in the row kept; `g j`, `g k` go by lines. A diff, a file side by side with its base and an image are never cut. Terminal and window alike. `:set soft-wrap true|false`;
  - `[editor.lsp]`: `enable`, `display-messages`, `auto-signature-help`, `display-inlay-hints`, `highlight-references`.
- `[keys.<mode>]`:
  - a value can be a command (`"move_line_down"`), a typed command (`":write"`), an
    array of commands run one after the other, or a table (submenu, added to the existing menu);
  - key names of Helix (`C-`, `A-`, `S-`, `ret`, `space`, `minus`, `F1`…);
  - `no_op` does nothing;
  - `Commands.NAMES` lists the valid commands, and a test checks that it follows the `switch`.

languages.toml:

- An entry only changes the keys it gives. A new name adds a language; it then needs
  `file-types`, and its grammar has its name by default.
- `[language-server.X]`:
  - `command`, `args`, `environment`, `config`;
  - `config` is sent as `initializationOptions`, then through
    `workspace/didChangeConfiguration`, and serves as the answer to `workspace/configuration`,
    following the section pointed to.
- tenor-lsp:
  - the trusted mode stays decided by `:lsp-trust`: the keys `trusted`, `projects` and
    `serverPath` of `config` are ignored;
  - `config.build` (`driver`, `arguments`, `mainClass`, `checkOnSave`) describes the trusted
    projects.
- `[[language]]`:
  - `name`, `file-types` (extensions, or `{ glob }` limited to `*.ext` and to file names);
  - `roots`, `language-servers` (names, or `{ name, only-features, except-features }`), `grammar`;
  - `comment-token(s)`, `indent { tab-width, unit }`;
  - `auto-pairs` (`true`, `false` or a table, as in `[editor]`): the pairs of the language, used unless `editor.auto-pairs` is `false` (the built-in table: no `'` in Rust, for the lifetimes…).
  - `soft-wrap` (a table, as `[editor.soft-wrap]`, over it) and `text-width`: those of the language.
  - `auto-format` (`false` by default; `true` in the built-in table for many languages, as Helix) and `formatter = { command, args }` (see `[editor] auto-format`).
  - `diagnostic-severity` (`"hint"` by default, `"info"`, `"warning"`, `"error"`): the least severe diagnostic of the language servers kept, as Helix; the others are left out when they arrive (gutter, end of line, `]d`, pickers, counts), also in the picker of the project for the files not open. The marks of the plugins are not filtered.
  - The other known keys of Helix (`rulers`, `word-completion`…) are reported as "not
    supported yet".

## 13. Scripting

[DECIDED] **Scripts and plugins are written in Tenor and run in the process of the editor**
by the script engine of the SDK (`lib/tenor-compiler.folio`, package `tenor.compiler.eval`),
without a C compiler nor LLVM at run time. Since SDK 2026.12.48 a plugin is compiled once into
bytecode, kept on disk, and a hook costs about a microsecond (§13.3). [IN PROGRESS: first
version, `tine.script.Plugins`, §13.5.]

### 13.1 API of the engine (`tenor.compiler.eval`, SDK 2026.12.48)

| Item | Role |
|---------|------|
| `TenorScriptEngine` | Engine: limits, host API (`addApiSource`) and its natives (`registerNative`) |
| `CompiledScript.compile(engine, sources)` | Compiles a plugin (relative path → source) into a self-contained bytecode module, without the AST or the standard library |
| `CompiledScript.load(cacheDir, engine, sources)` | The same through a disk cache (`.tbc`): reloaded without compiling while the sources, the host API and the engine are the same |
| `toBytes` / `fromBytes` | The bytecode as bytes |
| `instantiate()` → `ScriptInstance` | A live, isolated instance: its static fields stay between calls |
| `ScriptInstance.call(class, method, ScriptValue...)` | Calls a static method with typed arguments, returns a `ScriptValue` |
| `ScriptValue` | Typed value: `int64`, `fp64`, `boolean`, `String`, handle (an id of the host), array |
| `ScriptHost.NativeHandler` | A method of the host API, bound by owner and name, with `ScriptValue` arguments |
| `ScriptCompileFailure` / `ScriptDiagnostic` | Compile errors: file, line, column, code, message, in the coordinates of the author |
| `setTimeoutMs`, `setMemoryLimit`, `setOperationLimit`, `cancel()` | Limits, per engine and per instance |
| `evalExpression`, `evalScript`, `evalSource` | The first API (SDK .44): parses everything again at each call, not used |

**Closed isolation by default**: a script has access to nothing (files, network, processes)
beyond what the host exposes. To allow a precise access, the editor exposes a **filtered** host
function, which checks the path or the domain before acting.

**The standard library at compile time.** Compiling needs the standard library of Tenor: since
SDK 2026.12.51 it is embedded in every program that compiles scripts
(`tenor.compiler.eval.EmbeddedLibrary`, D-534), so the tine executable alone compiles plugins; no
`tenor-stdlib.folio` to ship beside it.

### 13.2 Design rules

1. **One engine per plugin** [DONE]: separate variables, limits and state; a plugin does not see
   the others. The user config has its own engine.
2. **Editor API = host functions.** Everything a script sees goes through `ScriptHost`:
   documents and views named by identifiers checked at each call, changes
   only through transactions (consistent undo), never a direct reference to the state (§2.1
   rule 1).
3. **Declared permissions** [PROPOSED]: a plugin declares in a manifest the accesses it
   needs (paths, network domains, external commands); the editor only registers the matching host
   functions, filtered on these values. Agreement of the user at install time.
4. **Limits per context** [DONE]:

   | Context | Timeout | Note |
   |----------|---------|----------|
   | Hook, command, timer, choice of a picker | 1 s | on the thread of the plugin (§13.5): tine does not wait for it |
   | Loading a plugin | 5 s | idem, compiling included |
   | A thread of a plugin (`Threads.start`) | 60 s | |
   | Memory per plugin | 64 MB | |

5. **Interruption**: `cancel()` is tied to an interrupt key of the user
   [PROPOSED: `C-c`] and to the closing of the editor.
6. **Errors** [DONE]: exception, limit exceeded or cancellation → message in the log, never a
   crash. A plugin that fails 3 times in a row is turned off until it is reloaded.
7. **Standard output** of scripts → message log of the editor (`:plugin-log`) [DONE].

### 13.3 State of the engine (measured)

SDK 2026.12.48 answered the requests made on 2026-12-26 (`reports/tenor-scripts-plugins.html`):
compile once and keep the result on disk, standard library not parsed again, state kept
between calls, calls with arguments and a result, typed values, diagnostics at the right line.

| Measure (`-O2` build, plugin of 10 lines, 2 calls to the host per hook) | SDK .44 | SDK .48 |
|-----------------------------------|---------:|---------:|
| First load (compiling) | — | 23 ms |
| Load from the disk cache | — | < 1 ms |
| Call of a hook | 3.6 to 4.4 s | ~1.2 µs |
| Memory of the process | up to 958 MB | 35 MB |
| Static field incremented by 2 calls | 1 (lost) | 2 |

Compiling still takes some tens of milliseconds per plugin, at start or at `:plugin-reload`, only
after a change of the plugin: to move to a background thread if plugins grow (§2.1 rule 6).

Gap of SDK .48, fixed in SDK 2026.12.49 (`reports/tenor-script-stdlib-objets.html`): the
instance methods of the classes of the standard library were not compiled into a script, so
`StringBuilder.append`, `ArrayList.add` and `HashMap.put` failed at the call, and
`StringBuilder.toString()` returned `tenor.lang.StringBuilder@…`. With .49 the 15 cases of the
probe pass, and the examples use `StringBuilder` and `HashMap`. Plugins need SDK .50 or later (§13.6).

Still to check: asynchronous calls (long task started by a script, callback at the end).

### 13.4 Features of the script API
- Register **commands** (callable through the keymap and `:`). [DONE]
- Read/change documents and selections **through transactions** (hence a consistent undo). [DONE: text, insertion at the cursors]
- Subscribe to **hooks**: `on_open`, `on_save`, `on_mode_change`, `on_change`, `on_lsp_attach`… [DONE: `on_change`; §13.6: `onOpen`, `onClose`]
- Show messages, prompts, pickers. [DONE: messages; §13.6: status, picker, marks]
- Run in the main loop, with a **time budget**; long tasks → asynchronous API [§13.6: `Workspace.task`].
- Isolated script errors: they never interrupt the editor. [DONE]

### 13.5 First version (`tine.script.Plugins`) [IN PROGRESS]

The guide for writing plugins, with the whole API and recipes, is `docs/PLUGINS.md`; its code
blocks are compiled by `PluginsTest`. This section is the design.

A plugin is `~/.config/tine/plugins/NAME.tenor`, or a folder `plugins/NAME/` of `.tenor` files
(packages by subfolder). Its class `Plugin` (default package) has `static void load()`, called
at start, which registers the commands and the hooks. Bytecode in `~/.cache/tine/plugins/NAME/`
(`XDG_CACHE_HOME`), one file per plugin: a changed plugin is compiled again and its old file
removed.

**tine never waits for a plugin.** Each plugin runs on a thread of its own
(`tine.script.PluginLoop`, a daemon), which compiles it (or loads it from the cache) and runs its
`load()`: tine starts with its plugins still loading. tine posts to it events (a command, a hook, a
choice of a picker) and goes on: posting costs it about 1 µs (measured), and when the queue of a
plugin is full (4096) the event is dropped, never waited for. The plugin calls `tine.Editor` as
before, but each call is an operation sent back to tine (`tine.script.PluginWire`):

- the actions (`info`, `status`, `insert`, `replace`, `mark`, `open`, `picker`...) return at once;
  tine applies them at its next tick (`Editor.tickWork`, woken by the plugin), 4 ms of them per
  tick, the rest at the next one;
- the reads (`document`, `text`, `line`, `selections`, `setting`...) wait for their answer, given
  at that tick, after the actions sent before them: a plugin reads its own edits.

Measured (65 KB document, -O2): a key to an action of a plugin in tine, 16 µs median; a plugin
that reads the whole document, 0.8 ms, on its thread and not on tine. The positions a plugin gives
(`mark`, `replace`) are of the text it read: tine moves them over the edits made since (keys of the
user while the plugin worked), from the last 256 changes the document keeps
(`Document.mapSince`); a `replace` of a range that those edits touched is not made (logged), a
`mark` too old is dropped (the plugin marks again at the next change). A change hook waits once per
document: while it waits, the next changes post nothing, and the plugin reads the latest text.
Only the queues and their flags are shared between tine and the thread of a plugin, never the
editor nor the instance (a shared instance runs about 2.7 times slower, measured).
removed.

```tenor
import tine.Editor;

public class Plugin {
    static int64 edits = 0;

    public static void load() {
        Editor.command("stamp", "stamp");      // :stamp ARG calls Plugin.stamp(ARG)
        Editor.onChange("changed");            // after each key that changed a document
    }

    public static void stamp(String arg) {
        Editor.insert("[" + arg + "]");        // at every cursor, one undo step
    }

    public static void changed(int64 document) {
        edits = edits + 1;
    }
}
```

API `tine.Editor` (all natives of the host, `Plugins.API`):

| Method | Role |
|---------|------|
| `command(name, method)` | `:name ARG` calls `Plugin.method(String)`; only from `load()`, not a name of tine nor of another plugin |
| `onChange(method)` | `Plugin.method(int64 document)` after the keys that changed the document, one waiting at a time per document; the edits of the plugins do not call them |
| `onOpen(method)`, `onClose(method)` | `Plugin.method(int64 document)` when a document is opened (also those already open at load, and the files of the command line before the first key) or closed (its handle is then invalid) |
| `onFocus(method)` | `Plugin.method(int64 document)` when the current view shows another document (a buffer, a split, a file opened, a view closed; after a key, or at the next tick for a click), and once at load for the current one. Only from `load()` |
| `onKey(method)` | `Plugin.method(String key)` at each key the user presses, changing the text or not, in order: `"MODE KEY"`, MODE `normal`, `insert`, `select`, `picker` or `prompt` (where the key went), KEY as in `[keys]` (`"C-s"`, `"space"`); not the keys a macro replays. No permission: like the project, the keys are the user's own editor. Only from `load()` |
| `onDropped(method)` | `Plugin.method(int64 count)`: tine dropped `count` events of the plugin (keys, hooks, commands, messages of its threads) since the last call, its queue being full (4096); told as soon as the queue has room again. With it, a plugin counts exactly: received + dropped = sent (`PluginsTest`: 6000 keys on a plugin too slow). A command dropped also says so in the status line. Only from `load()` |
| `bind(mode, keys, command)` | Keys of `normal`, `select` or `insert` (`"space T"`, names of `[keys.MODE]`) to a command of the plugin (with its argument: `":NAME ARG"`) or of tine; only from `load()`, and only where the keymap of the user (defaults and `config.toml`) leaves them free: no command on them nor on a shorter part, no key after them; and not when `config.toml` binds that command (`F7 = ":todo"` in `[keys.normal]`): the keys of a plugin are a default, the user chooses others. Else `false`, and `:plugins` says why (`taken`, `the user binds it: normal F7`). Bound again after `:config-reload`, removed by `:plugin-reload` |
| `info(text)`, `error(text)` | Message of the status line |
| `status(text)` | The field of the plugin in the status line (terminal and window), kept until changed; `""` removes it |
| `document()` | Handle of the document of the current view |
| `path(d)`, `length(d)`, `lineCount(d)`, `text(d, from, to)` | Reading, in bytes (D7); an unknown handle fails the call |
| `lineOf(d, offset)`, `lineStart(d, line)`, `lineEnd(d, line)`, `line(d, line)` | Lines (from 0) and their offsets; outside the document fails the call |
| `cursor()` | Byte offset of the primary cursor |
| `selections()` | The selections of the current view, in the order of the text: `[from0, to0, from1, to1, ...]` |
| `insert(text)` | Inserts at every cursor of the current view, through a transaction |
| `replace(d, ranges, texts)` | Replaces ordered, not overlapping ranges of the document of the current view: one transaction, one undo step |
| `open(path, line)` | Opens a file (absolute or relative to the folder of tine) in the current view, the cursor on the line |
| `picker(title, items, method)`, `pickerAdd(picker, items)` | The picker of tine (fuzzy filter): choosing an item calls `Plugin.method(int64 picker, int64 index)` (index in the order given, budget of a command), escape calls nothing; `pickerAdd` adds items while it is open (the chosen one stays chosen), `false` once closed; 100000 items |
| `setting(key, fallback)` | `[plugins.NAME]` of `config.toml`, as text (a list: its items, one per line) |
| `load(key)`, `store(key, value)` | Values kept between sessions in `~/.local/state/tine/plugins/NAME/KEY` (`XDG_STATE_HOME`), 64 KB each; `""` removes |
| `mark(d, from, to, kind, message)`, `clearMarks(d)` | Marks of the plugin: diagnostics of `kind` `error`, `warning`, `info` or `hint`, shown as those of the language servers (gutter, underline, message at the cursor, `]d`, pickers), moved by the edits; `Diagnostic.server` is `plugin:NAME`: never sent to the servers, kept by `:lsp-restart`, removed with the plugin (turned off, `:plugin-reload`); 10000 per document |
| `after(ms, method, value)`, `cancel(timer)` | `Plugin.method(int64 value)` once, after `ms` (0 to one day), on the thread of the plugin: tine has no tick to make for it; the timers due run after the event being handled, in their order; 100 waiting per plugin; `cancel` of a timer run or of another plugin does nothing |

Commands of tine: `:plugins` (state of each plugin, its commands and hooks), `:plugin-log`
(output and errors), `:plugin-reload` (reads them again, state lost). `:help` lists the commands
of the plugins.

The view does not know the engine: it calls the interface `tine.view.Scripts`, which
`tine.term.Main` sets (`Editor.setScripts`); the tests and `--health` have none. Hooks are posted
after the key (`Editor.afterKey`), never inside a change. The tests tick the editor until
`Scripts.idle()` (no event waiting, no operation to apply; their threads may still run). Tests: `PluginsTest` (group
`script.plugins`), which also loads and runs the examples of `examples/plugins/`: `stats` (a
command and a hook that keeps its state; the hook only counts, the command reads the text) and
`lorem` (an argument, an error, an insertion undone in one step) and `todo` (§13.6).

Threads (`tine.Threads`, `tine.script.PluginThreads`). A script cannot make threads: the script
compiler of SDK 2026.12.50 refuses `Thread`, `VirtualThread` and the atomics (natives it does not
support). tine gives them instead:

- `Threads.start(method, arg)` runs `Plugin.method(String arg)` on a virtual thread of a scheduler
  of the plugins (a quarter of the cores, 1 to 4 carriers: the plugins never take every core);
  4 threads of a plugin run at once, the others wait (64 in all).
- A thread has its own engine and instance of the plugin, loaded from the cache on the thread:
  its own static fields, nothing shared with the plugin nor with the other threads. Measured: a
  script whose instance the main loop can reach runs about 2.7 times slower (objects shared
  between threads, §9.5); two instances loaded each on its thread run in parallel at full speed.
- It talks to the plugin by messages: `Threads.post(method, value)` puts `Plugin.method(String
  value)` in the queue of events of the plugin, without tine; while half of that queue is full
  (2048), `post` waits: the other half stays for tine.
- `Editor` fails in a thread; `Workspace` works there. `Threads.post` and `cancelled` fail in the
  plugin.
- Cancelling is cooperative (`Threads.cancel`, the plugin turned off, `:plugin-reload`):
  `Threads.cancelled()` becomes true, every call of `Threads` and `Workspace` of the thread then
  fails, its messages not yet handled are dropped. A loop that calls nothing stops at 60 s: stopping
  it sooner needs `ScriptInstance.cancel()` from another thread, which would share the instance.
- The output of a thread goes to `:plugin-log`; its failure too, and to the status line (not
  counted as a failure of the plugin).

Workspace (`tine.Workspace`): `root()` (the working folder of tine), `files(glob)` (relative,
sorted, `*` and `?` on the name, or on the path when the glob has a `/`; skipped: what the
`.gitignore` files ignore (those of the repository above the root, `.git/info/exclude`, and those
below, with `tine.core.Ignore` as the tree of files), hidden files, `build`, `target` and
`node_modules`; 100000 at most), `read(path)` (relative
to the root or absolute, 16 MB at most; `""` for a file that is not text, as the global search: a
NUL byte in its first 8000 bytes, or not UTF-8). Every plugin reads the project, without a permission.

Next: the user config as a script, compiling in the background.

### 13.6 Target API: the `todo` example [DONE]

To find what plugins miss, `todo` was first written against the API tine should have, before tine
had it; it is now `examples/plugins/todo/` and loads. It marks the `TODO`, `FIXME` and `XXX` of the
open documents after a pause of the keys (a timer), lists those of the project in a picker
(`:todo`, `space T`) filled by a thread, turns them into `DONE(FIXME)` on every selection (`:todo-done`, one undo step; `:todo-toggle`
back and forth) and hides some between sessions (`:todo-hide`). `PluginsTest` runs it on a project of
three files.

| Group | API |
|-------|-----|
| Simple | `lineOf`, `lineStart`, `lineEnd`, `line`; `selections()`; `replace(doc, ranges, texts)`; `status(text)`; `open(path, line)`; `onOpen`, `onClose`; `setting(key, fallback)`; `load` / `store` |
| Marks and timers | `mark` / `clearMarks`, as diagnostics of the plugin; `after` / `cancel`, run on the thread of the plugin |
| Picker and keys | `picker` / `pickerAdd`, the picker of tine; `bind`, a default: where the user's keymap leaves the keys free and does not bind the command |
| Project and threads | `Workspace.root` / `files` / `read`, for every plugin (no permission: a plugin reads the project); `Threads.start` / `post` / `cancelled` / `cancel` / `running` |

Each group is tested by a plugin of `PluginsTest`: `api` (a `:todo-done` on every selection),
`marks` (its `TODO`s 200 ms after the last key), `pick` (`space T`, and `F7` chosen by the user),
`threads` (6 threads, cancel, refusals), then `todo` itself.

Gaps of the script compiler of SDK 2026.12.49 found on the way (tuples and `indexOf`,
`startsWith(prefix, from)`, `splitLiteral`, `parseInt64`, `ArrayList.clear`, syntax errors not
reported as diagnostics; `reports/tenor-script-compilateur-49.html`): fixed in SDK 2026.12.50.

## 14. Performance (goals)

[DECIDED] — targets set from reference measures (see §14.3).

### 14.1 Targets

| Metric | Target |
|----------|-------|
| First display, file of 1,000 lines | **< 15 ms** |
| Syntax highlighting visible after the first display | **< 50 ms** |
| First display, file of 100 MB | **< 100 ms** |
| Handling a key → frame ready (without the terminal) | **p99 < 1 ms**; < 2 ms with tree-sitter reparsing |
| Single line of 10 MB | no freeze; < 16 ms per operation |
| One insert in a file of 100 MB | < 0.05 ms |
| Global replace, ~485,000 occurrences in 100 MB | **< 300 ms** |
| Undo of that replace | **< 20 ms** |
| 1 key with 10,000 selections | < 2 ms (100,000 selections: < 20 ms) |
| Memory | ≤ 1.5 × the size of the file, undo history included |
| CPU at rest | 0%: no wake-up without an event |

"First display" = time between the start of the process and the content of the
file appearing on the screen, LSP excluded.

### 14.2 Design rules

1. **Minimal first display.** It depends only on reading the file and rendering the
   raw text. Tree-sitter grammar, queries, language configuration and LSP are loaded
   **in the background**; highlighting appears as soon as they are ready (§9).
2. **Tree-sitter queries compiled only once.** Kept in memory for the whole session;
   disk cache if the library allows it [OPEN: depends on the implementation language].
3. **Progressive loading of big files.** Beyond 8 MiB, the visible part is read and
   shown first, the rope is built in the background. The document has a "loading" state
   (§3.2) and is highlighted by window meanwhile (§9.3). **[DONE]**
4. **Benchmark in the repository.** Script, generated test files and the comparison with
   Helix / Neovim are part of the project; they run in CI and the build fails if a target of
   §14.1 is no longer met.

### 14.3 Reference measures

Machine: AMD Ryzen 9 3900X, Linux. Helix 25.07.1, Neovim 0.13.0. Files: synthetic Rust
of 1,000 lines (43 KB) and its repetition up to 100 MB (2.4 M lines).

First display (in tmux, cost of the bench of 25 ms subtracted, 10 measures):

| Case | Helix | `nvim --clean` | nvim with user config |
|-----|------:|---------------:|-----------------------------:|
| 1,000 lines | ~236 ms | ~24 ms | ~289 ms |
| 100 MB | ~728 ms | ~177 ms | — |

Operations in Neovim `-u NONE --headless`, file of 100 MB:

| Operation | Time |
|-----------|------:|
| Inserting a character | 0.02 ms |
| 1,000 inserts of a character | 2.3 ms |
| Undo of a small change | 0.9 ms |
| Global `:%s`, ~485,000 replacements | 1,557 ms |
| Undo of that `:%s` | 205 ms |

Reference for the home-made rope (D9): `tenor.tui.model.TextDocument`, same file of 100 MB,
`-O2` build:

| Operation | Time |
|-----------|------:|
| Loading | 156 ms |
| Memory after loading | 142 MB (~1.36 × the file) |
| Inserting a character in the middle | 0.075 ms |
| 1,000 inserts of a character | 24 ms |
| Access to the start of the last line | 0.002 ms |
| Undo | 0.011 ms |
| Snapshot | 0.0005 ms |

`TextDocument` counts its positions in characters (code points), not in bytes.

### 14.4 Benchmark of tine (`tenorc --build --opt-level=2 driver -- bench [FILE]`)

`bench/Bench.tenor` opens the file (by default, a synthetic Tenor file of 100 MB, 3.56 M lines: classes of 1,000 `static uint32 fN(uint32 x)` methods; until 2026-12-29, a synthetic Rust file of 5.25 M lines) in a terminal without a screen (`Pilot`), then measures:
- the opening and the first display;
- the appearance of colors;
- the end of reading;
- a jump to line 1,200,000;
- 50 keys in a function, at 100 ms intervals;
- the memory.

The bench runs without an LSP server: see the note under the tables. `BENCH_LSP=1 ./build/bench FILE` runs it with the servers of the configuration. The measure files are kept in `bench/samples/` (`bench-256k.tenor`, versioned for `pgo`; 2 MB, 7 MB and 100 MB are prefixes of the generated file, not versioned).

Measures of 2026-12-25, `-O2` build, synthetic Rust file of 100 MB:

| Measure | Result | Target §14.1 |
|--------|---------:|------------:|
| First display | 13–15 ms (164 ms before progressive loading) | < 100 ms |
| Colors at the top of the file | ~64 ms after the start (~49 ms after the first display) | < 50 ms after |
| Full reading | 150–170 ms, in the background | — |
| Jump to line 1,200,000 | frame 1 ms, colors 15–19 ms | — |
| Typing: key + colors of the 40 lines around | 1.1–1.25 ms on average | < 2 ms with reparsing |
| Longest slice of the loop while typing | ≤ 4.4 ms | 5 ms |
| Memory (VmHWM) | 188 MB, that is 1.8 × the file | ≤ 1.5 × |

To do: memory still exceeds the target, because of the leaves of the rope and of the runtime. The bench also still has to run in CI and be compared with Helix / Neovim (rule 4).

By size (synthetic Rust):

| File | Typing: average / worst | Longest slice | `z M` | `]f` | Memory |
|--------:|------------------------:|--------------------:|------:|-----:|--------:|
| 256 KB (whole tree) | 0.84 / 7 ms | 3.2 ms | 52 ms | 2 ms | 38 MB |
| 2 MB (window + whole tree) | 0.87 / 3.6 ms | 2.6 ms | 0.5 s | 18 ms | 155 MB |
| 7 MB (window + whole tree) | 0.74 / 3 ms | 2.9 ms while typing; 14 ms once, in the background | 3.2 s | 82 ms | 470 MB |
| 100 MB (window only) | 1.16 / 5.2 ms | 4.4 ms | 45 ms (window) | 10 ms | 189 MB |

- `z M` on 2 and 7 MB: almost all of that time is the Rust `textobjects.scm` query run over the whole file, ~48 ms per 256 KiB in C.
- The 14 ms slice on 7 MB is the last step of the first parse of the whole tree: tree-sitter rebalances 87,000 top-level nodes, and that is atomic.

By size (synthetic Tenor, 2026-12-29, `-O2` build):

| File | Typing: average / worst | Longest slice | `z M` | `]f` | Memory |
|--------:|------------------------:|--------------------:|------:|-----:|--------:|
| 256 KB (whole tree) | 2.7 / 3.5 ms | 28 ms | 40 ms | 0 ms | 73 MB |
| 2 MB (window + whole tree) | 7.9 / 11 ms | 5 ms while typing; 29 ms in the pause | 0.37 s | 0 ms | 117 MB |
| 100 MB (window only) | 17.8 / 36 ms | 3.8 ms | 15.2 s | 7 ms | 199 MB |

- Compared to Rust, typing costs 3 to 15 times more, and `z M` on 100 MB 300 times more. A class of 1,000 methods is a single top-level node of ~160 KiB, which the window must take whole (window of 162 KiB after typing on 100 MB, 90 KiB on 2 MB). To investigate.

**Problem found, outside tree-sitter.** With an LSP server, a full sync (`didOpen`, or a `didChange` of the whole text when the server has just become ready) encodes the whole text as JSON on the main loop. For 7 MB, a key froze for 1 to 3.4 s. Measure of each step (7 MB, rust-analyzer): text → String 8–9 ms, JSON 30 ms, UTF-8 1.5–1.8 ms, writing the `didOpen` into the pipe 9–13 ms. The slow key comes next: the following `didChange`, of 273 bytes, waits 3.4 s in `write`, because the pipe is full until the server has read the 7.5 MB of the `didOpen`. **[DONE]**: each client writes to its server from a separate thread (`LspClient.Writer`), which empties a queue in order. With rust-analyzer on 7 MB, the worst key goes from 3.4 s to 6 ms (average 2.5 ms: the server takes CPU). The `lsp.writer` test uses a fake server that reads nothing for 2 s: sending 3 MB used to block for 2 s before the change.

## 15. Tests

- `core`: unit tests + **property tests** (selection invariants, `apply(invert(cs)) == id`, associative `compose`).
- DSL integration tests: `initial state #[selection]# + keys → expected state`.
- Snapshot rendering tests (grid of cells).
- LSP: integration tests against the **real tenor-lsp** (`LspTest`). They check semantic tokens, diagnostics, `gd`, `C-o`, hover, filtered and accepted completion, undo, then the shutdown in less than 2.5 s. A **fake server** (`FakeLsp`, run as `build/tests fake-lsp`: no other program needed) also checks inlay hints, occurrences under the cursor, progress, and the order of the requests: none of the background while a completion is awaited, no occurrences while typing, the requests in flight cancelled by a change (it can hold the answers of a method, `tine/hold`) (`LspTest.fakeServer`, group `lsp.fake`).
- **What tine sends to the servers** is checked by `LspCheck` (`test/tine/lsp/`), which keeps its own copy of each document from the `didChange` it sees (its own positions, UTF-8 or UTF-16, nothing of `Positions` or `Rope`): in the tests, on every client (`LspClient.tap`), each group of `LspTest` ends with no violation and the copy of the server equal to the text of the editor; `FakeLsp` checks on its side too (`tine/check`). The rules: nothing before the answer to `initialize` and `initialized`, nothing but `exit` after `shutdown`, unique ids, `$/cancelRequest` of a request sent, `didOpen`/`didChange`/`didClose` of documents open (or not) as they should be, versions that grow, no range for a server that takes the whole text, positions in the text and not inside a character, an answer to each request of the server. What the server does wrong is shown, not failed (tenor-lsp up to SDK 2026.12.52 sent `window/workDoneProgress/create` after `shutdown`).
- `build/lspcheck` (`tenorc --build driver -- lspcheck`) does the same in front of a real server, as the `command` of a server in `languages.toml` (`args = ["--log", FILE, "--", "tenor-lsp"]`), and also compares the copy with the file at each `didSave`; `--trace` writes every message there too, with its time in ms (what the editor asks, how long the server takes).
- Highlighting: tree-sitter tests (Rust) and a `Pilot` rendering test that checks the color of a keyword on the screen.

## 16. Milestones

1. **M1 — Core**: rope, selections, ChangeSet, history, moves. Tests only, no UI.
2. **M2 — Minimal editor**: terminal, modes, keymap, open/edit/save, undo.
3. **M3 — Comfort**: full multiple selections, search, registers, splits, pickers, config.
4. **M4 — Tree-sitter**: highlighting, injections, locals, navigation, text objects, indentation, comments, folds, context, rainbow [DONE, §9.2].
5. **M5 — LSP**: diagnostics, completion, goto, hover, rename, format, code actions, symbols [DONE, validated with tenor-lsp].
6. **M6 — Scripting**: runtime, API, hooks [IN PROGRESS: first version, §13.5].
7. **M7 — Images**: show images in the terminal (kitty, sixel, iTerm2, fallback in
   half blocks) [DONE for a view, §11.8; the preview of the picker remains].

---

## Open questions (to handle together)

1. ~~Future Tenor SDK: single compilation, shared stdlib, typed bridge of the script engine~~: done in SDK 2026.12.48 (§13.3).
2. Name of the project (used for the config paths).
3. Non-UTF-8 files in v1?
4. LSP snippets, soft wrap: v1 or later? (The VCS diff in the gutter is done, §11.4.)
5. ~~Per-project config~~: no, only the configuration of the user is read (§12).
6. Scripting language.
7. Keymap: which differences from Helix (§7.1)?
8. Editing during the progressive loading of a big file: **blocked** for now (§3.2), allowed on the part already loaded?
9. ~~Images~~: done with tenor-tui, an open image is a read-only document (§11.8).
