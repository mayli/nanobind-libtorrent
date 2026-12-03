#include "python_helpers.hpp"

#include <nanobind/operators.h>

#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/alert.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/piece_picker.hpp>
#include <libtorrent/session_stats.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {

struct AlertCategory {};
struct AlertCategoryNamespace {};
struct SeverityLevels {};

template <std::size_t N>
nb::bytes array_to_bytes(const std::array<char, N> &value) {
    return nb::bytes(value.data(), value.size());
}

std::string alert_what(const lt::alert &alert) {
    return alert.what();
}

std::string alert_message(const lt::alert &alert) {
    return alert.message();
}

std::uint32_t alert_category(const lt::alert &alert) {
    return static_cast<std::uint32_t>(alert.category());
}

nb::bytes read_piece_buffer(const lt::read_piece_alert &alert) {
    if (!alert.buffer)
        return nb::bytes("", 0);
    return nb::bytes(alert.buffer.get(), alert.size);
}

nb::list stats_alert_transferred(const lt::stats_alert &alert) {
    nb::list result;
    for (int i = 0; i < alert.num_channels; ++i)
        result.append(alert.transferred[i]);
    return result;
}

nb::list state_update_status(const lt::state_update_alert &alert) {
    nb::list result;
    for (const auto &status : alert.status)
        result.append(nb::cast(status));
    return result;
}

nb::list dht_stats_active_requests(const lt::dht_stats_alert &alert) {
    nb::list result;
    for (const auto &lookup : alert.active_requests) {
        nb::dict item;
        item["type"] = lookup.type;
        item["outstanding_requests"] = lookup.outstanding_requests;
        item["timeouts"] = lookup.timeouts;
        item["responses"] = lookup.responses;
        item["branch_factor"] = lookup.branch_factor;
        item["nodes_left"] = lookup.nodes_left;
        item["last_sent"] = lookup.last_sent;
        item["first_timeout"] = lookup.first_timeout;
        result.append(item);
    }
    return result;
}

nb::list dht_stats_routing_table(const lt::dht_stats_alert &alert) {
    nb::list result;
    for (const auto &bucket : alert.routing_table) {
        nb::dict item;
        item["num_nodes"] = bucket.num_nodes;
        item["num_replacements"] = bucket.num_replacements;
        result.append(item);
    }
    return result;
}

nb::dict dht_immutable_item(const lt::dht_immutable_item_alert &alert) {
    nb::dict result;
    result["key"] = alert.target;
    result["value"] = nb::bytes(alert.item.string().data(),
                                alert.item.string().size());
    return result;
}

nb::dict dht_mutable_item(const lt::dht_mutable_item_alert &alert) {
    nb::dict result;
    result["key"] = array_to_bytes(alert.key);
    result["value"] = nb::bytes(alert.item.string().data(),
                                alert.item.string().size());
    result["signature"] = array_to_bytes(alert.signature);
    result["seq"] = alert.seq;
    result["salt"] = nb::bytes(alert.salt.data(), alert.salt.size());
    result["authoritative"] = alert.authoritative;
    return result;
}

nb::dict dht_put_item(const lt::dht_put_alert &alert) {
    nb::dict result;
    if (alert.target.is_all_zeros()) {
        result["public_key"] = array_to_bytes(alert.public_key);
        result["signature"] = array_to_bytes(alert.signature);
        result["seq"] = alert.seq;
        result["salt"] = nb::bytes(alert.salt.data(), alert.salt.size());
    } else {
        result["target"] = alert.target;
    }
    return result;
}

nb::dict session_stats_values(const lt::session_stats_alert &alert) {
    nb::dict result;
    auto counters = alert.counters();
    for (const auto &metric : lt::session_stats_metrics())
        result[nb::str(metric.name)] = counters[metric.value_index];
    return result;
}

nb::list dht_nodes_list(const std::vector<std::pair<lt::sha1_hash,
                                                    lt::udp::endpoint>> &nodes) {
    nb::list result;
    for (const auto &[nid, endpoint] : nodes) {
        nb::dict item;
        item["nid"] = nid;
        item["endpoint"] = py_lt::endpoint_to_tuple(endpoint);
        result.append(item);
    }
    return result;
}

nb::list dht_live_nodes_nodes(const lt::dht_live_nodes_alert &alert) {
    return dht_nodes_list(alert.nodes());
}

nb::list dht_sample_infohashes_nodes(const lt::dht_sample_infohashes_alert &alert) {
    return dht_nodes_list(alert.nodes());
}

nb::bytes get_pkt_buf(const lt::dht_pkt_alert &alert) {
    return nb::bytes(alert.pkt_buf().data(), alert.pkt_buf().size());
}

nb::list get_dropped_alerts(const lt::alerts_dropped_alert &alert) {
    nb::list result;
    for (std::size_t i = 0; i < alert.dropped_alerts.size(); ++i)
        result.append(alert.dropped_alerts[i]);
    return result;
}

nb::list peer_request_blocks(const lt::picker_log_alert &alert) {
    nb::list result;
    for (const auto &block : alert.blocks())
        result.append(nb::make_tuple(static_cast<int>(block.piece_index),
                                     block.block_index));
    return result;
}

} // namespace

void bind_alerts(nb::module_ &m) {
    auto alert = nb::class_<lt::alert>(m, "alert")
        .def("message", &alert_message)
        .def("what", &alert_what)
        .def("category", &alert_category)
        .def("severity", [](const lt::alert &value) {
            return static_cast<int>(value.severity());
        })
        .def("__str__", &alert_message);

    auto severity_levels = nb::class_<SeverityLevels>(alert, "severity_levels")
                               .def(nb::init<>());
    severity_levels.attr("debug") = static_cast<int>(lt::alert::debug);
    severity_levels.attr("info") = static_cast<int>(lt::alert::info);
    severity_levels.attr("warning") = static_cast<int>(lt::alert::warning);
    severity_levels.attr("critical") = static_cast<int>(lt::alert::critical);
    severity_levels.attr("fatal") = static_cast<int>(lt::alert::fatal);
    severity_levels.attr("none") = static_cast<int>(lt::alert::none);

    auto category_t = nb::class_<AlertCategory>(alert, "category_t")
                          .def(nb::init<>());
#define ALERT_CATEGORY(name) category_t.attr(#name) = nb::int_(static_cast<std::uint32_t>(lt::alert::name))
    ALERT_CATEGORY(error_notification);
    ALERT_CATEGORY(peer_notification);
    ALERT_CATEGORY(port_mapping_notification);
    ALERT_CATEGORY(storage_notification);
    ALERT_CATEGORY(tracker_notification);
    ALERT_CATEGORY(connect_notification);
    ALERT_CATEGORY(status_notification);
    ALERT_CATEGORY(debug_notification);
    ALERT_CATEGORY(progress_notification);
    ALERT_CATEGORY(ip_block_notification);
    ALERT_CATEGORY(performance_warning);
    ALERT_CATEGORY(dht_notification);
    ALERT_CATEGORY(stats_notification);
    ALERT_CATEGORY(session_log_notification);
    ALERT_CATEGORY(torrent_log_notification);
    ALERT_CATEGORY(peer_log_notification);
    ALERT_CATEGORY(incoming_request_notification);
    ALERT_CATEGORY(dht_log_notification);
    ALERT_CATEGORY(dht_operation_notification);
    ALERT_CATEGORY(port_mapping_log_notification);
    ALERT_CATEGORY(picker_log_notification);
    ALERT_CATEGORY(file_progress_notification);
    ALERT_CATEGORY(piece_progress_notification);
    ALERT_CATEGORY(upload_notification);
    ALERT_CATEGORY(block_progress_notification);
    ALERT_CATEGORY(all_categories);
#undef ALERT_CATEGORY

    auto alert_category = nb::class_<AlertCategoryNamespace>(m, "alert_category")
                             .def(nb::init<>());
#define ALERT_CATEGORY2(name) alert_category.attr(#name) = nb::int_(static_cast<std::uint32_t>(lt::alert_category::name))
    ALERT_CATEGORY2(error);
    ALERT_CATEGORY2(peer);
    ALERT_CATEGORY2(port_mapping);
    ALERT_CATEGORY2(storage);
    ALERT_CATEGORY2(tracker);
    ALERT_CATEGORY2(connect);
    ALERT_CATEGORY2(status);
    ALERT_CATEGORY2(ip_block);
    ALERT_CATEGORY2(performance_warning);
    ALERT_CATEGORY2(dht);
    ALERT_CATEGORY2(stats);
    ALERT_CATEGORY2(session_log);
    ALERT_CATEGORY2(torrent_log);
    ALERT_CATEGORY2(peer_log);
    ALERT_CATEGORY2(incoming_request);
    ALERT_CATEGORY2(dht_log);
    ALERT_CATEGORY2(dht_operation);
    ALERT_CATEGORY2(port_mapping_log);
    ALERT_CATEGORY2(picker_log);
    ALERT_CATEGORY2(file_progress);
    ALERT_CATEGORY2(piece_progress);
    ALERT_CATEGORY2(upload);
    ALERT_CATEGORY2(block_progress);
    ALERT_CATEGORY2(all);
#undef ALERT_CATEGORY2

    nb::enum_<lt::socket_type_t>(m, "socket_type_t", nb::is_arithmetic())
        .value("tcp", lt::socket_type_t::tcp)
        .value("socks5", lt::socket_type_t::socks5)
        .value("udp", lt::socket_type_t::udp)
        .value("i2p", lt::socket_type_t::i2p)
        .value("tcp_ssl", lt::socket_type_t::tcp_ssl)
        .value("utp_ssl", lt::socket_type_t::utp_ssl);

    // Core alert hierarchy ---------------------------------------------------
    nb::class_<lt::torrent_alert, lt::alert>(m, "torrent_alert")
        .def_prop_ro("handle", [](const lt::torrent_alert &value) {
            return value.handle;
        })
        .def_prop_ro("torrent_name", [](const lt::torrent_alert &value) {
            return std::string(value.torrent_name());
        });

    nb::class_<lt::tracker_alert, lt::torrent_alert>(m, "tracker_alert")
        .def_ro("url", &lt::tracker_alert::url)
        .def_prop_ro("local_endpoint", [](const lt::tracker_alert &value) {
            return py_lt::endpoint_to_tuple(value.local_endpoint);
        })
        .def_prop_ro("tracker_url", [](const lt::tracker_alert &value) {
            return std::string(value.tracker_url());
        });

    nb::class_<lt::torrent_added_alert, lt::torrent_alert>(m,
                                                           "torrent_added_alert");
    nb::class_<lt::torrent_removed_alert, lt::torrent_alert>(
        m, "torrent_removed_alert")
        .def_ro("info_hash", &lt::torrent_removed_alert::info_hash);

    nb::class_<lt::read_piece_alert, lt::torrent_alert>(m, "read_piece_alert")
        .def_ro("error", &lt::read_piece_alert::error)
        .def_ro("ec", &lt::read_piece_alert::ec)
        .def_prop_ro("buffer", &read_piece_buffer)
        .def_prop_ro("piece", [](const lt::read_piece_alert &value) {
            return static_cast<int>(value.piece);
        })
        .def_ro("size", &lt::read_piece_alert::size);

    auto peer_alert = nb::class_<lt::peer_alert, lt::torrent_alert>(
        m, "peer_alert")
        .def_prop_ro("ip", [](const lt::peer_alert &value) {
            return py_lt::endpoint_to_tuple(value.ip);
        })
        .def_prop_ro("endpoint", [](const lt::peer_alert &value) {
            return py_lt::endpoint_to_tuple(value.endpoint);
        })
        .def_ro("pid", &lt::peer_alert::pid);

    nb::class_<lt::tracker_error_alert, lt::tracker_alert>(
        m, "tracker_error_alert")
        .def_ro("msg", &lt::tracker_error_alert::msg)
        .def_ro("status_code", &lt::tracker_error_alert::status_code)
        .def_prop_ro("error_message", [](const lt::tracker_error_alert &value) {
            return value.error_message();
        })
        .def_ro("times_in_row", &lt::tracker_error_alert::times_in_row)
        .def_ro("error", &lt::tracker_error_alert::error);

    nb::class_<lt::tracker_warning_alert, lt::tracker_alert>(
        m, "tracker_warning_alert");
    nb::class_<lt::tracker_reply_alert, lt::tracker_alert>(
        m, "tracker_reply_alert")
        .def_ro("num_peers", &lt::tracker_reply_alert::num_peers);
    nb::class_<lt::tracker_announce_alert, lt::tracker_alert>(
        m, "tracker_announce_alert")
        .def_ro("event", &lt::tracker_announce_alert::event);

    nb::class_<lt::hash_failed_alert, lt::torrent_alert>(m, "hash_failed_alert")
        .def_prop_ro("piece_index", [](const lt::hash_failed_alert &value) {
            return static_cast<int>(value.piece_index);
        });

    nb::class_<lt::peer_ban_alert, lt::peer_alert>(m, "peer_ban_alert");
    nb::class_<lt::peer_error_alert, lt::peer_alert>(m, "peer_error_alert")
        .def_ro("error", &lt::peer_error_alert::error)
        .def_ro("op", &lt::peer_error_alert::op);

    nb::class_<lt::peer_request>(m, "peer_request")
        .def(nb::init<>())
        .def_prop_ro("piece", [](const lt::peer_request &value) {
            return static_cast<int>(value.piece);
        })
        .def_ro("start", &lt::peer_request::start)
        .def_ro("length", &lt::peer_request::length)
        .def(nb::self == nb::self);

    nb::class_<lt::invalid_request_alert, lt::peer_alert>(
        m, "invalid_request_alert")
        .def_ro("request", &lt::invalid_request_alert::request);

    nb::class_<lt::torrent_error_alert, lt::torrent_alert>(
        m, "torrent_error_alert")
        .def_ro("error", &lt::torrent_error_alert::error);
    nb::class_<lt::torrent_finished_alert, lt::torrent_alert>(
        m, "torrent_finished_alert");
    nb::class_<lt::piece_finished_alert, lt::torrent_alert>(
        m, "piece_finished_alert")
        .def_prop_ro("piece_index", [](const lt::piece_finished_alert &value) {
            return static_cast<int>(value.piece_index);
        });

    nb::class_<lt::block_finished_alert, lt::peer_alert>(
        m, "block_finished_alert")
        .def_prop_ro("block_index", [](const lt::block_finished_alert &value) {
            return value.block_index;
        })
        .def_prop_ro("piece_index", [](const lt::block_finished_alert &value) {
            return static_cast<int>(value.piece_index);
        });

    nb::class_<lt::block_downloading_alert, lt::peer_alert>(
        m, "block_downloading_alert")
        .def_ro("peer_speedmsg", &lt::block_downloading_alert::peer_speedmsg)
        .def_prop_ro("block_index",
                     [](const lt::block_downloading_alert &value) {
                         return value.block_index;
                     })
        .def_prop_ro("piece_index",
                     [](const lt::block_downloading_alert &value) {
                         return static_cast<int>(value.piece_index);
                     });

    nb::class_<lt::storage_moved_alert, lt::torrent_alert>(
        m, "storage_moved_alert")
        .def_ro("path", &lt::storage_moved_alert::path)
        .def_prop_ro("storage_path", [](const lt::storage_moved_alert &value) {
            return value.storage_path();
        });

    nb::class_<lt::storage_moved_failed_alert, lt::torrent_alert>(
        m, "storage_moved_failed_alert")
        .def_ro("error", &lt::storage_moved_failed_alert::error)
        .def_prop_ro("file_path",
                     [](const lt::storage_moved_failed_alert &value) {
                         return value.file_path();
                     })
        .def_ro("op", &lt::storage_moved_failed_alert::op)
        .def_ro("operation", &lt::storage_moved_failed_alert::operation);

    nb::class_<lt::torrent_deleted_alert, lt::torrent_alert>(
        m, "torrent_deleted_alert")
        .def_ro("info_hash", &lt::torrent_deleted_alert::info_hash);
    nb::class_<lt::torrent_paused_alert, lt::torrent_alert>(
        m, "torrent_paused_alert");
    nb::class_<lt::torrent_checked_alert, lt::torrent_alert>(
        m, "torrent_checked_alert");

    nb::class_<lt::url_seed_alert, lt::torrent_alert>(m, "url_seed_alert")
        .def_ro("url", &lt::url_seed_alert::url)
        .def_ro("msg", &lt::url_seed_alert::msg)
        .def_ro("error", &lt::url_seed_alert::error)
        .def_prop_ro("server_url", [](const lt::url_seed_alert &value) {
            return value.server_url();
        })
        .def_prop_ro("error_message", [](const lt::url_seed_alert &value) {
            return value.error_message();
        });

    nb::class_<lt::file_error_alert, lt::torrent_alert>(m, "file_error_alert")
        .def_ro("error", &lt::file_error_alert::error)
        .def_prop_ro("filename", [](const lt::file_error_alert &value) {
            return std::string(value.filename());
        })
        .def_ro("file", &lt::file_error_alert::file)
        .def_ro("msg", &lt::file_error_alert::msg);

    nb::class_<lt::metadata_failed_alert, lt::torrent_alert>(
        m, "metadata_failed_alert")
        .def_ro("error", &lt::metadata_failed_alert::error);
    nb::class_<lt::metadata_received_alert, lt::torrent_alert>(
        m, "metadata_received_alert");

    nb::class_<lt::listen_failed_alert, lt::alert>(m, "listen_failed_alert")
        .def_prop_ro("endpoint", [](const lt::listen_failed_alert &value) {
            return py_lt::endpoint_to_tuple(value.endpoint);
        })
        .def_prop_ro("address", [](const lt::listen_failed_alert &value) {
            return value.address.to_string();
        })
        .def_ro("port", &lt::listen_failed_alert::port)
        .def_prop_ro("listen_interface",
                     [](const lt::listen_failed_alert &value) {
                         return std::string(value.listen_interface());
                     })
        .def_ro("error", &lt::listen_failed_alert::error)
        .def_ro("op", &lt::listen_failed_alert::op)
        .def_ro("operation", &lt::listen_failed_alert::operation)
        .def_ro("sock_type", &lt::listen_failed_alert::sock_type)
        .def_ro("socket_type", &lt::listen_failed_alert::socket_type);

    nb::class_<lt::listen_succeeded_alert, lt::alert>(
        m, "listen_succeeded_alert")
        .def_prop_ro("endpoint", [](const lt::listen_succeeded_alert &value) {
            return py_lt::endpoint_to_tuple(value.endpoint);
        })
        .def_prop_ro("address", [](const lt::listen_succeeded_alert &value) {
            return value.address.to_string();
        })
        .def_ro("port", &lt::listen_succeeded_alert::port)
        .def_ro("sock_type", &lt::listen_succeeded_alert::sock_type)
        .def_ro("socket_type", &lt::listen_succeeded_alert::socket_type);

    nb::enum_<lt::listen_succeeded_alert::socket_type_t>(
        m, "listen_succeded_alert_socket_type_t", nb::is_arithmetic())
        .value("tcp", lt::listen_succeeded_alert::socket_type_t::tcp)
        .value("tcp_ssl", lt::listen_succeeded_alert::socket_type_t::tcp_ssl)
        .value("udp", lt::listen_succeeded_alert::socket_type_t::udp)
        .value("i2p", lt::listen_succeeded_alert::socket_type_t::i2p)
        .value("socks5", lt::listen_succeeded_alert::socket_type_t::socks5)
        .value("utp_ssl", lt::listen_succeeded_alert::socket_type_t::utp_ssl);

    nb::enum_<lt::listen_failed_alert::socket_type_t>(
        m, "listen_failed_alert_socket_type_t", nb::is_arithmetic())
        .value("tcp", lt::listen_failed_alert::socket_type_t::tcp)
        .value("tcp_ssl", lt::listen_failed_alert::socket_type_t::tcp_ssl)
        .value("udp", lt::listen_failed_alert::socket_type_t::udp)
        .value("i2p", lt::listen_failed_alert::socket_type_t::i2p)
        .value("socks5", lt::listen_failed_alert::socket_type_t::socks5)
        .value("utp_ssl", lt::listen_failed_alert::socket_type_t::utp_ssl);

    nb::class_<lt::portmap_error_alert, lt::alert>(m, "portmap_error_alert")
        .def_prop_ro("mapping", [](const lt::portmap_error_alert &value) {
            return static_cast<int>(value.mapping);
        })
        .def_ro("error", &lt::portmap_error_alert::error)
        .def_ro("map_transport", &lt::portmap_error_alert::map_transport)
        .def_ro("map_type", &lt::portmap_error_alert::map_type)
        .def_ro("type", &lt::portmap_error_alert::map_type)
        .def_ro("msg", &lt::portmap_error_alert::msg);

    nb::class_<lt::portmap_alert, lt::alert>(m, "portmap_alert")
        .def_prop_ro("mapping", [](const lt::portmap_alert &value) {
            return static_cast<int>(value.mapping);
        })
        .def_ro("external_port", &lt::portmap_alert::external_port)
        .def_ro("map_protocol", &lt::portmap_alert::map_protocol)
        .def_ro("map_transport", &lt::portmap_alert::map_transport)
        .def_ro("type", &lt::portmap_alert::map_type)
        .def_ro("map_type", &lt::portmap_alert::map_type);

    nb::class_<lt::portmap_log_alert, lt::alert>(m, "portmap_log_alert")
        .def_ro("map_transport", &lt::portmap_log_alert::map_transport)
        .def_ro("type", &lt::portmap_log_alert::map_type)
        .def_ro("msg", &lt::portmap_log_alert::msg)
        .def_ro("map_type", &lt::portmap_log_alert::map_type);

    nb::class_<lt::fastresume_rejected_alert, lt::torrent_alert>(
        m, "fastresume_rejected_alert")
        .def_ro("error", &lt::fastresume_rejected_alert::error)
        .def_prop_ro("file_path",
                     [](const lt::fastresume_rejected_alert &value) {
                         return value.file_path();
                     })
        .def_ro("op", &lt::fastresume_rejected_alert::op)
        .def_ro("operation", &lt::fastresume_rejected_alert::operation)
        .def_ro("msg", &lt::fastresume_rejected_alert::msg);

    nb::class_<lt::peer_blocked_alert, lt::peer_alert>(
        m, "peer_blocked_alert")
        .def_prop_ro("ip", [](const lt::peer_blocked_alert &value) {
            return py_lt::endpoint_to_tuple(value.ip);
        })
        .def_ro("reason", &lt::peer_blocked_alert::reason);

    nb::enum_<lt::peer_blocked_alert::reason_t>(m, "reason_t", nb::is_arithmetic())
        .value("ip_filter", lt::peer_blocked_alert::reason_t::ip_filter)
        .value("port_filter", lt::peer_blocked_alert::reason_t::port_filter)
        .value("i2p_mixed", lt::peer_blocked_alert::reason_t::i2p_mixed)
        .value("privileged_ports",
               lt::peer_blocked_alert::reason_t::privileged_ports)
        .value("utp_disabled", lt::peer_blocked_alert::reason_t::utp_disabled)
        .value("tcp_disabled", lt::peer_blocked_alert::reason_t::tcp_disabled)
        .value("invalid_local_interface",
               lt::peer_blocked_alert::reason_t::invalid_local_interface);

    nb::class_<lt::scrape_reply_alert, lt::tracker_alert>(
        m, "scrape_reply_alert")
        .def_ro("incomplete", &lt::scrape_reply_alert::incomplete)
        .def_ro("complete", &lt::scrape_reply_alert::complete);
    nb::class_<lt::scrape_failed_alert, lt::tracker_alert>(
        m, "scrape_failed_alert")
        .def_ro("msg", &lt::scrape_failed_alert::msg)
        .def_prop_ro("error_message", [](const lt::scrape_failed_alert &value) {
            return value.error_message();
        })
        .def_ro("error", &lt::scrape_failed_alert::error);

    nb::class_<lt::udp_error_alert, lt::alert>(m, "udp_error_alert")
        .def_prop_ro("endpoint", [](const lt::udp_error_alert &value) {
            return py_lt::endpoint_to_tuple(value.endpoint);
        })
        .def_ro("error", &lt::udp_error_alert::error);

    nb::class_<lt::external_ip_alert, lt::alert>(m, "external_ip_alert")
        .def_prop_ro("external_address",
                     [](const lt::external_ip_alert &value) {
                         return value.external_address.to_string();
                     });

    nb::class_<lt::save_resume_data_alert, lt::torrent_alert>(
        m, "save_resume_data_alert")
        .def_ro("params", &lt::save_resume_data_alert::params)
        .def_prop_ro("resume_data", [](const lt::save_resume_data_alert &value) {
            return py_lt::entry_to_py(*value.resume_data);
        });

    nb::class_<lt::file_completed_alert, lt::torrent_alert>(
        m, "file_completed_alert")
        .def_prop_ro("index", [](const lt::file_completed_alert &value) {
            return static_cast<int>(value.index);
        });
    nb::class_<lt::file_renamed_alert, lt::torrent_alert>(
        m, "file_renamed_alert")
        .def_prop_ro("index", [](const lt::file_renamed_alert &value) {
            return static_cast<int>(value.index);
        })
        .def_ro("name", &lt::file_renamed_alert::name)
        .def_prop_ro("new_name", [](const lt::file_renamed_alert &value) {
            return std::string(value.new_name());
        });
    nb::class_<lt::file_rename_failed_alert, lt::torrent_alert>(
        m, "file_rename_failed_alert")
        .def_prop_ro("index",
                     [](const lt::file_rename_failed_alert &value) {
                         return static_cast<int>(value.index);
                     })
        .def_ro("error", &lt::file_rename_failed_alert::error);

    nb::class_<lt::torrent_resumed_alert, lt::torrent_alert>(
        m, "torrent_resumed_alert");
    nb::class_<lt::state_changed_alert, lt::torrent_alert>(
        m, "state_changed_alert")
        .def_ro("state", &lt::state_changed_alert::state)
        .def_ro("prev_state", &lt::state_changed_alert::prev_state);
    nb::class_<lt::state_update_alert, lt::alert>(m, "state_update_alert")
        .def_prop_ro("status", &state_update_status);

    nb::class_<lt::i2p_alert, lt::alert>(m, "i2p_alert")
        .def_ro("error", &lt::i2p_alert::error);
    nb::class_<lt::dht_reply_alert, lt::tracker_alert>(m, "dht_reply_alert")
        .def_ro("num_peers", &lt::dht_reply_alert::num_peers);
    nb::class_<lt::dht_announce_alert, lt::alert>(m, "dht_announce_alert")
        .def_prop_ro("ip", [](const lt::dht_announce_alert &value) {
            return value.ip.to_string();
        })
        .def_ro("port", &lt::dht_announce_alert::port)
        .def_ro("info_hash", &lt::dht_announce_alert::info_hash);
    nb::class_<lt::dht_get_peers_alert, lt::alert>(m, "dht_get_peers_alert")
        .def_ro("info_hash", &lt::dht_get_peers_alert::info_hash);

    nb::class_<lt::peer_unsnubbed_alert, lt::peer_alert>(
        m, "peer_unsnubbed_alert");
    nb::class_<lt::peer_snubbed_alert, lt::peer_alert>(m, "peer_snubbed_alert");
    nb::class_<lt::peer_connect_alert, lt::peer_alert>(m, "peer_connect_alert");
    nb::class_<lt::peer_disconnected_alert, lt::peer_alert>(
        m, "peer_disconnected_alert")
        .def_ro("socket_type", &lt::peer_disconnected_alert::socket_type)
        .def_ro("op", &lt::peer_disconnected_alert::op)
        .def_ro("error", &lt::peer_disconnected_alert::error)
        .def_prop_ro("reason", [](const lt::peer_disconnected_alert &value) {
            return static_cast<int>(value.reason);
        })
        .def_ro("msg", &lt::peer_disconnected_alert::msg);

    nb::class_<lt::request_dropped_alert, lt::peer_alert>(
        m, "request_dropped_alert")
        .def_prop_ro("block_index",
                     [](const lt::request_dropped_alert &value) {
                         return value.block_index;
                     })
        .def_prop_ro("piece_index",
                     [](const lt::request_dropped_alert &value) {
                         return static_cast<int>(value.piece_index);
                     });
    nb::class_<lt::block_timeout_alert, lt::peer_alert>(
        m, "block_timeout_alert")
        .def_prop_ro("block_index",
                     [](const lt::block_timeout_alert &value) {
                         return value.block_index;
                     })
        .def_prop_ro("piece_index",
                     [](const lt::block_timeout_alert &value) {
                         return static_cast<int>(value.piece_index);
                     });
    nb::class_<lt::unwanted_block_alert, lt::peer_alert>(
        m, "unwanted_block_alert")
        .def_prop_ro("block_index",
                     [](const lt::unwanted_block_alert &value) {
                         return value.block_index;
                     })
        .def_prop_ro("piece_index",
                     [](const lt::unwanted_block_alert &value) {
                         return static_cast<int>(value.piece_index);
                     });

    nb::class_<lt::torrent_delete_failed_alert, lt::torrent_alert>(
        m, "torrent_delete_failed_alert")
        .def_ro("msg", &lt::torrent_delete_failed_alert::msg)
        .def_ro("error", &lt::torrent_delete_failed_alert::error)
        .def_ro("info_hash", &lt::torrent_delete_failed_alert::info_hash);
    nb::class_<lt::save_resume_data_failed_alert, lt::torrent_alert>(
        m, "save_resume_data_failed_alert")
        .def_ro("msg", &lt::save_resume_data_failed_alert::msg)
        .def_ro("error", &lt::save_resume_data_failed_alert::error);

    nb::class_<lt::performance_alert, lt::torrent_alert>(
        m, "performance_alert")
        .def_ro("warning_code", &lt::performance_alert::warning_code);

    nb::enum_<lt::performance_alert::performance_warning_t>(
        m, "performance_warning_t", nb::is_arithmetic())
        .value("outstanding_disk_buffer_limit_reached",
               lt::performance_alert::outstanding_disk_buffer_limit_reached)
        .value("outstanding_request_limit_reached",
               lt::performance_alert::outstanding_request_limit_reached)
        .value("upload_limit_too_low",
               lt::performance_alert::upload_limit_too_low)
        .value("download_limit_too_low",
               lt::performance_alert::download_limit_too_low)
        .value("send_buffer_watermark_too_low",
               lt::performance_alert::send_buffer_watermark_too_low)
        .value("too_many_optimistic_unchoke_slots",
               lt::performance_alert::too_many_optimistic_unchoke_slots)
        .value("bittyrant_with_no_uplimit",
               lt::performance_alert::bittyrant_with_no_uplimit)
        .value("too_high_disk_queue_limit",
               lt::performance_alert::too_high_disk_queue_limit)
        .value("too_few_outgoing_ports",
               lt::performance_alert::too_few_outgoing_ports)
        .value("too_few_file_descriptors",
               lt::performance_alert::too_few_file_descriptors);

    nb::class_<lt::stats_alert, lt::torrent_alert>(m, "stats_alert")
        .def_prop_ro("transferred", &stats_alert_transferred)
        .def_ro("interval", &lt::stats_alert::interval);

    nb::enum_<lt::stats_alert::stats_channel>(m, "stats_channel", nb::is_arithmetic())
        .value("upload_payload", lt::stats_alert::upload_payload)
        .value("upload_protocol", lt::stats_alert::upload_protocol)
        .value("upload_ip_protocol", lt::stats_alert::upload_ip_protocol)
        .value("upload_dht_protocol", lt::stats_alert::upload_dht_protocol)
        .value("upload_tracker_protocol", lt::stats_alert::upload_tracker_protocol)
        .value("download_payload", lt::stats_alert::download_payload)
        .value("download_protocol", lt::stats_alert::download_protocol)
        .value("download_ip_protocol", lt::stats_alert::download_ip_protocol)
        .value("download_dht_protocol", lt::stats_alert::download_dht_protocol)
        .value("download_tracker_protocol",
               lt::stats_alert::download_tracker_protocol);

    nb::class_<lt::cache_flushed_alert, lt::torrent_alert>(
        m, "cache_flushed_alert");
    nb::class_<lt::anonymous_mode_alert, lt::torrent_alert>(
        m, "anonymous_mode_alert")
        .def_ro("kind", &lt::anonymous_mode_alert::kind)
        .def_ro("str", &lt::anonymous_mode_alert::str);

    nb::enum_<lt::anonymous_mode_alert::kind_t>(m, "kind", nb::is_arithmetic())
        .value("tracker_no_anonymous",
               lt::anonymous_mode_alert::tracker_not_anonymous);

    nb::class_<lt::incoming_connection_alert, lt::alert>(
        m, "incoming_connection_alert")
        .def_ro("socket_type", &lt::incoming_connection_alert::socket_type)
        .def_prop_ro("ip", [](const lt::incoming_connection_alert &value) {
            return py_lt::endpoint_to_tuple(value.ip);
        })
        .def_prop_ro("endpoint",
                     [](const lt::incoming_connection_alert &value) {
                         return py_lt::endpoint_to_tuple(value.endpoint);
                     });
    nb::class_<lt::torrent_need_cert_alert, lt::torrent_alert>(
        m, "torrent_need_cert_alert")
        .def_ro("error", &lt::torrent_need_cert_alert::error);
    nb::class_<lt::add_torrent_alert, lt::torrent_alert>(m, "add_torrent_alert")
        .def_ro("error", &lt::add_torrent_alert::error)
        .def_prop_ro("params", [](const lt::add_torrent_alert &value) {
            return value.params;
        });
    nb::class_<lt::torrent_update_alert, lt::torrent_alert>(
        m, "torrent_update_alert")
        .def_ro("old_ih", &lt::torrent_update_alert::old_ih)
        .def_ro("new_ih", &lt::torrent_update_alert::new_ih);

    nb::class_<lt::dht_outgoing_get_peers_alert, lt::alert>(
        m, "dht_outgoing_get_peers_alert")
        .def_ro("info_hash", &lt::dht_outgoing_get_peers_alert::info_hash)
        .def_ro("obfuscated_info_hash",
                &lt::dht_outgoing_get_peers_alert::obfuscated_info_hash)
        .def_prop_ro("ip",
                     [](const lt::dht_outgoing_get_peers_alert &value) {
                         return py_lt::endpoint_to_tuple(value.ip);
                     })
        .def_prop_ro("endpoint",
                     [](const lt::dht_outgoing_get_peers_alert &value) {
                         return py_lt::endpoint_to_tuple(value.endpoint);
                     });

    nb::class_<lt::log_alert, lt::alert>(m, "log_alert")
        .def("msg", [](const lt::log_alert &value) {
            return std::string(value.msg());
        })
        .def("log_message", [](const lt::log_alert &value) {
            return std::string(value.log_message());
        });
    nb::class_<lt::torrent_log_alert, lt::torrent_alert>(
        m, "torrent_log_alert")
        .def("msg", [](const lt::torrent_log_alert &value) {
            return std::string(value.msg());
        })
        .def("log_message", [](const lt::torrent_log_alert &value) {
            return std::string(value.log_message());
        });
    nb::class_<lt::peer_log_alert, lt::peer_alert>(m, "peer_log_alert")
        .def("msg", [](const lt::peer_log_alert &value) {
            return std::string(value.msg());
        })
        .def("log_message", [](const lt::peer_log_alert &value) {
            return std::string(value.log_message());
        });
    nb::class_<lt::picker_log_alert, lt::peer_alert>(m, "picker_log_alert")
        .def_prop_ro("picker_flags", [](const lt::picker_log_alert &value) {
            return static_cast<std::uint32_t>(value.picker_flags);
        })
        .def("blocks", &peer_request_blocks);

    nb::class_<lt::lsd_error_alert, lt::alert>(m, "lsd_error_alert")
        .def_ro("error", &lt::lsd_error_alert::error);
    nb::class_<lt::dht_stats_alert, lt::alert>(m, "dht_stats_alert")
        .def_prop_ro("active_requests", &dht_stats_active_requests)
        .def_prop_ro("routing_table", &dht_stats_routing_table);
    nb::class_<lt::dht_log_alert, lt::alert>(m, "dht_log_alert")
        .def_prop_ro("module", [](const lt::dht_log_alert &value) {
            return static_cast<int>(value.module);
        })
        .def("log_message", [](const lt::dht_log_alert &value) {
            return std::string(value.log_message());
        });
    nb::class_<lt::dht_pkt_alert, lt::alert>(m, "dht_pkt_alert")
        .def_prop_ro("pkt_buf", &get_pkt_buf);

    nb::class_<lt::dht_immutable_item_alert, lt::alert>(
        m, "dht_immutable_item_alert")
        .def_ro("target", &lt::dht_immutable_item_alert::target)
        .def_prop_ro("item", &dht_immutable_item);
    nb::class_<lt::dht_mutable_item_alert, lt::alert>(
        m, "dht_mutable_item_alert")
        .def_prop_ro("key", [](const lt::dht_mutable_item_alert &value) {
            return array_to_bytes(value.key);
        })
        .def_prop_ro("signature",
                     [](const lt::dht_mutable_item_alert &value) {
                         return array_to_bytes(value.signature);
                     })
        .def_ro("seq", &lt::dht_mutable_item_alert::seq)
        .def_ro("salt", &lt::dht_mutable_item_alert::salt)
        .def_prop_ro("item", &dht_mutable_item)
        .def_ro("authoritative", &lt::dht_mutable_item_alert::authoritative);

    nb::class_<lt::dht_put_alert, lt::alert>(m, "dht_put_alert")
        .def_ro("target", &lt::dht_put_alert::target)
        .def_prop_ro("public_key", [](const lt::dht_put_alert &value) {
            return array_to_bytes(value.public_key);
        })
        .def_prop_ro("signature", [](const lt::dht_put_alert &value) {
            return array_to_bytes(value.signature);
        })
        .def_ro("salt", &lt::dht_put_alert::salt)
        .def_ro("seq", &lt::dht_put_alert::seq)
        .def_ro("num_success", &lt::dht_put_alert::num_success)
        .def_prop_ro("item", &dht_put_item);

    nb::class_<lt::session_stats_alert, lt::alert>(m, "session_stats_alert")
        .def_prop_ro("values", &session_stats_values);
    nb::class_<lt::session_stats_header_alert, lt::alert>(
        m, "session_stats_header_alert");

    nb::class_<lt::dht_get_peers_reply_alert, lt::alert>(
        m, "dht_get_peers_reply_alert")
        .def_ro("info_hash", &lt::dht_get_peers_reply_alert::info_hash)
        .def("num_peers", &lt::dht_get_peers_reply_alert::num_peers)
        .def("peers", [](const lt::dht_get_peers_reply_alert &value) {
            nb::list result;
            for (const auto &peer : value.peers())
                result.append(py_lt::endpoint_to_tuple(peer));
            return result;
        });

    nb::class_<lt::block_uploaded_alert, lt::peer_alert>(
        m, "block_uploaded_alert")
        .def_prop_ro("block_index",
                     [](const lt::block_uploaded_alert &value) {
                         return value.block_index;
                     })
        .def_prop_ro("piece_index",
                     [](const lt::block_uploaded_alert &value) {
                         return static_cast<int>(value.piece_index);
                     });
    nb::class_<lt::alerts_dropped_alert, lt::alert>(m, "alerts_dropped_alert")
        .def_prop_ro("dropped_alerts", &get_dropped_alerts);
    nb::class_<lt::socks5_alert, lt::alert>(m, "socks5_alert")
        .def_ro("error", &lt::socks5_alert::error)
        .def_ro("op", &lt::socks5_alert::op)
        .def_prop_ro("ip", [](const lt::socks5_alert &value) {
            return py_lt::endpoint_to_tuple(value.ip);
        });

    nb::class_<lt::dht_live_nodes_alert, lt::alert>(m, "dht_live_nodes_alert")
        .def_ro("node_id", &lt::dht_live_nodes_alert::node_id)
        .def("num_nodes", &lt::dht_live_nodes_alert::num_nodes)
        .def_prop_ro("nodes", &dht_live_nodes_nodes);

    nb::class_<lt::dht_sample_infohashes_alert, lt::alert>(
        m, "dht_sample_infohashes_alert")
        .def_prop_ro("endpoint",
                     [](const lt::dht_sample_infohashes_alert &value) {
                         return py_lt::endpoint_to_tuple(value.endpoint);
                     })
        .def_prop_ro("interval",
                     [](const lt::dht_sample_infohashes_alert &value) {
                         return py_lt::duration_to_py(value.interval);
                     })
        .def_ro("num_infohashes",
                &lt::dht_sample_infohashes_alert::num_infohashes)
        .def("num_samples", &lt::dht_sample_infohashes_alert::num_samples)
        .def_prop_ro("samples",
                     [](const lt::dht_sample_infohashes_alert &value) {
                         nb::list result;
                         for (const auto &sample : value.samples())
                             result.append(sample);
                         return result;
                     })
        .def("num_nodes", &lt::dht_sample_infohashes_alert::num_nodes)
        .def_prop_ro("nodes", &dht_sample_infohashes_nodes);

    nb::class_<lt::dht_bootstrap_alert, lt::alert>(m, "dht_bootstrap_alert");
}
