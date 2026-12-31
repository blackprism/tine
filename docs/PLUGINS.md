# Writing plugins for tine

A plugin is a small program in Tenor that tine compiles and runs in its own
process. It can add commands and keys, react to what the user types, mark ranges of text, open
pickers, edit documents, read the project and run work on threads.

This guide starts with a first plugin, explains how plugins run, then gives the whole API and some
recipes. The examples of `examples/plugins/` (`stats`, `lorem`, `todo`) use everything described here.

- [A first plugin](#a-first-plugin)
- [How a plugin runs](#how-a-plugin-runs)
- [API: tine.Editor](#api-tineeditor)
- [API: tine.Threads](#api-tinethreads)
- [API: tine.Workspace](#api-tineworkspace)
- [Limits](#limits)
- [Recipes](#recipes)
- [Debugging](#debugging)
- [What a script cannot do](#what-a-script-cannot-do)

## A first plugin

Create `~/.config/tine/plugins/hello.tenor`:

```tenor
import tine.Editor;

public class Plugin {
    public static void load() {
        Editor.command("hello", "hello");     // :hello ARG calls Plugin.hello(ARG)
    }

    public static void hello(String arg) {
        Editor.info("hello " + (arg.isEmpty() ? "world" : arg));
    }
}
```

In tine, run `:plugin-reload` (or restart tine), then `:hello` or `:hello you`.

- A plugin is a file `plugins/NAME.tenor`, or a folder `plugins/NAME/` of `.tenor` files (a
  subfolder is a package). `NAME` is its name in `:plugins`, in the log and in `[plugins.NAME]`.
- Its class `Plugin`, in the default package, has `public static void load()`. tine calls it once:
  it registers what the plugin does (commands, hooks, keys). The other methods are called by tine
  when what they were registered for happens.
- The static fields keep their values from one call to the next, until `:plugin-reload` or the
  end of tine.
- `System.out.println` goes to `:plugin-log`: the simplest way to see what a plugin does.

To try the examples: `mkdir -p ~/.config/tine/plugins && cp -r examples/plugins/* ~/.config/tine/plugins/`.

Compiling a plugin needs the standard library of Tenor, `tenor-stdlib.folio`, beside the tine
executable (the build puts it in `build/`) or in `TENOR_STDLIB`. The bytecode is kept in
`~/.cache/tine/plugins/NAME/` (`XDG_CACHE_HOME`): the next starts load it without compiling, until
the plugin changes.

## How a plugin runs

**tine never waits for a plugin.** Each plugin runs on a thread of its own, which compiles it and
runs `load()`; tine starts without waiting for its plugins. When something happens (a command, a
key, a hook), tine puts an event in the queue of the plugin and goes on. The plugin handles its
events one at a time, in order.

So a plugin may take its time: a slow plugin delays only itself, never the typing.

**Its calls of `Editor` go back to tine.** tine applies them at its next tick, usually within a
millisecond:

- The actions (`info`, `status`, `insert`, `replace`, `mark`, `open`, `picker`...) return at once,
  and take effect a moment later. Do not expect `Editor.info` to be visible while your method still
  runs.
- The reads (`document`, `text`, `line`, `selections`, `setting`...) wait for their answer. They are
  answered after the actions sent before them: a plugin that replaces some text then reads it sees
  its own edit.

**The user may type while the plugin works.** The offsets a plugin gives to `mark` and `replace`
are those of the text it read. tine moves them over the edits made since. A `replace` of a range
the user changed in between is not made (it is logged): the plugin was replacing text it did not
see.

**Documents are handles.** A document is an `int64` handle (`Editor.document()`, the argument of the
hooks). A handle of a closed document makes the call fail. Offsets are in bytes of UTF-8, lines
count from 0.

**Hooks of a change are grouped; keys are not.**

- `onChange` tells that a document changed. While one call waits in the queue of the plugin, the
  next changes of that document post nothing: the plugin reads the latest text when its turn
  comes. Ten keys typed fast may be one call. That is what a linter, a counter of words or todo
  wants.
- `onKey` gets every key, in order, with its name. Use it to count keys or react to one.

**tine drops events rather than wait.** If a plugin is 4096 events behind, tine drops the next
ones, logs it once, and tells the plugin how many with `onDropped`. A plugin that keeps up never
sees it.

**Failures stop the plugin, not tine.** An exception or a time limit fails the call: it is shown in
the status line and logged. After 3 failures in a row the plugin is turned off until
`:plugin-reload`; the other plugins go on.

## API: tine.Editor

`import tine.Editor;` Every method is static.

### Registering (only from `load()`)

| Method | What it does |
|--------|--------------|
| `command(String name, String method)` | `:name ARG` calls `Plugin.method(String arg)`; `arg` is `""` without argument. Not a name of tine nor of another plugin |
| `bind(String mode, String keys, String command)` | Binds keys of `"normal"`, `"select"` or `"insert"` to a command of this plugin (`"todo"`, `"todo all"`) or of tine (`"goto_next_function"`). Only where the keymap of the user leaves them free, and not when the user binds that command in `config.toml`: the keys of a plugin are a default. Returns false when not bound; `:plugins` says why |
| `onChange(String method)` | `Plugin.method(int64 document)` after the keys that changed a document; grouped (see above). The edits of the plugins do not call it |
| `onOpen(String method)` | `Plugin.method(int64 document)` when a document is opened; at load, once for each document already open |
| `onClose(String method)` | `Plugin.method(int64 document)` when a document is closed; its handle is no longer valid |
| `onFocus(String method)` | `Plugin.method(int64 document)` when the current view shows another document (a buffer, a split, a file opened or closed, a click); at load, once for the current one |
| `onKey(String method)` | `Plugin.method(String key)` at each key the user presses, changing the text or not: `"MODE KEY"`, MODE `normal`, `insert`, `select`, `picker` or `prompt` (where the key went), KEY as in `[keys]` of `config.toml` (`"C-s"`, `"space"`, `"a"`). Not the keys a macro replays |
| `onDropped(String method)` | `Plugin.method(int64 count)`: tine dropped `count` events of this plugin since the last call (keys, hooks, commands, messages of its threads). Received + dropped = sent |

Key names are those of `[keys]` in `config.toml`: see `docs/KEYBINDINGS.md`. Several keys are
separated by spaces (`"space t"`).

### Messages and status

| Method | What it does |
|--------|--------------|
| `info(String text)` | A message in the status line |
| `error(String text)` | An error in the status line |
| `status(String text)` | The field of this plugin in the status line, kept until changed; `""` removes it |

### Reading documents

| Method | Returns |
|--------|---------|
| `document()` | The document of the current view |
| `path(d)` | Its file, or `""` for a buffer without a file |
| `length(d)` | Its length, in bytes |
| `lineCount(d)` | Its number of lines |
| `text(d, from, to)` | The text between two byte offsets |
| `line(d, n)` | The text of line `n`, without its line break |
| `lineOf(d, offset)` | The line of a byte offset |
| `lineStart(d, n)`, `lineEnd(d, n)` | The offsets where line `n` starts, and ends before its line break |
| `cursor()` | The offset of the primary cursor of the current view |
| `selections()` | The selections of the current view, in the order of the text: `[from0, to0, from1, to1, ...]` |

An offset or a line outside the document fails the call.

### Editing

| Method | What it does |
|--------|--------------|
| `insert(String text)` | Inserts at every cursor of the current view; one step of undo |
| `replace(d, int64[] ranges, String[] texts)` | Replaces ranges of the document of the current view: `ranges` is `[from0, to0, from1, to1, ...]`, ordered and not overlapping, `texts` their new texts; one step of undo for all |
| `open(String path, int64 line)` | Opens a file (absolute, or relative to the folder of tine) in the current view, the cursor on `line` |

### Marks

| Method | What it does |
|--------|--------------|
| `mark(d, from, to, String kind, String message)` | Marks a range: `kind` is `"error"`, `"warning"`, `"info"` or `"hint"`. Shown as the diagnostics of the language servers (gutter, underline, message at the cursor, `]d`); moved by the edits; kept by `:lsp-restart`; removed with the plugin. 10000 per document |
| `clearMarks(d)` | Removes the marks of this plugin from a document |

### Pickers

| Method | What it does |
|--------|--------------|
| `picker(String title, String[] items, String method)` | Opens the picker of tine (fuzzy filter as you type). Choosing an item calls `Plugin.method(int64 picker, int64 index)`, `index` in the order given; escape calls nothing. Returns the picker. 100000 items |
| `pickerAdd(int64 picker, String[] items)` | Adds items while that picker is open (the chosen one stays chosen); false once it is closed: stop sending |

### Timers

| Method | What it does |
|--------|--------------|
| `after(int64 ms, String method, int64 value)` | Calls `Plugin.method(int64 value)` once, after `ms` (0 to one day). Returns the timer. 100 waiting per plugin |
| `cancel(int64 timer)` | Cancels a timer of this plugin that has not run yet; nothing otherwise |

### Settings and state

| Method | What it does |
|--------|--------------|
| `setting(String key, String fallback)` | `key` of `[plugins.NAME]` in `config.toml`, as text; a list gives its items, one per line; `fallback` when absent |
| `load(String key)` | A value kept between sessions, `""` when absent |
| `store(String key, String value)` | Keeps a value between sessions, in `~/.local/state/tine/plugins/NAME/KEY` (`XDG_STATE_HOME`); 64 KB; `""` removes it. Keys: letters, digits, `.`, `_`, `-` |

```toml
[plugins.todo]
keywords = ["TODO", "FIXME", "XXX", "HACK"]
```

## API: tine.Threads

`import tine.Threads;` For work too long to hold the plugin: reading many files, computing. A
script cannot create threads itself; tine gives these.

| Method | What it does |
|--------|--------------|
| `start(String method, String arg)` | Runs `Plugin.method(String arg)` on a thread; returns the thread. At most 4 threads of a plugin run at once: the next ones wait their turn, in order. At most 64 started and not ended (4 running, 60 waiting): beyond, `start` fails. Not from a thread |
| `post(String method, String value)` | From a thread: `Plugin.method(String value)` in the plugin, in order. 1 MB per message |
| `cancelled()` | From a thread: whether the plugin cancelled it. Check it in long loops |
| `cancel(int64 thread)` | Cancels a thread: one waiting never runs; its messages not yet handled are dropped |
| `running(int64 thread)` | Whether a thread waits or runs |

**A thread has its own instance of the plugin.** Its static fields are not those of the plugin
nor of the other threads: give it what it needs in `arg`, and send results back with `post`. This
keeps the threads truly parallel.

From a thread, `Editor` fails (read the documents in the plugin, before `start`); `Workspace`
works.

Cancelling is cooperative: once cancelled, `cancelled()` is true and every call of `Threads` and
`Workspace` in that thread fails. A loop that calls nothing is stopped by the time limit of the
thread.

## API: tine.Workspace

`import tine.Workspace;` The project: the working folder of tine. Works in the plugin and in its
threads; no permission is needed.

| Method | What it does |
|--------|--------------|
| `root()` | The folder of the project |
| `files(String glob)` | The files under the root, relative, sorted. `glob` matches the name (`"*.rs"`), or the path when it has a `/` (`"src/*.rs"`); `"*"` for all; `*` and `?`. Skipped: what the `.gitignore` files ignore, hidden files, `build`, `target`, `node_modules`. 100000 at most |
| `read(String path)` | The text of a file, relative to the root or absolute; 16 MB at most. `""` for a file that is not text (a NUL byte in its first 8000 bytes, or not UTF-8) |

`read` reads the disk: a document open with unsaved edits is read as saved. Use `Editor.text` for
open documents.

## Limits

| What | Limit |
|------|-------|
| `load()` | 5 s |
| Any other call (command, hook, timer, choice of a picker, message of a thread) | 1 s |
| A thread | 60 s |
| Memory | 64 MB per plugin, and per thread |
| Failures in a row before the plugin is turned off | 3 |
| Events waiting for a plugin | 4096 (then dropped, see `onDropped`) |
| Messages of threads waiting | 2048 (then `post` waits) |
| Threads of a plugin | 4 running at once; 64 started and not ended (the 60 others wait) |
| Threads of all plugins | 1024 running at once |

The threads of all plugins share a quarter of the cores (1 to 4): plugins never take the whole
machine.

## Recipes

### Work after a pause of the keys

Reading a whole document at every change is wasted while the user types. Start a timer at each
change and cancel the previous one: it runs once the keys stop.

```tenor
static Map<int64, int64> timers = new HashMap<int64, int64>(Equalities.forInt64());

public static void load() {
    Editor.onOpen("opened");
    Editor.onChange("changed");
}

public static void opened(int64 doc) {
    schedule(doc, 0);
}

public static void changed(int64 doc) {
    schedule(doc, 300);
}

static void schedule(int64 doc, int64 ms) {
    if (timers.containsKey(doc)) {
        Editor.cancel(timers.get(doc));
    }
    timers.put(doc, Editor.after(ms, "refresh", doc));
}

public static void refresh(int64 doc) {
    timers.remove(doc);
    Editor.clearMarks(doc);
    String text = Editor.text(doc, 0, Editor.length(doc));
    // ... Editor.mark(doc, from, to, "warning", "...") for what you find
}
```

### A picker filled by a thread

Open the picker at once with what is cheap, then let a thread read the rest and add it.

```tenor
static int64 picker = 0;
static int64 scan = 0;

public static void list(String arg) {
    if (scan != 0) {
        Threads.cancel(scan);
    }
    picker = Editor.picker("Files", new String[0], "picked");
    scan = Threads.start("scan", "*.md");
}

/** On a thread: its own static fields, no Editor. */
public static void scan(String glob) {
    for (String file : Workspace.files(glob)) {
        if (Threads.cancelled()) {
            return;
        }
        Threads.post("found", file);
    }
}

/** Back in the plugin. */
public static void found(String file) {
    if (not Editor.pickerAdd(picker, new String[] [file])) {
        // The user closed the picker: no use reading the rest.
        Threads.cancel(scan);
    }
}

public static void picked(int64 from, int64 index) {
    // ...
}
```

Keep in the plugin what each index leads to (a list filled in `found`), as `todo` does.

### Several edits, one undo

Collect every range first, then one `replace`: `u` undoes them all.

```tenor
int64 doc = Editor.document();
int64[] sel = Editor.selections();
List<int64> ranges = new ArrayList<int64>();
List<String> texts = new ArrayList<String>();
for (uint64 i = 0; i + 1 < sel.length; i = i + 2) {
    ranges.add(sel[i]);
    ranges.add(sel[i + 1]);
    texts.add(Editor.text(doc, sel[i], sel[i + 1]).toUpperCase());
}
int64[] r = new int64[ranges.size()];
for (uint64 i = 0; i < ranges.size(); i = i + 1) {
    r[i] = ranges.get(i);
}
Editor.replace(doc, r, texts.toArray());
```

The edits of a plugin do not call its own `onChange`: when the plugin keeps marks of that
document, it updates them itself after its `replace`.

### A key the user can change

```tenor
Editor.command("todo", "list");
Editor.bind("normal", "space t", "todo");
```

`space t` is bound only if the user's keymap leaves it free. When the user binds the command
(`F7 = ":todo"` under `[keys.normal]`), the plugin's key is not bound at all: the user chose
another.

### A status per document

`status` is one field per plugin. Keep a value per document and show the one of the current
document on `onFocus`:

```tenor
static Map<int64, int64> counts = new HashMap<int64, int64>(Equalities.forInt64());

public static void focused(int64 doc) {
    int64 n = counts.getOrDefault(doc, 0);
    Editor.status(n == 0 ? "" : n + " tasks");
}
```

### Counting every key

```tenor
static int64 keys = 0;
static int64 lost = 0;

public static void load() {
    Editor.onKey("key");
    Editor.onDropped("dropped");
}

public static void key(String key) {        // "insert a", "normal C-s"...
    keys = keys + 1;
}

public static void dropped(int64 count) {
    lost = lost + count;                    // keys + lost = what the user pressed
}
```

## Debugging

| Command | Shows |
|---------|-------|
| `:plugins` | Each plugin: loading, compiled or loaded from the cache, or off and why; its commands, hooks and keys (with why a key is not bound) |
| `:plugin-log` | The output of the plugins (`System.out.println`), their errors, compile errors with their file and line |
| `:plugin-reload` | Reads every plugin again: state lost, marks and keys removed, then loaded again |

- A plugin that does not compile is off: `:plugins` says `off (does not compile)`, and
  `:plugin-log` has the errors at `Plugin.tenor:LINE:COLUMN`.
- A call that fails shows its error in the status line. After 3 in a row the plugin is off.
- `Editor.command` or `bind` outside `load()` fails: register everything in `load()`.
- When the cache seems wrong, remove `~/.cache/tine/plugins/NAME/`: the plugin is compiled again.

## What a script cannot do

Plugins are compiled by the script compiler of the Tenor SDK (2026.12.50), which supports the
language and most of the standard library (collections, text, `tenor.math`...), but not what
needs native support it does not have:

- `Thread`, `VirtualThread`, the atomics, sleeping: use `tine.Threads` and `Editor.after`.
- The files directly: use `tine.Workspace` for the project, `Editor.load`/`store` for the state of
  the plugin.

Such a use is a compile error (`SCR001`), shown in `:plugin-log`.
