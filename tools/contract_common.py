#!/usr/bin/env python3
"""Source parsing for the contract checks."""
from __future__ import annotations

import re

# Match each comment/literal in one pass so delimiters inside a string, or
# quotes inside a comment, cannot consume real code later in the file. Consume
# backslash-LF/CRLF continuations inside // comments without changing offsets.
NON_CODE_RE = re.compile(
    r'//(?:\\\r?\n|[^\n])*|/\*.*?\*/|'
    r'(?:u8|u|U|L)?R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"|'
    r'"(?:\\.|[^"\\])*"|(?<![\w\'])(?:u8|u|U|L)?\'(?:\\.|[^\'\\])*\'',
    re.DOTALL,
)


def strip_non_code(text: str) -> str:
    """Blank C++ comments and literals, preserving token boundaries and lines."""
    return NON_CODE_RE.sub(lambda match: re.sub(r"[^\n]", " ", match.group()), text)
