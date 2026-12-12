"""Public-key construction tests; known insecure vectors are fixtures only."""
import itertools
import unittest

import development_fund as f


class DevelopmentFundTests(unittest.TestCase):
    def setUp(self):
        self.keys = f.TEST_KEYS

    def fixture(self, keys):
        return f.construct(keys, allow_test_keys=True)

    def test_fixed_vector(self):
        got = self.fixture(self.keys)
        self.assertEqual(got["threshold"], 2)
        self.assertEqual(got["key_count"], 3)
        self.assertEqual(got["script_hash160"], "15fc0754e73eb85d1cbce08786fadb7320ecb8dc")
        self.assertEqual(got["script_pub_key"], "a91415fc0754e73eb85d1cbce08786fadb7320ecb8dc87")
        self.assertEqual(got["development_p2sh_address"], "PAbRGFwZESsqGWgweGpzvx9LmM7UN6BCET")
        self.assertEqual(len(bytes.fromhex(got["redeem_script"])), 105)
        self.assertEqual(got["redeem_script"], "52" + "".join("21" + k for k in self.keys) + "53ae")

    def test_all_permutations(self):
        expected = self.fixture(self.keys)
        for keys in itertools.permutations(self.keys):
            with self.subTest(keys=keys):
                self.assertEqual(self.fixture(keys), expected)
        self.assertEqual(self.fixture([k.upper() for k in self.keys]), expected)

    def test_reject_wrong_count(self):
        for keys in ([], self.keys[:1], self.keys[:2], self.keys + self.keys[:1]):
            with self.assertRaises(ValueError):
                self.fixture(keys)

    def test_reject_duplicate_and_negated_keys(self):
        for duplicate in (self.keys[0], "03" + self.keys[0][2:]):
            with self.assertRaises(ValueError):
                self.fixture((self.keys[0], duplicate, self.keys[2]))

    def test_reject_invalid_curve_and_encoding(self):
        for invalid in ("", "ff" * 33, "02" + "00" * 32, "02" + "ff" * 32,
                        "04" + "00" * 64, "aa" * 32, "02" + "zz" * 32,
                        self.keys[0] + "00"):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                self.fixture((invalid, self.keys[1], self.keys[2]))

    def test_known_insecure_fixture_rejected_by_default(self):
        with self.assertRaises(ValueError):
            f.construct(self.keys)
        with self.assertRaises(ValueError):
            f.construct(("03" + self.keys[0][2:], self.keys[1], self.keys[2]))

    def test_base58check_leading_zero_vector(self):
        self.assertEqual(f.base58check(bytes(21)), "1111111111111111111114oLvT2")


if __name__ == "__main__":
    unittest.main()
