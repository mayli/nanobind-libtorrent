#include <nanobind/nanobind.h>
#include <nanobind/operators.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/version.hpp>

#include <new>
#include <sstream>
#include <utility>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {
nb::bytes hash_bytes(const lt::sha1_hash &hash) {
    return nb::bytes(hash.data(), hash.size());
}

std::string hash_hex(const lt::sha1_hash &hash) {
    std::ostringstream out;
    out << hash;
    return out.str();
}

lt::file_index_t file_index(const lt::file_storage &files, int idx) {
    if (idx < 0 || idx >= files.num_files())
        throw nb::index_error("file index out of range");
    return lt::file_index_t{idx};
}
}

NB_MODULE(libtorrent, m) {
    m.doc() = "A subset of the libtorrent 1.2 Python API.";
    m.attr("__version__") = lt::version();
    m.attr("version") = LIBTORRENT_VERSION;
    m.attr("version_major") = LIBTORRENT_VERSION_MAJOR;
    m.attr("version_minor") = LIBTORRENT_VERSION_MINOR;

    nb::class_<lt::sha1_hash>(m, "sha1_hash")
        .def(nb::init<>())
        .def("__init__", [](lt::sha1_hash *self, nb::bytes data) {
            if (data.size() != lt::sha1_hash::size())
                throw nb::value_error("sha1_hash requires exactly 20 bytes");
            new (self) lt::sha1_hash(data.c_str());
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

    nb::class_<lt::file_storage>(m, "file_storage")
        .def("num_files", &lt::file_storage::num_files)
        .def("file_path", [](const lt::file_storage &files, int idx, const std::string &save_path) {
            return files.file_path(file_index(files, idx), save_path);
        }, "idx"_a, "save_path"_a = "")
        .def("file_size", [](const lt::file_storage &files, int idx) {
            return files.file_size(file_index(files, idx));
        });

    nb::class_<lt::torrent_info>(m, "torrent_info")
        .def(nb::init<const std::string &>())
        .def("__init__", [](lt::torrent_info *self, nb::bytes data) {
            lt::span<const char> buffer{data.c_str(), static_cast<std::ptrdiff_t>(data.size())};
            new (self) lt::torrent_info(buffer, lt::from_span);
        })
        .def("name", &lt::torrent_info::name)
        .def("total_size", &lt::torrent_info::total_size)
        .def("piece_length", &lt::torrent_info::piece_length)
        .def("num_pieces", &lt::torrent_info::num_pieces)
        .def("num_files", &lt::torrent_info::num_files)
        .def("info_hash", &lt::torrent_info::info_hash, nb::rv_policy::copy)
        .def("files", &lt::torrent_info::files, nb::rv_policy::reference_internal);

    nb::class_<lt::add_torrent_params>(m, "add_torrent_params")
        .def(nb::init<>())
        .def_rw("info_hash", &lt::add_torrent_params::info_hash)
        .def_rw("name", &lt::add_torrent_params::name)
        .def_prop_rw("trackers",
            [](const lt::add_torrent_params &params) -> const std::vector<std::string> & {
                return params.trackers;
            },
            [](lt::add_torrent_params &params, std::vector<std::string> trackers) {
                params.trackers = std::move(trackers);
            })
        .def_rw("save_path", &lt::add_torrent_params::save_path);

    m.def("make_magnet_uri", [](const lt::torrent_info &info) {
        return lt::make_magnet_uri(info);
    });
    m.def("parse_magnet_uri", [](const std::string &uri) {
        return lt::parse_magnet_uri(uri);
    });
}
