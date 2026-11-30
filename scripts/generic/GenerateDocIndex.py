from __future__ import annotations

import json
import re
from pathlib import Path


PROJECT_ROOT = Path(__file__).resolve().parents[2]
HEADER_ROOT = PROJECT_ROOT / "include" / "LuAudio"
OUTPUT_PATH = PROJECT_ROOT / "private" / "out" / "DocIndex.json" # alt path for myself
WEBSITE_OUTPUT_PATH = PROJECT_ROOT / "website" / "data" / "DocIndex.json"

COMMENT_RE = re.compile(r"/\*\*(.*?)\*/", re.DOTALL)
TYPE_DECLARATION_RE = re.compile(
    r"(enum\s+(?:class|struct)\b|enum\b|struct\b|class\b|using\b)\s+([A-Za-z_]\w*)"
)
METHOD_HEAD_RE = re.compile(
    r"(?P<prefix>.*?)\b(?P<name>~?[A-Za-z_]\w*)\s*\("
)
METHOD_MODIFIERS = {
    "constexpr",
    "consteval",
    "constinit",
    "explicit",
    "extern",
    "friend",
    "inline",
    "static",
    "virtual",
}
PARAM_RE = re.compile(r"@param\s+(\w+)\s+(.+)")
TAG_RE = re.compile(
    r"@(summary|details|returns|note|example|related|todo|internal)\s*(.*)"
)
LIST_TAGS = {"related": "related"}


def clean_comment(comment: str) -> list[str]:
    lines = []
    for line in comment.splitlines():
        line = re.sub(r"^\s*\*\s?", "", line).strip()
        if line:
            lines.append(line)
    return lines


def parse_comment(comment: str) -> dict:
    result = {
        "summary": "",
        "details": "",
        "returns": "",
        "example": "",
        "params": {},
        "related": [],
    }
    is_internal = False
    current_tag = None

    for line in clean_comment(comment):
        match = TAG_RE.match(line)
        if match:
            tag, value = match.groups()
            current_tag = tag
            if tag == "internal":
                is_internal = True
            elif tag in {"summary", "details", "returns", "example"}:
                result[tag] = value.strip()
            elif tag in LIST_TAGS:
                result[LIST_TAGS[tag]].append(value.strip())
            else:
                current_tag = None
            continue

        param_match = PARAM_RE.match(line)
        if param_match:
            name, text = param_match.groups()
            result["params"][name] = text.strip()
            current_tag = None
            continue

        if current_tag in {"summary", "details", "returns", "example"}:
            result[current_tag] = f"{result[current_tag]} {line}".strip()
        elif current_tag in LIST_TAGS:
            result[LIST_TAGS[current_tag]][-1] += f" {line}"

    result["isInternal"] = is_internal
    return result


def make_entry(kind: str, name: str, code: str, comment: dict, source: str) -> dict:
    params = [
        {"name": parameter, "text": text}
        for parameter, text in comment["params"].items()
    ]
    return {
        "kind": kind,
        "name": name,
        "source": source,
        "code": code,
        "summary": comment["summary"],
        "details": comment["details"],
        "returns": comment["returns"],
        "example": comment["example"],
        "params": params,
        "related": comment["related"],
        "isInternal": bool(comment.get("isInternal")),
    }


def is_documented(comment: dict) -> bool:
    return any((
        comment["summary"],
        comment["details"],
        comment["returns"],
        comment["example"],
        comment["params"],
        comment["related"],
    ))


def extract_braced_code(text: str, start: int) -> str:
    opening_brace = text.find("{", start)
    if opening_brace < 0:
        return ""

    depth = 0
    for index in range(opening_brace, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                end = index + 1
                while end < len(text) and text[end].isspace():
                    end += 1
                if end < len(text) and text[end] == ";":
                    end += 1
                return text[start:end].strip()

    return ""


def extract_method_code(text: str, start: int, opening_paren: int) -> str:
    depth = 0
    quote = ""
    escaped = False

    for index in range(opening_paren, len(text)):
        character = text[index]
        if quote:
            if escaped:
                escaped = False
            elif character == "\\":
                escaped = True
            elif character == quote:
                quote = ""
            continue

        if character in {"'", '"'}:
            quote = character
        elif character == "(":
            depth += 1
        elif character == ")":
            depth -= 1
        elif depth == 0 and character == ";":
            return text[start:index + 1].strip()
        elif depth == 0 and character == "{":
            return f"{text[start:index].strip()};"

    return ""


def extract_declaration(text: str, comment_end: int) -> tuple[str, str, str] | None:
    start = comment_end
    while start < len(text) and text[start].isspace():
        start += 1

    type_match = TYPE_DECLARATION_RE.match(text, start)
    if type_match:
        keyword, name = type_match.groups()
        if keyword.startswith("enum"):
            code = extract_braced_code(text, start)
            kind = "enum"
        elif keyword == "using":
            terminator = text.find(";", type_match.end())
            code = text[start:terminator + 1].strip() if terminator >= 0 else ""
            kind = "alias"
        elif keyword == "struct":
            code = extract_braced_code(text, start)
            if not code:
                semicolon = text.find(";", type_match.end())
                code = text[start:semicolon + 1].strip() if semicolon >= 0 else ""
            kind = keyword
        else:
            brace = text.find("{", type_match.end())
            semicolon = text.find(";", type_match.end())
            if brace >= 0 and (semicolon < 0 or brace < semicolon):
                code = text[start:brace].strip()
            elif semicolon >= 0:
                code = text[start:semicolon + 1].strip()
            else:
                code = ""
            kind = keyword

        return (kind, name, code) if code else None

    method_match = METHOD_HEAD_RE.match(text, start)
    if not method_match:
        return None

    name = method_match.group("name")
    prefix = method_match.group("prefix")
    return_type = re.sub(r"\[\[.*?\]\]", "", prefix, flags=re.DOTALL)
    return_type = re.sub(
        r"\b(?:" + "|".join(METHOD_MODIFIERS) + r")\b",
        "",
        return_type,
    ).strip()
    if name.startswith("~") or not return_type:
        return None

    code = extract_method_code(text, start, method_match.end() - 1)
    return ("method", name, code) if code else None


def parse_header(path: Path) -> list[dict]:
    text = path.read_text(encoding="utf-8")
    source = path.relative_to(HEADER_ROOT).as_posix()
    entries = []
    for comment_match in COMMENT_RE.finditer(text):
        comment = parse_comment(comment_match.group(1))
        if not is_documented(comment):
            continue

        declaration = extract_declaration(text, comment_match.end())
        if declaration:
            kind, name, code = declaration
            entries.append(make_entry(kind, name, code, comment, source))

    return entries


def main() -> None:
    entries = []
    for header in sorted(HEADER_ROOT.rglob("*.h")):
        entries.extend(parse_header(header))

    document = {
        "format": 1,
        "project": "LuAudio",
        "sourceRoot": "include/LuAudio",
        "entries": entries,
    }
    serialized_document = json.dumps(document, indent=2, ensure_ascii=False) + "\n"
    for output_path in (OUTPUT_PATH, WEBSITE_OUTPUT_PATH):
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(serialized_document, encoding="utf-8")


if __name__ == "__main__":
    main()
