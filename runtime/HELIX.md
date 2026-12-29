# Files taken from Helix

tine depends on no installation of Helix: what it reuses from Helix is copied here, from Helix
25.07.1 (https://github.com/helix-editor/helix, Mozilla Public License 2.0):

- `languages.toml`: the language table (the section "tine additions" at its end is tine's);
- `queries/`: the tree-sitter queries of every language, except `queries/tenor/` (tine's own);
- `themes/`: the themes, except the eclipse, jetbrains, vscode and zed families (tine's own);
  `themes/licenses/` holds the licenses of the themes that have their own.

## Licenses

tine is under the LGPL-3.0. Only what that license admits is copied:

- MPL-2.0 (Helix: the table, the queries and the themes without a license of their own): no file
  is marked "Incompatible With Secondary Licenses", so MPL-2.0 §3.3 admits the LGPL-3.0 next to
  it; these files stay under the MPL-2.0.
- Apache-2.0, compatible with the (L)GPL-3.0: `queries/elixir/highlights.scm`,
  `queries/gn/highlights.scm` and `injections.scm`, `queries/pkl/` (highlights, indents,
  injections), `queries/yaml/injections.scm` (taken from nvim-treesitter); kept with their notice.
- MIT, 0BSD, public domain (the files whose header or `themes/licenses/` file says so), and the
  Vim license (`themes/peachpuff.toml`, compatible with the GPL): kept with their notice.
- Left out, because their license is not compatible with the LGPL-3.0: the modus themes of Helix
  (GNU Free Documentation License 1.3, a license for documentation).
