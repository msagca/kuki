# The documentation site

The site at https://msagca.github.io/kuki/, built by Zensical and published by
`.github/workflows/docs.yml` from main, is hand-written Markdown in `pages/`, for someone using the
engine and not for Claude, and an API reference written from the headers:

- **The manual**, `pages/manual/`: what to do. It walks through making a game, with the template's code
  (`template/game/`) as the example.
- **How it works**, `pages/engine/`: the design of each part of the engine, a page each. A new subsystem
  gets a page here, and a row in the table of `pages/engine/index.md`.
- **Building worlds**, `pages/worlds/`: the generators, and which algorithms they are.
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
- A page about how something works has a diagram: a block diagram for what it is made of, a flow chart
  for what it does in which order, a sequence diagram for two sides that talk. They are Mermaid
  blocks, so they are text in a diff, and GitHub draws them too. Labels with punctuation are quoted.
  No node is named `end`, a word of Mermaid's own: the build passes and the page shows an error.
- The change that alters how a part works, or an algorithm, alters its page.
- Every page is listed in its folder's `index.md`, with what is on it, and in the root `INDEX.md`, with
  the code it is about. A new page, or a new header a game would look for, gets its row in the same
  change. `Docs.NamesExist` fails on a page with no row, or a link from `INDEX.md` that leads nowhere.
- A page names an algorithm by the name it is known by, and credits what it comes from under a Reading
  heading, where a visitor to the site sees it: a paper, a talk, a book, a project or a dataset, with
  its authors, title and year, what was taken from it, and a link, opened to check it is the right one,
  to a page its authors or publisher keep, or to a library's where there is none. A credit in a comment
  or a commit does not stand in for it.
- The rules Claude follows, and what only matters to someone changing the engine, stay in the
  `CLAUDE.md` files.
- A page says what the code does now, in plain words, for a reader who has not seen the
  `CLAUDE.md` files. A planned feature is not mentioned.
