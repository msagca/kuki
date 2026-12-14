# The documentation site

The site at https://msagca.github.io/kuki/, built by Zensical and published by
`.github/workflows/docs.yml` from main, is two parts:

- **The manual**, `pages/` (but its api folder): hand-written Markdown for someone making a game, not
  for Claude. It walks through what a game does, with the template's code (`template/game/`) as the
  example; the rules and the engine's internals stay in the `CLAUDE.md` files.
- **The API reference**, pages/api: one page per header in `engine/include/`, written by
  `make_api.py` from Doxygen's XML (`Doxyfile`) and never committed. What a page says is the
  header's `///` comments, so the reference is improved in the header, not here.

## Building

Doxygen (pinned in the workflow's `DOXYGEN_VERSION`) on the `PATH` and the packages in
`requirements.txt` (`pip install -r docs/requirements.txt`). Then:

```bash
python docs/make_api.py
```

```bash
zensical build -f docs/zensical.generated.toml --strict
```

Or `zensical serve -f docs/zensical.generated.toml` to see it at http://localhost:8000/kuki/. The
generated configuration is `zensical.toml` with the API pages listed in the navigation; Zensical
builds only under its configuration's folder, so it and the built site (its site folder) are written into `docs/`,
ignored by git. A new manual page is added to `zensical.toml`'s `nav`. The favicon and the logo
are Kuki's icon, which `make_api.py` copies in from `assets/icon/` to the pages' images folder.

## Rules

- `--strict` fails on a link to a page or an anchor that does not exist, and CI builds that way on
  every push. A manual page links to the API as `../api/<header stem>.md#<anchor>`; a type's anchor
  is its name in lowercase (gesture.md#gesturerecognizer), a member's is the type's and its own
  joined by a hyphen (application.md#application-registerbinding).
- Names between backticks in a manual page must exist, as in a `CLAUDE.md` (`Docs.NamesExist`);
  paths are resolved against `template/` too, since the manual describes a game's repository.
- A generator's algorithm is explained in the manual, in `pages/manual/generating-a-town.md` for a town,
  and the change that alters the algorithm alters the page.
- The manual says what the code does now, in plain words, for a reader who has not seen the
  `CLAUDE.md` files. A planned feature is not mentioned.
