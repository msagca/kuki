"""Fails when a CLAUDE.md or a skill names something the repository no longer has.

The CLAUDE.md files and the skills in `.claude/skills/` are read before nearly every change, and
what they say is taken on trust: a function they name is assumed to exist, a file they point at is
opened. When a rename leaves one behind, nothing breaks -- the build does not read prose -- and the
next change is planned against a name that is gone. So this is a test, run by ctest with the rest
and so by CI on every push, and a rename that strands a name fails until the text is brought along.

The hand-written pages of the documentation site (`docs/pages/`, but not the API pages written from
the headers) are checked too, since they name the engine's functions as freely. They describe a
game's repository as `kuki new` makes it, so their paths are also resolved against `template/`.

What is checked is everything between backticks outside fenced code blocks:

- A path (it has a `/` or a file extension) must be a file or directory in git. With a `/`, it is
  resolved against the document's own directory, the repository's root and `engine/` (where
  `include/...` and `internal/...` are written from) -- not matched against the end of any path,
  which would let `tools/x.py` in the root pass for `games/chess/tools/x.py`. Without one it is a bare
  name, as headers are included, and may be anywhere. A `<placeholder>` matches one path segment
  and `*` a glob. A path the build writes (under `build/`) is not checked; a file name the code
  writes or reads at run time (`kuki.config.json`) passes if the code spells it.
- Anything else is split into identifiers, and each one of three letters or more must appear as a
  whole word in a tracked source file (C++, HLSL, Python, CMake, JSON, YAML, TOML,
  `.clang-format`).
  A span that is another program's command (`gh issue list`) or flag (`-spirv`) is skipped. Prose is not a source
  file, so a name surviving only in another CLAUDE.md does not count.

That is deliberately loose -- `Camera::transform` passes if `Camera` and `transform` both exist
somewhere, not only if one is a member of the other -- because what goes stale in practice is a name
that has gone altogether, and a checker that needed the C++ parsed would be a project of its own.

The indexes are checked as well, since one that leaves something out is worse than none: whoever
looks there stops looking. Every link in the root `INDEX.md` has to lead to a file, and to a heading
in it where it names one, and every hand-written page has to be linked there and in the `index.md` of
its own folder. The site's own build checks the links between its pages, but does not read `INDEX.md`.

Run by hand: `python tests/check_docs.py` from anywhere in the repository.
"""

import fnmatch
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[1]
SOURCE_SUFFIXES = {".hpp", ".cpp", ".h", ".hlsl", ".py", ".cmake", ".json", ".yml", ".yaml", ".toml", ".in", ".txt"}
# Configuration with no suffix to go by, whose keys the conventions name (`ColumnLimit`).
SOURCE_NAMES = {"CMakeLists.txt", ".clang-format", ".clang-tidy", ".gitattributes", ".gitmodules"}
# Spans that are a command of another program, whose words are that program's and not the repo's.
COMMANDS = ("git ", "gh ", "cmake ", "ctest ", "python ", "dxc ")
PATH_SUFFIX = re.compile(r"\.(hpp|cpp|h|hlsl|py|md|json|yml|yaml|txt|cmake|blend|glb|png|ttf)$")
IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
LINK = re.compile(r"\]\(([^)\s]+)\)")
HEADING = re.compile(r"^#+ (.+)$", re.MULTILINE)
SPAN = re.compile(r"`([^`\n]+)`")
# Bases a path with a slash is resolved from, besides the document's own directory.
PATH_BASES = [PurePosixPath("."), PurePosixPath("engine")]
# Produced by the build, so never in git.
BUILD_OUTPUT = ("build/",)


def tracked_files() -> list[PurePosixPath]:
    # Untracked files too, unless ignored, so a file added and not yet staged counts.
    result = subprocess.run(["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"], cwd=REPO, capture_output=True, check=True)
    return [PurePosixPath(name) for name in result.stdout.decode("utf-8").split("\0") if name]


def documents(files: list[PurePosixPath]) -> list[PurePosixPath]:
    # Not `template/`'s: it is the CLAUDE.md of a game's repository, copied there by `kuki new`, and
    # names what that repository has (`external/kuki/...`), not what this one does.
    return [f for f in files if (f.name == "CLAUDE.md" and f.parts[0] != "template") or (f.name == "SKILL.md" and f.parts[:2] == (".claude", "skills")) or is_manual(f)]


def is_manual(f: PurePosixPath) -> bool:
    """A hand-written page of the documentation site. The API pages are written from the headers."""
    return f.suffix == ".md" and f.parts[:2] == ("docs", "pages") and f.parts[2:3] != ("api",)


def spans(text: str):
    """(line number, span) for each inline code span outside fenced blocks."""
    fenced = False
    for number, line in enumerate(text.splitlines(), 1):
        if line.lstrip().startswith("```"):
            fenced = not fenced
            continue
        if not fenced:
            for match in SPAN.finditer(line):
                yield number, match.group(1)


def is_path(span: str) -> bool:
    return " " not in span and "(" not in span and ("/" in span or PATH_SUFFIX.search(span) is not None)


def to_glob(path: str) -> str:
    return re.sub(r"<[^>]+>", "[!/]*", path.replace("[", "[[]"))


def path_exists(span: str, document: PurePosixPath, files: set[str], directories: set[str], names: set[str], corpus: str) -> bool:
    path = span.rstrip("/")
    if span.startswith(BUILD_OUTPUT):
        return True
    if span.startswith(".") and "/" not in span:
        return True  # an extension on its own, such as `.glb`
    pattern = "<" in path or "*" in path
    if "/" not in path:
        if pattern:
            return any(fnmatch.fnmatchcase(name, to_glob(path)) for name in names)
        return path in names or path in corpus
    # The manual describes a game's repository, which `kuki new` copies from `template/`.
    bases = [document.parent, *PATH_BASES, *([PurePosixPath("template")] if is_manual(document) else [])]
    for base in bases:
        candidate = str(base / path).removeprefix("./")
        if pattern:
            glob = to_glob(candidate)
            if any(fnmatch.fnmatchcase(f, glob) for f in files) or any(fnmatch.fnmatchcase(d, glob) for d in directories):
                return True
        elif candidate in files or candidate in directories:
            return True
    return False


def links(text: str) -> list[tuple[str, str]]:
    """(path, heading) for each link to a file, the heading empty where none is named."""
    return [(path, heading) for path, _, heading in (link.partition("#") for link in LINK.findall(text)) if path and "://" not in path]


def headings(text: str) -> set[str]:
    """The anchors of a page's headings, as GitHub and the site make them."""
    return {re.sub(r"[^\w -]", "", heading.lower()).strip().replace(" ", "-") for heading in HEADING.findall(text)}


def index_faults(files: list[PurePosixPath], directories: set[str]) -> list[str]:
    faults = []
    file_set = {str(f) for f in files}
    listed = links((REPO / "INDEX.md").read_text(encoding="utf-8"))
    for path, heading in listed:
        if path not in file_set and path.rstrip("/") not in directories:
            faults.append(f"INDEX.md links to {path}, which is not in the repository")
        elif heading and heading not in headings((REPO / path).read_text(encoding="utf-8")):
            faults.append(f"INDEX.md links to #{heading} in {path}, which has no such heading")
    for page in (f for f in files if is_manual(f) and len(f.parts) > 3):
        if str(page) not in {path for path, _ in listed}:
            faults.append(f"{page} is not in INDEX.md")
        index = page.parent / "index.md"
        if page.name != "index.md" and str(index) in file_set and page.name not in {path for path, _ in links((REPO / index).read_text(encoding="utf-8"))}:
            faults.append(f"{page} is not in {index}")
    return faults


def main() -> int:
    files = tracked_files()
    file_set = {str(f) for f in files}
    directories = {str(parent) for f in files for parent in f.parents if str(parent) != "."}
    names = {f.name for f in files}
    texts = []
    for f in files:
        if f.suffix in SOURCE_SUFFIXES or f.name in SOURCE_NAMES:
            try:
                texts.append((REPO / f).read_text(encoding="utf-8", errors="replace"))
            except OSError:
                pass  # a submodule's gitlink, or a file deleted but not yet staged
    corpus = "\n".join(texts)
    words = set(IDENTIFIER.findall(corpus))
    stale = []
    for document in documents(files):
        text = (REPO / document).read_text(encoding="utf-8")
        for number, span in spans(text):
            if is_path(span):
                if not path_exists(span, document, file_set, directories, names, corpus):
                    stale.append(f"{document}:{number}: `{span}` is not a path in the repository")
                continue
            if span.startswith(COMMANDS):
                continue
            # A CMake cache entry is its name: `-DKUKI_ENABLE_LINTING=ON` names `KUKI_ENABLE_LINTING`.
            # Any other single-dash flag is another program's (`-spirv` is dxc's); ours are `--name`.
            if span.startswith("-D"):
                span = span[2:]
            elif span.startswith("-") and not span.startswith("--"):
                continue
            # A placeholder is a slot, not a name: `<Target>Test` names `Test` only.
            for word in IDENTIFIER.findall(re.sub(r"<[a-z][^>]*>", "", span)):
                if len(word) >= 3 and word not in words:
                    stale.append(f"{document}:{number}: `{span}` names `{word}`, which no source file has")
    faults = index_faults(files, directories)
    for line in stale + faults:
        print(line)
    if faults:
        print(f"\n{len(faults)} fault(s) in the indexes. Give the page its row, or the link a file that is there.")
    if stale:
        print(f"\n{len(stale)} stale name(s). Bring the text along with the rename, or put the name back.")
    if stale or faults:
        return 1
    print(f"Every name in {len(documents(files))} documents was found.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
