"""A game played as "Original": every extra off, and the player's own settings left alone."""
import json
import os
import tempfile
import unittest
from unittest import mock

from sparkplay import paths


class Original(unittest.TestCase):
    def test_in_game_changes_stay_in_that_game(self):
        with tempfile.TemporaryDirectory() as d:
            conf = os.path.join(d, "settings.json")
            with open(conf, "w", encoding="utf-8") as fh:
                json.dump({"n64_freecam": True, "n64_volume": 80}, fh)
            with mock.patch.object(paths, "CONFIG", conf), mock.patch.dict(os.environ, {"SPARK_PLAY_ORIGINAL": "1"}):
                self.assertFalse(paths.load_settings()["n64_freecam"])
                paths.update_settings({"n64_freecam": False, "n64_widescreen": True, "n64_volume": 50})
            with open(conf, encoding="utf-8") as fh:
                self.assertEqual(json.load(fh), {"n64_freecam": True, "n64_volume": 50})


if __name__ == "__main__":
    unittest.main()
