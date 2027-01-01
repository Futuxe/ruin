import copy
import unittest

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

    def test_oracle(self):
        self.assertEqual(oracle(2), f"{(1664525 + 1) * 1664525}\n".encode())
