import copy
import unittest

from bench.apps import regressions
from bench.measure import compare, oracle


class RegressionChecks(unittest.TestCase):
    def test_regression_floors(self):
        old = {"profile": {"cpu": "same"},
               "medians": {"ruin/queued": {"bytes": 10000, "peak_kib": 512, "run_ms": 10,
                                          "check_ms": 1, "build_ms": 100, "agent_ns": 5}}}
        current = copy.deepcopy(old)
        self.assertEqual(compare(old, current), [])
        row = current["medians"]["ruin/queued"]
        for name in row:
            row[name] *= 1.01
        self.assertEqual(compare(old, current), [])
        for name in row:
            row[name] *= 2
        self.assertEqual(len(compare(old, current)), len(row))
        current["profile"]["cpu"] = "different"
        with self.assertRaises(ValueError):
            compare(old, current)

    def test_native_app_regression(self):
        old = {"profile": {"cc": "cc"}, "medians": {
            "new/speed/decimal": {"cpu_ms": 10, "run_ms": 12, "peak_kib": 1000, "bytes": 16000}}}
        current = copy.deepcopy(old)
        self.assertEqual(list(regressions(old, current)), [])
        current["medians"]["new/speed/decimal"].update(cpu_ms=15, peak_kib=1200)
        self.assertEqual(len(list(regressions(old, current))), 2)
        current["profile"]["cc"] = "other"
        with self.assertRaises(ValueError):
            list(regressions(old, current))

    def test_oracle(self):
        self.assertEqual(oracle(2), f"{(1664525 + 1) * 1664525}\n".encode())
