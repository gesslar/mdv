# Adding a language

mdv colors code blocks in a few hundred languages. For one it doesn't know, or
colors in a way you don't like, you can add a **TextMate grammar**: the
`.tmLanguage.json` files that VS Code, Sublime Text and others use.

## Install a grammar

1. Choose **File → Preferences**, then **Custom content**, and choose **Open**.
2. Put the grammar file in the `grammars` folder.
3. Reload the document (`Ctrl+R`).

For LPC, for example, the file is `lpc.tmLanguage.json` from
[lpc-language-tmgrammar-hl](https://github.com/gesslar/lpc-language-tmgrammar-hl).
After that, this is in color:

````markdown
```lpc
int query_hp() { return hp; }
```
````

To remove a language, delete its file.

## Which label it answers to

A grammar colors a code block whose label is any of these, in upper or lower
case:

- The file's name up to the first dot: `lpc` for `lpc.tmLanguage.json`.
- The `name` in the grammar.
- Any of the `aliases` in the grammar, if it has them.
- Any of the `fileTypes` in the grammar, if no other language has that name.

Your grammar is used ahead of a built-in language with the same name, so
`python.tmLanguage.json` replaces the built-in Python. File types don't do that:
the LPC grammar lists `c`, but a block labeled `c` is still C.

## Colors

The colors come from your theme, the same as for built-in languages. Each scope
in the grammar is matched to one of the theme's `syntax.*` colors (see
[THEMING.md](THEMING.md#syntax-highlighting)):

| Scope | Color |
| --- | --- |
| `comment` | `syntax.comment` |
| `string`, `constant.other.placeholder` (`%s`) | `syntax.string` |
| `string.regexp` | `syntax.regex` |
| `constant.numeric` | `syntax.number` |
| `constant.character.escape`, `keyword.operator` | `syntax.operator` |
| `constant` | `syntax.constant` |
| `keyword.control` | `syntax.controlflow` |
| `keyword`, `storage`, `variable.language`, `entity.name.tag` | `syntax.keyword` |
| `entity.name.function` | `syntax.function` |
| `support.function` | `syntax.builtin` |
| `entity.name`, `support.type`, `support.class`, `storage.type.built-in` | `syntax.type` |
| `entity.other.attribute-name` | `syntax.attribute` |
| `variable` | `syntax.variable` |
| `meta.preprocessor` | `syntax.preprocessor` |
| `invalid` | `syntax.error` |

A scope that isn't listed has the color of what is around it.

## What works

- JSON files, and the older XML ones (`.tmLanguage`, `.plist`). YAML sources
  (`.YAML-tmLanguage`) have to be converted first.
- A grammar that includes another one (`source.css` inside HTML) needs that one
  in the folder too. Without it, the rest still works.
- Grammars that only add to another grammar (`injectionSelector`) aren't
  supported and are skipped.
- A few expressions have no equivalent in the engine mdv uses. A rule with one is
  left out, and the rest of the grammar works.

If a grammar has no effect, start mdv from a terminal. It says there which files
it skipped, and why.
