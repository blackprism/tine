# plugins-next: the API that plugins need

`todo/` is a plugin written against the API that tine **should** have, to find what is missing.
It does not load in tine yet. `api/tine/Editor.tenor` and `api/tine/Workspace.tenor` are that
API, where `[DONE]` marks what tine has (`src/tine/script/Plugins.tenor`) and `[NEW]` what is
missing. `PluginsTest` compiles `todo/` against `api/` with the script compiler of the SDK, and
runs its `Task.find`: the target stays valid Tenor as both change.

## todo

The tasks of the project (`TODO`, `FIXME`, `XXX`):

- **marks**: each task of an open document is marked like a diagnostic (gutter, underline,
  message at the cursor), 300 ms after the last key; their count is in the status line;
- **`:todo`**, `space t`: a picker of the tasks; those of the current document at once, the others
  as a background task reads the project;
- **`:todo-done`**: `TODO`, `FIXME`... become `DONE` on the lines of every selection, one undo step;
- **`:todo-hide`**: hides the tasks of the line of the cursor, also in the next sessions
  (`:todo-hide clear` shows them again);
- **settings**: `[plugins.todo] keywords = ["TODO", "FIXME", "XXX"]` in `config.toml`.

## What is missing

| Need of todo | API | Group |
|---|---|---|
| Lines and offsets | `lineOf`, `lineStart`, `lineEnd`, `line` | simple, done |
| Every selection | `selections()` | simple, done |
| Several edits, one undo step | `replace(doc, ranges, texts)` | simple, done |
| Status line field | `status(text)` | simple, done |
| Open a file at a line | `open(path, line)` | simple, done |
| Document events | `onOpen`, `onClose` | simple, done |
| Settings | `setting(key, fallback)` | simple, done |
| State between sessions | `load(key)`, `store(key, value)` | simple, done |
| Keys | `bind(mode, keys, command)` | to design: conflicts with the user's keymap |
| Marks | `mark(doc, from, to, kind, message)`, `clearMarks(doc)` | to design: next to the diagnostics of the language servers, moved by the edits |
| Picker | `picker(title, items, method)`, `pickerAdd` | to design: a callback, items added while it is open |
| Delay after the keys | `after(ms, method, value)`, `cancel(timer)` | to design: budget of a timer, cancellation |
| Files of the project | `Workspace.files(glob)`, `read(path)` | to discuss: permissions (`plugin.toml`) |
| Work longer than 100 ms | `Workspace.task`, `post`, `cancelled`, `cancel` | to discuss: a separate instance on a worker, messages as text |

## Script compiler

SDK 2026.12.49 lacked tuples (`indexOf`), `splitLiteral`, `Numbers.parseInt64`, `ArrayList.clear`
and `removeAt`, read `startsWith(prefix, from)` wrongly and gave syntax errors as exceptions
(`reports/tenor-script-compilateur-49.html`). SDK 2026.12.50 fixes all of them: todo uses them.
