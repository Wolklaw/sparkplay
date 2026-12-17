"""The seed's pages of the pause menu: what's left to find and where, and what's been had."""

import textwrap
from typing import Callable, List, Optional

from . import menu64
from .rando import hints, seed as seeds, track

R = menu64.Row
SEE, BACK = "ENTER/A OPEN   ESC/B BACK", "ESC/B BACK"


def opens(page: Callable[[], menu64.Page]) -> Callable:
    return lambda d: page() if d >= 0 else None


def short(place: str, area: str) -> str:
    """A place's name, on its area's page."""
    rest = place[len(area):].lstrip(" ") if place.startswith(area + " ") else ""
    return rest or place


def told(text: str, under: str = "") -> List[R]:
    """A row to read: a name, over as many lines as it takes, and something under it."""
    lines = textwrap.wrap(text.upper(), menu64.WIDTH - 2) or [""]
    return [R(lines[0])] + [R(x, note=True) for x in lines[1:] + (
        textwrap.wrap(under.upper(), menu64.WIDTH - 2) if under else [])]


def area_page(a: track.Area) -> menu64.Page:
    def build():
        rows = []
        for head, places in ("YOU CAN GET", a.now), ("NOT YET", a.later):
            if places:
                rows.append(R(f"{head}: {len(places)}", heading=True))
                for p in places:
                    rows += told(short(p, a.name))
        if a.had:
            rows.append(R(f"FOUND: {len(a.had)}", heading=True))
            for p, item in a.had:
                rows += told(short(p, a.name), item)
        return rows
    return menu64.Page(a.name, build, BACK)


def items_page(t: track.Track, found: seeds.Found) -> menu64.Page:
    def build():
        return [R(i.upper(), (lambda n=n: f"x{n}") if n > 1 else None) for i, n in t.useful(found)] or [R("NOTHING YET")]
    return menu64.Page("Items had", build, BACK)


def places_page(t: track.Track, found: seeds.Found, title: str) -> menu64.Page:
    def build():
        areas = t.areas(found)
        rows = [R("ITEMS HAD", lambda: str(sum(n for _, n in t.useful(found))),
                  opens(lambda: items_page(t, found)))]
        for head, some in (("SOMETHING TO GET", [a for a in areas if a.now]),
                           ("NOTHING YET", [a for a in areas if a.later and not a.now]),
                           ("ALL FOUND", [a for a in areas if not a.now and not a.later])):
            if some:
                rows.append(R(head, heading=True))
                for a in some:
                    rows.append(R(a.name.upper(), lambda a=a: (f"{len(a.now)} NOW " if a.now else "")
                                  + f"{len(a.had)}/{a.count}".rjust(6), opens(lambda a=a: area_page(a))))
        return rows
    return menu64.Page(title, build, SEE)


def hints_page(h: hints.Hints) -> menu64.Page:
    def build():
        heard, out = h.told(), []
        for head, some in (("TOLD SO FAR", [t for t, news in heard if news]),
                           ("FOUND SINCE", [t for t, news in heard if not news])):
            if some:
                out.append(R(head, heading=True))
                for t in some:
                    out += told(t)
        return out or [R("NONE YET", heading=True)] + told(h.how)
    return menu64.Page("Hints", build, BACK)


def rows(seed: seeds.Seed, n: int, found: seeds.Found, h: Optional[hints.Hints] = None) -> List[R]:
    """For the pause menu: the world that's played, then the rest of the seed's."""
    out = []
    for i in [n] + [i for i in range(len(seed.worlds)) if i != n]:
        label = "PLACES FOUND" if i == n else f"  {seed.called(i, n).upper()}"
        mine = seed.worlds[i].player == seed.worlds[n].player
        tracks: List[track.Track] = []

        def page(i=i, tracks=tracks):
            if not tracks:
                tracks.append(track.Track(seed, i))
            return places_page(tracks[0], found, "Places" if i == n else seeds.GAMES[seed.worlds[i].game])

        def count(i=i):
            return f"{sum(w == i for w, _ in found.order)} / {len(seed.worlds[i].places)}"
        out.append(R(label[:menu64.WIDTH - 12], count, opens(page) if mine else None))
        if h and i == n:
            out.append(R("HINTS", lambda: str(len(h.told())), opens(lambda: hints_page(h))))
    return out
