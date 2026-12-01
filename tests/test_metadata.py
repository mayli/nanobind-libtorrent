import hashlib
import os
from pathlib import Path
import tempfile
import unittest

import libtorrent as lt


# A v1 torrent with one four-byte file and one piece.
INFO = (b"d6:lengthi4e4:name8:test.txt12:piece lengthi16384e6:pieces20:"
        + hashlib.sha1(b"data").digest() + b"e")
METAINFO = b"d4:info" + INFO + b"e"


class MetadataTests(unittest.TestCase):
    def test_metadata_from_bytes_and_filename(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "example.torrent"
            path.write_bytes(METAINFO)
            for source in (METAINFO, str(path)):
                info = lt.torrent_info(source)
                self.assertEqual(info.name(), "test.txt")
                self.assertEqual(info.total_size(), 4)
                self.assertEqual(info.num_pieces(), 1)
                self.assertEqual(info.piece_length(), 16384)
                self.assertEqual(info.num_files(), 1)
                digest = info.info_hash()
                self.assertEqual(digest.to_bytes(), hashlib.sha1(INFO).digest())
                digest.clear()
                self.assertFalse(info.info_hash().is_all_zeros())
                files = info.files()
                del info
                self.assertEqual(files.num_files(), 1)
                self.assertEqual(files.file_size(0), 4)
                self.assertEqual(files.file_path(idx=0, save_path=directory),
                                 os.path.join(directory, "test.txt"))

    def test_metadata_constructors(self):
        fields = lt.bdecode(METAINFO)
        for source in (fields, bytearray(METAINFO), lt.torrent_info(METAINFO)):
            info = lt.torrent_info(source)
            self.assertTrue(info.is_valid())
            self.assertEqual(info.metadata(), INFO)
            self.assertEqual(info.metadata_size(), len(INFO))
            self.assertEqual(info.hash_for_piece(0), hashlib.sha1(b"data").digest())
            self.assertEqual(info.piece_size(0), 4)
            self.assertEqual(info.files().file_name(0), "test.txt")
            self.assertEqual(info.creation_date(), 0)

        digest = lt.sha1_hash("a" * 20)
        placeholder = lt.torrent_info(info_hash=digest)
        self.assertFalse(placeholder.is_valid())
        self.assertEqual(placeholder.info_hash(), digest)
        self.assertEqual(placeholder.metadata(), b"")

    def test_load_limits(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "example.torrent"
            path.write_bytes(METAINFO)
            with self.assertRaises(RuntimeError):
                lt.torrent_info(str(path), {"max_buffer_size": 1})
            for source in (str(path), METAINFO, bytearray(METAINFO), lt.bdecode(METAINFO)):
                self.assertEqual(lt.torrent_info(source, {}).name(), "test.txt")
                for limits in ({"max_decode_tokens": 1}, {"max_pieces": 0},
                               {"max_decode_depth": 1}):
                    with self.subTest(source=type(source), limits=limits):
                        with self.assertRaises(RuntimeError):
                            lt.torrent_info(source, limits)

    def test_magnet_round_trip(self):
        info = lt.torrent_info(METAINFO)
        params = lt.parse_magnet_uri(lt.make_magnet_uri(info) + "&tr=https%3A%2F%2Ftracker.example")
        self.assertIsInstance(params, lt.add_torrent_params)
        self.assertEqual(params.name, info.name())
        self.assertEqual(params.info_hash, info.info_hash())
        self.assertEqual(params.trackers, ["https://tracker.example"])
        params.trackers = ["https://new.example"]
        self.assertEqual(params.trackers, ["https://new.example"])
        params.save_path = "."
        self.assertEqual(params.save_path, ".")

    def test_sha1_hash(self):
        data = bytes(range(20))
        digest = lt.sha1_hash(data)
        self.assertEqual(digest.to_string(), data)
        self.assertEqual(str(digest), data.hex())
        self.assertEqual(hash(digest), hash(str(digest)))
        self.assertIs(lt.peer_id, lt.sha1_hash)
        self.assertLess(lt.sha1_hash(), digest)

    def test_invalid_metadata_and_magnet(self):
        with self.assertRaises(RuntimeError):
            lt.torrent_info(b"bad metadata")
        with self.assertRaises(RuntimeError):
            lt.parse_magnet_uri("bad magnet")
