"""Run with python3 tools/test_check_sat.py."""
import unittest

from check_sat import report, scan


def row(count, size):
    return b"".join(bytes([0, 128, size, (i + 1) % count, 0, 0, 0, 128])
                    for i in range(count))


class BudgetTest(unittest.TestCase):
    def test_limits(self):
        # 16x8 tiles in pixels, then narrow count and wide pixel overflow.
        self.assertFalse(report(scan(row(20, 4)))[0])
        self.assertTrue(report(scan(row(21, 0)))[0])
        self.assertFalse(report(scan(row(10, 12)))[0])
        self.assertTrue(report(scan(row(11, 12)))[0])

    def test_links_and_clipping(self):
        # Skip entry 1. Entry 0 spans -31..0, entry 2 spans 223..230.
        data = bytes.fromhex("0061 0302 0000 0080  0080 0f01 0000 0080 "
                             "015f 0800 0000 0080")
        lines = scan(data)
        self.assertEqual(lines[0], [(0, 8)])
        self.assertEqual(lines[223], [(2, 24)])
        self.assertEqual(sum(map(len, lines)), 2)

    def test_invalid(self):
        for data in (b"", bytes(7), bytes(648), row(2, 0)[:8],
                     row(2, 0)[:8] + row(2, 0)[:8]):
            with self.assertRaises(ValueError):
                scan(data)


if __name__ == "__main__":
    unittest.main()
