import array
import os
import unittest


@unittest.skipUnless(os.getenv("BOBCAT_LIB_PATH"), "requires shared library")
class PlanTest(unittest.TestCase):
    def test_plan(self):
        from bobcat_ctypes import FecPlan
        p = FecPlan(512, 256)
        self.assertTrue(p.fingerprint)
        with self.assertRaises(ValueError):
            p.encode(b"")
        for byte in (42, 87):
            msg = bytes([byte])*32
            encoded = p.encode(msg)
            llr = bytes(208 if x & (1 << i) else 48 for x in encoded for i in range(8))
            self.assertEqual(p.decode_unverified(llr), msg)
            q8 = array.array("h", (768 if x == 48 else -768 for x in llr))
            self.assertEqual(p.decode_unverified_q8(q8, low_ram=True), msg)
            self.assertEqual(p.info.wire_fingerprint_u64, p.fingerprint)

    def test_stale_plan(self):
        from bobcat_ctypes import FecPlan
        p = FecPlan(256, 128)
        for stale in [b"", FecPlan(256, 127)._plan, FecPlan(65536, 32769)._plan]:
            p._plan = stale
            with self.assertRaises(ValueError):
                _ = p.info
            with self.assertRaises(ValueError):
                p.encode(bytes(16))
            with self.assertRaises(ValueError):
                p.decode_unverified(bytes(256))
            with self.assertRaises(ValueError):
                p.decode_unverified_q8(array.array("h", [1] * 256))
