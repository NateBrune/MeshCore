#!/usr/bin/env python3
"""Checks a served copy of the site: every page, image, stylesheet and file it links to on the same site answers
200, and every #anchor exists. Links to other sites are listed, not fetched.

    python3 -m http.server -d OUT_DIR 8099 &   then   web/check-links.py http://localhost:8099/
"""
import sys
import urllib.error
import urllib.parse
import urllib.request
from html.parser import HTMLParser


class Page(HTMLParser):
    def __init__(self):
        super().__init__()
        self.links, self.ids = [], set()

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if "id" in a:
            self.ids.add(a["id"])
        for k in ("href", "src"):
            if a.get(k) and not (tag == "a" and k == "src"):
                self.links.append(a[k])


def fetch(url):
    with urllib.request.urlopen(url, timeout=10) as r:
        return r.status, r.headers.get("Content-Type", ""), r.read()


def main():
    start = sys.argv[1] if len(sys.argv) > 1 else "http://localhost:8099/"
    host = urllib.parse.urlsplit(start).netloc
    todo, seen, pages, bad, outside, anchors = [start], set(), {}, [], set(), []
    while todo:
        url = todo.pop()
        if url in seen:
            continue
        seen.add(url)
        try:
            status, kind, body = fetch(url)
        except (urllib.error.URLError, OSError) as e:
            bad.append(f"{url}: {e}")
            continue
        if status != 200 or not body:
            bad.append(f"{url}: {status}, {len(body)} bytes")
        if "text/html" not in kind:
            continue
        p = Page()
        p.feed(body.decode("utf-8", "replace"))
        pages[url] = p.ids
        for link in p.links:
            full = urllib.parse.urljoin(url, link)
            parts = urllib.parse.urlsplit(full)
            if parts.scheme not in ("http", "https"):
                continue
            if parts.netloc != host:
                outside.add(full)
                continue
            if parts.fragment:
                anchors.append((url, full))
            todo.append(urllib.parse.urlunsplit(parts._replace(fragment="")))
    for src, full in anchors:
        page, frag = full.split("#", 1)
        if page in pages and frag not in pages[page]:
            bad.append(f"{src}: no #{frag} in {page}")
    print(f"{len(seen)} on the site checked ({len(pages)} pages), {len(outside)} links elsewhere not fetched:")
    for u in sorted(outside):
        print("  ", u)
    for b in bad:
        print("BROKEN", b)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
