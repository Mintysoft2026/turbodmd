#!/usr/bin/env python3
"""Turns a release-notes file into the summary that goes in latest.json.

From 2.6.0 a release-notes file starts with a "## Summary" section: short bullet points that
say in very general terms what changed ("Changes to the clock"). The feed carries at most
four of them, one to a line, and the line "and other changes" when there are more. That is
all the board's Updates page shows.

A file without a Summary section (releases before 2.6.0) gives the first few bullet points
joined with "; ", each kept whole even when it runs over several lines in the file.

  python3 scripts/feed_notes.py < release-notes/v2.0.0.md
"""
import re
import sys

MAX_BULLETS = 5
MAX_CHARS = 600
MAX_SUMMARY = 4            # the rule: at most four bullet points on the Updates page
MAX_SUMMARY_CHARS = 48     # each short enough for one line on a phone
OTHER = "and other changes"


def short_summary(text):
    """The lines for the feed from the "## Summary" section, or None when the file has none."""
    lines, inside, more = [], False, False
    for line in text.splitlines():
        if line.startswith("#"):
            if inside:
                break
            inside = re.match(r"^##\s+summary\s*$", line.strip(), re.I) is not None
            continue
        if not inside:
            continue
        m = re.match(r"^[-*] +(.*)$", line)
        if m:
            lines.append(re.sub(r"\*\*|`", "", m.group(1)).strip().rstrip(".;"))
        elif line.strip().lower().rstrip(".") == OTHER:
            more = True
    if not lines:
        return None
    out = lines[:MAX_SUMMARY]
    if more or len(lines) > MAX_SUMMARY:
        out.append(OTHER)
    return "\n".join(out)


def summary(text, max_bullets=MAX_BULLETS, max_chars=MAX_CHARS):
    short = short_summary(text)
    if short is not None:
        return short
    bullets, cur = [], None
    for line in text.splitlines():
        m = re.match(r"^[-*] +(.*)$", line)
        if m:
            cur = [m.group(1).strip()]
            bullets.append(cur)
        elif cur is not None and line[:1] in (" ", "\t") and line.strip():
            cur.append(line.strip())            # the bullet carries on
        else:
            cur = None                          # blank line, heading or plain paragraph
    out = []
    for b in bullets[:max_bullets]:
        t = re.sub(r"\*\*|`", "", " ".join(b))  # plain words: the board shows it as text
        out.append(t.rstrip(".;"))
    s = "; ".join(out)
    if len(s) > max_chars:
        s = s[:max_chars - 3].rsplit(" ", 1)[0] + "..."
    return s


if __name__ == "__main__":
    print(summary(sys.stdin.read()))
