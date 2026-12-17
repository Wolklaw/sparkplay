"""Spark Play: Game Boy, Game Boy Color, Game Boy Advance, 3DS, N64 and GameCube.

The same code also runs Temple of Time's games (its own folder, TempleOfTime, next to this repository): the four
Zeldas, played as they are or randomized, alone or with friends. Which of the two this is comes from SPARK_PLAY_APP,
which Temple of Time's own start sets, with its version in TEMPLE_OF_TIME_VERSION; a game's window is started with
the same environment, so it's the same app's."""

import os

VERSION = "0.4.1"                   # Spark Play's: build.ps1 and release.yml read this line
TEMPLE_VERSION = os.environ.get("TEMPLE_OF_TIME_VERSION", "")   # templeoftime/__init__.py

APPS = {
    #                  name              id                           version         its folders' name
    "spark-play":     ("Spark Play",     "dev.wolklaw.SparkPlay",     VERSION,        "spark-play"),
    "temple-of-time": ("Temple of Time", "dev.wolklaw.TempleOfTime",  TEMPLE_VERSION, "temple-of-time"),
}
APP = os.environ.get("SPARK_PLAY_APP", "")
if APP not in APPS:
    APP = "spark-play"
TEMPLE = APP == "temple-of-time"
APP_NAME, APP_ID, VERSION, SLUG = APPS[APP]
