# rapidyaml

[rapidyaml](https://github.com/biojppm/rapidyaml) reads the front matter of a
document (`src/FrontMatter.cpp`). This is its single-header form, which
bundles c4core, [debugbreak](https://github.com/scottt/debugbreak) and
[fast_float](https://github.com/fastfloat/fast_float); their licenses are in
the header and in `THIRDPARTY.md`.

- `ryml_all.hpp`: generated from rapidyaml at commit
  `788786b` (master, 2026-12-16). Don't edit it.
- `ryml.cpp`: compiles the implementation, once, into the `mdv_ryml` library.
- `LICENSE.txt`: rapidyaml's license (MIT).

One line of `ryml_all.hpp` is changed from upstream, and marked `mdv:` there:
where it decides to write decimal numbers with `std::to_chars`, it also checks
that `MDV_RYML_NO_STD_TOCHARS` isn't set, and falls back to `snprintf` when it
is. mdv sets it (in `CMakeLists.txt`), because the floating-point
`std::to_chars` is only in macOS from 13.3 and mdv runs from 13.0, where the
header would not compile. Carry the change over when updating the header.

It is built with `RYML_WITH_TAB_TOKENS` (set in `CMakeLists.txt`, on everything
that includes the header), so that a tab after a key's colon or a list's dash
is read as the space it stands for.

To move to another commit, check that commit out in a clone of rapidyaml
(with its submodules) and regenerate the header there:

```sh
git clone --recurse-submodules https://github.com/biojppm/rapidyaml
cd rapidyaml && git checkout <commit> && git submodule update
python3 tools/amalgamate.py /path/to/mdv/third_party/rapidyaml/ryml_all.hpp
```

Then update the commit above and in `DEVELOPMENT.md`, and run the front
matter tests in `tests/tst_markdown.cpp`.
