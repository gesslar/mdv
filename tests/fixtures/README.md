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

Each fixture starts by saying what it's for. Fixtures are made up: never copy
real documents here.
