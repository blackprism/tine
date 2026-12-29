#!/usr/bin/env python3
"""Writes runtime/themes/*.toml: one scope template, one palette per theme.

    python3 tools/themes.py [runtime/themes]
"""
import sys, os

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "runtime", "themes")

def mix(a, b, t):
    a = int(a[1:], 16); b = int(b[1:], 16)
    r = [round(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t) for s in (16, 8, 0)]
    return "#%02x%02x%02x" % tuple(r)

THEMES = {}

def theme(name, title, dark, kw_bold=False, comment_italic=True, member_italic=False, **p):
    p.setdefault("chrome", mix(p["bg"], "#ffffff" if dark else "#000000", 0.05 if dark else 0.03))
    p.setdefault("chrome_inactive", mix(p["bg"], "#000000", 0.12) if dark else mix(p["bg"], "#000000", 0.05))
    p.setdefault("popup", mix(p["bg"], "#ffffff", 0.07) if dark else "#ffffff")
    p.setdefault("menu_sel", mix(p["popup"], p["accent"], 0.32 if dark else 0.18))
    p.setdefault("accent_fg", "#ffffff")
    p.setdefault("whitespace", mix(p["bg"], p["fg"], 0.18))
    p.setdefault("inlay", mix(p["bg"], p["comment"], 0.8))
    p.setdefault("context", p["cursorline"])
    p.setdefault("ruler", mix(p["bg"], p["fg"], 0.08))
    p.setdefault("highlight", mix(p["bg"], p["fg"], 0.12))
    p.setdefault("muted", mix(p["fg"], p["bg"], 0.45))
    THEMES[name] = (title, dark, kw_bold, comment_italic, member_italic, p)

# ---------------------------------------------------------------- jetbrains
theme("jetbrains-dark", "JetBrains dark", True,
      bg="#1e1f22", fg="#bcbec4", linenr="#4b5059", linenr_sel="#a1a3ab", cursorline="#26282e",
      selection="#214283", selection_primary="#214283", cursor="#ced0d6", accent="#3574f0",
      insert="#5fb865", select="#e0b45a", keyword="#cf8e6d", control="#cf8e6d", string="#6aab73",
      number="#2aacb8", comment="#7a7e85", doc="#5f826b", function="#56a8f5", type="#bcbec4",
      variable="#bcbec4", param="#bcbec4", member="#c77dbb", constant="#c77dbb", macro="#b3ae60",
      attribute="#b3ae60", tag="#d5b778", operator="#bcbec4", punct="#bcbec4", escape="#cf8e6d",
      namespace="#bcbec4", label="#32b8af", error="#f75464", warning="#e0b45a", info="#548af7",
      hint="#7a7e85", added="#549159", modified="#375fad", removed="#868a91",
      popup="#2b2d30", chrome="#2b2d30", chrome_inactive="#1e1f22", highlight="#373b39")
theme("jetbrains-light", "JetBrains light", False,
      bg="#ffffff", fg="#080808", linenr="#aeb3c2", linenr_sel="#767a8a", cursorline="#f5f8fe",
      selection="#a6d2ff", selection_primary="#a6d2ff", cursor="#000000", accent="#3574f0",
      insert="#208a3c", select="#c27d04", keyword="#0033b3", control="#0033b3", string="#067d17",
      number="#1750eb", comment="#8c8c8c", doc="#8c8c8c", function="#00627a", type="#000000",
      variable="#000000", param="#000000", member="#871094", constant="#871094", macro="#9e880d",
      attribute="#9e880d", tag="#0033b3", operator="#080808", punct="#080808", escape="#0037a6",
      namespace="#000000", label="#00627a", error="#e55757", warning="#c27d04", info="#3574f0",
      hint="#8c8c8c", added="#c9dec1", modified="#c3d6e8", removed="#d6d6d6",
      chrome="#f7f8fa", chrome_inactive="#ebecf0", highlight="#edebfc")
# ---------------------------------------------------------------- vscode
theme("vscode-dark", "VS Code dark", True, comment_italic=False,
      bg="#1f1f1f", fg="#cccccc", linenr="#6e7681", linenr_sel="#cccccc", cursorline="#282828",
      selection="#264f78", selection_primary="#264f78", cursor="#aeafad", accent="#0078d4",
      insert="#16825d", select="#cc6633", keyword="#569cd6", control="#c586c0", string="#ce9178",
      number="#b5cea8", comment="#6a9955", doc="#6a9955", function="#dcdcaa", type="#4ec9b0",
      variable="#9cdcfe", param="#9cdcfe", member="#9cdcfe", constant="#4fc1ff", macro="#569cd6",
      attribute="#dcdcaa", tag="#569cd6", operator="#d4d4d4", punct="#cccccc", escape="#d7ba7d",
      namespace="#4ec9b0", label="#c8c8c8", error="#f85149", warning="#cca700", info="#3794ff",
      hint="#8b949e", added="#2ea043", modified="#0078d4", removed="#f85149",
      chrome="#181818", chrome_inactive="#1f1f1f", popup="#202020", highlight="#3a3d41")
theme("vscode-light", "VS Code light", False, comment_italic=False,
      bg="#ffffff", fg="#3b3b3b", linenr="#6e7681", linenr_sel="#171184", cursorline="#f5f5f5",
      selection="#add6ff", selection_primary="#add6ff", cursor="#000000", accent="#005fb8",
      insert="#2ea043", select="#bc4c00", keyword="#0000ff", control="#af00db", string="#a31515",
      number="#098658", comment="#008000", doc="#008000", function="#795e26", type="#267f99",
      variable="#001080", param="#001080", member="#001080", constant="#0070c1", macro="#0000ff",
      attribute="#795e26", tag="#800000", operator="#000000", punct="#3b3b3b", escape="#ee0000",
      namespace="#267f99", label="#000000", error="#e51400", warning="#bf8803", info="#1a85ff",
      hint="#6e7681", added="#2ea043", modified="#005fb8", removed="#f85149",
      chrome="#f8f8f8", chrome_inactive="#ececec", highlight="#e5ebf1")
# ---------------------------------------------------------------- zed
theme("zed-dark", "Zed dark", True, comment_italic=False,
      bg="#282c33", fg="#acb2be", linenr="#4e5a5f", linenr_sel="#d0d4da", cursorline="#2f343e",
      selection="#3a4a63", selection_primary="#3e5373", cursor="#74ade8", accent="#74ade8",
      accent_fg="#282c33", insert="#a1c181", select="#dec184", keyword="#b477cf", control="#b477cf",
      string="#a1c181", number="#bf956a", comment="#5d636f", doc="#878e98", function="#73ade9",
      type="#6eb4bf", variable="#acb2be", param="#acb2be", member="#d07277", constant="#dfc184",
      macro="#6eb4bf", attribute="#74ade8", tag="#74ade8", operator="#6eb4bf", punct="#b2b9c6",
      escape="#878e98", namespace="#dfc184", label="#74ade8", error="#d07277", warning="#dec184",
      info="#74ade8", hint="#788ca6", added="#a7c088", modified="#dec184", removed="#d07277",
      chrome="#2f343e", chrome_inactive="#282c33", popup="#2f343e", highlight="#3b414d")
theme("zed-light", "Zed light", False, comment_italic=False,
      bg="#fafafa", fg="#242529", linenr="#b5b5b6", linenr_sel="#242529", cursorline="#f0f0f1",
      selection="#dde4f9", selection_primary="#d0dafa", cursor="#5c78e2", accent="#5c78e2",
      insert="#669f59", select="#a48819", keyword="#a449ab", control="#a449ab", string="#649f57",
      number="#ad6e25", comment="#a2a3a7", doc="#7c7e86", function="#5b79e3", type="#3882b7",
      variable="#242529", param="#242529", member="#d3604f", constant="#c18401", macro="#3882b7",
      attribute="#5c78e2", tag="#5c78e2", operator="#3882b7", punct="#4d4f52", escape="#7c7e86",
      namespace="#c18401", label="#5c78e2", error="#d36151", warning="#a48819", info="#5c78e2",
      hint="#7274a7", added="#669f59", modified="#a48819", removed="#d36151",
      chrome="#ebebec", chrome_inactive="#dcdcdd", popup="#ffffff", highlight="#e6e7ea")
# ---------------------------------------------------------------- eclipse
theme("eclipse-dark", "Eclipse dark", True, kw_bold=True, comment_italic=False, member_italic=False,
      bg="#2f2f2f", fg="#d9e8f7", linenr="#808080", linenr_sel="#d9e8f7", cursorline="#373737",
      selection="#3c5674", selection_primary="#46668a", cursor="#d9e8f7", accent="#3c84d6",
      insert="#1eb540", select="#cc6c1d", keyword="#cc6c1d", control="#cc6c1d", string="#17c6a3",
      number="#6897bb", comment="#7d8c93", doc="#808cc4", function="#1eb540", type="#1290c3",
      variable="#d9e8f7", param="#79abff", member="#66e1f8", constant="#8ddaf8", macro="#a0a0a0",
      attribute="#a0a0a0", tag="#cc6c1d", operator="#e6e6fa", punct="#e6e6fa", escape="#17c6a3",
      namespace="#d9e8f7", label="#cc6c1d", error="#ff5555", warning="#f0c040", info="#79abff",
      hint="#7d8c93", added="#1eb540", modified="#6897bb", removed="#ff5555",
      chrome="#383838", chrome_inactive="#2a2a2a", popup="#3a3a3a", highlight="#4a4a4a")
theme("eclipse-light", "Eclipse light", False, kw_bold=True, comment_italic=False, member_italic=False,
      bg="#ffffff", fg="#000000", linenr="#787878", linenr_sel="#000000", cursorline="#e8f2fe",
      selection="#c4dcf6", selection_primary="#a8c8ef", cursor="#000000", accent="#2c6fbe",
      insert="#2a7f3f", select="#9e6500", keyword="#7f0055", control="#7f0055", string="#2a00ff",
      number="#000000", comment="#3f7f5f", doc="#3f5fbf", function="#000000", type="#000000",
      variable="#000000", param="#6a3e3e", member="#0000c0", constant="#0000c0", macro="#646464",
      attribute="#646464", tag="#3f7f7f", operator="#000000", punct="#000000", escape="#2a00ff",
      namespace="#000000", label="#7f0055", error="#dd2222", warning="#b8860b", info="#2c6fbe",
      hint="#787878", added="#2a7f3f", modified="#2c6fbe", removed="#dd2222",
      chrome="#f0f0f0", chrome_inactive="#e4e4e4", popup="#ffffe1", highlight="#d4d4d4")

def mods(*m):
    m = [x for x in m if x]
    return ", modifiers = [" + ", ".join('"%s"' % x for x in m) + "]" if m else ""

def write(name, title, dark, kw_bold, comment_italic, member_italic, p):
    it = "italic" if comment_italic else None
    kb = "bold" if kw_bold else None
    L = []
    a = L.append
    a("# %s: a theme of tine (Helix format), %s." % (title, "dark" if dark else "light"))
    a("# The GUI takes its panels from ui.background, its accent from ui.statusline.normal.")
    a("")
    a('"attribute" = "attribute"')
    a('"comment" = { fg = "comment"%s }' % mods(it))
    a('"comment.block.documentation" = { fg = "doc"%s }' % mods(it))
    a('"comment.line.documentation" = { fg = "doc"%s }' % mods(it))
    a('"keyword" = { fg = "keyword"%s }' % mods(kb))
    a('"keyword.control" = { fg = "control"%s }' % mods(kb))
    a('"keyword.operator" = { fg = "keyword"%s }' % mods(kb))
    a('"keyword.directive" = { fg = "macro"%s }' % mods(kb))
    a('"string" = "string"')
    a('"string.regexp" = "escape"')
    a('"string.special" = "escape"')
    a('"string.special.url" = { fg = "function", modifiers = ["underlined"] }')
    a('"constant" = "constant"')
    a('"constant.numeric" = "number"')
    a('"constant.character" = "string"')
    a('"constant.character.escape" = "escape"')
    a('"constant.builtin" = { fg = "keyword"%s }' % mods(kb))
    a('"function" = "function"')
    a('"function.builtin" = "function"')
    a('"function.macro" = "macro"')
    a('"function.special" = "macro"')
    a('"constructor" = "function"')
    a('"type" = "type"')
    a('"type.builtin" = { fg = "keyword"%s }' % mods(kb))
    a('"type.enum.variant" = { fg = "constant"%s }' % mods("italic" if member_italic else None))
    a('"variable" = "variable"')
    a('"variable.builtin" = { fg = "keyword"%s }' % mods(kb))
    a('"variable.parameter" = "param"')
    a('"variable.other.member" = "member"')
    a('"namespace" = "namespace"')
    a('"module" = "namespace"')
    a('"label" = "label"')
    a('"operator" = "operator"')
    a('"punctuation" = "punct"')
    a('"special" = "macro"')
    a('"tag" = "tag"')
    a("")
    a('"markup.heading" = { fg = "function", modifiers = ["bold"] }')
    a('"markup.bold" = { modifiers = ["bold"] }')
    a('"markup.italic" = { modifiers = ["italic"] }')
    a('"markup.strikethrough" = { modifiers = ["crossed_out"] }')
    a('"markup.link.url" = { fg = "function", modifiers = ["underlined"] }')
    a('"markup.link.text" = "string"')
    a('"markup.raw" = "string"')
    a('"markup.list" = "keyword"')
    a('"markup.quote" = { fg = "comment", modifiers = ["italic"] }')
    a('"diff.plus" = "added"')
    a('"diff.minus" = "removed"')
    a('"diff.delta" = "modified"')
    a("")
    a('"ui.background" = { bg = "bg" }')
    a('"ui.text" = "fg"')
    a('"ui.text.focus" = { fg = "fg", bg = "menu_sel", modifiers = ["bold"] }')
    a('"ui.text.directory" = "function"')
    a('"ui.cursor" = { fg = "bg", bg = "cursor" }')
    a('"ui.cursor.primary" = { fg = "bg", bg = "cursor" }')
    a('"ui.cursor.match" = { bg = "highlight", modifiers = ["bold"] }')
    a('"ui.cursorline" = { bg = "cursorline" }')
    a('"ui.cursorline.primary" = { bg = "cursorline" }')
    a('"ui.selection" = { bg = "selection" }')
    a('"ui.selection.primary" = { bg = "selection_primary" }')
    a('"ui.highlight" = { bg = "highlight" }')
    a('"ui.linenr" = "linenr"')
    a('"ui.linenr.selected" = "linenr_sel"')
    a('"ui.statusline" = { fg = "fg", bg = "chrome" }')
    a('"ui.statusline.inactive" = { fg = "muted", bg = "chrome_inactive" }')
    a('"ui.statusline.normal" = { fg = "accent_fg", bg = "accent", modifiers = ["bold"] }')
    a('"ui.statusline.insert" = { fg = "accent_fg", bg = "insert", modifiers = ["bold"] }')
    a('"ui.statusline.select" = { fg = "accent_fg", bg = "select", modifiers = ["bold"] }')
    a('"ui.bufferline" = { fg = "muted", bg = "chrome" }')
    a('"ui.bufferline.active" = { fg = "fg", bg = "bg", modifiers = ["bold"] }')
    a('"ui.bufferline.background" = { bg = "chrome" }')
    a('"ui.breadcrumb" = "muted"')
    a('"ui.breadcrumb.separator" = "linenr"')
    a('"ui.popup" = { fg = "fg", bg = "popup" }')
    a('"ui.help" = { fg = "fg", bg = "popup" }')
    a('"ui.menu" = { fg = "fg", bg = "popup" }')
    a('"ui.menu.selected" = { fg = "fg", bg = "menu_sel", modifiers = ["bold"] }')
    a('"ui.window" = "linenr"')
    a('"ui.virtual" = "linenr"')
    a('"ui.virtual.ruler" = { bg = "ruler" }')
    a('"ui.virtual.whitespace" = "whitespace"')
    a('"ui.virtual.trailing_whitespace" = "error"')
    a('"ui.virtual.indent-guide" = "whitespace"')
    a('"ui.virtual.inlay-hint" = { fg = "inlay", modifiers = ["italic"] }')
    a('"ui.virtual.inline-blame" = "inlay"')
    a('"ui.virtual.jump-label" = { fg = "error", modifiers = ["bold"] }')
    a('"ui.virtual.context" = { bg = "context" }')
    a('"ui.virtual.fold" = "comment"')
    a("")
    a('"error" = "error"')
    a('"warning" = "warning"')
    a('"info" = "info"')
    a('"hint" = "hint"')
    a('"diagnostic" = { underline = { style = "line" } }')
    a('"diagnostic.error" = { underline = { color = "error", style = "curl" } }')
    a('"diagnostic.warning" = { underline = { color = "warning", style = "curl" } }')
    a('"diagnostic.info" = { underline = { color = "info", style = "curl" } }')
    a('"diagnostic.hint" = { underline = { color = "hint", style = "line" } }')
    a('"diagnostic.unnecessary" = { modifiers = ["dim"] }')
    a('"diagnostic.deprecated" = { modifiers = ["crossed_out"] }')
    a("")
    a("[palette]")
    for k in sorted(p):
        a('%s = "%s"' % (k, p[k]))
    with open(os.path.join(out, name + ".toml"), "w") as f:
        f.write("\n".join(L) + "\n")

os.makedirs(out, exist_ok=True)
for n, t in THEMES.items():
    write(n, *t)
print("wrote", len(THEMES), "themes")
