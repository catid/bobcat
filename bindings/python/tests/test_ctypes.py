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
