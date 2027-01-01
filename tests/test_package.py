"""Check archive staging independently of installed GUI libraries."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from apps import package


class Packaging(unittest.TestCase):
    def test_distinct_launchers(self):
        def fake_build(app, path):
            path.write_bytes(b"native")

        for system in ("Darwin", "Linux", "Windows"):
            with self.subTest(system=system), tempfile.TemporaryDirectory() as work:
                root = Path(work)
                with patch.object(package, "build", fake_build), patch.object(
                        package.sp, "check_output", return_value="1.0"):
                    data = package.stage(root, system, False)
                self.assertNotEqual(data["binary"].casefold(), data["launcher"].casefold())
                self.assertEqual((root / data["binary"]).read_bytes(), b"native")
                script = (root / data["launcher"]).read_text()
                self.assertIn(Path(data["binary"]).name, script)
