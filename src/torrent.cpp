#include "bencode.hpp"
#include "python_helpers.hpp"

#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/create_torrent.hpp>
#include <libtorrent/file_storage.hpp>
#include <libtorrent/torrent_info.hpp>

#include <cstdint>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {

struct FileFlags {};
struct CreateTorrentFlags {};

lt::load_torrent_limits load_limits(nb::dict options) {
    lt::load_torrent_limits limits;
    for (nb::handle item : options.items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        std::string key = py_lt::as_string(pair[0]);
        int value = py_lt::as_int(pair[1]);
        if (key == "max_buffer_size")
            limits.max_buffer_size = value;
        else if (key == "max_pieces")
            limits.max_pieces = value;
        else if (key == "max_decode_depth")
            limits.max_decode_depth = value;
        else if (key == "max_decode_tokens")
            limits.max_decode_tokens = value;
    }
    return limits;
}

nb::bytes metadata_buffer(nb::handle source) {
    if (nb::isinstance<nb::bytes>(source) ||
        nb::isinstance<nb::bytearray>(source))
        return py_lt::as_bytes(source);
    return encode_entry(source);
}

void init_metadata(lt::torrent_info *self, nb::handle source,
                   const lt::load_torrent_limits *limits) {
    nb::bytes data = metadata_buffer(source);
    lt::span<const char> buffer{data.c_str(),
                                static_cast<std::ptrdiff_t>(data.size())};
    if (limits)
        new (self) lt::torrent_info(buffer, *limits, lt::from_span);
    else
        new (self) lt::torrent_info(buffer, lt::from_span);
}

lt::file_index_t file_index(const lt::file_storage &files, int index) {
    if (index < 0 || index >= files.num_files())
        throw nb::index_error("file index out of range");
    return lt::file_index_t(index);
}

nb::bytes sha1_to_bytes(const lt::sha1_hash &hash) {
    return nb::bytes(hash.data(), hash.size());
}

lt::sha1_hash sha1_from_bytes(nb::handle value) {
    nb::bytes data = py_lt::as_bytes(value);
    if (data.size() != lt::sha1_hash::size())
        throw nb::value_error("sha1_hash requires exactly 20 bytes");
    return lt::sha1_hash(data.c_str());
}

std::vector<lt::sha1_hash> hashes_from_py(nb::handle value) {
    std::vector<lt::sha1_hash> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(sha1_from_bytes(item));
    return result;
}

std::vector<std::pair<std::string, std::string>>
headers_from_py(nb::handle value) {
    std::vector<std::pair<std::string, std::string>> result;
    if (value.is_none())
        return result;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        nb::tuple pair = nb::borrow<nb::tuple>(item);
        result.emplace_back(py_lt::as_string(pair[0]),
                            py_lt::as_string(pair[1]));
    }
    return result;
}

std::vector<lt::web_seed_entry> web_seeds_from_py(nb::handle value) {
    std::vector<lt::web_seed_entry> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        nb::dict seed = nb::borrow<nb::dict>(item);
        std::string url = py_lt::as_string(seed["url"]);
        int type = seed.contains("type") ? py_lt::as_int(seed["type"]) : 0;
        std::string auth = seed.contains("auth") ? py_lt::as_string(seed["auth"]) : "";
        result.emplace_back(url, static_cast<lt::web_seed_entry::type_t>(type),
                            auth);
    }
    return result;
}

nb::list web_seeds_to_py(const std::vector<lt::web_seed_entry> &seeds) {
    nb::list result;
    for (const auto &seed : seeds) {
        nb::dict item;
        item["url"] = seed.url;
        item["type"] = static_cast<int>(seed.type);
        item["auth"] = seed.auth;
        result.append(item);
    }
    return result;
}

nb::list similar_torrents_py(const lt::torrent_info &info) {
    nb::list result;
    for (const auto &hash : info.similar_torrents())
        result.append(hash);
    return result;
}

nb::list collections_py(const lt::torrent_info &info) {
    nb::list result;
    for (const auto &collection : info.collections())
        result.append(nb::cast(collection));
    return result;
}

nb::list merkle_tree_py(const lt::torrent_info &info) {
    nb::list result;
    for (const auto &hash : info.merkle_tree())
        result.append(sha1_to_bytes(hash));
    return result;
}

void set_merkle_tree_py(lt::torrent_info &info, nb::handle hashes) {
    std::vector<lt::sha1_hash> values = hashes_from_py(hashes);
    info.set_merkle_tree(values);
}

nb::list trackers_py(const lt::torrent_info &info) {
    nb::list result;
    for (const auto &tracker : info.trackers())
        result.append(tracker);
    return result;
}

nb::list nodes_py(const lt::torrent_info &info) {
    nb::list result;
    for (const auto &[host, port] : info.nodes())
        result.append(nb::make_tuple(host, port));
    return result;
}

nb::list map_block_py(lt::torrent_info &info, int piece, std::int64_t offset,
                      int size) {
    nb::list result;
    for (const auto &slice : info.map_block(lt::piece_index_t(piece), offset, size))
        result.append(slice);
    return result;
}

void add_tracker_py(lt::torrent_info &info, std::string url, int tier,
                    nb::handle source) {
    info.add_tracker(url, tier,
                     static_cast<lt::announce_entry::tracker_source>(
                         py_lt::as_int(source)));
}

void add_url_seed_py(lt::torrent_info &info, std::string url,
                     std::string auth, nb::handle extra_headers) {
    info.add_url_seed(url, auth, headers_from_py(extra_headers));
}

void add_http_seed_py(lt::torrent_info &info, std::string url,
                      std::string auth, nb::handle extra_headers) {
    info.add_http_seed(url, auth, headers_from_py(extra_headers));
}

void add_node_py(lt::torrent_info &info, std::string host, int port) {
    info.add_node({host, port});
}

// announce_entry ------------------------------------------------------------

int announce_source(const lt::announce_entry &entry) {
    return static_cast<int>(entry.source);
}

bool announce_verified(const lt::announce_entry &entry) {
    return entry.verified;
}

std::string announce_message(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? std::string() : entry.endpoints.front().message;
}

lt::error_code announce_last_error(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? lt::error_code() : entry.endpoints.front().last_error;
}

nb::object announce_next_announce(const lt::announce_entry &entry) {
    if (entry.endpoints.empty())
        return nb::none();
    return py_lt::time_point32_to_py(entry.endpoints.front().next_announce);
}

nb::object announce_min_announce(const lt::announce_entry &entry) {
    if (entry.endpoints.empty())
        return nb::none();
    return py_lt::time_point32_to_py(entry.endpoints.front().min_announce);
}

int announce_scrape_incomplete(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? 0 : entry.endpoints.front().scrape_incomplete;
}

int announce_scrape_complete(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? 0 : entry.endpoints.front().scrape_complete;
}

int announce_scrape_downloaded(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? 0 : entry.endpoints.front().scrape_downloaded;
}

int announce_fails(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? 0 : entry.endpoints.front().fails;
}

bool announce_updating(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? false : entry.endpoints.front().updating;
}

bool announce_start_sent(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? false : entry.endpoints.front().start_sent;
}

bool announce_complete_sent(const lt::announce_entry &entry) {
    return entry.endpoints.empty() ? false : entry.endpoints.front().complete_sent;
}

bool announce_send_stats(const lt::announce_entry &entry) {
    return entry.send_stats;
}

bool announce_can_announce(const lt::announce_entry &entry, bool is_seed) {
    if (entry.endpoints.empty())
        return true;
    return entry.endpoints.front().can_announce(lt::clock_type::now(), is_seed,
                                                entry.fail_limit);
}

bool announce_is_working(const lt::announce_entry &entry) {
    return !entry.endpoints.empty() && entry.endpoints.front().is_working();
}

std::int64_t file_entry_size(const lt::file_entry &entry) { return entry.size; }
std::int64_t file_entry_offset(const lt::file_entry &entry) { return entry.offset; }
bool file_entry_pad(const lt::file_entry &entry) { return entry.pad_file; }
bool file_entry_executable(const lt::file_entry &entry) {
    return entry.executable_attribute;
}
bool file_entry_hidden(const lt::file_entry &entry) { return entry.hidden_attribute; }
bool file_entry_symlink(const lt::file_entry &entry) {
    return entry.symlink_attribute;
}

// file storage --------------------------------------------------------------

nb::object file_storage_at(const lt::file_storage &files, int index) {
    return nb::cast(files.at(file_index(files, index)));
}

void file_storage_add_file_py(lt::file_storage &files, std::string path,
                              std::int64_t size, nb::handle flags,
                              std::int64_t mtime, std::string linkpath) {
    files.add_file(path, size,
                   lt::file_flags_t(py_lt::as_int(flags)),
                   static_cast<std::time_t>(mtime), linkpath);
}

void file_storage_add_entry(lt::file_storage &files,
                            const lt::file_entry &entry) {
    files.add_file(entry);
}

nb::list file_storage_iter(const lt::file_storage &files) {
    nb::list result;
    for (int i = 0; i < files.num_files(); ++i)
        result.append(files.at(lt::file_index_t(i)));
    return result;
}

// create_torrent ------------------------------------------------------------

nb::object create_torrent_generate_py(lt::create_torrent &torrent) {
    return py_lt::entry_to_py(torrent.generate());
}

void create_torrent_set_hash(lt::create_torrent &torrent, int index,
                             nb::handle hash) {
    torrent.set_hash(lt::piece_index_t(index), sha1_from_bytes(hash));
}

void create_torrent_set_file_hash(lt::create_torrent &torrent, int index,
                                  nb::handle hash) {
    torrent.set_file_hash(lt::file_index_t(index), sha1_from_bytes(hash));
}

void create_torrent_add_node(lt::create_torrent &torrent, std::string host,
                             int port) {
    torrent.add_node({host, port});
}

void create_torrent_add_tracker(lt::create_torrent &torrent, std::string url,
                                int tier) {
    torrent.add_tracker(url, tier);
}

void create_torrent_add_similar_torrent(lt::create_torrent &torrent,
                                        nb::handle hash) {
    torrent.add_similar_torrent(sha1_from_bytes(hash));
}

void set_piece_hashes_py(lt::create_torrent &torrent, std::string path) {
    lt::set_piece_hashes(torrent, path);
}

void set_piece_hashes_callback_py(lt::create_torrent &torrent, std::string path,
                                  nb::object callback) {
    lt::set_piece_hashes(torrent, path,
                         [&](lt::piece_index_t index) {
                             callback(static_cast<int>(index));
                         });
}

void add_files_py(lt::file_storage &files, std::string path,
                  nb::handle flags) {
    lt::add_files(files, path, lt::create_flags_t(py_lt::as_int(flags)));
}

void add_files_callback_py(lt::file_storage &files, std::string path,
                           nb::object predicate, nb::handle flags) {
    lt::add_files(
        files, path,
        [&](std::string const &name) { return nb::cast<bool>(predicate(name)); },
        lt::create_flags_t(py_lt::as_int(flags)));
}

void bind_torrent_info(nb::module_ &m) {
    nb::class_<lt::file_slice>(m, "file_slice")
        .def(nb::init<>())
        .def_prop_ro("file_index", [](const lt::file_slice &slice) {
            return static_cast<int>(slice.file_index);
        })
        .def_rw("offset", &lt::file_slice::offset)
        .def_rw("size", &lt::file_slice::size);

    nb::enum_<lt::announce_entry::tracker_source>(m, "tracker_source", nb::is_arithmetic())
        .value("source_torrent", lt::announce_entry::source_torrent)
        .value("source_client", lt::announce_entry::source_client)
        .value("source_magnet_link", lt::announce_entry::source_magnet_link)
        .value("source_tex", lt::announce_entry::source_tex);

    auto file_storage = nb::class_<lt::file_storage>(m, "file_storage")
        .def(nb::init<>())
        .def("is_valid", &lt::file_storage::is_valid)
        .def("add_file", &file_storage_add_file_py, "path"_a, "size"_a,
             "flags"_a = 0, "mtime"_a = 0, "linkpath"_a = "")
        .def("num_files", &lt::file_storage::num_files)
        .def("at", &file_storage_at)
        .def("add_file", &file_storage_add_entry, "entry"_a)
        .def("__iter__", [](const lt::file_storage &files) {
            return nb::iter(file_storage_iter(files));
        })
        .def("__len__", &lt::file_storage::num_files)
        .def("hash", [](const lt::file_storage &files, int index) {
            return files.hash(file_index(files, index));
        })
        .def("symlink", [](const lt::file_storage &files, int index) {
            return files.symlink(file_index(files, index));
        })
        .def("file_path",
             [](const lt::file_storage &files, int index,
                const std::string &save_path) {
                 return files.file_path(file_index(files, index), save_path);
             },
             "idx"_a, "save_path"_a = "")
        .def("file_name", [](const lt::file_storage &files, int index) {
            return files.file_name(file_index(files, index)).to_string();
        })
        .def("file_size", [](const lt::file_storage &files, int index) {
            return files.file_size(file_index(files, index));
        })
        .def("file_offset", [](const lt::file_storage &files, int index) {
            return files.file_offset(file_index(files, index));
        })
        .def("file_flags", [](const lt::file_storage &files, int index) {
            return static_cast<std::uint8_t>(
                files.file_flags(file_index(files, index)));
        })
        .def("total_size", &lt::file_storage::total_size)
        .def("set_num_pieces", &lt::file_storage::set_num_pieces)
        .def("num_pieces", &lt::file_storage::num_pieces)
        .def("set_piece_length", &lt::file_storage::set_piece_length)
        .def("piece_length", &lt::file_storage::piece_length)
        .def("piece_size", [](const lt::file_storage &files, int index) {
            return files.piece_size(lt::piece_index_t(index));
        })
        .def("set_name",
             [](lt::file_storage &files, std::string name) {
                 files.set_name(name);
             })
        .def("rename_file",
             [](lt::file_storage &files, int index, std::string name) {
                 files.rename_file(file_index(files, index), name);
             })
        .def("name", [](const lt::file_storage &files) {
            return files.name();
        });

    file_storage.attr("flag_pad_file") =
        static_cast<std::uint8_t>(lt::file_storage::flag_pad_file);
    file_storage.attr("flag_hidden") =
        static_cast<std::uint8_t>(lt::file_storage::flag_hidden);
    file_storage.attr("flag_executable") =
        static_cast<std::uint8_t>(lt::file_storage::flag_executable);
    file_storage.attr("flag_symlink") =
        static_cast<std::uint8_t>(lt::file_storage::flag_symlink);

    auto file_flags = nb::class_<FileFlags>(m, "file_flags_t")
        .def(nb::init<>());
    file_flags.attr("flag_pad_file") =
        static_cast<std::uint8_t>(lt::file_storage::flag_pad_file);
    file_flags.attr("flag_hidden") =
        static_cast<std::uint8_t>(lt::file_storage::flag_hidden);
    file_flags.attr("flag_executable") =
        static_cast<std::uint8_t>(lt::file_storage::flag_executable);
    file_flags.attr("flag_symlink") =
        static_cast<std::uint8_t>(lt::file_storage::flag_symlink);

    nb::class_<lt::file_entry>(m, "file_entry")
        .def(nb::init<>())
        .def_rw("path", &lt::file_entry::path)
        .def_rw("symlink_path", &lt::file_entry::symlink_path)
        .def_rw("filehash", &lt::file_entry::filehash)
        .def_rw("mtime", &lt::file_entry::mtime)
        .def_prop_ro("pad_file", &file_entry_pad)
        .def_prop_ro("executable_attribute", &file_entry_executable)
        .def_prop_ro("hidden_attribute", &file_entry_hidden)
        .def_prop_ro("symlink_attribute", &file_entry_symlink)
        .def_prop_ro("offset", &file_entry_offset)
        .def_prop_ro("size", &file_entry_size);

    nb::class_<lt::announce_entry>(m, "announce_entry")
        .def(nb::init<const std::string &>(), "url"_a)
        .def(nb::init<>())
        .def_rw("url", &lt::announce_entry::url)
        .def_ro("trackerid", &lt::announce_entry::trackerid)
        .def_prop_ro("message", &announce_message)
        .def_prop_ro("last_error", &announce_last_error)
        .def_prop_ro("next_announce", &announce_next_announce)
        .def_prop_ro("min_announce", &announce_min_announce)
        .def_prop_ro("scrape_incomplete", &announce_scrape_incomplete)
        .def_prop_ro("scrape_complete", &announce_scrape_complete)
        .def_prop_ro("scrape_downloaded", &announce_scrape_downloaded)
        .def_rw("tier", &lt::announce_entry::tier)
        .def_rw("fail_limit", &lt::announce_entry::fail_limit)
        .def_prop_ro("source", &announce_source)
        .def_prop_ro("verified", &announce_verified)
        .def_prop_ro("fails", &announce_fails)
        .def_prop_ro("updating", &announce_updating)
        .def_prop_ro("start_sent", &announce_start_sent)
        .def_prop_ro("complete_sent", &announce_complete_sent)
        .def_prop_ro("send_stats", &announce_send_stats)
        .def("next_announce_in", [](const lt::announce_entry &) { return 0; })
        .def("min_announce_in", [](const lt::announce_entry &) { return 0; })
        .def("can_announce", &announce_can_announce)
        .def("is_working", &announce_is_working)
        .def("reset", &lt::announce_entry::reset)
        .def("trim", [](lt::announce_entry &entry) {
            entry.trim();
        });

    nb::class_<lt::torrent_info>(m, "torrent_info")
        .def(nb::init<const lt::sha1_hash &>(), "info_hash"_a)
        .def(nb::init<const lt::torrent_info &>(), "ti"_a)
        .def("__init__",
             [](lt::torrent_info *self, nb::handle source) {
                 if (nb::isinstance<nb::str>(source))
                     new (self) lt::torrent_info(py_lt::as_string(source));
                 else
                     init_metadata(self, source, nullptr);
             })
        .def("__init__",
             [](lt::torrent_info *self, nb::handle source, nb::dict options) {
                 auto limits = load_limits(options);
                 if (nb::isinstance<nb::str>(source))
                     new (self) lt::torrent_info(py_lt::as_string(source), limits);
                 else
                     init_metadata(self, source, &limits);
             })
        .def("add_tracker", &add_tracker_py,
             "url"_a, "tier"_a = 0, "source"_a = 2)
        .def("add_url_seed", &add_url_seed_py, "url"_a, "extern_auth"_a = "",
             "extra_headers"_a = nb::none())
        .def("add_http_seed", &add_http_seed_py, "url"_a, "extern_auth"_a = "",
             "extra_headers"_a = nb::none())
        .def("web_seeds", [](const lt::torrent_info &info) {
            return web_seeds_to_py(info.web_seeds());
        })
        .def("set_web_seeds",
             [](lt::torrent_info &info, nb::handle seeds) {
                 info.set_web_seeds(web_seeds_from_py(seeds));
             })
        .def("name", &lt::torrent_info::name)
        .def("comment", &lt::torrent_info::comment)
        .def("creator", &lt::torrent_info::creator)
        .def("total_size", &lt::torrent_info::total_size)
        .def("piece_length", &lt::torrent_info::piece_length)
        .def("num_pieces", &lt::torrent_info::num_pieces)
        .def("info_hash", &lt::torrent_info::info_hash, nb::rv_policy::copy)
        .def("hash_for_piece", [](const lt::torrent_info &info, int index) {
            return sha1_to_bytes(info.hash_for_piece(lt::piece_index_t(index)));
        })
        .def("merkle_tree", &merkle_tree_py)
        .def("set_merkle_tree", &set_merkle_tree_py)
        .def("piece_size", [](const lt::torrent_info &info, int index) {
            return info.piece_size(lt::piece_index_t(index));
        })
        .def("similar_torrents", &similar_torrents_py)
        .def("collections", &collections_py)
        .def("ssl_cert", [](const lt::torrent_info &info) {
            return info.ssl_cert().to_string();
        })
        .def("num_files", &lt::torrent_info::num_files)
        .def("rename_file",
             [](lt::torrent_info &info, int index, std::string name) {
                 info.rename_file(file_index(info.files(), index), name);
             })
        .def("remap_files",
             [](lt::torrent_info &info, const lt::file_storage &files) {
                 info.remap_files(files);
             })
        .def("files", &lt::torrent_info::files, nb::rv_policy::reference_internal)
        .def("orig_files", &lt::torrent_info::orig_files,
             nb::rv_policy::reference_internal)
        .def("file_at", [](const lt::torrent_info &info, int index) {
            return info.file_at(index);
        })
        .def("is_valid", &lt::torrent_info::is_valid)
        .def("priv", &lt::torrent_info::priv)
        .def("is_i2p", &lt::torrent_info::is_i2p)
        .def("is_merkle_torrent", &lt::torrent_info::is_merkle_torrent)
        .def("trackers", &trackers_py)
        .def("creation_date", &lt::torrent_info::creation_date)
        .def("add_node", &add_node_py)
        .def("nodes", &nodes_py)
        .def("metadata", [](const lt::torrent_info &info) {
            return nb::bytes(info.metadata().get(), info.metadata_size());
        })
        .def("metadata_size", &lt::torrent_info::metadata_size)
        .def("map_block", &map_block_py)
        .def("map_file", [](const lt::torrent_info &info, int index,
                            std::int64_t offset, int size) {
            return info.map_file(lt::file_index_t(index), offset, size);
        });

    // create_torrent ---------------------------------------------------------
    nb::class_<lt::create_torrent>(m, "create_torrent")
        .def("__init__",
             [](lt::create_torrent *self, lt::file_storage &files) {
                 new (self) lt::create_torrent(files);
             })
        .def("__init__",
             [](lt::create_torrent *self, const lt::torrent_info &info) {
                 new (self) lt::create_torrent(info);
             },
             "ti"_a)
        .def("__init__",
             [](lt::create_torrent *self, lt::file_storage &files, int piece_size,
                int pad_file_limit, nb::handle flags) {
                 new (self) lt::create_torrent(
                     files, piece_size, pad_file_limit,
                     lt::create_flags_t(py_lt::as_int(flags)));
             },
             "storage"_a, "piece_size"_a = 0, "pad_file_limit"_a = -1,
             "flags"_a = static_cast<std::uint32_t>(
                 lt::create_torrent::optimize_alignment))
        .def("generate", &create_torrent_generate_py)
        .def("files", &lt::create_torrent::files,
             nb::rv_policy::reference_internal)
        .def("set_comment",
             [](lt::create_torrent &torrent, std::string value) {
                 torrent.set_comment(value.c_str());
             })
        .def("set_creator",
             [](lt::create_torrent &torrent, std::string value) {
                 torrent.set_creator(value.c_str());
             })
        .def("set_hash", &create_torrent_set_hash)
        .def("set_file_hash", &create_torrent_set_file_hash)
        .def("add_url_seed",
             [](lt::create_torrent &torrent, std::string url) {
                 torrent.add_url_seed(url);
             })
        .def("add_http_seed",
             [](lt::create_torrent &torrent, std::string url) {
                 torrent.add_http_seed(url);
             })
        .def("add_node", &create_torrent_add_node)
        .def("add_tracker", &create_torrent_add_tracker, "announce_url"_a,
             "tier"_a = 0)
        .def("set_priv", &lt::create_torrent::set_priv)
        .def("num_pieces", &lt::create_torrent::num_pieces)
        .def("piece_length", &lt::create_torrent::piece_length)
        .def("piece_size", [](const lt::create_torrent &torrent, int index) {
            return torrent.piece_size(lt::piece_index_t(index));
        })
        .def("priv", &lt::create_torrent::priv)
        .def("set_root_cert",
             [](lt::create_torrent &torrent, std::string pem) {
                 torrent.set_root_cert(pem);
             },
             "pem"_a)
        .def("add_collection",
             [](lt::create_torrent &torrent, std::string value) {
                 torrent.add_collection(value);
             })
        .def("add_similar_torrent", &create_torrent_add_similar_torrent);

    auto create_flags = nb::class_<CreateTorrentFlags>(m, "create_torrent_flags_t")
        .def(nb::init<>());
    create_flags.attr("optimize") =
        static_cast<std::uint32_t>(lt::create_torrent::optimize);
    create_flags.attr("optimize_alignment") =
        static_cast<std::uint32_t>(lt::create_torrent::optimize_alignment);
    create_flags.attr("merkle") =
        static_cast<std::uint32_t>(lt::create_torrent::merkle);
    create_flags.attr("modification_time") =
        static_cast<std::uint32_t>(lt::create_torrent::modification_time);
    create_flags.attr("symlinks") =
        static_cast<std::uint32_t>(lt::create_torrent::symlinks);

    m.def("add_files", &add_files_py, "fs"_a, "path"_a, "flags"_a = 0);
    m.def("add_files", &add_files_callback_py, "fs"_a, "path"_a,
          "predicate"_a, "flags"_a = 0);
    m.def("set_piece_hashes", &set_piece_hashes_py);
    m.def("set_piece_hashes", &set_piece_hashes_callback_py);
}

} // namespace

void bind_torrent(nb::module_ &m) {
    bind_torrent_info(m);
}
