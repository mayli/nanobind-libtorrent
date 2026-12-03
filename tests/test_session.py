import hashlib
import os
from pathlib import Path
import tempfile
import time
import unittest

import libtorrent as lt


ISOLATED = {
    "enable_dht": False,
    "enable_lsd": False,
    "enable_natpmp": False,
    "enable_upnp": False,
    "listen_interfaces": "127.0.0.1:0",
    "alert_mask": lt.alert.category_t.all_categories,
}


def metadata(data=b"data", name="test.txt"):
    info = (b"d6:lengthi" + str(len(data)).encode() + b"e4:name" +
            str(len(name)).encode() + b":" + name.encode() +
            b"12:piece lengthi16384e6:pieces20:" + hashlib.sha1(data).digest() +
            b"e")
    return b"d4:info" + info + b"e"


def wait_for(predicate, timeout=5.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.02)
    raise AssertionError("condition timed out")


def wait_for_alert(session, alert_type, timeout=5.0):
    def find():
        for alert in session.pop_alerts():
            if isinstance(alert, alert_type):
                return alert
        return None
    return wait_for(find, timeout)


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.session = lt.session(ISOLATED)

    def tearDown(self):
        self.session = None
        self.directory.cleanup()

    def add_seed(self):
        info = lt.torrent_info(metadata())
        Path(self.directory.name, "test.txt").write_bytes(b"data")
        params = lt.add_torrent_params()
        params.ti = info
        params.save_path = self.directory.name
        params.flags = (lt.torrent_flags.seed_mode |
                        lt.torrent_flags.paused |
                        lt.torrent_flags.auto_managed)
        handle = self.session.add_torrent(params)
        handle.resume()
        wait_for(lambda: handle.status().is_seeding)
        return info, handle

    def test_settings(self):
        settings = self.session.get_settings()
        self.assertFalse(settings["enable_dht"])
        self.assertIn("listen_interfaces", settings)
        self.session.apply_settings({"num_want": 66, "user_agent": "test123"})
        settings = self.session.get_settings()
        self.assertEqual(settings["num_want"], 66)
        self.assertEqual(settings["user_agent"], "test123")
        with self.assertRaises(KeyError):
            lt.session({"unexpected-key-name": 42})

    def test_add_torrent_and_status(self):
        info, handle = self.add_seed()
        self.assertTrue(handle.is_valid())
        self.assertEqual(handle.info_hash(), info.info_hash())
        self.assertEqual(handle.name(), "test.txt")
        self.assertEqual(handle.torrent_file().name(), "test.txt")
        self.assertEqual(handle.save_path(), self.directory.name)

        status = handle.status()
        self.assertEqual(status.info_hash, info.info_hash())
        self.assertEqual(status.name, "test.txt")
        self.assertEqual(status.save_path, self.directory.name)
        self.assertTrue(status.is_seeding)
        self.assertTrue(status.has_metadata)
        self.assertEqual(status.progress, 1.0)
        self.assertEqual(status.num_pieces, 1)
        self.assertEqual(status.handle, handle)
        self.assertEqual(status.last_upload, None)
        self.assertEqual(status.last_download, None)
        self.assertIsInstance(status.active_duration,
                              __import__("datetime").timedelta)
        self.assertEqual(status.state, lt.torrent_status.seeding)
        self.assertEqual(status, handle.status())

        self.assertEqual(self.session.get_torrents(), [handle])
        self.assertEqual(self.session.find_torrent(info.info_hash()), handle)
        statuses = self.session.get_torrent_status(lambda st: st.is_seeding)
        self.assertEqual(len(statuses), 1)
        refreshed = self.session.refresh_torrent_status(statuses)
        self.assertEqual(refreshed[0].info_hash, info.info_hash())

    def test_add_torrent_dict_and_flags(self):
        info = lt.torrent_info(metadata())
        Path(self.directory.name, "test.txt").write_bytes(b"data")
        handle = self.session.add_torrent({
            "ti": info,
            "save_path": self.directory.name,
            "flags": lt.torrent_flags.seed_mode | lt.torrent_flags.paused,
            "trackers": ["http://test.com/announce"],
            "url_seeds": ["http://test.com/seed"],
        })
        self.assertTrue(handle.is_valid())
        self.assertEqual(handle.status().save_path, self.directory.name)
        trackers = handle.trackers()
        self.assertEqual(trackers[0]["url"], "http://test.com/announce")
        self.assertEqual(handle.url_seeds(), ["http://test.com/seed"])
        with self.assertRaises(KeyError):
            self.session.add_torrent({"unexpected-key-name": ""})

    def test_add_piece(self):
        info = lt.torrent_info(metadata())
        params = lt.add_torrent_params()
        params.ti = info
        params.save_path = self.directory.name
        handle = self.session.add_torrent(params)
        wait_for(lambda: handle.status().state not in
                 (lt.torrent_status.checking_files,
                  lt.torrent_status.checking_resume_data))
        handle.add_piece(0, b"data", 0)
        wait_for(lambda: handle.status().progress == 1.0)
        self.assertEqual(Path(self.directory.name, "test.txt").read_bytes(),
                         b"data")

    def test_trackers_priorities_and_seeds(self):
        handle = self.session.add_torrent({
            "ti": lt.torrent_info(metadata()),
            "save_path": self.directory.name,
        })
        wait_for(lambda: handle.status().state not in
                 (lt.torrent_status.checking_files,
                  lt.torrent_status.checking_resume_data))
        self.assertEqual(handle.get_file_priorities(), [4])
        self.assertEqual(handle.get_piece_priorities(), [4])

        handle.prioritize_files([0])
        wait_for(lambda: handle.get_file_priorities() == [0])
        handle.prioritize_pieces([0])
        wait_for(lambda: handle.get_piece_priorities() == [0])
        handle.prioritize_pieces([(0, 1)])
        wait_for(lambda: handle.get_piece_priorities() == [1])
        self.assertEqual(handle.piece_priority(0), 1)
        handle.piece_priority(0, 2)
        self.assertEqual(handle.piece_priority(0), 2)
        self.assertEqual(handle.file_priority(0), 0)
        handle.file_priority(0, 1)
        wait_for(lambda: handle.file_priority(0) == 1)

        tracker = lt.announce_entry("udp://tracker1.com")
        tracker.tier = 1
        tracker.fail_limit = 2
        handle.replace_trackers([tracker])
        trackers = handle.trackers()
        self.assertEqual(trackers[0]["url"], "udp://tracker1.com")
        self.assertEqual(trackers[0]["tier"], 1)
        self.assertEqual(trackers[0]["fail_limit"], 2)
        handle.add_tracker({"url": "udp://tracker2.com", "tier": 3})
        self.assertEqual(handle.trackers()[-1]["tier"], 3)

        handle.add_url_seed("http://test.com/seed")
        self.assertIn("http://test.com/seed", handle.url_seeds())
        handle.remove_url_seed("http://test.com/seed")
        self.assertNotIn("http://test.com/seed", handle.url_seeds())
        handle.add_http_seed("http://test.com/http")
        self.assertIn("http://test.com/http", handle.http_seeds())
        handle.remove_http_seed("http://test.com/http")

    def test_alerts(self):
        info = lt.torrent_info(metadata())
        handle = self.session.add_torrent({
            "ti": info,
            "save_path": self.directory.name,
            "flags": lt.torrent_flags.paused,
        })
        alert = wait_for_alert(self.session, lt.add_torrent_alert)
        self.assertEqual(alert.what(), "add_torrent")
        self.assertEqual(alert.torrent_name, "test.txt")
        self.assertEqual(alert.handle, handle)
        self.assertEqual(alert.params.info_hash, info.info_hash())
        self.assertEqual(alert.category(),
                         int(lt.alert_category.status))
        self.assertIn("added torrent", str(alert))

        handle.save_resume_data()
        saved = wait_for_alert(self.session, lt.save_resume_data_alert)
        self.assertEqual(saved.params.info_hash, info.info_hash())
        encoded = lt.write_resume_data_buf(saved.params)
        restored = lt.read_resume_data(encoded)
        self.assertEqual(restored.info_hash, info.info_hash())

        self.session.remove_torrent(handle)
        removed = wait_for_alert(self.session, lt.torrent_removed_alert)
        self.assertEqual(removed.info_hash, info.info_hash())

    def test_state_update_alert(self):
        handle = self.session.add_torrent({
            "ti": lt.torrent_info(metadata()),
            "save_path": self.directory.name,
        })
        wait_for(lambda: handle.status().state not in
                 (lt.torrent_status.checking_files,
                  lt.torrent_status.checking_resume_data))
        self.session.post_torrent_updates()
        alert = wait_for_alert(self.session, lt.state_update_alert)
        self.assertEqual(len(alert.status), 1)
        self.assertEqual(alert.status[0].info_hash, handle.info_hash())

    def test_peer_class(self):
        info = self.add_seed()[0]
        self.assertIsInstance(info, lt.torrent_info)
        peer_class = self.session.create_peer_class("test class")
        values = self.session.get_peer_class(peer_class)
        self.assertEqual(values["label"], "test class")
        self.assertEqual(values["connection_limit_factor"], 100)
        values["download_limit"] = 1337
        values["ignore_unchoke_slots"] = True
        self.session.set_peer_class(peer_class, values)
        self.assertEqual(self.session.get_peer_class(peer_class), values)

        filt = lt.peer_class_type_filter()
        filt.add(lt.peer_class_type_filter.tcp_socket,
                 lt.session.global_peer_class_id)
        filt.remove(lt.peer_class_type_filter.utp_socket,
                    lt.session.local_peer_class_id)
        self.session.set_peer_class_type_filter(filt)
        self.session.set_peer_class_filter(lt.ip_filter())
        self.session.delete_peer_class(peer_class)

    def test_save_and_load_state(self):
        self.add_seed()
        state = self.session.save_state()
        self.assertIsInstance(state, dict)
        self.session.load_state(state)

    def test_session_status(self):
        status = self.session.status()
        self.assertGreaterEqual(status.num_peers, 0)
        self.assertIsInstance(status.dht_nodes, int)
        self.assertIsInstance(status.utp_stats, dict)

    def test_cache_info(self):
        self.add_seed()
        info = self.session.get_cache_info()
        self.assertIsInstance(info, lt.cache_status)
        self.assertIsInstance(info.pieces, list)
        self.assertIsInstance(self.session.get_cache_status(), lt.cache_status)


class FakeClockTests(unittest.TestCase):
    def test_add_torrent_params_roundtrip(self):
        info = lt.torrent_info(metadata())
        params = lt.add_torrent_params()
        params.ti = info
        params.info_hash = info.info_hash()
        params.name = "test.txt"
        params.save_path = "."
        params.trackers = ["http://test.com/announce"]
        params.tracker_tiers = [1]
        params.dht_nodes = [("1.2.3.4", 6881)]
        params.url_seeds = ["http://test.com/url"]
        params.http_seeds = ["http://test.com/http"]
        params.peers = [("5.6.7.8", 6881)]
        params.banned_peers = [("8.7.6.5", 6881)]
        params.flags = lt.torrent_flags.paused
        params.file_priorities = [1, 1]
        params.piece_priorities = [1]
        params.have_pieces = [True]
        params.verified_pieces = [False]
        params.unfinished_pieces = {0: [True, False]}
        params.renamed_files = {0: "test.txt"}
        params.merkle_tree = [b"\x00" * 20]
        params.max_uploads = 5
        params.max_connections = 6
        params.upload_limit = 7
        params.download_limit = 8
        params.total_uploaded = 9
        params.total_downloaded = 10
        params.active_time = 11
        params.finished_time = 12
        params.seeding_time = 13
        params.num_complete = 14
        params.num_incomplete = 15
        params.num_downloaded = 16

        copy = lt.add_torrent_params()
        for name in ("ti", "info_hash", "name", "save_path", "trackers",
                     "tracker_tiers", "dht_nodes", "url_seeds", "http_seeds",
                     "peers", "banned_peers", "flags", "file_priorities",
                     "piece_priorities", "have_pieces", "verified_pieces",
                     "unfinished_pieces", "renamed_files", "merkle_tree",
                     "max_uploads", "max_connections", "upload_limit",
                     "download_limit", "total_uploaded", "total_downloaded",
                     "active_time", "finished_time", "seeding_time",
                     "num_complete", "num_incomplete", "num_downloaded"):
            setattr(copy, name, getattr(params, name))
        self.assertEqual(copy.trackers, params.trackers)
        self.assertEqual(copy.peers, params.peers)
        self.assertEqual(copy.have_pieces, [True])
        self.assertEqual(copy.unfinished_pieces, {0: [True, False]})
        self.assertEqual(copy.merkle_tree, [b"\x00" * 20])
        self.assertEqual(copy.flags, int(lt.torrent_flags.paused))

    def test_bytes_arguments(self):
        info = lt.torrent_info(metadata())
        self.assertEqual(info.name(), "test.txt")
        with self.assertRaises(RuntimeError):
            lt.torrent_info(b"missing.torrent")
        params = lt.parse_magnet_uri(
            b"magnet:?xt=urn:btih:C6EIF4CCYDBTIJVG3APAGM7M4NDONCTI")
        self.assertEqual(str(params.info_hash),
                         "178882f042c0c33426a6d81e0333ece346e68a68")
        with tempfile.TemporaryDirectory() as directory:
            files = lt.file_storage()
            files.add_file(b"bytes.txt", 4)
            self.assertEqual(files.file_name(0), "bytes.txt")
            torrent = lt.create_torrent(files, 16384)
            torrent.add_tracker(b"http://tracker.example")
            generated = lt.torrent_info(torrent.generate())
            self.assertEqual(generated.trackers()[0].url,
                             "http://tracker.example")

    def test_parse_magnet_uri_dict(self):
        magnet = "magnet:?xt=urn:btih:C6EIF4CCYDBTIJVG3APAGM7M4NDONCTI&tr=http%3A%2F%2Ftracker.example"
        values = lt.parse_magnet_uri_dict(magnet)
        self.assertEqual(values["info_hash"].hex(),
                         "178882f042c0c33426a6d81e0333ece346e68a68")
        self.assertEqual(values["trackers"], ["http://tracker.example"])
        self.assertEqual(values["name"], "")
        params = lt.parse_magnet_uri(magnet)
        self.assertEqual(str(params.info_hash), values["info_hash"].hex())


class CreateTorrentTests(unittest.TestCase):
    def test_from_scratch(self):
        files = lt.file_storage()
        files.add_file("test/file1", 1000)
        files.add_file("test/file2", 2000)
        self.assertEqual(files.file_name(0), "file1")
        self.assertEqual(files.file_name(1), "file2")
        torrent = lt.create_torrent(files)
        torrent.add_url_seed("foo")
        torrent.add_http_seed("bar")
        torrent.add_tracker("bar")
        torrent.set_root_cert("1234567890")
        torrent.add_collection("1337")
        encoded = lt.bencode(torrent.generate())
        encoded = encoded.split(b"13:creation datei", 1)
        encoded[1] = b"0e" + encoded[1].split(b"e", 1)[1]
        encoded = b"13:creation datei".join(encoded)
        self.assertEqual(
            encoded,
            b"d8:announce3:bar13:creation datei0e9:httpseeds3:bar4:infod"
            b"11:collectionsl4:1337e5:filesld6:lengthi2000e4:pathl5:file2ee"
            b"d6:lengthi1000e4:pathl5:file1eee4:name4:test12:piece length"
            b"i16384e6:pieces20:" + b"\x00" * 20 +
            b"8:ssl-cert10:1234567890e8:url-list3:fooe")

    def test_files_from_disk(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "a.txt").write_bytes(b"hello")
            Path(directory, "b.txt").write_bytes(b"world")
            files = lt.file_storage()
            lt.add_files(files, directory)
            self.assertEqual(files.num_files(), 2)
            torrent = lt.create_torrent(files, 16384)
            lt.set_piece_hashes(torrent, str(Path(directory).parent))
            info = lt.torrent_info(torrent.generate())
            self.assertEqual(info.num_files(), 2)
            self.assertEqual(info.total_size(), 10)
            self.assertEqual({info.files().file_name(0), info.files().file_name(1)},
                             {"a.txt", "b.txt"})


class UtilityTests(unittest.TestCase):
    def test_ip_filter(self):
        ip_filter = lt.ip_filter()
        self.assertEqual(ip_filter.access("1.1.1.1"), 0)
        ip_filter.add_rule("1.1.1.1", "1.1.1.2", 1)
        self.assertEqual(ip_filter.access("1.1.1.0"), 0)
        self.assertEqual(ip_filter.access("1.1.1.1"), 1)
        self.assertEqual(ip_filter.access("1.1.1.2"), 1)
        self.assertEqual(ip_filter.access("1.1.1.3"), 0)
        self.assertEqual(ip_filter.export_filter(), (
            [("0.0.0.0", "1.1.1.0"), ("1.1.1.1", "1.1.1.2"),
             ("1.1.1.3", "255.255.255.255")],
            [("::", "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff")]))

    def test_error_code(self):
        code = lt.error_code()
        self.assertEqual(code.value(), 0)
        code = lt.error_code(10, lt.libtorrent_category())
        self.assertEqual(code.category().name(), "libtorrent")
        self.assertEqual(lt.libtorrent_category().name(), "libtorrent")
        self.assertEqual(lt.upnp_category().name(), "upnp")
        self.assertEqual(lt.http_category().name(), "http")
        self.assertEqual(lt.socks_category().name(), "socks")
        self.assertEqual(lt.bdecode_category().name(), "bdecode")
        self.assertEqual(lt.generic_category().name(), "generic")
        self.assertEqual(lt.system_category().name(), "system")

    def test_peer_info(self):
        peer = lt.peer_info()
        self.assertEqual(peer.pieces, [])
        self.assertEqual(peer.ip, ("0.0.0.0", 0))
        self.assertEqual(peer.local_endpoint, ("0.0.0.0", 0))
        self.assertIsInstance(peer.client, bytes)
        self.assertIsInstance(peer.flags, int)

    def test_operation_and_fingerprint(self):
        self.assertEqual(lt.operation_name(lt.operation_t.sock_accept),
                         "sock_accept")
        self.assertEqual(lt.operation_name(lt.operation_t.unknown), "unknown")
        self.assertEqual(lt.operation_name(lt.operation_t.mkdir), "mkdir")
        self.assertEqual(lt.generate_fingerprint("LT", 0, 1, 2, 3),
                         "-LT0123-")
        self.assertEqual(str(lt.fingerprint("LT", 0, 1, 2, 3)), "-LT0123-")
        peer_id = lt.peer_id(b"-LT1200-abcdefghijkl")
        self.assertEqual(lt.identify_client(peer_id), "libtorrent 1.2.0")
        self.assertEqual(str(lt.client_fingerprint(peer_id)), "-LT1200-")

    def test_dht_and_proxy_settings(self):
        dht = lt.dht_settings()
        self.assertIsInstance(dht.max_peers_reply, int)
        dht.max_peers_reply = 100
        self.assertEqual(dht.max_peers_reply, 100)
        proxy = lt.proxy_settings()
        proxy.hostname = "localhost"
        self.assertEqual(proxy.hostname, "localhost")
        self.assertEqual(proxy.type, lt.proxy_type_t.none)
        self.assertEqual(lt.proxy_type.socks5, lt.proxy_type_t.socks5)
        self.assertTrue(hasattr(lt.dht_lookup(), "type"))


if __name__ == "__main__":
    unittest.main()
