import unittest

import libtorrent as lt


class BencodeTests(unittest.TestCase):
    def test_nested_binary_and_text(self):
        value = {"z": bytearray(b"\xff\x00"), b"a": [-3, "é", {}, []]}
        encoded = b"d1:ali-3e2:\xc3\xa9delee1:z2:\xff\x00e"
        self.assertEqual(lt.bencode(value), encoded)
        self.assertEqual(lt.bdecode(bytearray(encoded)),
                         {b"a": [-3, b"\xc3\xa9", {}, []], b"z": b"\xff\x00"})

    def test_legacy_values(self):
        self.assertEqual(lt.bencode((0, 128, 255)), b"\x00\x80\xff")
        with self.assertWarns(DeprecationWarning):
            self.assertEqual(lt.bencode(None), b"0:")

    def test_integer_range(self):
        for value in (-2**53, 2**63 - 1):
            self.assertEqual(lt.bdecode(lt.bencode(value)), value)
        with self.assertRaises(OverflowError):
            lt.bencode(2**63)

    def test_large_negative_integers(self):
        for number in (-10**18, -(2**63)):
            token = f"i{number}e".encode()
            self.assertEqual(lt.bencode(number), token)
            self.assertEqual(lt.bdecode(token), number)

    def test_invalid_inputs(self):
        with self.assertRaises(RuntimeError):
            lt.bdecode(b"d1:a")
        with self.assertRaises(TypeError):
            lt.bencode({1: "invalid key"})
