"""External BAT trace tests, no physical measurements or device connection."""
from io import StringIO
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
from battery_measurements import compare, measure


def sample(rows, limit=3600000):
    return measure(StringIO("time_ms,current_ma,voltage_mv\n" + rows), limit)


class BatteryMeasurements(unittest.TestCase):
    def test_irregular_clock_and_wake_extrema(self):
        trace = sample("500,20,3900\n900500,80,3450\n3600500,40,3800\n")
        self.assertEqual(trace["duration_ms"], 3600000)
        self.assertAlmostEqual(trace["mean_ma"], 57.5)
        self.assertAlmostEqual(trace["charge_mah"], 57.5)
        self.assertEqual(trace["peak_ma"], 80)
        self.assertEqual(trace["min_mv"], 3450)
        self.assertEqual(trace["max_gap_ms"], 2700000)
        self.assertEqual(trace["samples"], 3)

    def test_energy_uses_simultaneous_voltage_and_current(self):
        before = sample("0,100,4000\n1000,200,3500\n3000,100,4000\n")
        after = sample("100,100,4000\n3100,100,4000\n")
        self.assertEqual(before["mean_ma"], 150)
        self.assertAlmostEqual(before["energy_mwh"], 550 * 3 / 3600)
        result = compare(before, after, None)
        self.assertAlmostEqual(result["reduction_mwh"], 150 * 3 / 3600)
        with self.assertRaisesRegex(ValueError, "overflow"):
            sample("0,1e280,1e280\n1,1,1")

    def test_fractional_intervals_at_the_gap_limit(self):
        trace = sample("0.1,20,3900\n0.2,80,3450\n0.3,40,3800\n0.4,10,3700", 0.1)
        self.assertEqual(trace["duration_ms"], 0.3)
        self.assertEqual(trace["max_gap_ms"], 0.1)

    def test_equal_duration_and_error_bands(self):
        before = sample("0,100,3800\n1800000,100,3800\n")
        after = sample("5,90,3800\n100,90,3800\n1800005,90,3800\n")
        result = compare(before, after, 4)
        self.assertAlmostEqual(result["reduction_ma"], 10)
        self.assertAlmostEqual(result["reduction_mah"], 5)
        self.assertTrue(result["above_error_bound"])
        self.assertFalse(compare(before, after, 5)["above_error_bound"])
        self.assertFalse(compare(after, before, 1)["above_error_bound"])
        self.assertIsNone(compare(before, after, None)["above_error_bound"])
        for bound in (-1, float("nan"), float("inf")):
            with self.assertRaises(ValueError):
                compare(before, after, bound)
        with self.assertRaises(ValueError):
            compare(before, sample("0,90,3800\n1799999,90,3800\n"), 1)

    def test_no_silent_repairs_or_interpolation_across_outages(self):
        for data in ("", "0,42,3800\n", "0,21,3800\n0,18,3800", "1,21,3800\n0,18,3800",
                     "0,10,3800\n51,20,3800", "0,-1,3800\n50,1,3800", "0,10,0\n50,10,1",
                     "0,NaN,3800\n50,12,3700", "0,1,inf\n50,12,3700", "0,8,3800\n50,1",
                     "0,9,3800\n50,200,3500,other", "0,1e308,3800\n50,1e308,3700"):
            with self.subTest(data=data), self.assertRaises(ValueError):
                sample(data, 50)
        with self.assertRaises(ValueError):
            measure(StringIO("time_ms,current_a,voltage_mv\n0,1,3800\n50,2,3800"), 50)
        self.assertEqual(sample("0,1,3800\n50,1,3800", 50)["samples"], 2)


if __name__ == "__main__":
    unittest.main()
