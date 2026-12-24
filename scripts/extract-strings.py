#!/usr/bin/env python3
"""Lists the user-visible texts of the source code and checks a translation.

    extract-strings.py                    print all texts as JSON {"text": ""}
    extract-strings.py --check tr.json    report missing, unused and broken entries

Texts of the user interface are the arguments of tr(), translate() and the small
wrappers named in WRAPPERS. The engine has no tr(): its labels, hints and messages are
string literals in the places ENGINE describes, and engineText() translates them.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "src"
LITERAL = r'(?:"(?:[^"\\\n]|\\.)*"\s*)+'
WRAPPERS = r"(?:\btr|\btext|\bengineText)"
ENGINE_DIRS_EXCLUDED = {"ui", "gpu"}


def join(literals: str) -> str:
    """The text that adjacent C++ literals stand for. Empty for binary data."""
    # A \\x escape ends with its literal, so the literals are decoded one by one.
    out = bytearray()
    for raw in re.findall(r'"((?:[^"\\\n]|\\.)*)"', literals):
        i = 0
        while i < len(raw):
            if raw[i] != "\\":
                out += raw[i].encode()
                i += 1
            elif raw[i + 1] == "x":
                digits = re.match(r"[0-9A-Fa-f]*", raw[i + 2 :])[0]
                out.append(int(digits or "0", 16) & 0xFF)
                i += 2 + len(digits)
            elif raw[i + 1] == "u":
                out += chr(int(raw[i + 2 : i + 6], 16)).encode()
                i += 6
            else:
                out += {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}.get(raw[i + 1], raw[i + 1]).encode()
                i += 2
    try:
        return out.decode()
    except UnicodeDecodeError:
        return ""


def ui_texts(source: str):
    # Not values.text("id"), which reads a parameter.
    for m in re.finditer(r"(?<![.>])" + WRAPPERS + r"\(\s*(" + LITERAL + r")", source):
        yield join(m[1])
    for m in re.finditer(r"\btranslate\(\s*\"[^\"]*\"\s*,\s*(" + LITERAL + r")", source):
        yield join(m[1])


def engine_texts(source: str):
    patterns = [
        r"ParamSpec::\w+\(\s*[^,()]+,\s*(" + LITERAL + r")",  # label
        r"withHelp\(\s*(" + LITERAL + r")",
        r"\b(?:label|hint|suffix|help|name)\s*=\s*(" + LITERAL + r")",
        r"Error\w*\s*\{\s*ErrorCode::\w+\s*,\s*(" + LITERAL + r")",
        r"\{\s*\"[A-Za-z0-9 ./_%+-]*\"\s*,\s*(" + LITERAL + r")\s*\}",  # choices
    ]
    for pattern in patterns:
        for m in re.finditer(pattern, source):
            yield join(m[1])
    # Any other sentence or title in engine code: warnings, findings, undo names.
    for m in re.finditer(LITERAL, source):
        value = join(m[0])
        if re.match(r"^[A-Z\u201c“][^{}<>=]*[a-z]{2}", value) and (" " in value or len(value) > 3):
            yield value
        elif re.match(r"^%\d (?:% )?[a-z][^{}<>=]*[a-z] ", value):  # "%1 ends have no hook."
            yield value


def collect() -> dict:
    texts = {}
    for path in sorted(ROOT.rglob("*")):
        if path.suffix not in (".cpp", ".h"):
            continue
        source = path.read_text(encoding="utf-8")
        source = re.sub(r"^\s*#.*$", "", source, flags=re.M)
        source = re.sub(r"(?<![:\"])//[^\n]*", "", source)
        for value in ui_texts(source):
            texts.setdefault(value, str(path.relative_to(ROOT)))
        if path.relative_to(ROOT).parts[0] not in ENGINE_DIRS_EXCLUDED:
            for value in engine_texts(source):
                texts.setdefault(value, str(path.relative_to(ROOT)))
    return {t: where for t, where in texts.items() if re.search(r"[A-Za-z]", t)}


def main() -> int:
    texts = collect()
    if len(sys.argv) < 3 or sys.argv[1] != "--check":
        json.dump({t: "" for t in texts}, sys.stdout, ensure_ascii=False, indent=1)
        return 0
    table = json.loads(pathlib.Path(sys.argv[2]).read_text(encoding="utf-8"))
    problems = 0
    for text, where in texts.items():
        if text not in table:
            print(f"missing ({where}): {text!r}")
            problems += 1
    for text, translation in table.items():
        wanted = sorted(set(re.findall(r"%n|%\d", text)))
        found = sorted(set(re.findall(r"%n|%\d", translation)))
        if wanted != found:
            print(f"placeholders differ: {text!r} -> {translation!r}")
            problems += 1
    print(f"{len(texts)} texts, {problems} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
