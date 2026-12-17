"""A game's places, how they hang together, and what it takes to get to them.

Each game has them as text (oot_logic.py), a line each:

    = macro | rule              short for a rule
    @ Region | Dungeon          a part of the game; the lines below are in it. +both: coming here
                                as a child means it can be reached grown up too, and back
    > Region | rule             the way to another region
    * Place | what the running game calls it | what's there in the original | rule | tags
    ! Event | rule              something that, once done, stays done

A rule is made of and, or and brackets, and of names: items, events, macros, settings, child and
adult. Nothing means always. Hookshot(2) is two of them, Key(3) three of the dungeon's small keys,
and Boss_Key its boss key. A rule can't ask for something not to be there: whatever more is found
never closes a way."""

import ast
import re
from dataclasses import dataclass
from typing import Any, Callable, Dict, Iterable, List, Set, Tuple

OF_DUNGEONS = ("Map", "Compass", "Small Key", "Boss Key")       # short for the ones of the dungeon it's in
START, WON = "Start", "Won"         # the region it begins in, and the event that ends it

Rule = Callable[[List[int], bool], bool]


class BadRules(ValueError):
    pass


@dataclass(frozen=True)
class Place:
    name: str
    match: Tuple                    # what the running game calls it
    item: str                       # what's there in the original
    region: str
    dungeon: str = ""
    tags: Tuple[str, ...] = ()


def ident(name: str) -> str:
    """An item's or event's name, the way rules write it."""
    return re.sub(r"\W+", "_", name.replace("'", "")).strip("_")


def match_of(text: str) -> Tuple:
    """"c 3E 0C" is ("c", 0x3E, 0x0C); "x Anything" is ("x", "Anything")."""
    kind, _, rest = text.partition(" ")
    if kind == "x":
        return kind, rest.strip()
    return (kind,) + tuple(int(x, 16) for x in rest.split())


class _Compiler(ast.NodeTransformer):
    """A rule's names, as what they stand for."""

    def __init__(self, map_: "Map"):
        self.map, self.dungeon = map_, ""
        self.inside: List[str] = []

    def compile(self, text: str, dungeon: str) -> Rule:
        self.dungeon, self.inside = dungeon, []
        code = ast.parse("lambda h, adult: 0", mode="eval")
        code.body.body = self.part(text or "True")
        return eval(compile(ast.fix_missing_locations(code), "<rule>", "eval"), {})

    def part(self, text: str) -> ast.expr:
        try:
            tree = ast.parse(text, mode="eval").body
        except SyntaxError as e:
            raise BadRules(f"can't read the rule: {text}") from e
        return self.visit(tree)

    def has(self, name: str, n: int) -> ast.expr:
        if name in ("Key", "Boss_Key"):
            name = ident(self.dungeon + (" Small Key" if name == "Key" else " Boss Key"))
        if name not in self.map.numbers:
            raise BadRules(f"what's {name}?")
        self.map.used.add(name)
        return ast.parse(f"h[{self.map.numbers[name]}] >= {n}", mode="eval").body

    def visit_BoolOp(self, node):
        # what the settings decide needn't be asked again
        ends = isinstance(node.op, ast.Or)
        left = []
        for v in node.values:
            v = self.visit(v)
            if not isinstance(v, ast.Constant):
                left.append(v)
            elif v.value == ends:
                return ast.Constant(ends)
        if not left:
            return ast.Constant(not ends)
        return left[0] if len(left) == 1 else ast.BoolOp(node.op, left)

    def visit_Name(self, node):
        name = node.id
        if name == "adult":
            return ast.Name("adult", ast.Load())
        if name == "child":
            return ast.UnaryOp(ast.Not(), ast.Name("adult", ast.Load()))
        if name in self.map.settings:
            return ast.Constant(bool(self.map.settings[name]))
        if name in self.map.macros:
            if name in self.inside:
                raise BadRules(f"{name} is made of itself")
            self.inside.append(name)
            out = self.part(self.map.macros[name])
            self.inside.pop()
            return out
        return self.has(name, 1)

    def visit_Constant(self, node):
        if not isinstance(node.value, bool):
            raise BadRules(f"{node.value} isn't a rule")
        return node

    def visit_Call(self, node):
        if not (isinstance(node.func, ast.Name) and len(node.args) == 1 and not node.keywords
                and isinstance(node.args[0], ast.Constant) and isinstance(node.args[0].value, int)):
            raise BadRules("a name can only have a number after it")
        return self.has(node.func.id, node.args[0].value)

    def generic_visit(self, node):
        raise BadRules(f"a rule can't have a {type(node).__name__}")


class Map:
    """A game, with the settings it's played with."""

    def __init__(self, text: str, items: Iterable[str], settings: Dict[str, Any]):
        self.settings = settings
        self.macros: Dict[str, str] = {}
        self.used: Set[str] = set()         # what some rule asks for
        rows = [(line.strip()[0], [p.strip() for p in line.strip()[1:].split("|")])
                for line in text.splitlines() if line.strip() and not line.strip().startswith("#")]
        idents = {name: ident(name) for name in items}
        names = dict.fromkeys(list(idents.values()) + [ident(f[0]) for k, f in rows if k == "!"])
        self.numbers = {name: i for i, name in enumerate(names)}
        self.item_numbers = {name: self.numbers[i] for name, i in idents.items()}
        for kind, f in rows:
            if kind == "=":
                self.macros[f[0]] = f[1]
        self.places: Dict[str, Place] = {}
        self.both: Set[str] = set()
        # by region, what there is to try there: the rule, the line's mark, and where it leads
        self.here: Dict[str, List[Tuple[Rule, str, Any]]] = {}
        compiler, region, dungeon = _Compiler(self), "", ""
        ways = [START]
        for kind, f in rows:
            def rule(n):
                try:
                    return compiler.compile(f[n] if len(f) > n else "", dungeon)
                except BadRules as e:
                    raise BadRules(f"{region}: {f[0]}: {e}") from None
            if kind == "@":
                region, dungeon = f[0], f[1] if len(f) > 1 else ""
                if dungeon == "+both":
                    self.both.add(region)
                    dungeon = ""
                if region in self.here:
                    raise BadRules(f"{region} is there twice")
                self.here[region] = []
            elif kind == ">":
                ways.append(f[0])
                self.here[region].append((rule(1), ">", f[0]))
            elif kind == "!":
                self.here[region].append((rule(1), "!", self.numbers[ident(f[0])]))
            elif kind == "*":
                if f[0] in self.places:
                    raise BadRules(f"{f[0]} is there twice")
                tags = tuple(f[4].split()) if len(f) > 4 else ()
                item = f"{dungeon} {f[2]}" if f[2] in OF_DUNGEONS else f[2]
                self.places[f[0]] = Place(f[0], match_of(f[1]), item, region, dungeon, tags)
                self.here[region].append((rule(3), "*", f[0]))
            elif kind != "=":
                raise BadRules(f"what's a {kind} line?")
        lost = set(ways) - set(self.here)
        if lost:
            raise BadRules("no such region: " + ", ".join(sorted(lost)))
        self.won = self.numbers[WON]


class Trip:
    """Going through a game, with more and more items."""

    def __init__(self, map_: Map):
        self.map = map_
        self.has = [0] * len(map_.numbers)
        self.seen: Set[Tuple[str, bool]] = set()
        self.reached: Set[str] = set()
        self.wait: List[Tuple[Rule, bool, str, Any]] = []
        self.enter(START, False)

    @property
    def won(self) -> bool:
        return bool(self.has[self.map.won])

    def take(self, item: str, n: int = 1) -> None:
        self.has[self.map.item_numbers[item]] += n

    def enter(self, region: str, adult: bool) -> None:
        if (region, adult) in self.seen:
            return
        self.seen.add((region, adult))
        self.wait += [(rule, adult, kind, what) for rule, kind, what in self.map.here[region]]
        if region in self.map.both:
            self.enter(region, not adult)
            self.enter(START, True)
            self.enter(START, False)

    def go(self) -> List[str]:
        """As far as it goes with what there is. The places that weren't reached before."""
        new: List[str] = []
        moved = True
        while moved:
            moved = False
            now, self.wait = self.wait, []
            for one in now:
                rule, adult, kind, what = one
                done = ((what, adult) in self.seen if kind == ">" else what in self.reached if kind == "*"
                        else self.has[what])
                if done:
                    continue
                if not rule(self.has, adult):
                    self.wait.append(one)
                elif kind == ">":
                    self.enter(what, adult)
                    moved = True
                elif kind == "*":
                    self.reached.add(what)
                    new.append(what)
                else:
                    self.has[what] = 1
                    moved = True
        return new
