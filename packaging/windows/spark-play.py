# The entry point of both Windows exes: "Spark Play.exe" (windowed: the library, and the game windows
# it starts) and spark-play-cli.exe (console: the `spark-play` command).
import os
import sys

# A windowed exe has no stdout or stderr, and printing to None raises
for name in ("stdout", "stderr"):
    if getattr(sys, name) is None:
        setattr(sys, name, open(os.devnull, "w"))

from sparkplay.__main__ import main  # noqa: E402

sys.exit(main())
