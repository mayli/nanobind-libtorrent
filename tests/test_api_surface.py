import unittest

import libtorrent as lt


MODULE_NAMES = {
    "add_files", "add_magnet_uri", "add_piece_flags_t", "add_torrent_alert",
    "add_torrent_params", "add_torrent_params_flags_t", "alert",
    "alert_category", "alerts_dropped_alert", "announce_entry",
    "anonymous_mode_alert", "bandwidth_mixed_algo_t", "bdecode",
    "bdecode_category", "bencode", "block_downloading_alert",
    "block_finished_alert", "block_timeout_alert", "block_uploaded_alert",
    "cache_flushed_alert", "cache_status", "choking_algorithm_t",
    "client_fingerprint", "create_smart_ban_plugin", "create_torrent",
    "create_torrent_flags_t", "create_ut_metadata_plugin",
    "create_ut_pex_plugin", "deadline_flags_t", "default_settings",
    "deprecated_move_flags_t", "dht_announce_alert", "dht_bootstrap_alert",
    "dht_get_peers_alert", "dht_get_peers_reply_alert",
    "dht_immutable_item_alert", "dht_live_nodes_alert", "dht_log_alert",
    "dht_lookup", "dht_mutable_item_alert", "dht_outgoing_get_peers_alert",
    "dht_pkt_alert", "dht_put_alert", "dht_reply_alert",
    "dht_sample_infohashes_alert", "dht_settings", "dht_stats_alert",
    "enc_level", "enc_policy", "error_category", "error_code",
    "external_ip_alert", "fastresume_rejected_alert", "file_completed_alert",
    "file_entry", "file_error_alert", "file_flags_t", "file_open_mode",
    "file_progress_flags", "file_rename_failed_alert", "file_renamed_alert",
    "file_slice", "file_storage", "find_metric_idx", "fingerprint",
    "generate_fingerprint", "generic_category", "get_bdecode_category",
    "get_http_category", "get_libtorrent_category", "get_socks_category",
    "get_upnp_category", "hash_failed_alert", "high_performance_seed",
    "http_category", "i2p_alert", "identify_client",
    "incoming_connection_alert", "invalid_request_alert", "io_buffer_mode_t",
    "ip_filter", "kind", "libtorrent_category", "listen_failed_alert",
    "listen_failed_alert_socket_type_t", "listen_on_flags_t",
    "listen_succeded_alert_socket_type_t", "listen_succeeded_alert",
    "log_alert", "lsd_error_alert", "make_magnet_uri",
    "metadata_failed_alert", "metadata_received_alert", "metric_type_t",
    "min_memory_usage", "move_flags_t", "open_file_state", "operation_name",
    "operation_t", "options_t", "parse_magnet_uri", "parse_magnet_uri_dict",
    "pause_flags_t", "pe_settings", "peer_alert", "peer_ban_alert",
    "peer_blocked_alert", "peer_class_type_filter",
    "peer_class_type_filter_socket_type_t", "peer_connect_alert",
    "peer_disconnected_alert", "peer_error_alert", "peer_id", "peer_info",
    "peer_log_alert", "peer_request", "peer_snubbed_alert",
    "peer_unsnubbed_alert", "performance_alert", "performance_warning_t",
    "picker_log_alert", "piece_finished_alert", "portmap_alert",
    "portmap_error_alert", "portmap_log_alert", "portmap_protocol",
    "portmap_transport", "proxy_settings", "proxy_type", "proxy_type_t",
    "read_piece_alert", "read_resume_data", "reannounce_flags_t", "reason_t",
    "request_dropped_alert", "save_resume_data_alert",
    "save_resume_data_failed_alert", "save_resume_flags_t",
    "save_state_flags_t", "scrape_failed_alert", "scrape_reply_alert",
    "seed_choking_algorithm_t", "session", "session_flags_t",
    "session_stats_alert", "session_stats_header_alert",
    "session_stats_metrics", "session_status", "set_piece_hashes",
    "sha1_hash", "socket_type_t", "socks5_alert", "socks_category",
    "state_changed_alert", "state_update_alert", "stats_alert",
    "stats_channel", "stats_metric", "status_flags_t", "storage_mode_t",
    "storage_moved_alert", "storage_moved_failed_alert", "suggest_mode_t",
    "system_category", "torrent_added_alert", "torrent_alert",
    "torrent_checked_alert", "torrent_delete_failed_alert",
    "torrent_deleted_alert", "torrent_error_alert", "torrent_finished_alert",
    "torrent_flags", "torrent_handle", "torrent_info", "torrent_log_alert",
    "torrent_need_cert_alert", "torrent_paused_alert",
    "torrent_removed_alert", "torrent_resumed_alert", "torrent_status",
    "torrent_update_alert", "tracker_alert", "tracker_announce_alert",
    "tracker_error_alert", "tracker_reply_alert", "tracker_source",
    "tracker_warning_alert", "udp_error_alert", "unwanted_block_alert",
    "upnp_category", "url_seed_alert", "write_resume_data",
    "write_resume_data_buf",
}

SESSION_MEMBERS = {
    "add_torrent", "async_add_torrent", "remove_torrent", "status",
    "get_settings", "apply_settings", "load_state", "save_state",
    "pop_alerts", "wait_for_alert", "set_alert_notify", "set_alert_fd",
    "add_extension", "set_ip_filter", "get_ip_filter", "find_torrent",
    "get_torrents", "get_torrent_status", "refresh_torrent_status", "pause",
    "resume", "is_paused", "get_cache_info", "add_port_mapping",
    "delete_port_mapping", "reopen_network_sockets", "set_peer_class_filter",
    "set_peer_class_type_filter", "create_peer_class", "delete_peer_class",
    "get_peer_class", "set_peer_class", "post_torrent_updates",
    "post_dht_stats", "post_session_stats", "is_listening", "listen_port",
    "add_dht_node", "add_dht_router", "is_dht_running", "set_dht_settings",
    "get_dht_settings", "dht_get_immutable_item", "dht_get_mutable_item",
    "dht_put_immutable_item", "dht_put_mutable_item", "dht_get_peers",
    "dht_announce", "dht_live_nodes", "dht_sample_infohashes", "id",
    "listen_on", "outgoing_ports", "set_local_download_rate_limit",
    "local_download_rate_limit", "set_local_upload_rate_limit",
    "local_upload_rate_limit", "set_download_rate_limit",
    "download_rate_limit", "set_upload_rate_limit", "upload_rate_limit",
    "set_max_uploads", "set_max_connections", "max_connections",
    "num_connections", "set_max_half_open_connections",
    "set_severity_level", "set_alert_queue_size_limit", "set_alert_mask",
    "start_dht", "stop_dht", "dht_state", "set_dht_proxy", "dht_proxy",
    "set_peer_proxy", "peer_proxy", "set_tracker_proxy", "tracker_proxy",
    "set_web_seed_proxy", "web_seed_proxy", "set_proxy", "proxy",
    "start_upnp", "stop_upnp", "start_lsd", "stop_lsd", "start_natpmp",
    "stop_natpmp", "get_cache_status", "set_peer_id", "set_pe_settings",
    "get_pe_settings",
}

HANDLE_MEMBERS = {
    "get_peer_info", "status", "get_download_queue", "file_progress",
    "trackers", "replace_trackers", "add_tracker", "add_url_seed",
    "remove_url_seed", "url_seeds", "add_http_seed", "remove_http_seed",
    "http_seeds", "torrent_file", "set_metadata", "is_valid", "pause",
    "resume", "clear_error", "queue_position", "queue_position_up",
    "queue_position_down", "queue_position_top", "queue_position_bottom",
    "add_piece", "read_piece", "have_piece", "set_piece_deadline",
    "reset_piece_deadline", "clear_piece_deadlines", "piece_availability",
    "piece_priority", "prioritize_pieces", "get_piece_priorities",
    "prioritize_files", "get_file_priorities", "file_priority",
    "file_status", "save_resume_data", "need_save_resume_data",
    "force_reannounce", "force_dht_announce", "scrape_tracker", "flush_cache",
    "set_upload_limit", "upload_limit", "set_download_limit",
    "download_limit", "connect_peer", "set_max_uploads", "max_uploads",
    "set_max_connections", "max_connections", "move_storage", "info_hash",
    "force_recheck", "rename_file", "set_ssl_certificate", "flags",
    "set_flags", "unset_flags", "piece_priorities", "file_priorities",
    "stop_when_ready", "super_seeding", "auto_managed", "set_priority",
    "get_torrent_info", "write_resume_data", "is_seed", "is_finished",
    "has_metadata", "use_interface", "name", "is_paused", "is_auto_managed",
    "set_upload_mode", "set_share_mode", "apply_ip_filter",
    "set_sequential_download", "set_peer_upload_limit",
    "set_peer_download_limit", "set_ratio", "save_path",
    "set_tracker_login",
}

INFO_MEMBERS = {
    "add_tracker", "add_url_seed", "add_http_seed", "web_seeds",
    "set_web_seeds", "name", "comment", "creator", "total_size",
    "piece_length", "num_pieces", "info_hash", "hash_for_piece",
    "merkle_tree", "set_merkle_tree", "piece_size", "similar_torrents",
    "collections", "ssl_cert", "num_files", "rename_file", "remap_files",
    "files", "orig_files", "file_at", "is_valid", "priv", "is_i2p",
    "is_merkle_torrent", "trackers", "creation_date", "add_node", "nodes",
    "metadata", "metadata_size", "map_block", "map_file",
}

PARAMS_MEMBERS = {
    "version", "ti", "trackers", "tracker_tiers", "dht_nodes", "name",
    "save_path", "storage_mode", "file_priorities", "trackerid", "flags",
    "info_hash", "max_uploads", "max_connections", "upload_limit",
    "download_limit", "total_uploaded", "total_downloaded", "active_time",
    "finished_time", "seeding_time", "added_time", "completed_time",
    "last_seen_complete", "last_download", "last_upload", "num_complete",
    "num_incomplete", "num_downloaded", "http_seeds", "url_seeds", "peers",
    "banned_peers", "unfinished_pieces", "have_pieces", "verified_pieces",
    "piece_priorities", "merkle_tree", "renamed_files", "url", "uuid",
    "resume_data",
}

STATUS_MEMBERS = {
    "handle", "info_hash", "torrent_file", "state", "paused",
    "stop_when_ready", "auto_managed", "sequential_download", "is_seeding",
    "is_finished", "has_metadata", "progress", "progress_ppm",
    "next_announce", "announce_interval", "current_tracker", "total_download",
    "total_upload", "total_payload_download", "total_payload_upload",
    "total_failed_bytes", "total_redundant_bytes", "download_rate",
    "upload_rate", "download_payload_rate", "upload_payload_rate",
    "num_seeds", "num_peers", "num_complete", "num_incomplete", "list_seeds",
    "list_peers", "connect_candidates", "pieces", "verified_pieces",
    "num_pieces", "total_done", "total", "total_wanted_done", "total_wanted",
    "distributed_full_copies", "distributed_fraction", "distributed_copies",
    "block_size", "num_uploads", "num_connections", "uploads_limit",
    "connections_limit", "storage_mode", "up_bandwidth_queue",
    "down_bandwidth_queue", "all_time_upload", "all_time_download",
    "seed_rank", "has_incoming", "seed_mode", "upload_mode", "share_mode",
    "super_seeding", "active_time", "finished_time", "seeding_time",
    "last_scrape", "error", "priority", "time_since_upload",
    "time_since_download", "errc", "error_file", "name", "save_path",
    "added_time", "completed_time", "last_seen_complete", "queue_position",
    "need_save_resume", "ip_filter_applies", "moving_storage", "is_loaded",
    "announcing_to_trackers", "announcing_to_lsd", "announcing_to_dht",
    "last_upload", "last_download", "active_duration", "finished_duration",
    "seeding_duration", "flags",
}

class ApiSurfaceTests(unittest.TestCase):
    def test_module_names(self):
        missing = MODULE_NAMES - set(dir(lt))
        self.assertEqual(missing, set())

    def test_class_members(self):
        for cls, members in (
            (lt.session, SESSION_MEMBERS),
            (lt.torrent_handle, HANDLE_MEMBERS),
            (lt.torrent_info, INFO_MEMBERS),
            (lt.add_torrent_params, PARAMS_MEMBERS),
            (lt.torrent_status, STATUS_MEMBERS),
            (lt.file_storage, {
                "is_valid", "add_file", "num_files", "at", "hash", "symlink",
                "file_path", "file_name", "file_size", "file_offset",
                "file_flags", "total_size", "set_num_pieces", "num_pieces",
                "set_piece_length", "piece_length", "piece_size", "set_name",
                "rename_file", "name"}),
            (lt.create_torrent, {
                "generate", "files", "set_comment", "set_creator", "set_hash",
                "set_file_hash", "add_url_seed", "add_http_seed", "add_node",
                "add_tracker", "set_priv", "num_pieces", "piece_length",
                "piece_size", "priv", "set_root_cert", "add_collection",
                "add_similar_torrent"}),
            (lt.peer_info, {
                "flags", "source", "read_state", "write_state", "ip",
                "up_speed", "down_speed", "payload_up_speed",
                "payload_down_speed", "total_download", "total_upload", "pid",
                "pieces", "upload_limit", "download_limit", "load_balancing",
                "remote_dl_rate", "last_request", "last_active",
                "download_queue_time", "queue_bytes", "request_timeout",
                "send_buffer_size", "used_send_buffer", "receive_buffer_size",
                "used_receive_buffer", "num_hashfails",
                "download_queue_length", "upload_queue_length", "failcount",
                "downloading_piece_index", "downloading_block_index",
                "downloading_progress", "downloading_total", "client",
                "connection_type", "pending_disk_bytes", "send_quota",
                "receive_quota", "rtt", "num_pieces", "download_rate_peak",
                "upload_rate_peak", "progress", "progress_ppm",
                "estimated_reciprocation_rate", "local_endpoint"}),
            (lt.announce_entry, {
                "url", "trackerid", "message", "last_error", "next_announce",
                "min_announce", "scrape_incomplete", "scrape_complete",
                "scrape_downloaded", "tier", "fail_limit", "source",
                "verified", "fails", "updating", "start_sent",
                "complete_sent", "send_stats", "next_announce_in",
                "min_announce_in", "can_announce", "is_working", "reset",
                "trim"}),
            (lt.ip_filter, {"add_rule", "access", "export_filter"}),
            (lt.error_code, {
                "message", "value", "clear", "category", "assign"}),
            (lt.error_category, {"name", "message"}),
            (lt.session_status, {
                "has_incoming_connections", "upload_rate", "download_rate",
                "total_download", "total_upload", "payload_upload_rate",
                "payload_download_rate", "total_payload_download",
                "total_payload_upload", "num_peers", "num_unchoked",
                "allowed_upload_slots", "dht_nodes", "active_requests",
                "utp_stats"}),
            (lt.dht_settings, {
                "max_peers_reply", "search_branching", "max_fail_count",
                "max_torrents", "max_dht_items", "restrict_routing_ips",
                "restrict_search_ips", "max_torrent_search_reply",
                "extended_routing_table", "aggressive_lookups",
                "privacy_lookups", "enforce_node_id", "ignore_dark_internet",
                "block_timeout", "block_ratelimit", "read_only",
                "item_lifetime"}),
            (lt.proxy_settings, {
                "hostname", "port", "password", "username", "type",
                "proxy_peer_connections", "proxy_hostnames"}),
            (lt.pe_settings, {
                "out_enc_policy", "in_enc_policy", "allowed_enc_level",
                "prefer_rc4"}),
        ):
            with self.subTest(cls=cls.__name__):
                missing = members - set(dir(cls))
                self.assertEqual(missing, set())

    def test_torrent_status_states(self):
        for name in ("queued_for_checking", "checking_files",
                     "downloading_metadata", "downloading", "finished",
                     "seeding", "allocating", "checking_resume_data"):
            self.assertTrue(hasattr(lt.torrent_status, name), name)
            self.assertTrue(hasattr(lt.torrent_status.states, name), name)

    def test_flags_and_enums(self):
        self.assertTrue(hasattr(lt.torrent_status, "states"))
        self.assertTrue(hasattr(lt.alert, "category_t"))
        self.assertEqual(lt.peer_id, lt.sha1_hash)
        self.assertIsInstance(lt.torrent_flags.default_flags, int)
        self.assertIsInstance(lt.session.global_peer_class_id, int)
        self.assertIs(lt.proxy_type.socks5, lt.proxy_type_t.socks5)
        self.assertEqual(lt.session.tcp, lt.portmap_protocol.tcp)
        self.assertEqual(lt.session.udp, lt.portmap_protocol.udp)


if __name__ == "__main__":
    unittest.main()
