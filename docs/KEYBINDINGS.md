# Keys of tine

Every key of tine, by mode and by context. The default keymap is the one of Helix, with one
deviation: **no key uses Alt** (SPEC §7.1, K2). The commands Helix puts on `A-…` are under
`space` or on `C-…`.

Source: `src/tine/view/Keymap.tenor` (default keymap); the pickers, the prompt, the file
explorer, the completion and the mouse are coded in `Picker`, `Prompt`, `FileTree`/`Editor` and
`term/EditorComponent`. The command name of each key is used to bind it again (see
[Customize](#customize)).

Notation: `C-x` = Ctrl+x, `S-tab` = Shift+Tab, `space` = space bar, `ret` = Enter,
`esc` = Escape. `g g` = `g` then `g`.

## General

- **Count**: in normal or select mode, digits before a command repeat it (`3w`, `10j`, `5G` goes
  to line 5). A `0` alone is not a count.
- **Minor modes**: `g`, `[`, `]`, `m`, `z`, `space`, `C-w` wait for another key. A box at the
  bottom right lists the keys that can follow; an unknown key cancels.
- **Next key awaited**: `f`, `t`, `F`, `T`, `r`, `m i`, `m a`, `m s`, `m d` and `"` wait for a character (`m r` for two);
  `esc` cancels.
- In **select** mode (`v`), the same moves extend the selection instead of moving it. Unless
  stated otherwise, each key of the "normal" tables also works in select mode.

## Normal and select modes

### Moves

| Key | Command | Effect |
|---|---|---|
| `h`, `←` | `move_char_left` | character to the left |
| `l`, `→` | `move_char_right` | character to the right |
| `j`, `↓` | `move_visual_line_down` | line below (the row below when soft-wrap cuts the line) |
| `k`, `↑` | `move_visual_line_up` | line above (the row above when soft-wrap cuts the line) |
| `w` | `move_next_word_start` | start of the next word |
| `b` | `move_prev_word_start` | start of the previous word |
| `e` | `move_next_word_end` | end of the next word |
| `W` | `move_next_long_word_start` | start of the next WORD (separated by blanks) |
| `B` | `move_prev_long_word_start` | start of the previous WORD |
| `E` | `move_next_long_word_end` | end of the next WORD |
| `f` *c* | `find_next_char` | up to the next *c*, included |
| `t` *c* | `find_till_char` | up to just before the next *c* |
| `F` *c* | `find_prev_char` | back to the previous *c*, included |
| `T` *c* | `till_prev_char` | back to just after the previous *c* |
| `home` | `goto_line_start` | start of the line |
| `end` | `goto_line_end` | end of the line |
| `G` | `goto_line` | line *n* (with a count) |
| `C-b`, `pageup` | `page_up` | previous page |
| `C-f`, `pagedown` | `page_down` | next page |
| `C-u` | `page_cursor_half_up` | half a page up |
| `C-d` | `page_cursor_half_down` | half a page down |
| `C-e` | `scroll_down` | scrolls one line down |
| `C-y` | `scroll_up` | scrolls one line up |
| `C-o` | `jump_backward` | previous jump |
| `C-i` | `jump_forward` | next jump |
| `tab` | `jump_forward` | next jump (normal mode only) |

### `g`: go to

| Key | Command | Effect |
|---|---|---|
| `g g` | `goto_file_start` | start of the file (line *n* with a count) |
| `g e` | `goto_last_line` | last line |
| `g h` | `goto_line_start` | start of the line |
| `g l` | `goto_line_end` | end of the line |
| `g s` | `goto_first_nonwhitespace` | first character that is not blank |
| `g t` | `goto_window_top` | top of the window |
| `g c` | `goto_window_center` | middle of the window |
| `g b` | `goto_window_bottom` | bottom of the window |
| `g w` | `goto_word` | a label of two letters on each visible word (the nearest to the cursor first); typing the label selects the word (extends to it in select mode), `esc` cancels; `C-o` comes back |
| `g d` | `goto_definition` | definition (LSP) |
| `g D` | `goto_declaration` | declaration (LSP) |
| `g y` | `goto_type_definition` | definition of the type (LSP) |
| `g i` | `goto_implementation` | implementation (LSP) |
| `g r` | `goto_reference` | references (LSP) |
| `g n` | `goto_next_buffer` | next buffer |
| `g p` | `goto_previous_buffer` | previous buffer |
| `g a` | `goto_last_accessed_file` | the buffer shown before this one in the window (again: back) |
| `g m` | `goto_last_modified_file` | the other buffer changed last |
| `g .` | `goto_last_modification` | where the last change of the buffer ended |
| `g f` | `goto_file` | opens the file whose path is under the cursor (or the selected paths): from the folder of the buffer, then the working folder; `path:line` and `path:line:column` go to that place; `C-o` comes back |
| `g \|` | `goto_column` | column *n* of the line (a count; the first without one) |
| `g j` | `move_line_down` | line below, even when soft-wrap cuts the line (`j` goes by rows) |
| `g k` | `move_line_up` | line above, even when soft-wrap cuts the line |

### `]` and `[`: next and previous

| Next | Previous | Command | Target |
|---|---|---|---|
| `] d` | `[ d` | `goto_next_diag` / `goto_prev_diag` | diagnostic |
| `] D` | `[ D` | `goto_last_diag` / `goto_first_diag` | last / first diagnostic |
| `] g` | `[ g` | `goto_next_change` / `goto_prev_change` | jj/git change |
| `] G` | `[ G` | `goto_last_change` / `goto_first_change` | last / first change |
| `] f` | `[ f` | `goto_next_function` / `goto_prev_function` | function (tree-sitter) |
| `] t` | `[ t` | `goto_next_class` / `goto_prev_class` | class or type |
| `] a` | `[ a` | `goto_next_parameter` / `goto_prev_parameter` | parameter |
| `] c` | `[ c` | `goto_next_comment` / `goto_prev_comment` | comment |
| `] T` | `[ T` | `goto_next_test` / `goto_prev_test` | test |
| `] e` | `[ e` | `goto_next_entry` / `goto_prev_entry` | entry (list, table…) |
| `] x` | `[ x` | `goto_next_xml_element` / `goto_prev_xml_element` | XML element |
| `] p` | `[ p` | `goto_next_paragraph` / `goto_prev_paragraph` | paragraph: `] p` selects the rest of the paragraph and the blank lines after it, `[ p` up to its start (the previous one from its start) |

| Key | Command | Effect |
|---|---|---|
| `] space` | `add_newline_below` | adds an empty line below the selection (*n* with a count); the selection stays |
| `[ space` | `add_newline_above` | adds an empty line above |

### Selections

| Key | Command | Effect |
|---|---|---|
| `x` | `extend_line_below` | selects the line, then the next one |
| `X` | `extend_line_above` | selects the line, then the previous one |
| `%` | `select_all` | the whole file |
| `;` | `collapse_selection` | shrinks each selection to its cursor |
| `,` | `keep_primary_selection` | keeps only the primary selection |
| `C` | `copy_selection_on_next_line` | copies the selection to the next line |
| `(` | `rotate_selections_backward` | primary selection: the previous one |
| `)` | `rotate_selections_forward` | primary selection: the next one |
| `s` | `select_regex` | selects the matches of a regex inside the selections |
| `S` | `split_selection` | splits the selections on a regex |
| `K` | `keep_selections` | keeps the selections that contain the regex |
| `&` | `align_selections` | aligns the selections in columns (the first of each line, then the second…) with spaces before them; one line per selection |
| `_` | `trim_selections` | leaves the blanks out of both ends of each selection (one of blanks only is dropped) |
| `C-↑` | `expand_selection` | grows to the parent node (tree-sitter) |
| `C-↓` | `shrink_selection` | shrinks to the child node |
| `C-→` | `select_next_sibling` | next sibling node |
| `C-←` | `select_prev_sibling` | previous sibling node |

### `m`: matches and text objects

| Key | Command | Effect |
|---|---|---|
| `m m` | `match_brackets` | goes to the matching parenthesis, bracket or brace |
| `m i` *o* | `select_textobject_inner` | selects the inside of the object *o* |
| `m a` *o* | `select_textobject_around` | selects the object *o* with its edges |
| `m s` *c* | `surround_add` | puts the pair of *c* around each selection (`(` or `)`: `( )`; `[ ] { } < > « » “ ” ‘ ’` likewise; any other character on both sides), then selects it |
| `m d` *c* | `surround_delete` | deletes the pair of *c* around each selection (`m`: the closest pair; a count: the *n*th level) |
| `m r` *c* *d* | `surround_replace` | replaces the pair of *c* around each selection by the pair of *d* |

Objects *o*:

| *o* | Object |
|---|---|
| `w` | word |
| `W` | WORD |
| `p` | paragraph |
| `(` `)` `[` `]` `{` `}` `<` `>` | pair of delimiters |
| `"` `'` `` ` `` | quotes |
| `m` | nearest pair |
| `g` | jj/git change |
| `f` | function (tree-sitter) |
| `t` | class or type (tree-sitter) |
| `a` | argument (tree-sitter) |
| `c` | comment (tree-sitter) |
| `T` | test (tree-sitter) |
| `e` | entry (tree-sitter) |
| `x` | XML element (tree-sitter) |
| another character | pair of that character (`m i *`, `m a +`) |

### Editing

| Key | Command | Effect |
|---|---|---|
| `i` | `insert_mode` | inserts before the selection |
| `a` | `append_mode` | inserts after the selection |
| `I` | `insert_at_line_start` | inserts at the start of the line |
| `A` | `insert_at_line_end` | inserts at the end of the line |
| `o` | `open_below` | new line below |
| `O` | `open_above` | new line above |
| `d` | `delete_selection` | deletes (into the `"` register) |
| `c` | `change_selection` | deletes, then goes to insert mode |
| `y` | `yank` | copies |
| `p` | `paste_after` | pastes after |
| `P` | `paste_before` | pastes before |
| `R` | `replace_with_yanked` | replaces the selection by the copy |
| `r` *c* | `replace` | replaces each character by *c* |
| `u` | `undo` | undoes |
| `U` | `redo` | redoes |
| `>` | `indent` | indents |
| `<` | `unindent` | unindents |
| `J` | `join_selections` | joins the lines |
| `~` | `switch_case` | switches the case |
| `` ` `` | `switch_to_lowercase` | puts in lowercase |
| `.` | `repeat_last_change` | repeats the last change |
| `"` *r* | `select_register` | chooses the register *r* for the next command |

Registers: `"` (default), `a`…`z`, `+` (system clipboard), `*` (primary selection), `/` (last search), `_` (black hole).
`y`, `d`, `c` also copy to the system clipboard, and `p` pastes what another program copied (`[editor] yank-to-clipboard = false`: they stay inside tine, as in Helix); `[editor] clipboard-provider`: how (SPEC §7.3).
`"` alone opens a menu of the registers and of their history (SPEC §7.2).

The paste of the terminal (Ctrl+Shift+V) inserts the text at the cursor in insert mode, and puts it before the selection (as `P`) in normal mode.

### Shell

| Key | Command | Effect |
|---|---|---|
| `\|` | `shell_pipe` | gives each selection to a shell command, replaced by its output |
| `!` | `shell_insert_output` | puts the output of a shell command before each selection |
| `$` | `shell_keep_pipe` | keeps the selections for which the command succeeds (exit code 0) |

The command runs in `/bin/sh -c`, in the working folder, while tine waits (30 s at most). A
command that fails (exit code other than 0) changes nothing and shows its first line of errors.
When the selection does not end with a line end, the last line end of the output is dropped
(`!date`, `| tr a-z A-Z` on a word). The same as commands: `:pipe`, `:pipe-to`, `:insert-output`,
`:append-output`; `:sh` (`:run-shell-command`) shows the output (a popup when it has several lines).

### Search

| Key | Command | Effect |
|---|---|---|
| `/` | `search` | searches forward |
| `?` | `rsearch` | searches backward |
| `n` | `search_next` | next match |
| `N` | `search_prev` | previous match |
| `*` | `search_selection` | searches the selected text |

### Modes

| Key | Command | Effect |
|---|---|---|
| `v` | `select_mode` | select mode (in select mode: back to normal mode) |
| `esc` | `normal_mode` | normal mode |
| `:` | `command_mode` | command line (`:w`, `:q`…) |

### `z`: view and folds

| Key | Command | Effect |
|---|---|---|
| `z z` | `align_view_center` | centers the line of the cursor |
| `z t` | `align_view_top` | puts the line at the top |
| `z b` | `align_view_bottom` | puts the line at the bottom |
| `z c` | `fold_close` | folds |
| `z o` | `fold_open` | unfolds |
| `z a` | `fold_toggle` | folds or unfolds |
| `z R` | `fold_open_all` | unfolds everything |
| `z M` | `fold_close_all` | folds everything |

### `space`: pickers, LSP, and the commands on Alt in Helix

| Key | Command | Effect |
|---|---|---|
| `space f` | `file_picker` | file picker |
| `space b` | `buffer_picker` | buffer picker |
| `space e` | `file_explorer` | shows the file explorer and gives it the keys; when it has them already, hides it |
| `space q` | `close_file_explorer` | hides the file explorer, from the text as from the explorer (the keys go back to the text) |
| `space /` | `global_search` | search in all the files |
| `space s` | `symbol_picker` | symbols of the document (LSP) |
| `space d` | `diagnostics_picker` | diagnostics (LSP) |
| `space D` | `workspace_diagnostics_picker` | diagnostics of the whole project (LSP: open files and those the servers checked) |
| `space G` | `toggle_inline_blame` | switches the inline blame on or off (jj or git): who changed the line last, after it; `:blame` gives the details in the status line |
| `space g` | `vcs_diff` | jj (or git) changes: the explorer shows only the changed files, with the diff of the file chosen (see [File explorer](#file-explorer)) |
| `space k` | `hover` | documentation under the cursor (LSP) |
| `space r` | `rename_symbol` | renames the symbol (LSP) |
| `space a` | `code_action` | code actions (LSP) |
| `space h` | `select_references_to_symbol_under_cursor` | selects the references of the symbol |
| `space J` | `join_selections_space` | joins the lines, then selects the spaces put between them (Helix `A-J`) |
| `space \|` | `shell_pipe_to` | gives each selection to a shell command, its output ignored (Helix `A-\|`) |
| `space !` | `shell_append_output` | puts the output of a shell command after each selection (Helix `A-!`) |
| `space c` | `toggle_comments` | comments or uncomments |
| `space C` | `toggle_block_comments` | block comment |
| `space y` | `yank_to_clipboard` | copies to the system clipboard |
| `space p` | `paste_clipboard_after` | pastes the clipboard after |
| `space P` | `paste_clipboard_before` | pastes the clipboard before |
| `space R` | `replace_selections_with_clipboard` | replaces with the clipboard |
| `space u` | `earlier` | goes back in the history (in time) |
| `space U` | `later` | goes forward in the history |
| `space ;` | `flip_selections` | swaps anchor and cursor (Helix `A-;`) |
| `space ,` | `remove_primary_selection` | removes the primary selection (Helix `A-,`) |
| `space X` | `extend_to_line_bounds` | extends to whole lines |
| `space v` | `copy_selection_on_prev_line` | copies the selection to the line above (Helix `A-C`) |
| `space l` | `split_selection_on_newline` | splits at the ends of lines (Helix `A-s`) |
| `space K` | `remove_selections` | removes the selections that contain the regex (Helix `A-K`) |
| `space -` | `merge_selections` | merges into one selection (Helix `A--`) |
| `space _` | `merge_consecutive_selections` | merges those that touch (Helix `A-_`) |
| `space o` | `expand_selection` | grows to the parent node (Helix `A-o`) |
| `space i` | `shrink_selection` | shrinks to the child node (Helix `A-i`) |
| `space n` | `select_next_sibling` | next sibling node (Helix `A-n`) |
| `space N` | `select_prev_sibling` | previous sibling node (Helix `A-p`) |
| `space A` | `select_all_siblings` | all the sibling nodes |
| `space I` | `select_all_children` | all the child nodes |
| `space B` | `move_parent_node_start` | start of the parent node |
| `space E` | `move_parent_node_end` | end of the parent node |

`C-c` (`toggle_comments`) comments too.

### `C-w`: windows

| Key | Command | Effect |
|---|---|---|
| `C-w w`, `C-w C-w` | `rotate_view` | next window |
| `C-w W` | `rotate_view_reverse` | previous window |
| `C-w h`, `C-w C-h`, `C-w ←` | `jump_view_left` | window to the left (or file explorer) |
| `C-w j`, `C-w C-j`, `C-w ↓` | `jump_view_down` | window below |
| `C-w k`, `C-w C-k`, `C-w ↑` | `jump_view_up` | window above |
| `C-w l`, `C-w C-l`, `C-w →` | `jump_view_right` | window to the right |
| `C-w H` | `swap_view_left` | swaps with the window to the left |
| `C-w J` | `swap_view_down` | swaps with the window below |
| `C-w K` | `swap_view_up` | swaps with the window above |
| `C-w L` | `swap_view_right` | swaps with the window to the right |
| `C-w t`, `C-w C-t` | `transpose_view` | switches vertical and horizontal splits |
| `C-w v`, `C-w C-v` | `vsplit` | splits vertically |
| `C-w s`, `C-w C-s` | `hsplit` | splits horizontally |
| `C-w f` | `goto_file_hsplit` | opens the file under the cursor in a horizontal split |
| `C-w F` | `goto_file_vsplit` | opens the file under the cursor in a vertical split |
| `C-w n v`, `C-w n C-v` | `vsplit_new` | new scratch buffer in a vertical split |
| `C-w n s`, `C-w n C-s` | `hsplit_new` | new scratch buffer in a horizontal split |
| `C-w q`, `C-w C-q` | `wclose` | closes the window (or hides the file explorer if focused) |
| `C-w o`, `C-w C-o` | `wonly` | keeps only this window |

## Insert mode

**Pairs** (`[editor] auto-pairs`, on by default as in Helix): typing `(` `[` `{` `"` `'` or a backquote also
puts its closing character after the cursor, unless a letter or a digit follows (for a quote: nor
precedes); typing the closing character over it only moves over it; `backspace` between the two
deletes both; `ret` between them puts the closing one on its own line and the cursor on an indented
line between. `:set auto-pairs false` turns them off; a language may have its own (`languages.toml`).

| Key | Command | Effect |
|---|---|---|
| `esc` | `normal_mode` | back to normal mode |
| `backspace`, `C-h` | `delete_char_backward` | deletes the character before |
| `del`, `C-d` | `delete_char_forward` | deletes the character after |
| `ret`, `C-j` | `insert_newline` | new line |
| `tab` | `insert_tab` | tab or indentation |
| `C-w` | `delete_word_backward` | deletes the word before |
| `C-u` | `kill_to_line_start` | deletes up to the start of the line |
| `C-k` | `kill_to_line_end` | deletes up to the end of the line |
| `C-x` | `completion` | opens the completion (LSP) |
| `C-s` | `signature_help` | signature help (LSP) |
| `←` `→` `↑` `↓` | `move_char_*`, `move_line_*` | moves the cursor |
| `home` | `goto_line_start` | start of the line |
| `end` | `goto_line_end_newline` | end of the line |

### Completion list open

| Key | Effect |
|---|---|
| `C-n`, `↓`, `tab` | next item |
| `C-p`, `↑`, `S-tab` | previous item |
| `ret` | accepts the item chosen |
| `C-e` | closes the list |
| a character that is not of a word | closes the list and is inserted |

## Popups (documentation, signature)

A popup closes at the next key, which keeps its effect. A fixed popup (signature in insert mode)
closes with `esc` or when leaving insert mode.

## Prompt (`:`, `/`, `?`, rename, names in the explorer)

| Key | Effect |
|---|---|
| `ret` | validates |
| `esc`, `C-c` | cancels |
| `←`, `C-b` | character to the left |
| `→`, `C-f` | character to the right |
| `home`, `C-a` | start |
| `end`, `C-e` | end |
| `backspace`, `C-h` | deletes before |
| `del`, `C-d` | deletes after |
| `C-u` | deletes up to the start |
| `C-k` | deletes up to the end |
| `C-w` | deletes the word before |
| `↑`, `C-p` | the previous line of the history that starts with what is typed (`:`, `/` and `?` together, `s`, `S`…; not rename nor the explorer) |
| `↓`, `C-n` | the next one; after the newest, the line typed |
| `C-r` | searches back in the history (as bash): what is typed is searched in the lines, `C-r` again an older one, `ret` runs the line found, `esc` keeps it to change it, `C-g` gives back the line from before |
| `tab`, `S-tab` | (`:` only) chooses the next, the previous item of the menu shown above the line, as the completion in the text: the line does not change yet |
| `↓` `C-n`, `↑` `C-p` | once an item is chosen: the next, the previous one (before, the history) |
| `ret` | an item chosen: puts it in place of the word before the cursor (the menu then follows: a folder, its files); none: runs the line |
| `C-e` | an item chosen: closes the menu |

The history is kept between sessions in `$XDG_STATE_HOME/tine/history` (`~/.local/state/tine/history`), 500 lines per kind, a line run again moved last.

The command line completes, in a menu above it as soon as something is typed: the names of the commands (those of tine and of the plugins), then their argument: the files for `:open` `:edit` `:write` `:wq` `:vsplit` `:hsplit` `:diff` (and `all`), the folders for `:cd`, the themes for `:theme`, the options of `:set` and their values. The items that start with the word come first (folders before files, by name), then those that match it as in the pickers; the hidden names only after a `.`.

## Pickers (`space f`, `space b`, `space s`, `space d`, `space D`, `space /`, `"`, choice of a folder…)

The text typed filters the list (fuzzy search), except in `space /` where it is the text searched.

| Key | Effect |
|---|---|
| `ret` | opens or chooses the item |
| `esc`, `C-c` | closes |
| `↓`, `C-n`, `tab` | next item |
| `↑`, `C-p`, `S-tab` | previous item |
| `←`, `C-b` / `→`, `C-f` | cursor in the query |
| `home`, `C-a` / `end`, `C-e` | start / end of the query |
| `backspace`, `C-h` / `del`, `C-d` | deletes before / after |
| `C-u` / `C-k` | deletes up to the start / the end |
| `C-r` | `space /` and `/` of the explorer: switches from text to regex, and back |

## File explorer

`space e` shows the explorer and gives it the keys; when it has the keys already, it hides it. From the view of the changes (`space g`), it goes back to the explorer of all the files. In the explorer, `space …`, the `C-…` keys and
`:` keep their usual role.

| Key | Effect |
|---|---|
| `j`, `↓` | next line |
| `k`, `↑` | previous line |
| `g`, `home` | first line |
| `G`, `end` | last line |
| `l`, `→` | opens the folder or goes into it; opens the file |
| `ret` | opens or closes the folder; opens the file |
| `h`, `←` | closes the folder or goes up to the parent |
| `R` | reads the folders again |
| `.` | shows or hides the hidden files (`.name`) and those the `.gitignore` files ignore |
| `c` | shows only the changed files (jj, or git), or all the files again |
| `a` | new file or folder (a name that ends with `/` makes a folder) |
| `r` | renames |
| `m` | moves to a folder |
| `d` then `y` | deletes for good (another key cancels) |
| `y` | copies the item |
| `x` | cuts the item |
| `p` | pastes into the folder chosen |
| `/` | searches in the folder chosen |
| `esc` | gives the keys back to the text |
| `q` | hides the explorer (from the text: `space q`) |

### Changes (`space g` or `c` in the explorer)

The explorer shows only the files changed against `@-` (jj) or `HEAD` (git, the untracked files
counted as added), in their folders, with their change on the right: `A` added (green), `M`
modified (yellow), `D` deleted (red), `R` renamed. The diff of the file chosen is shown in the view
at each move.

| Key | Effect |
|---|---|
| `j`, `k`… | chooses another file: its diff is shown |
| `ret` | gives the keys to the diff |
| `l`, `→` | opens the file |
| `R` | asks jj or git for the list again |
| `c` | goes back to all the files |

In a diff (read-only), `ret` opens the file at the line under the cursor (for a removed line, the
line that follows it); `C-o` goes back to the diff. `:diff` shows the diff of the current file,
`:diff all` the one of the whole repository, `:diff path` the one of a file.

The diff is unified (as `jj diff --git`) or side by side: `[editor.diff] layout = "side-by-side"`
in `config.toml`, or `:set diff-layout side-by-side` (or `unified`). Side by side, the base
version is on the left and the current file on the right, each whole without filler lines; bands
between the two join each changed block to its place on the other side, and the shorter side
waits while a block added or removed is scrolled through. The diff of the whole repository
(`:diff all`) stays unified.

## Mouse

On by default (`editor.mouse = false` leaves the mouse to the terminal).

| Action | Effect |
|---|---|
| click in the text | places the cursor |
| double click in the text | selects the word |
| click in the explorer | chooses and opens |
| click on a tab of the bufferline | shows that buffer |
| click on a symbol of the breadcrumb | puts the cursor on its name |
| middle click on a tab | closes that buffer (not when it has changes not saved) |
| wheel | scrolls the text or the explorer by 3 lines (the other way with `editor.natural-scroll = true`) |

## Customize

In `~/.config/tine/config.toml`, in the format of Helix, tables `[keys.normal]`, `[keys.select]`
and `[keys.insert]`. A key can be given a command name, a typed command (`":w"`), a list of
commands run one after the other, or a table that becomes a minor mode:

```toml
[keys.normal]
C-s = ":w"
Q = ["select_all", "yank"]

[keys.normal.space.w]
w = ":w"
q = ":q"
```

Key names: a character (`a`, `A`, `%`), or `backspace`, `space`, `ret`, `left`, `right`, `up`,
`down`, `home`, `end`, `pageup`, `pagedown`, `tab`, `del`, `ins`, `esc`, `F1`…`F12`, `minus`
(for `-`). Prefixes: `C-` (Ctrl), `A-` (Alt), `S-` (Shift; `S-a` is `A`). An unknown key or
command is reported at start.
