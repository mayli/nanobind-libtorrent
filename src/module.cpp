#include "bencode.hpp"
#include <nanobind/operators.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>
#include <nanobind/stl/variant.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/version.hpp>

#include <limits>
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

using MetadataInput = std::variant<nb::bytes, nb::bytearray, nb::dict>;

nb::bytes metadata_buffer(const MetadataInput &source) {
    if (const auto *encoded = std::get_if<nb::bytes>(&source))
        return *encoded;
    if (const auto *data = std::get_if<nb::bytearray>(&source))
        return nb::bytes(*data);
    return encode_entry(std::get<nb::dict>(source));
}

lt::load_torrent_limits load_limits(nb::dict options) {
    lt::load_torrent_limits limits;
    for (nb::handle item : options.items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        nb::handle key = pair[0];
        std::string name;
        if (nb::isinstance<nb::bytes>(key)) {
            auto bytes = nb::borrow<nb::bytes>(key);
            name.assign(bytes.c_str(), bytes.size());
        } else if (nb::isinstance<nb::str>(key)) {
            name = nb::cast<std::string>(key);
        } else {
            throw nb::type_error("expected a string load limit name");
        }

        int *setting;
        if (name == "max_buffer_size") setting = &limits.max_buffer_size;
        else if (name == "max_pieces") setting = &limits.max_pieces;
        else if (name == "max_decode_depth") setting = &limits.max_decode_depth;
        else if (name == "max_decode_tokens") setting = &limits.max_decode_tokens;
        else continue;  // Upstream ignores unknown load limit names.

        long value = PyLong_AsLong(pair[1].ptr());
        if (value == -1 && PyErr_Occurred())
            throw nb::python_error();
        if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
            throw std::overflow_error("load limit exceeds int range");
        *setting = static_cast<int>(value);
    }
    if (limits.max_decode_depth < 0)
        throw nb::value_error("max_decode_depth must be nonnegative");
    return limits;
}

void init_metadata(lt::torrent_info *self, const MetadataInput &source,
                   const lt::load_torrent_limits *limits) {
    nb::bytes data = metadata_buffer(source);
    lt::span<const char> buffer{data.c_str(), static_cast<std::ptrdiff_t>(data.size())};
    if (limits)
        new (self) lt::torrent_info(buffer, *limits, lt::from_span);
    else
        new (self) lt::torrent_info(buffer, lt::from_span);
}

lt::piece_index_t piece_index(const lt::torrent_info &info, int idx) {
    if (idx < 0 || idx >= info.num_pieces())
        throw nb::index_error("piece index out of range");
    return lt::piece_index_t{idx};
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

    bind_bencode(m);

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

    nb::class_<lt::file_storage>(m, "file_storage")
        .def("num_files", &lt::file_storage::num_files)
        .def("file_path", [](const lt::file_storage &files, int idx, const std::string &save_path) {
            return files.file_path(file_index(files, idx), save_path);
        }, "idx"_a, "save_path"_a = "")
        .def("file_name", [](const lt::file_storage &files, int idx) {
            return files.file_name(file_index(files, idx)).to_string();
        })
        .def("file_size", [](const lt::file_storage &files, int idx) {
            return files.file_size(file_index(files, idx));
        });

    nb::class_<lt::torrent_info>(m, "torrent_info")
        .def(nb::init<const std::string &>())
        .def(nb::init<const lt::sha1_hash &>(), "info_hash"_a)
        .def(nb::init<const lt::torrent_info &>(), "ti"_a)
        .def("__init__", [](lt::torrent_info *self, const std::string &path, nb::dict options) {
            new (self) lt::torrent_info(path, load_limits(options));
        })
        .def("__init__", [](lt::torrent_info *self, const MetadataInput &source) {
            init_metadata(self, source, nullptr);
        })
        .def("__init__", [](lt::torrent_info *self, const MetadataInput &source, nb::dict options) {
            auto limits = load_limits(options);
            init_metadata(self, source, &limits);
        })
        .def("is_valid", &lt::torrent_info::is_valid)
        .def("creation_date", &lt::torrent_info::creation_date)
        .def("comment", &lt::torrent_info::comment)
        .def("creator", &lt::torrent_info::creator)
        .def("priv", &lt::torrent_info::priv)
        .def("metadata", [](const lt::torrent_info &info) {
            return nb::bytes(info.metadata().get(), info.metadata_size());
        })
        .def("metadata_size", &lt::torrent_info::metadata_size)
        .def("piece_size", [](const lt::torrent_info &info, int idx) {
            return info.piece_size(piece_index(info, idx));
        })
        .def("hash_for_piece", [](const lt::torrent_info &info, int idx) {
            return hash_bytes(info.hash_for_piece(piece_index(info, idx)));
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
