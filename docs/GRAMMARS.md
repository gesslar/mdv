# Adding a language

mdv colors code blocks in a few hundred languages. For one it doesn't know, or
colors in a way you don't like, you can add a **TextMate grammar**: the
`.tmLanguage.json` files that VS Code, Sublime Text and others use.

## Install a grammar

1. Choose **File → Preferences**, then **Languages**.
2. Choose **Import** and pick the grammar file.

Open documents show the new colors right away.

For LPC, for example, the file is `lpc.tmLanguage.json` from
[lpc-language-tmgrammar-hl](https://github.com/gesslar/lpc-language-tmgrammar-hl).
After that, this is in color:

````markdown
```lpc
int query_hp() { return hp; }
```
````

To remove a language, select it under **Languages** and choose **Remove**. That
deletes its file.

The files are in the `grammars` folder inside the **Custom content** folder. You
can also add and delete them there yourself; reload the document (`Ctrl+R`) to
see the change.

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

## Grammars that add to others

Some grammars aren't languages of their own but add to others: they have an
`injectionSelector` that says where. The LPC doc comment grammar,
`lpcdoc.injection.tmLanguage.json`, is one. With it in the folder too,
`@example` code and fenced code blocks inside `/** */` comments are colored as
LPC.

Import one the same way as any grammar. Under **Languages** it shows as adding
to other languages rather than as a language, and its file name labels no code
block.

- **Which grammars it adds to:** if the file has an `injectTo` list of scope
  names, as Shiki uses, only those grammars. Otherwise any grammar whose scopes
  match its selector. VS Code keeps `injectTo` in an extension's
  `package.json`, so a file taken from there may not have one.
- **Where:** wherever its selector matches the scopes around that spot, such
  as `comment.block.documentation`. A selector can list several, separated by
  commas, name scopes inside each other (`source.lpc comment`), and leave some
  out after ` - `. With nothing before the ` - `, it is everywhere but there
  (`- comment`). Selectors with `(`, `)` or `|` in them aren't read.
- **Before or after the grammar's own patterns:** an `L:` in front of the
  selector puts the injection first, so it wins where both match at the same
  spot. Otherwise the grammar's own patterns win.
- **In what order:** several files that add at the same spot are tried in the
  order of their file names. A grammar's own `injections` come before any
  file's, and among themselves go by their selectors in alphabetical order,
  not by where they are in the file.
- A grammar's own `injections` work the same way.
- Injections don't apply inside a match's captures.
- Only grammars you have added are added to. A built-in language takes no
  injection: add a grammar for that language first.
- One that can never add anything shows under **Languages** as "can't be
  used", with the reason when you point at it: a selector mdv doesn't read,
  or an `injectTo` list with no names in it.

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
- Grammars that add to other grammars (injections); see
  [Grammars that add to others](#grammars-that-add-to-others).
- A few expressions have no equivalent in the engine mdv uses. A rule with one is
  left out, and the rest of the grammar works.

A file mdv can't use is marked in the list under **Languages**. Point at it to see
why.
