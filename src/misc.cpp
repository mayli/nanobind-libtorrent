#include "python_helpers.hpp"

#include <nanobind/operators.h>

#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/bdecode.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/fingerprint.hpp>
#include <libtorrent/identify_client.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/operations.hpp>
#include <libtorrent/socks5_stream.hpp>
#include <libtorrent/upnp.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {

struct CategoryHolder {
    explicit CategoryHolder(const boost::system::error_category &category)
        : m_category(&category) {}

    const char *name() const { return m_category->name(); }
    std::string message(int value) const { return m_category->message(value); }

    const boost::system::error_category &ref() const { return *m_category; }

    friend bool operator==(const CategoryHolder &lhs, const CategoryHolder &rhs) {
        return *lhs.m_category == *rhs.m_category;
    }
    friend bool operator!=(const CategoryHolder &lhs, const CategoryHolder &rhs) {
        return *lhs.m_category != *rhs.m_category;
    }
    friend bool operator<(const CategoryHolder &lhs, const CategoryHolder &rhs) {
        return *lhs.m_category < *rhs.m_category;
    }

private:
    const boost::system::error_category *m_category;
};

CategoryHolder libtorrent_category_holder() {
    return CategoryHolder(lt::libtorrent_category());
}
CategoryHolder upnp_category_holder() {
    return CategoryHolder(lt::upnp_category());
}
CategoryHolder http_category_holder() {
    return CategoryHolder(lt::http_category());
}
CategoryHolder socks_category_holder() {
    return CategoryHolder(lt::socks_category());
}
CategoryHolder bdecode_category_holder() {
    return CategoryHolder(lt::bdecode_category());
}
CategoryHolder generic_category_holder() {
    return CategoryHolder(lt::generic_category());
}
CategoryHolder system_category_holder() {
    return CategoryHolder(lt::system_category());
}

void error_code_assign(lt::error_code &code, int value,
                       const CategoryHolder &category) {
    code.assign(value, category.ref());
}

CategoryHolder error_code_category(const lt::error_code &code) {
    return CategoryHolder(code.category());
}

void add_rule_py(lt::ip_filter &filter, std::string start, std::string end,
                 int flags) {
    filter.add_rule(lt::make_address(start), lt::make_address(end), flags);
}

int access_py(lt::ip_filter &filter, std::string address) {
    return filter.access(lt::make_address(address));
}

template <typename T>
nb::list convert_range_list(const std::vector<lt::ip_range<T>> &ranges) {
    nb::list result;
    for (const auto &range : ranges)
        result.append(nb::make_tuple(range.first.to_string(),
                                     range.last.to_string()));
    return result;
}

nb::tuple export_filter_py(const lt::ip_filter &filter) {
    auto ranges = filter.export_filter();
    return nb::make_tuple(convert_range_list(std::get<0>(ranges)),
                          convert_range_list(std::get<1>(ranges)));
}

nb::list peer_info_pieces(const lt::peer_info &info) {
    nb::list result;
    for (auto bit : info.pieces)
        result.append(nb::bool_(bit));
    return result;
}

nb::tuple peer_info_ip(const lt::peer_info &info) {
    return py_lt::endpoint_to_tuple(info.ip);
}

nb::tuple peer_info_local_endpoint(const lt::peer_info &info) {
    return py_lt::endpoint_to_tuple(info.local_endpoint);
}

nb::bytes peer_info_client(const lt::peer_info &info) {
    return nb::bytes(info.client.data(), info.client.size());
}

std::int64_t peer_info_last_active(const lt::peer_info &info) {
    return lt::total_seconds(info.last_active);
}

std::int64_t peer_info_last_request(const lt::peer_info &info) {
    return lt::total_seconds(info.last_request);
}

std::int64_t peer_info_download_queue_time(const lt::peer_info &info) {
    return lt::total_seconds(info.download_queue_time);
}

std::string fingerprint_string(const lt::fingerprint &print) {
    return print.to_string();
}

void bind_error_code(nb::module_ &m) {
    nb::class_<CategoryHolder>(m, "error_category")
        .def("name", &CategoryHolder::name)
        .def("message", &CategoryHolder::message)
        .def(nb::self == nb::self)
        .def(nb::self != nb::self)
        .def(nb::self < nb::self);

    nb::class_<lt::error_code>(m, "error_code")
        .def(nb::init<>())
        .def("__init__",
             [](lt::error_code *self, int value, const CategoryHolder &category) {
                 new (self) lt::error_code(value, category.ref());
             })
        .def("message", [](const lt::error_code &code) {
            return code.message();
        })
        .def("value", &lt::error_code::value)
        .def("clear", &lt::error_code::clear)
        .def("category", &error_code_category)
        .def("assign", &error_code_assign)
        .def("__bool__", [](const lt::error_code &code) {
            return code.value() != 0;
        })
        .def("__getstate__", [](const lt::error_code &code) {
            return nb::make_tuple(code.value(), code.category().name());
        })
        .def("__setstate__", [](lt::error_code &code, nb::tuple state) {
            if (nb::len(state) != 2)
                throw nb::value_error("expected a 2-item tuple");
            int value = py_lt::as_int(state[0]);
            std::string category = py_lt::as_string(state[1]);
            if (category == "system")
                code.assign(value, lt::system_category());
            else if (category == "generic")
                code.assign(value, lt::generic_category());
            else if (category == "libtorrent")
                code.assign(value, lt::libtorrent_category());
            else if (category == "http error")
                code.assign(value, lt::http_category());
            else if (category == "UPnP error")
                code.assign(value, lt::upnp_category());
            else if (category == "bdecode error")
                code.assign(value, lt::bdecode_category());
            else
                throw nb::value_error("unknown error category");
        });

    m.def("libtorrent_category", &libtorrent_category_holder);
    m.def("upnp_category", &upnp_category_holder);
    m.def("http_category", &http_category_holder);
    m.def("socks_category", &socks_category_holder);
    m.def("bdecode_category", &bdecode_category_holder);
    m.def("generic_category", &generic_category_holder);
    m.def("system_category", &system_category_holder);

    m.def("get_libtorrent_category", &libtorrent_category_holder);
    m.def("get_upnp_category", &upnp_category_holder);
    m.def("get_http_category", &http_category_holder);
    m.def("get_socks_category", &socks_category_holder);
    m.def("get_bdecode_category", &bdecode_category_holder);
}

void bind_ip_filter(nb::module_ &m) {
    nb::class_<lt::ip_filter>(m, "ip_filter")
        .def(nb::init<>())
        .def("add_rule", &add_rule_py)
        .def("access", &access_py)
        .def("export_filter", &export_filter_py);
}

void bind_peer_info(nb::module_ &m) {
    auto info = nb::class_<lt::peer_info>(m, "peer_info")
        .def(nb::init<>())
        .def_prop_ro("flags", [](const lt::peer_info &value) {
            return static_cast<std::uint32_t>(value.flags);
        })
        .def_prop_ro("source", [](const lt::peer_info &value) {
            return static_cast<std::uint32_t>(value.source);
        })
        .def_prop_ro("read_state", [](const lt::peer_info &value) {
            return static_cast<std::uint32_t>(value.read_state);
        })
        .def_prop_ro("write_state", [](const lt::peer_info &value) {
            return static_cast<std::uint32_t>(value.write_state);
        })
        .def_prop_ro("ip", &peer_info_ip)
        .def_ro("up_speed", &lt::peer_info::up_speed)
        .def_ro("down_speed", &lt::peer_info::down_speed)
        .def_ro("payload_up_speed", &lt::peer_info::payload_up_speed)
        .def_ro("payload_down_speed", &lt::peer_info::payload_down_speed)
        .def_ro("total_download", &lt::peer_info::total_download)
        .def_ro("total_upload", &lt::peer_info::total_upload)
        .def_ro("pid", &lt::peer_info::pid)
        .def_prop_ro("pieces", &peer_info_pieces)
        .def_ro("upload_limit", &lt::peer_info::upload_limit)
        .def_ro("download_limit", &lt::peer_info::download_limit)
        .def_ro("load_balancing", &lt::peer_info::load_balancing)
        .def_ro("remote_dl_rate", &lt::peer_info::remote_dl_rate)
        .def_prop_ro("last_request", &peer_info_last_request)
        .def_prop_ro("last_active", &peer_info_last_active)
        .def_prop_ro("download_queue_time", &peer_info_download_queue_time)
        .def_ro("queue_bytes", &lt::peer_info::queue_bytes)
        .def_ro("request_timeout", &lt::peer_info::request_timeout)
        .def_ro("send_buffer_size", &lt::peer_info::send_buffer_size)
        .def_ro("used_send_buffer", &lt::peer_info::used_send_buffer)
        .def_ro("receive_buffer_size", &lt::peer_info::receive_buffer_size)
        .def_ro("used_receive_buffer", &lt::peer_info::used_receive_buffer)
        .def_ro("num_hashfails", &lt::peer_info::num_hashfails)
        .def_ro("download_queue_length", &lt::peer_info::download_queue_length)
        .def_ro("upload_queue_length", &lt::peer_info::upload_queue_length)
        .def_ro("failcount", &lt::peer_info::failcount)
        .def_prop_ro("downloading_piece_index", [](const lt::peer_info &value) {
            return static_cast<int>(value.downloading_piece_index);
        })
        .def_ro("downloading_block_index", &lt::peer_info::downloading_block_index)
        .def_ro("downloading_progress", &lt::peer_info::downloading_progress)
        .def_ro("downloading_total", &lt::peer_info::downloading_total)
        .def_prop_ro("client", &peer_info_client)
        .def_ro("connection_type", &lt::peer_info::connection_type)
        .def_ro("pending_disk_bytes", &lt::peer_info::pending_disk_bytes)
        .def_ro("send_quota", &lt::peer_info::send_quota)
        .def_ro("receive_quota", &lt::peer_info::receive_quota)
        .def_ro("rtt", &lt::peer_info::rtt)
        .def_ro("num_pieces", &lt::peer_info::num_pieces)
        .def_ro("download_rate_peak", &lt::peer_info::download_rate_peak)
        .def_ro("upload_rate_peak", &lt::peer_info::upload_rate_peak)
        .def_ro("progress", &lt::peer_info::progress)
        .def_ro("progress_ppm", &lt::peer_info::progress_ppm)
        .def_ro("estimated_reciprocation_rate",
               &lt::peer_info::estimated_reciprocation_rate)
        .def_prop_ro("local_endpoint", &peer_info_local_endpoint);

    info.attr("interesting") = nb::int_(py_lt::flag_value(lt::peer_info::interesting));
    info.attr("choked") = nb::int_(py_lt::flag_value(lt::peer_info::choked));
    info.attr("remote_interested") = nb::int_(py_lt::flag_value(lt::peer_info::remote_interested));
    info.attr("remote_choked") = nb::int_(py_lt::flag_value(lt::peer_info::remote_choked));
    info.attr("supports_extensions") = nb::int_(py_lt::flag_value(lt::peer_info::supports_extensions));
    info.attr("local_connection") = nb::int_(py_lt::flag_value(lt::peer_info::local_connection));
    info.attr("handshake") = nb::int_(py_lt::flag_value(lt::peer_info::handshake));
    info.attr("connecting") = nb::int_(py_lt::flag_value(lt::peer_info::connecting));
    info.attr("queued") = nb::int_(py_lt::flag_value(lt::peer_info::queued));
    info.attr("on_parole") = nb::int_(py_lt::flag_value(lt::peer_info::on_parole));
    info.attr("seed") = nb::int_(py_lt::flag_value(lt::peer_info::seed));
    info.attr("optimistic_unchoke") = nb::int_(py_lt::flag_value(lt::peer_info::optimistic_unchoke));
    info.attr("snubbed") = nb::int_(py_lt::flag_value(lt::peer_info::snubbed));
    info.attr("upload_only") = nb::int_(py_lt::flag_value(lt::peer_info::upload_only));
    info.attr("endgame_mode") = nb::int_(py_lt::flag_value(lt::peer_info::endgame_mode));
    info.attr("holepunched") = nb::int_(py_lt::flag_value(lt::peer_info::holepunched));
    info.attr("rc4_encrypted") = nb::int_(py_lt::flag_value(lt::peer_info::rc4_encrypted));
    info.attr("plaintext_encrypted") =
        nb::int_(py_lt::flag_value(lt::peer_info::plaintext_encrypted));

    info.attr("standard_bittorrent") =
        static_cast<int>(lt::peer_info::standard_bittorrent);
    info.attr("web_seed") = static_cast<int>(lt::peer_info::web_seed);

    info.attr("tracker") = nb::int_(py_lt::flag_value(lt::peer_info::tracker));
    info.attr("dht") = nb::int_(py_lt::flag_value(lt::peer_info::dht));
    info.attr("pex") = nb::int_(py_lt::flag_value(lt::peer_info::pex));
    info.attr("lsd") = nb::int_(py_lt::flag_value(lt::peer_info::lsd));
    info.attr("resume_data") = nb::int_(py_lt::flag_value(lt::peer_info::resume_data));
    info.attr("incoming") = nb::int_(py_lt::flag_value(lt::peer_info::incoming));

    info.attr("bw_idle") = nb::int_(py_lt::flag_value(lt::peer_info::bw_idle));
    info.attr("bw_torrent") = nb::int_(py_lt::flag_value(lt::peer_info::bw_torrent));
    info.attr("bw_global") = nb::int_(py_lt::flag_value(lt::peer_info::bw_global));
    info.attr("bw_limit") = nb::int_(py_lt::flag_value(lt::peer_info::bw_limit));
    info.attr("bw_network") = nb::int_(py_lt::flag_value(lt::peer_info::bw_network));
    info.attr("bw_disk") = nb::int_(py_lt::flag_value(lt::peer_info::bw_disk));
}

void bind_fingerprint(nb::module_ &m) {
    m.def("generate_fingerprint", &lt::generate_fingerprint, "id"_a,
          "major"_a, "minor"_a, "revision"_a, "tag"_a);
    m.def("identify_client", [](const lt::peer_id &id) {
        return lt::identify_client(id);
    });
    m.def("client_fingerprint", [](const lt::peer_id &id) -> nb::object {
        boost::optional<lt::fingerprint> result = lt::client_fingerprint(id);
        if (!result)
            return nb::none();
        return nb::cast(*result);
    });

    nb::class_<lt::fingerprint>(m, "fingerprint")
        .def("__init__",
             [](lt::fingerprint *self, std::string id, int major, int minor,
                int revision, int tag) {
                 if (id.size() != 2)
                     throw nb::value_error("fingerprint id must be 2 characters");
                 new (self) lt::fingerprint(id.c_str(), major, minor, revision, tag);
             },
             "id"_a, "major"_a, "minor"_a, "revision"_a, "tag"_a)
        .def("__str__", &fingerprint_string)
        .def_ro("major_version", &lt::fingerprint::major_version)
        .def_ro("minor_version", &lt::fingerprint::minor_version)
        .def_ro("revision_version", &lt::fingerprint::revision_version)
        .def_ro("tag_version", &lt::fingerprint::tag_version);
}

void bind_operations(nb::module_ &m) {
    nb::enum_<lt::operation_t>(m, "operation_t", nb::is_arithmetic())
        .value("unknown", lt::operation_t::unknown)
        .value("bittorrent", lt::operation_t::bittorrent)
        .value("iocontrol", lt::operation_t::iocontrol)
        .value("getpeername", lt::operation_t::getpeername)
        .value("getname", lt::operation_t::getname)
        .value("alloc_recvbuf", lt::operation_t::alloc_recvbuf)
        .value("alloc_sndbuf", lt::operation_t::alloc_sndbuf)
        .value("file_write", lt::operation_t::file_write)
        .value("file_read", lt::operation_t::file_read)
        .value("file", lt::operation_t::file)
        .value("sock_write", lt::operation_t::sock_write)
        .value("sock_read", lt::operation_t::sock_read)
        .value("sock_open", lt::operation_t::sock_open)
        .value("sock_bind", lt::operation_t::sock_bind)
        .value("available", lt::operation_t::available)
        .value("encryption", lt::operation_t::encryption)
        .value("connect", lt::operation_t::connect)
        .value("ssl_handshake", lt::operation_t::ssl_handshake)
        .value("get_interface", lt::operation_t::get_interface)
        .value("sock_listen", lt::operation_t::sock_listen)
        .value("sock_bind_to_device", lt::operation_t::sock_bind_to_device)
        .value("sock_accept", lt::operation_t::sock_accept)
        .value("parse_address", lt::operation_t::parse_address)
        .value("enum_if", lt::operation_t::enum_if)
        .value("file_stat", lt::operation_t::file_stat)
        .value("file_copy", lt::operation_t::file_copy)
        .value("file_fallocate", lt::operation_t::file_fallocate)
        .value("file_hard_link", lt::operation_t::file_hard_link)
        .value("file_remove", lt::operation_t::file_remove)
        .value("file_rename", lt::operation_t::file_rename)
        .value("file_open", lt::operation_t::file_open)
        .value("mkdir", lt::operation_t::mkdir)
        .value("check_resume", lt::operation_t::check_resume)
        .value("exception", lt::operation_t::exception)
        .value("alloc_cache_piece", lt::operation_t::alloc_cache_piece)
        .value("partfile_move", lt::operation_t::partfile_move)
        .value("partfile_read", lt::operation_t::partfile_read)
        .value("partfile_write", lt::operation_t::partfile_write)
        .value("hostname_lookup", lt::operation_t::hostname_lookup)
        .value("symlink", lt::operation_t::symlink)
        .value("handshake", lt::operation_t::handshake)
        .value("sock_option", lt::operation_t::sock_option);

    m.def("operation_name", [](lt::operation_t operation) {
        return std::string(lt::operation_name(operation));
    });
}

} // namespace

void bind_misc(nb::module_ &m) {
    bind_error_code(m);
    bind_ip_filter(m);
    bind_peer_info(m);
    bind_fingerprint(m);
    bind_operations(m);
}
