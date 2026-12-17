# Test fixtures

Markdown documents whose *shape* is what a test needs: something a few inline
lines can't show, or that is worth opening by hand to see a bug or its fix.
Small cases stay inline in the tests.

Tests open these in place through `fixture("name.md")` (TestSupport.h), which
resolves against `MDV_FIXTURES_DIR`, set by `tests/CMakeLists.txt`. To look at
one in the app:

```sh
build/mdv tests/fixtures/long-code-tail.md
```

| File | Shape | Used by |
| --- | --- | --- |
| `long-code-tail.md` | Long document ending in large code blocks with long lines | `tst_mainwindow::scrollRangeMatchesTheFinishedLayout` |
| `lpc.tmLanguage.json` | A complete TextMate grammar, from [lpc-language-tmgrammar-hl](https://github.com/gesslar/lpc-language-tmgrammar-hl) (0BSD) | `tst_highlighter::lpcWorks`, `lpcDocCommentsWork` |
| `lpcdoc.injection.tmLanguage.json` | The grammar that adds to it inside doc comments, from [lpc-language-server](https://github.com/jlchmura/lpc-language-server) (MIT), as of its pull request 513, which gives it a `name` and an `injectTo` and reads a fence inside `@example`: its own repository, includes of the LPC grammar and of a Markdown one that isn't installed, nested begin/while rules | `tst_highlighter::lpcDocCommentsWork` |

Each document starts by saying what it's for. Documents are made up: never copy
real documents here.
