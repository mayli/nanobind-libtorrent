#include "bencode.hpp"
#include "python_helpers.hpp"

#include <nanobind/operators.h>
#include <nanobind/stl/pair.h>
#include <nanobind/stl/shared_ptr.h>
#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/version.hpp>

#include <new>
#include <sstream>
#include <string>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

void bind_session(nb::module_ &m);
void bind_torrent(nb::module_ &m);
void bind_torrent_handle(nb::module_ &m);
void bind_alerts(nb::module_ &m);
void bind_misc(nb::module_ &m);

namespace {

nb::bytes hash_bytes(const lt::sha1_hash &hash) {
    return nb::bytes(hash.data(), hash.size());
}

void init_hash(lt::sha1_hash *self, const char *data, std::size_t size) {
    if (size != lt::sha1_hash::size())
        throw nb::value_error("sha1_hash requires exactly 20 bytes");
    new (self) lt::sha1_hash(data);
}

std::string hash_hex(const lt::sha1_hash &hash) {
    std::ostringstream out;
    out << hash;
    return out.str();
}

nb::dict parse_magnet_uri_dict(const std::string &uri) {
    lt::error_code error;
    lt::add_torrent_params params = lt::parse_magnet_uri(uri, error);
    if (error)
        throw lt::system_error(error);

    nb::dict result;
    if (params.ti)
        result["ti"] = params.ti;
    result["trackers"] = py_lt::string_vector_to_list(params.trackers);
    nb::list nodes;
    for (const auto &[host, port] : params.dht_nodes)
        nodes.append(nb::make_tuple(host, port));
    result["dht_nodes"] = nodes;
    result["info_hash"] = nb::bytes(params.info_hash.data(),
                                    params.info_hash.size());
    result["name"] = params.name;
    result["save_path"] = params.save_path;
    result["storage_mode"] = params.storage_mode;
    result["url"] = params.url;
    result["uuid"] = params.uuid;
    result["flags"] = static_cast<std::uint64_t>(params.flags);
    return result;
}


} // namespace

NB_MODULE(libtorrent, m) {
    m.doc() = "A Python binding for libtorrent 1.2.";
    m.attr("__version__") = lt::version();
    m.attr("version") = LIBTORRENT_VERSION;
    m.attr("version_major") = LIBTORRENT_VERSION_MAJOR;
    m.attr("version_minor") = LIBTORRENT_VERSION_MINOR;

    bind_bencode(m);
    bind_misc(m);

    nb::class_<lt::sha1_hash>(m, "sha1_hash")
        .def(nb::init<>())
        .def("__init__", [](lt::sha1_hash *self, nb::bytes data) {
            init_hash(self, data.c_str(), data.size());
        })
        .def("__init__", [](lt::sha1_hash *self, const std::string &text) {
            init_hash(self, text.data(), text.size());
        })
        .def("to_bytes", &hash_bytes)
        .def("to_string", &hash_bytes)
        .def("is_all_zeros", &lt::sha1_hash::is_all_zeros)
        .def("clear", &lt::sha1_hash::clear)
        .def("__str__", &hash_hex)
        .def("__hash__", [](const lt::sha1_hash &hash) {
            return nb::hash(nb::cast(hash_hex(hash)));
        })
        .def(nb::self == nb::self)
        .def(nb::self != nb::self)
        .def(nb::self < nb::self);
    m.attr("peer_id") = m.attr("sha1_hash");

    bind_torrent(m);
    bind_torrent_handle(m);
    bind_alerts(m);
    bind_session(m);

    m.def("make_magnet_uri", [](const lt::torrent_info &info) {
        return lt::make_magnet_uri(info);
    });
    m.def("make_magnet_uri", [](const lt::torrent_handle &handle) {
        return lt::make_magnet_uri(handle);
    });
    m.def("parse_magnet_uri", [](const std::string &uri) {
        lt::error_code error;
        lt::add_torrent_params params = lt::parse_magnet_uri(uri, error);
        if (error)
            throw lt::system_error(error);
        return params;
    });
    m.def("parse_magnet_uri_dict", &parse_magnet_uri_dict);
}
