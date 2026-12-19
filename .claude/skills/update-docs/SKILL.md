---
name: update-docs
description: Checklist for bringing Kuki's documentation in line with a change to the engine -- a feature added, changed or removed -- across the headers' comments, the site's pages and indexes, INDEX.md, the CLAUDE.md files and the skills, then checking it. Use in the same change as any new, changed or removed engine feature, setting, header, system or algorithm.
---

# Update the documentation

The documentation describes the code as it is, so a change to what the engine does changes its
documentation in the same commit: never a later one, and never a note of what it used to do. Go
through every place below; most changes touch several.

## Where it is said

1. **The header's `///` comments** (`engine/include/`). The API reference on the site is written
   from them by `docs/make_api.py`, so a new type, field or function is explained there and nowhere
   else. A removed one takes its comments with it, and a comment elsewhere that names it changes.
2. **Its page under How it works** (`docs/pages/engine/`, or `docs/pages/worlds/` for a generator).
   Say what it does now, in plain words, for a reader who has not seen the `CLAUDE.md` files:
   - the algorithm by the name it is known by, and every source it was made from under a Reading
     heading, linked, those a code comment credits included (`docs/CLAUDE.md` says how);
   - its place in the page's Mermaid diagram, or a diagram of its own (`docs/CLAUDE.md` says which
     kind);
   - links into the API as `../api/<header stem>.md#<anchor>`, which the strict build checks.
   A new subsystem gets a page of its own, listed in `docs/pages/engine/index.md`'s table and in
   `docs/zensical.toml`'s `nav`.
3. **The manual** (`docs/pages/manual/`), when it changes what someone making a game writes: what
   they call, list or set up. Its examples are the template's code (`template/game/`), which
   changes first.
4. **`INDEX.md`**: the row for the subject names its page and its code. A new header a game would
   look for, or a new page, gets a row or joins one; a removed one leaves.
5. **The `CLAUDE.md` files**, each for its own audience:
   - the root `CLAUDE.md`: what nearly every change needs, such as what a game calls and the
     architecture's shape;
   - `engine/CLAUDE.md`: the engine's internals, such as where state is kept and what runs in which
     order;
   - `engine/src/shader/CLAUDE.md`: the shaders;
   - `games/CLAUDE.md` and each game's own: what a game does with it.
6. **The skills** in `.claude/skills/`, where a recipe walks through the part that changed: a new
   step, a renamed file, a field that moved.
7. **Graphics settings**: a new one is listed on the graphics page and follows the
   `add-graphics-setting` skill. The page that explains the effect says what the setting turns down
   or off.

## A removed feature

Search the whole repository for every name it had (types, functions, fields, flags, settings, files)
and take each mention out of the documents above. Remove its page, along with its rows in the
indexes, the `nav` entry and links to it from other pages. Say nothing of what was there: the
documents describe what is.

## What does not go in

- Planned work, shortfalls and known bugs. Those are GitHub issues.
- Claude's rules and what only matters inside the engine. Those belong in a `CLAUDE.md`, not on the
  site.

## Check

```bash
python tests/check_docs.py
```

It is `Docs.NamesExist` in `ctest`: every name between backticks in a `CLAUDE.md`, a skill or a
manual page must exist, and every page needs a row in `INDEX.md`. Then, where Doxygen and Zensical
are installed (`docs/CLAUDE.md`), build the site strictly, which fails on a link to a page or anchor
that does not exist:

```bash
python docs/make_api.py
```

```bash
zensical build -f docs/zensical.generated.toml --strict
```

Without them, `docs.yml` runs the same build on the push.
