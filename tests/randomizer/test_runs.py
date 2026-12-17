"""What runs each game of a seed."""

import ast
import importlib
import inspect
import unittest

from sparkplay.rando import play


def kept(kind):
    """The names a class keeps things under (self.name = ...)."""
    for n in ast.walk(ast.parse(inspect.getsource(kind))):
        if isinstance(n, ast.Attribute) and isinstance(n.ctx, ast.Store) and getattr(n.value, "id", "") == "self":
            yield n.attr


class Runs(unittest.TestCase):
    def test_names(self):
        """Nothing's kept under a routine's name: it'd be lost."""
        for game, module in play.RUNS.items():
            kind = importlib.import_module("sparkplay.rando." + module).Run
            for c in kind.__mro__[:-1]:
                for name in kept(c):
                    self.assertFalse(inspect.isfunction(getattr(kind, name, None)), f"{game}: {name}")


if __name__ == "__main__":
    unittest.main()
