"""Writes the site's API reference from the engine's public headers, its configuration and icons.

Doxygen reads `engine/include/` (`Doxyfile`) into XML, and this turns the XML into one Markdown page
per header under `pages/api/`, with an index of every type. The site generator then builds them
with the hand-written pages, so the reference has the site's look, navigation and search. Doxygen's
own HTML would be a second site beside the first, searched apart from it. A Doxygen plugin for the
site generator was the other way, but it would tie the site to that plugin, and the generator was
changing hands when this was written (Material for MkDocs to Zensical).

A page is a header, not a type, because a game includes headers: `gesture.hpp` gives
`GestureRecognizer`, `Gesture`, `GestureStep` and `ParseGesture` together, and a page shows them as
they arrive. Declarations keep the header's order, and functions are shown in the engine's
trailing-return style (`auto Add(Gesture) -> GestureID`), as they are written.

The favicon and the header's logo are Kuki's icon, copied in from `assets/icon/`, where
`tools/icon/make_icon.py` writes it, to `pages/images/`, which git ignores: Zensical reads only what
is under `pages/`, and the icon is kept once.

The configuration is `zensical.toml` with the API pages added to its navigation, written to
`zensical.generated.toml` beside it, which git ignores, so the generated list is never committed.
Then build or serve:

    python docs/make_api.py
    zensical build -f docs/zensical.generated.toml --strict
    zensical serve -f docs/zensical.generated.toml
"""

import html
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

DOCS = Path(__file__).resolve().parent
REPO = DOCS.parent
OUTPUT = REPO / "build" / "docs"
XML = OUTPUT / "xml"
API = DOCS / "pages" / "api"
IMAGES = DOCS / "pages" / "images"
ICONS = {REPO / "assets" / "icon" / "favicon.ico": "favicon.ico", REPO / "assets" / "icon" / "kuki-head.svg": "logo.svg"}
CONFIG = DOCS / "zensical.toml"
# Beside the configuration it is written from, and ignored by git: Zensical builds only pages under
# the folder its configuration is in.
GENERATED_CONFIG = DOCS / "zensical.generated.toml"
# Where `zensical.toml` keeps the generated pages' place in the navigation.
NAV_MARKER = "# The headers' pages, listed by make_api.py."
NAMESPACE = "kuki::"


@dataclass
class Entry:
    """One declaration a page shows: a type, a concept, a macro, or a function with its overloads."""

    name: str  # without `kuki::`, so `GestureRecognizer::Memory`
    kind: str  # class, struct, union, concept, enum, typedef, function, variable, define
    line: int
    anchor: str
    element: ET.Element  # the compounddef, or the first memberdef
    overloads: list[ET.Element] = field(default_factory=list)


def run_doxygen() -> None:
    if not shutil.which("doxygen"):
        sys.exit("make_api.py: Doxygen is not on the PATH (https://www.doxygen.nl)")
    if XML.exists():
        shutil.rmtree(XML)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    subprocess.run(["doxygen", "Doxyfile"], cwd=DOCS, check=True)


def short(name: str) -> str:
    return name.removeprefix(NAMESPACE)


def slug(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "-", short(name).lower()).strip("-")


def header_of(element: ET.Element) -> str | None:
    location = element.find("location")
    if location is None:
        return None
    path = Path(location.get("file", ""))
    # Only what is declared in a public header: a template's specialization of a `std` type, or a
    # macro from a generated header, is not the engine's to document.
    if path.parent.name != "include" or path.suffix != ".hpp":
        return None
    return path.name


def line_of(element: ET.Element) -> int:
    location = element.find("location")
    return int(location.get("line", "0")) if location is not None else 0


def page_of(header: str) -> str:
    return Path(header).stem + ".md"


# Text --------------------------------------------------------------------------------------------


def escape(text: str) -> str:
    """Plain text as Markdown that shows it unchanged."""
    text = text.replace("\\", "\\\\")
    for character in "*_[]`":
        text = text.replace(character, "\\" + character)
    return text.replace("<", "&lt;").replace(">", "&gt;")


def plain(element: ET.Element | None) -> str:
    return " ".join("".join(element.itertext()).split()) if element is not None else ""


def tidy(code: str) -> str:
    """Doxygen's spacing of a declaration (`std::vector< T >`, `int=0`) as the engine writes it."""
    code = re.sub(r"<\s+", "<", code)
    code = re.sub(r"\s+>", ">", code)
    code = re.sub(r"(?<=[\w)\]>])=(?=[\w{(\-:\"'.])", " = ", code)
    return code


class Writer:
    """Turns Doxygen's description markup into Markdown, resolving its references to pages."""

    def __init__(self, links: dict[str, str], names: dict[str, str]):
        self.links = links
        # A documented name, as a comment writes it in backticks (`TickClock`, `Animator::Fired`), to
        # its link: Doxygen links only what it resolves itself, which misses most of them.
        self.names = names

    def link(self, refid: str | None, text: str) -> str:
        target = self.links.get(refid or "")
        return f"[{text}]({target})" if target else text

    def inline(self, element: ET.Element) -> str:
        """An element's inline content, with its tail left to the caller."""
        parts = [escape(element.text or "")]
        for child in element:
            parts.append(self.inline_element(child))
            parts.append(escape(child.tail or ""))
        return "".join(parts)

    def inline_element(self, element: ET.Element) -> str:
        tag = element.tag
        if tag == "computeroutput":
            text = "".join(element.itertext()).strip()
            ref = element.find("ref")
            code = f"`{text}`" if "`" not in text else f"`` {text} ``"
            if ref is not None and ref.text and ref.text.strip() == text:
                return self.link(ref.get("refid"), code)
            target = self.names.get(re.sub(r"\(\)$", "", text.removeprefix(NAMESPACE)))
            return f"[{code}]({target})" if target else code
        if tag == "ref":
            return self.link(element.get("refid"), self.inline(element))
        if tag == "bold":
            return f"**{self.inline(element)}**"
        if tag in ("emphasis", "italic"):
            return f"*{self.inline(element)}*"
        if tag == "ulink":
            return f"[{self.inline(element)}]({element.get('url')})"
        if tag in ("sp", "linebreak"):
            return " "
        if tag == "anchor":
            return ""
        # A character Doxygen writes as an element named after its HTML entity: `--` in a comment
        # arrives as `<ndash/>`.
        character = html.entities.html5.get(f"{tag};")
        if character is not None and len(element) == 0 and not element.text:
            return character
        return self.inline(element)

    def blocks(self, description: ET.Element | None) -> list[str]:
        """A description as Markdown blocks: paragraphs, lists, code and notes."""
        if description is None:
            return []
        out: list[str] = []
        for para in description.findall("para"):
            out.extend(self.para(para))
        return [block for block in out if block.strip()]

    def para(self, para: ET.Element) -> list[str]:
        # Doxygen nests a list or a code block inside the paragraph it interrupts, so a paragraph is
        # its inline runs with the blocks between them.
        out: list[str] = []
        run = [escape(para.text or "")]

        def flush():
            text = " ".join("".join(run).split())
            if text:
                out.append(text)
            run.clear()

        for child in para:
            block = self.block(child)
            if block is None:
                run.append(self.inline_element(child))
            else:
                flush()
                out.append(block)
            run.append(escape(child.tail or ""))
        flush()
        return out

    def block(self, element: ET.Element) -> str | None:
        tag = element.tag
        if tag in ("itemizedlist", "orderedlist"):
            bullet = "-" if tag == "itemizedlist" else "1."
            items = []
            for item in element.findall("listitem"):
                text = "\n\n".join(self.blocks(item))
                items.append(f"{bullet} " + text.replace("\n", "\n    "))
            return "\n".join(items)
        if tag == "programlisting":
            lines = ["".join(self.code_text(line)) for line in element.findall("codeline")]
            return "```cpp\n" + "\n".join(lines) + "\n```"
        if tag in ("verbatim", "preformatted"):
            return "```text\n" + (element.text or "").strip("\n") + "\n```"
        if tag == "simplesect":
            kind = element.get("kind")
            body = "\n\n".join(self.blocks(element))
            if kind in ("note", "warning", "attention", "remark"):
                admonition = "warning" if kind in ("warning", "attention") else "note"
                return f"!!! {admonition}\n\n" + indent(body)
            label = {"return": "Returns", "see": "See also", "pre": "Requires", "post": "Ensures"}.get(kind or "", "")
            if kind == "par":
                label = plain(element.find("title"))
            return f"**{label}** {body}" if label else body
        if tag == "parameterlist":
            rows = []
            for item in element.findall("parameteritem"):
                names = ", ".join(f"`{plain(n)}`" for n in item.iter("parametername"))
                text = " ".join(self.blocks(item.find("parameterdescription")))
                rows.append(f"- {names}: {text}")
            title = {"param": "Parameters", "templateparam": "Template parameters", "exception": "Throws"}.get(element.get("kind", ""), "Parameters")
            return f"**{title}**\n\n" + "\n".join(rows)
        if tag == "heading":
            return f"**{self.inline(element)}**"
        if tag == "blockquote":
            return "\n".join("> " + line for line in "\n\n".join(self.blocks(element)).splitlines())
        if tag == "table":
            return "\n\n".join(" | ".join(plain(cell) for cell in row) for row in element.findall("row"))
        return None

    def code_text(self, element: ET.Element):
        yield element.text or ""
        for child in element:
            if child.tag == "sp":
                yield " "
            else:
                yield from self.code_text(child)
            yield child.tail or ""

    def cell(self, description: ET.Element | None) -> str:
        """A description on one line, for a table cell."""
        text = "<br><br>".join(block.replace("\n", " ") for block in self.blocks(description))
        return text.replace("|", "\\|")


def indent(text: str) -> str:
    return "\n".join("    " + line if line else "" for line in text.splitlines())


# Declarations ------------------------------------------------------------------------------------


def template_line(element: ET.Element) -> str:
    params = element.find("templateparamlist")
    if params is None:
        return ""
    parts = []
    for param in params.findall("param"):
        text = plain(param.find("type"))
        name = plain(param.find("declname")) or plain(param.find("defname"))
        if name and not text.endswith(name):
            text = f"{text} {name}"
        default = plain(param.find("defval"))
        if default:
            text += f" = {default}"
        parts.append(text)
    return f"template <{', '.join(parts)}>\n"


def split_arguments(args: str) -> tuple[str, str]:
    """`(int, float) const override` into the parenthesized list and what follows it."""
    depth = 0
    for index, character in enumerate(args):
        if character == "(":
            depth += 1
        elif character == ")":
            depth -= 1
            if depth == 0:
                return args[: index + 1], args[index + 1 :]
    return args, ""


def signature(member: ET.Element) -> str:
    """A function as the engine writes one: `auto Name(Args) const -> Type override`."""
    name = plain(member.find("name"))
    kind_type = plain(member.find("type"))
    args, rest = split_arguments(member.findtext("argsstring") or "")
    rest = rest.replace(" ", "")
    qualifiers = [word for word in ("const", "noexcept") if word in re.findall(r"const|noexcept", rest)]
    trailing = [word for word in ("override", "final") if word in rest]
    body = next((f" = {word}" for word in ("default", "delete") if f"={word}" in rest), "")
    if rest.endswith("=0"):
        body = " = 0"
    prefix = []
    if member.get("explicit") == "yes":
        prefix.append("explicit")
    if member.get("static") == "yes":
        prefix.append("static")
    if member.get("virt") in ("virtual", "pure-virtual") and not trailing:
        prefix.append("virtual")
    if member.get("constexpr") == "yes":
        prefix.append("constexpr")
    # `virtual`, `static` and the like arrive in the type when Doxygen cannot place them.
    for word in ("static", "virtual", "constexpr", "inline", "friend"):
        if kind_type.startswith(word + " "):
            kind_type = kind_type.removeprefix(word + " ")
            if word not in prefix and word != "inline":
                prefix.append(word)
    head = " ".join(prefix + [""])
    after = "".join(" " + q for q in qualifiers)
    tail = "".join(" " + t for t in trailing) + body
    if not kind_type or name.startswith("operator ") or name.startswith("~"):
        return tidy(f"{template_line(member)}{head}{name}{args}{after}{tail}")
    return tidy(f"{template_line(member)}{head}auto {name}{args}{after} -> {kind_type}{tail}")


def summary(writer: Writer, element: ET.Element) -> str:
    """The brief, or the detailed description's first sentence when there is no brief."""
    text = writer.cell(element.find("briefdescription"))
    if text:
        return text
    blocks = writer.blocks(element.find("detaileddescription"))
    if not blocks or blocks[0].startswith(("```", "-", "!!!", "**")):
        return ""
    first = blocks[0].replace("\n", " ")
    match = re.match(r"(.+?\.)(\s|$)", first)
    return (match.group(1) if match else first).replace("|", "\\|")


def description(writer: Writer, element: ET.Element) -> list[str]:
    return writer.blocks(element.find("briefdescription")) + writer.blocks(element.find("detaileddescription"))


# Pages -------------------------------------------------------------------------------------------


class Reference:
    def __init__(self):
        self.compounds: dict[str, ET.Element] = {}
        self.pages: dict[str, list[Entry]] = {}
        self.links: dict[str, str] = {}
        self.names: dict[str, str] = {}
        self.load()
        self.writer = Writer(self.links, self.names)

    def load(self) -> None:
        index = ET.parse(XML / "index.xml").getroot()
        for compound in index.findall("compound"):
            kind = compound.get("kind")
            if kind not in ("class", "struct", "union", "concept", "namespace", "file"):
                continue
            root = ET.parse(XML / f"{compound.get('refid')}.xml").getroot()
            for definition in root.findall("compounddef"):
                self.compounds[definition.get("id", "")] = definition
        for definition in self.compounds.values():
            kind = definition.get("kind")
            name = plain(definition.find("compoundname"))
            if kind in ("class", "struct", "union", "concept"):
                if definition.get("prot", "public") != "public" or not name.startswith(NAMESPACE):
                    continue
                header = header_of(definition)
                if header:
                    self.add(header, Entry(short(name), kind, line_of(definition), slug(name), definition))
            elif kind == "namespace" and name.startswith("kuki"):
                for section in definition.findall("sectiondef"):
                    self.add_members(section, name)
            elif kind == "file":
                header = header_of(definition)
                for section in definition.findall("sectiondef"):
                    for member in section.findall("memberdef"):
                        if header and member.get("kind") == "define":
                            member_name = plain(member.find("name"))
                            self.add(header, Entry(member_name, "define", line_of(member), slug(member_name), member))
        for header, entries in self.pages.items():
            entries.sort(key=lambda entry: entry.line)
            page = page_of(header)
            for entry in entries:
                for element in [entry.element, *entry.overloads]:
                    self.links[element.get("id", "")] = f"{page}#{entry.anchor}"
                self.names.setdefault(entry.name, f"{page}#{entry.anchor}")
                if entry.kind in ("class", "struct", "union"):
                    for member in self.members(entry.element):
                        member_name = plain(member.find("name"))
                        self.links[member.get("id", "")] = f"{page}#{entry.anchor}-{slug(member_name)}"
                        self.names.setdefault(f"{entry.name}::{member_name}", f"{page}#{entry.anchor}-{slug(member_name)}")
                if entry.kind == "enum":
                    for value in entry.element.findall("enumvalue"):
                        self.links[value.get("id", "")] = f"{page}#{entry.anchor}"

    def add(self, header: str, entry: Entry) -> None:
        self.pages.setdefault(header, []).append(entry)

    def add_members(self, section: ET.Element, namespace: str) -> None:
        functions: dict[tuple[str, str], Entry] = {}  # by header and name
        for member in section.findall("memberdef"):
            kind = member.get("kind")
            if kind not in ("function", "typedef", "variable", "enum") or member.get("prot", "public") != "public":
                continue
            header = header_of(member)
            if not header:
                continue
            name = short(f"{namespace}::{plain(member.find('name'))}")
            # Overloads, and a variable template's specializations, are one entry under one name.
            key = (header, name.split("<")[0].strip())
            if key in functions:
                functions[key].overloads.append(member)
                continue
            functions[key] = entry = Entry(name, kind, line_of(member), slug(name), member)
            self.add(header, entry)

    def members(self, compound: ET.Element) -> list[ET.Element]:
        """A type's members a game can reach: the public ones, and a class's protected ones."""
        reachable = ("public", "protected") if compound.get("kind") == "class" else ("public",)
        found = []
        for section in compound.findall("sectiondef"):
            for member in section.findall("memberdef"):
                if member.get("prot") in reachable and member.get("kind") != "friend":
                    found.append(member)
        return found

    # Writing --------------------------------------------------------------------------------------

    def write(self) -> list[str]:
        if API.exists():
            shutil.rmtree(API)
        API.mkdir(parents=True)
        written = []
        for header in sorted(self.pages):
            (API / page_of(header)).write_text(self.header_page(header), encoding="utf-8")
            written.append(header)
        (API / "index.md").write_text(self.index_page(), encoding="utf-8")
        return written

    def header_summary(self, header: str) -> str:
        for entry in self.pages[header]:
            text = summary(self.writer, entry.element)
            if text:
                return text
        return ""

    def header_page(self, header: str) -> str:
        entries = self.pages[header]
        lines = []
        brief = plain(entries[0].element.find("briefdescription")) if entries else ""
        if brief:
            lines += ["---", f"description: {quote(brief)}", "---", ""]
        lines += [f"# {header}", "", "```cpp", f"#include <{header}>", "```", ""]
        lines += ["| Name | Kind | Summary |", "| --- | --- | --- |"]
        for entry in entries:
            lines.append(f"| [`{entry.name}`](#{entry.anchor}) | {kind_label(entry)} | {summary(self.writer, entry.element)} |")
        lines.append("")
        for entry in entries:
            lines += self.entry(entry)
        return "\n".join(lines).rstrip() + "\n"

    def entry(self, entry: Entry) -> list[str]:
        lines = [f"## {entry.name} {{#{entry.anchor}}}", "", f"<span class=\"kuki-kind\">{kind_label(entry)}</span>", ""]
        element = entry.element
        if entry.kind in ("class", "struct", "union"):
            declaration = f"{template_line(element)}{entry.kind} {entry.name.split('::')[-1]}"
            bases = [f"{b.get('prot', 'public')} {plain(b)}" for b in element.findall("basecompoundref")]
            if bases:
                declaration += " : " + ", ".join(bases)
            lines += ["```cpp", tidy(declaration), "```", ""]
            lines += paragraphs(description(self.writer, element))
            lines += self.type_members(entry)
        elif entry.kind == "concept":
            code = plain_code(element.find("initializer")).replace(f"concept {NAMESPACE}", "concept ")
            lines += ["```cpp", re.sub(r" {2,}", " ", code), "```", ""]
            lines += paragraphs(description(self.writer, element))
        elif entry.kind == "enum":
            lines += ["```cpp", enum_declaration(element), "```", ""]
            lines += paragraphs(description(self.writer, element))
            lines += self.enum_values(element)
        elif entry.kind == "typedef":
            lines += ["```cpp", tidy(f"{template_line(element)}using {entry.name.split('::')[-1]} = {plain(element.find('type'))};"), "```", ""]
            lines += paragraphs(description(self.writer, element))
        elif entry.kind == "variable":
            lines += ["```cpp", "\n".join(tidy(variable_declaration(m)) for m in [element, *entry.overloads]), "```", ""]
            lines += paragraphs(description(self.writer, element))
        elif entry.kind == "define":
            params = ", ".join(plain(p) for p in element.findall("param/defname"))
            lines += ["```cpp", f"#define {entry.name}" + (f"({params})" if element.find("param") is not None else ""), "```", ""]
            lines += paragraphs(description(self.writer, element))
        elif entry.kind == "function":
            lines += ["```cpp", "\n\n".join(signature(m) for m in [element, *entry.overloads]), "```", ""]
            for overload in [element, *entry.overloads]:
                lines += paragraphs(description(self.writer, overload))
        return lines

    def type_members(self, entry: Entry) -> list[str]:
        groups: dict[str, list[ET.Element]] = {}
        for member in self.members(entry.element):
            groups.setdefault(member_group(member), []).append(member)
        lines = []
        for group in ("Types", "Constants", "Fields", "Static fields", "Constructors", "Functions", "Static functions", "Protected functions", "Protected fields"):
            members = groups.get(group)
            if not members:
                continue
            lines += [f"### {group}", ""]
            if group in ("Types", "Constants", "Fields", "Static fields", "Protected fields"):
                lines += self.member_table(entry, members)
            else:
                lines += self.member_functions(entry, members)
        return lines

    def member_table(self, entry: Entry, members: list[ET.Element]) -> list[str]:
        lines = ["| Name | Type | Value | Description |", "| --- | --- | --- | --- |"]
        for member in members:
            name = plain(member.find("name"))
            anchor = f"{entry.anchor}-{slug(name)}"
            kind = member.get("kind")
            if kind == "enum":
                kind_type, value = "enum", ", ".join(plain(v.find("name")) for v in member.findall("enumvalue"))
            elif kind == "typedef":
                kind_type, value = "alias", plain(member.find("type"))
            else:
                kind_type, value = plain(member.find("type")), plain(member.find("initializer")).removeprefix("=").strip()
            text = self.writer.cell(member.find("briefdescription"))
            detail = self.writer.cell(member.find("detaileddescription"))
            text = "<br><br>".join(t for t in (text, detail) if t)
            lines.append(f"| <a id=\"{anchor}\"></a>`{name}` | {table_code(kind_type)} | {table_code(value)} | {text} |")
        return lines + [""]

    def member_functions(self, entry: Entry, members: list[ET.Element]) -> list[str]:
        lines = []
        by_name: dict[str, list[ET.Element]] = {}
        for member in members:
            by_name.setdefault(plain(member.find("name")), []).append(member)
        for name, overloads in by_name.items():
            anchor = f"{entry.anchor}-{slug(name)}"
            lines += [f"#### {name} {{#{anchor}}}", "", "```cpp", "\n\n".join(signature(m) for m in overloads), "```", ""]
            for overload in overloads:
                lines += paragraphs(description(self.writer, overload))
        return lines

    def enum_values(self, element: ET.Element) -> list[str]:
        values = element.findall("enumvalue")
        if not values:
            return []
        texts = ["<br><br>".join(t for t in (self.writer.cell(value.find("briefdescription")), self.writer.cell(value.find("detaileddescription"))) if t) for value in values]
        if not any(texts):
            return ["| Value |", "| --- |", *(f"| `{plain(value.find('name'))}` |" for value in values), ""]
        lines = ["| Value | Description |", "| --- | --- |"]
        for value, text in zip(values, texts):
            lines.append(f"| `{plain(value.find('name'))}` | {text} |")
        return lines + [""]

    def index_page(self) -> str:
        lines = [
            "# API reference",
            "",
            "Everything a game is given: the engine's public headers, one page each, with every type, function and constant they declare in the order they declare them. A game includes a header by its bare name (`#include <gesture.hpp>`), and everything in it is in `namespace kuki`.",
            "",
            "## Headers",
            "",
            "| Header | Summary |",
            "| --- | --- |",
        ]
        for header in sorted(self.pages):
            lines.append(f"| [{header}]({page_of(header)}) | {self.header_summary(header)} |")
        lines += ["", "## Types", ""]
        types = sorted(
            ((entry.name, header, entry) for header, entries in self.pages.items() for entry in entries if entry.kind in ("class", "struct", "union", "enum", "typedef", "concept")),
            key=lambda item: item[0].lower(),
        )
        letter = ""
        for name, header, entry in types:
            if name[0].upper() != letter:
                letter = name[0].upper()
                lines += ["", f"### {letter}", ""]
            lines.append(f"- [`{name}`]({page_of(header)}#{entry.anchor}): {kind_label(entry)} in `{header}`")
        return "\n".join(lines) + "\n"


def member_group(member: ET.Element) -> str:
    kind = member.get("kind")
    protected = member.get("prot") == "protected"
    static = member.get("static") == "yes"
    if kind in ("typedef", "enum"):
        return "Types"
    if kind == "variable":
        if protected:
            return "Protected fields"
        if member.get("constexpr") == "yes" or (static and "const" in plain(member.find("type")).split()):
            return "Constants"
        return "Static fields" if static else "Fields"
    if protected:
        return "Protected functions"
    if not plain(member.find("type")) and not plain(member.find("name")).startswith("operator"):
        return "Constructors"
    return "Static functions" if static else "Functions"


def kind_label(entry: Entry) -> str:
    return {"typedef": "alias", "variable": "constant", "define": "macro"}.get(entry.kind, entry.kind)


def enum_declaration(element: ET.Element) -> str:
    scoped = "enum class" if element.get("strong") == "yes" else "enum"
    name = plain(element.find("name"))
    underlying = plain(element.find("type"))
    return f"{scoped} {name}" + (f" : {underlying}" if underlying else "")


def variable_declaration(element: ET.Element) -> str:
    words = []
    if element.get("static") == "yes":
        words.append("static")
    kind_type = plain(element.find("type"))
    if element.get("constexpr") == "yes" and "constexpr" not in kind_type:
        words.append("constexpr")
    words += [kind_type, plain(element.find("name"))]
    initializer = plain(element.find("initializer"))
    if initializer:
        words.append(initializer if initializer.startswith(("=", "{")) else f"= {initializer}")
    return template_line(element) + " ".join(w for w in words if w) + ";"


def plain_code(element: ET.Element | None) -> str:
    return "".join(element.itertext()).strip() if element is not None else ""


def table_code(text: str) -> str:
    if not text:
        return ""
    text = tidy(text).replace("|", "\\|")
    return f"`{text}`" if "`" not in text else f"`` {text} ``"


def paragraphs(blocks: list[str]) -> list[str]:
    lines = []
    for block in blocks:
        lines += [block, ""]
    return lines


def quote(text: str) -> str:
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_config(headers: list[str]) -> None:
    text = CONFIG.read_text(encoding="utf-8")
    if NAV_MARKER not in text:
        sys.exit(f"make_api.py: {CONFIG.name} has no line `{NAV_MARKER}` to list the headers at")
    indentation = next(line[: len(line) - len(line.lstrip())] for line in text.splitlines() if NAV_MARKER in line)
    entries = "\n".join(f'{indentation}{{ "{header}" = "api/{page_of(header)}" }},' for header in headers)
    text = text.replace(f"{indentation}{NAV_MARKER}", entries)
    GENERATED_CONFIG.write_text(text, encoding="utf-8")


def copy_icons() -> None:
    IMAGES.mkdir(parents=True, exist_ok=True)
    for source, name in ICONS.items():
        shutil.copyfile(source, IMAGES / name)


def main() -> int:
    copy_icons()
    run_doxygen()
    reference = Reference()
    headers = reference.write()
    write_config(headers)
    print(f"Wrote {len(headers)} header pages to {API.relative_to(REPO).as_posix()} and {GENERATED_CONFIG.relative_to(REPO).as_posix()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
