#!/usr/bin/env python3
"""build.py: writes kern.einblick.dev's pages (index, releases/, install/, install/shell/) into public/ from src/,
INSTALL.md and INSTALL-SHELL.md.

    python3 -I update/site/build.py [--out DIR] [--install PATH/TO/INSTALL.md] [--install-shell PATH/TO/INSTALL-SHELL.md]

The install pages are the two guides rendered with a small Markdown converter (below) that knows only what those
files use, so a guide on the site and the one in the repository are the same text. It stops on a construct it does not
know rather than printing it wrongly. Standard library only. publish.sh runs this before it deploys."""
import html, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "src")
REPO = "https://github.com/Devko/KERN/blob/main/"


def fail(msg):
    sys.exit("build.py: " + msg)


# ---------------------------------------------------------------- Markdown (the subset INSTALL.md uses)

def slug(text):
    s = re.sub(r"<[^>]+>", "", text).strip().lower()
    s = re.sub(r"[^\w\- ]", "", s)
    return s.replace(" ", "-")


GUIDES = {"INSTALL.md": "/install/", "INSTALL-SHELL.md": "/install/shell/"}   # the guides the site carries itself


def link_target(url):
    if url.startswith(("http://", "https://", "#", "mailto:")):
        return url
    name, sep, frag = url.partition("#")
    if name in GUIDES:
        return GUIDES[name] + sep + frag
    return REPO + url.lstrip("./")


TAG = re.compile(r"\[((?:A\d+|R\d+|V:S\d+)[^\]]*)\](?!\()")


def inline(text):
    """Code spans are set aside first (so **`x`** and links around them work), then escapes, links, bold, italic, tags."""
    spans = []

    def keep(m):
        spans.append("<code>" + html.escape(m.group(1), quote=False) + "</code>")
        return "\x00%d\x00" % (len(spans) - 1)
    t = inline_plain(re.sub(r"`([^`]+)`", keep, text))
    return re.sub("\x00(\\d+)\x00", lambda m: spans[int(m.group(1))], t)


def inline_plain(t):
    t = html.escape(t, quote=False)
    t = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", lambda m: '<a href="%s">%s</a>' % (html.escape(link_target(html.unescape(m.group(2))), quote=True), m.group(1)), t)
    t = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", t)
    t = re.sub(r"(?<![\w*])\*([^*\s][^*]*?)\*(?![\w*])", r"<i>\1</i>", t)
    t = TAG.sub(lambda m: '<span class="tag">[%s]</span>' % m.group(1), t)
    return t


def split_row(line):
    cells = line.strip().strip("|").split("|")
    return [c.strip() for c in cells]


def render(md, headings):
    lines = md.split("\n")
    out, i, n = [], 0, len(lines)
    while i < n:
        line = lines[i]
        if not line.strip():
            i += 1
            continue
        m = re.match(r"^(#{1,4}) +(.*)$", line)
        if m:
            lvl, txt = len(m.group(1)), m.group(2)
            hid = slug(txt)
            headings.append((lvl, hid, re.sub(r"[`*]", "", txt)))
            out.append('<h%d id="%s">%s</h%d>' % (lvl, hid, inline(txt), lvl))
            i += 1
            continue
        m = re.match(r"^( *)(`{3,})(.*)$", line)
        if m:
            ind, fence = len(m.group(1)), m.group(2)
            i += 1
            code = []
            while i < n and not re.match(r"^ *" + fence + r" *$", lines[i]):
                code.append(lines[i][ind:] if lines[i][:ind].strip() == "" else lines[i])
                i += 1
            if i >= n:
                fail("an unclosed code fence")
            i += 1
            out.append("<pre><code>" + html.escape("\n".join(code), quote=False) + "</code></pre>")
            continue
        if line.startswith("|"):
            rows = []
            while i < n and lines[i].startswith("|"):
                rows.append(lines[i])
                i += 1
            if len(rows) < 2 or not re.match(r"^\|[ :\-|]+\|$", rows[1]):
                fail("a table without a header separator: " + rows[0][:40])
            head = split_row(rows[0])
            t = ["<table><thead><tr>" + "".join("<th>%s</th>" % inline(c) for c in head) + "</tr></thead><tbody>"]
            for r in rows[2:]:
                cells = split_row(r)
                if len(cells) != len(head):
                    fail("a table row with %d cells, the header has %d: %s" % (len(cells), len(head), r[:50]))
                t.append("<tr>" + "".join("<td>%s</td>" % inline(c) for c in cells) + "</tr>")
            out.append("".join(t) + "</tbody></table>")
            continue
        if line.startswith(">"):
            q = []
            while i < n and lines[i].startswith(">"):
                q.append(re.sub(r"^> ?", "", lines[i]))
                i += 1
            out.append("<blockquote>" + render("\n".join(q), []) + "</blockquote>")
            continue
        m = re.match(r"^( *)([-*]|\d+\.) +(.*)$", line)
        if m:
            ordered = m.group(2)[0].isdigit()
            base = len(m.group(1))
            items = []
            while i < n:
                mm = re.match(r"^( {%d})([-*]|\d+\.) +(.*)$" % base, lines[i])
                if not mm:
                    break
                width = len(mm.group(2)) + 1 + base
                body = [mm.group(3)]
                i += 1
                while i < n:
                    cur = lines[i]
                    if not cur.strip():
                        j = i
                        while j < n and not lines[j].strip():
                            j += 1
                        if j < n and len(lines[j]) - len(lines[j].lstrip(" ")) >= width:
                            body.append("")
                            i += 1
                            continue
                        break
                    if len(cur) - len(cur.lstrip(" ")) >= width:
                        body.append(cur[width:])
                        i += 1
                        continue
                    if re.match(r"^( *)([-*]|\d+\.) +", cur):
                        break
                    body.append(cur.strip())   # a lazy continuation line
                    i += 1
                sub = "\n".join(body)
                rendered = render(sub, [])
                if rendered.startswith("<p>") and rendered.count("<p>") == 1 and rendered.endswith("</p>"):
                    rendered = rendered[3:-4]   # a tight item: no paragraph
                items.append("<li>" + rendered + "</li>")
            tag = "ol" if ordered else "ul"
            out.append("<%s>%s</%s>" % (tag, "".join(items), tag))
            continue
        if re.match(r"^<[a-z]", line):
            fail("raw HTML in the Markdown: " + line[:40])
        para = []
        while i < n and lines[i].strip() and not re.match(r"^(#{1,4} |\|| *`{3}|>| *([-*]|\d+\.) +)", lines[i]):
            para.append(lines[i].strip())
            i += 1
        if not para:
            fail("a line the converter cannot place: " + line[:50])
        out.append("<p>" + inline(" ".join(para)) + "</p>")
    return "\n".join(out)


def link_sections(body, heads):
    """`§5` and `§3.2` in the running text become links to the heading that starts with that number."""
    ids = {}
    for _lvl, hid, txt in heads:
        m = re.match(r"^(\d+[a-z]?(?:\.\d+)?)\.? ", txt)
        if m:
            ids[m.group(1)] = hid
    parts = re.split(r"(<pre>.*?</pre>|<code>.*?</code>|<h[1-4][ >].*?</h[1-4]>|<[^>]+>)", body, flags=re.S)
    for k in range(0, len(parts), 2):   # the text between tags
        parts[k] = re.sub(r"§(\d+[a-z]?(?:\.\d+)?)", lambda m: '<a href="#%s">§%s</a>' % (ids[m.group(1)], m.group(1)) if m.group(1) in ids else m.group(0), parts[k])
    return "".join(parts)


# ---------------------------------------------------------------- pages

def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


def page(title, description, body, script="", cur=""):
    t = read("page.html")
    for k, v in (("title", title), ("description", description), ("css", read("site.css")), ("body", body), ("script", script),
                 ("cur_install", ' aria-current="page"' if cur == "install" else ""),
                 ("cur_releases", ' aria-current="page"' if cur == "releases" else "")):
        t = t.replace("{{%s}}" % k, v)
    return t


def write(root, rel, text):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main():
    out = os.path.join(HERE, "public")
    install = os.path.join(HERE, "..", "..", "..", "INSTALL.md")
    install_shell = os.path.join(HERE, "..", "..", "..", "INSTALL-SHELL.md")
    a = sys.argv[1:]
    while a:
        if a[0] == "--out" and len(a) > 1:
            out = a[1]
        elif a[0] == "--install" and len(a) > 1:
            install = a[1]
        elif a[0] == "--install-shell" and len(a) > 1:
            install_shell = a[1]
        else:
            fail("usage: build.py [--out DIR] [--install INSTALL.md] [--install-shell INSTALL-SHELL.md]")
        a = a[2:]
    notice = read("notice.html")
    short = '<div class="notice short"><b>No warranty, use at your own risk.</b> KERN is beta software. <a href="/install/#top">Read the full notice</a> before you install.</div>'
    desc = "KERN: a standalone groovebox for the Akai Force that runs from an SD card."

    write(out, "index.html", page("KERN: a groovebox for the Akai Force", desc,
          read("home.html").replace("{{notice}}", notice), read("home.js")))
    write(out, "releases/index.html", page("KERN releases", "KERN releases and first-install downloads.",
          read("releases.html").replace("{{notice_short}}", short), read("releases.js"), "releases"))

    for src, rel, label, other in ((install, "install/index.html", "Install guide", ("Install from a shell (Linux, macOS, WSL)", "/install/shell/")),
                                   (install_shell, "install/shell/index.html", "Install from a shell", ("The main install guide (Windows)", "/install/"))):
        with open(src, encoding="utf-8") as f:
            md = f.read()
        heads = []
        body = render(md, heads)
        toc = ['<nav class="toc" aria-label="This guide"><p class="t">%s</p>' % label]
        for lvl, hid, txt in heads:
            if lvl == 2:
                toc.append('<a href="#%s">%s</a>' % (hid, html.escape(txt, quote=False)))
        toc.append('<p class="t other">Other route</p><a href="%s">%s</a>' % (other[1], html.escape(other[0], quote=False)))
        toc.append("</nav>")
        body = link_sections(body, heads)
        title = "Install KERN on an Akai Force" if rel == "install/index.html" else "Install KERN on an Akai Force from a shell"
        write(out, rel, page(title, "How to install KERN on an Akai Force: the card, the starter, first boot.",
              '<div class="guide" id="top">' + "".join(toc) + '<article class="doc">' + body + "</article></div>", "", "install"))
    print("site built: %s (index, releases/, install/, install/shell/)" % out)


if __name__ == "__main__":
    main()
