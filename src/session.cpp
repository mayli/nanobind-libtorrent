#include "python_helpers.hpp"

#include <nanobind/stl/pair.h>
#include <nanobind/stl/shared_ptr.h>
#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/bdecode.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/bitfield.hpp>
#include <libtorrent/disk_io_thread.hpp>
#include <libtorrent/extensions/smart_ban.hpp>
#include <libtorrent/extensions/ut_metadata.hpp>
#include <libtorrent/extensions/ut_pex.hpp>
#include <libtorrent/file_storage.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/kademlia/item.hpp>
#include <libtorrent/peer_class.hpp>
#include <libtorrent/peer_class_type_filter.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_stats.hpp>
#include <libtorrent/session_status.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>

#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {

struct TorrentFlags {};
struct AddTorrentFlags {};
struct Options {};
struct SessionFlags {};
struct SaveStateFlags {};
struct ProtocolType {};

struct Session {
    Session() : impl(std::make_unique<lt::session>()) {}
    explicit Session(std::nullptr_t) noexcept : impl(nullptr) {}
    Session(lt::session_params params, lt::session_flags_t flags,
            std::nullptr_t)
        : impl(std::make_unique<lt::session>(std::move(params), flags)) {}
    Session(lt::fingerprint const &print, lt::session_flags_t flags,
            lt::alert_category_t mask)
        : impl(std::make_unique<lt::session>(print, flags, mask)) {}
    ~Session() {
        if (impl)
            impl->set_alert_notify(nullptr);
        nb::gil_scoped_release release;
        impl.reset();
    }

    lt::session *operator->() { return impl.get(); }
    const lt::session *operator->() const { return impl.get(); }
    operator lt::session &() { return *impl; }
    operator const lt::session &() const { return *impl; }

    std::unique_ptr<lt::session> impl;
};

// settings_pack conversion --------------------------------------------------

lt::settings_pack settings_from_py(nb::dict settings) {
    lt::settings_pack pack;
    for (nb::handle item : settings.items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        std::string key = py_lt::as_string(pair[0]);
        int setting = lt::setting_by_name(key);
        if (setting < 0)
            throw nb::key_error(("unknown name in settings_pack: " + key).c_str());

        nb::object value = nb::borrow<nb::object>(pair[1]);
        switch (setting & lt::settings_pack::type_mask) {
        case lt::settings_pack::string_type_base:
            pack.set_str(setting, py_lt::as_string(value));
            break;
        case lt::settings_pack::int_type_base:
            // Deliberately truncate like the upstream binding. Flag-style
            // settings such as alert_mask may be passed as 0xffffffff.
            pack.set_int(setting, static_cast<int>(py_lt::as_int64(value)));
            break;
        case lt::settings_pack::bool_type_base:
            pack.set_bool(setting, nb::cast<bool>(value));
            break;
        default:
            break;
        }
    }
    return pack;
}

nb::dict settings_to_py(const lt::settings_pack &pack) {
    nb::dict result;
    for (int i = lt::settings_pack::string_type_base;
         i < lt::settings_pack::max_string_setting_internal; ++i) {
        const char *name = lt::name_for_setting(i);
        if (name[0] != '\0' && pack.has_val(i))
            result[nb::str(name)] = nb::cast(pack.get_str(i));
    }
    for (int i = lt::settings_pack::int_type_base;
         i < lt::settings_pack::max_int_setting_internal; ++i) {
        const char *name = lt::name_for_setting(i);
        if (name[0] != '\0' && pack.has_val(i))
            result[nb::str(name)] = nb::int_(pack.get_int(i));
    }
    for (int i = lt::settings_pack::bool_type_base;
         i < lt::settings_pack::max_bool_setting_internal; ++i) {
        const char *name = lt::name_for_setting(i);
        if (name[0] != '\0' && pack.has_val(i))
            result[nb::str(name)] = nb::bool_(pack.get_bool(i));
    }
    return result;
}

void init_session(Session *self, nb::dict settings, std::uint32_t flags) {
    lt::settings_pack pack = settings_from_py(settings);
    lt::session_flags_t session_flags(flags);
    if (flags & static_cast<std::uint32_t>(lt::session::add_default_plugins))
        new (self) Session(lt::session_params(std::move(pack)), session_flags,
                           nullptr);
    else
        new (self) Session(lt::session_params(std::move(pack), {}),
                           session_flags, nullptr);
}

// add_torrent_params conversion --------------------------------------------

template <typename Bitfield>
nb::list bitfield_to_list(const Bitfield &bits) {
    nb::list result;
    for (auto bit : bits)
        result.append(nb::bool_(bit));
    return result;
}

template <typename Bitfield, typename Index>
Bitfield bitfield_from_list(nb::handle value) {
    Bitfield bits;
    int size = 0;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        (void)item;
        ++size;
    }
    bits.resize(size);
    int index = 0;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        if (nb::cast<bool>(item))
            bits.set_bit(Index{index});
        else
            bits.clear_bit(Index{index});
        ++index;
    }
    return bits;
}

std::vector<lt::download_priority_t> priorities_from_py(nb::handle value) {
    std::vector<lt::download_priority_t> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(lt::download_priority_t(py_lt::as_int(item)));
    return result;
}

nb::list priorities_to_py(const std::vector<lt::download_priority_t> &items) {
    nb::list result;
    for (auto item : items)
        result.append(static_cast<int>(item));
    return result;
}

nb::dict pieces_to_py(const std::map<lt::piece_index_t, lt::bitfield> &pieces) {
    nb::dict result;
    for (const auto &[index, bits] : pieces)
        result[nb::int_(static_cast<int>(index))] = bitfield_to_list(bits);
    return result;
}

std::map<lt::piece_index_t, lt::bitfield> pieces_from_py(nb::handle value) {
    std::map<lt::piece_index_t, lt::bitfield> result;
    for (nb::handle item : nb::borrow<nb::dict>(value).items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        result[lt::piece_index_t(py_lt::as_int(pair[0]))] =
            bitfield_from_list<lt::bitfield, lt::piece_index_t>(pair[1]);
    }
    return result;
}

nb::dict renamed_files_to_py(const std::map<lt::file_index_t, std::string> &files) {
    nb::dict result;
    for (const auto &[index, name] : files)
        result[nb::int_(static_cast<int>(index))] = nb::cast(name);
    return result;
}

std::map<lt::file_index_t, std::string> renamed_files_from_py(nb::handle value) {
    std::map<lt::file_index_t, std::string> result;
    for (nb::handle item : nb::borrow<nb::dict>(value).items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        result[lt::file_index_t(py_lt::as_int(pair[0]))] = py_lt::as_string(pair[1]);
    }
    return result;
}

nb::list hashes_to_py(const std::vector<lt::sha1_hash> &hashes) {
    nb::list result;
    for (const auto &hash : hashes)
        result.append(nb::bytes(hash.data(), hash.size()));
    return result;
}

std::vector<lt::sha1_hash> hashes_from_py(nb::handle value) {
    std::vector<lt::sha1_hash> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        nb::bytes data = py_lt::as_bytes(item);
        if (data.size() != lt::sha1_hash::size())
            throw nb::value_error("sha1_hash requires exactly 20 bytes");
        result.emplace_back(data.c_str());
    }
    return result;
}

nb::list tcp_endpoints_to_py(const std::vector<lt::tcp::endpoint> &endpoints) {
    nb::list result;
    for (const auto &endpoint : endpoints)
        result.append(py_lt::endpoint_to_tuple(endpoint));
    return result;
}

std::vector<std::pair<std::string, int>> nodes_from_py(nb::handle value) {
    std::vector<std::pair<std::string, int>> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value)) {
        nb::tuple pair = nb::borrow<nb::tuple>(item);
        if (nb::len(pair) != 2)
            throw nb::value_error("expected a (host, port) tuple");
        result.emplace_back(py_lt::as_string(pair[0]), py_lt::as_int(pair[1]));
    }
    return result;
}

nb::list nodes_to_py(const std::vector<std::pair<std::string, int>> &nodes) {
    nb::list result;
    for (const auto &[host, port] : nodes)
        result.append(nb::make_tuple(host, port));
    return result;
}

void dict_to_add_torrent_params(nb::dict params, lt::add_torrent_params &p) {
    for (nb::handle item : params.items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        std::string key = py_lt::as_string(pair[0]);
        nb::object value = nb::borrow<nb::object>(pair[1]);

        if (key == "ti" && !value.is_none()) {
            p.ti = std::make_shared<lt::torrent_info>(nb::cast<lt::torrent_info const &>(value));
        } else if (key == "info_hash") {
            if (nb::isinstance<lt::sha1_hash>(value))
                p.info_hash = nb::cast<lt::sha1_hash>(value);
            else {
                nb::bytes data = py_lt::as_bytes(value);
                if (data.size() != lt::sha1_hash::size())
                    throw nb::value_error("info_hash requires exactly 20 bytes");
                p.info_hash = lt::sha1_hash(data.c_str());
            }
        } else if (key == "name") {
            p.name = py_lt::as_string(value);
        } else if (key == "save_path") {
            p.save_path = py_lt::as_string(value);
        } else if (key == "resume_data") {
            p.resume_data.clear();
            for (nb::handle byte : nb::borrow<nb::iterable>(value))
                p.resume_data.push_back(static_cast<char>(py_lt::as_int(byte)));
        } else if (key == "uuid") {
            p.uuid = py_lt::as_string(value);
        } else if (key == "storage_mode") {
            p.storage_mode = py_lt::enum_from_py<lt::storage_mode_t>(value);
        } else if (key == "trackers") {
            p.trackers = py_lt::string_vector_from_py(value);
        } else if (key == "tracker_tiers") {
            p.tracker_tiers = py_lt::int_vector_from_py(value);
        } else if (key == "url_seeds") {
            p.url_seeds = py_lt::string_vector_from_py(value);
        } else if (key == "http_seeds") {
            p.http_seeds = py_lt::string_vector_from_py(value);
        } else if (key == "dht_nodes") {
            p.dht_nodes = nodes_from_py(value);
        } else if (key == "banned_peers") {
            p.banned_peers = py_lt::tcp_endpoints_from_py(value);
        } else if (key == "peers") {
            p.peers = py_lt::tcp_endpoints_from_py(value);
        } else if (key == "flags") {
            p.flags = py_lt::flag_from_py<lt::torrent_flags_t>(value);
        } else if (key == "trackerid") {
            p.trackerid = py_lt::as_string(value);
        } else if (key == "url") {
            p.url = py_lt::as_string(value);
        } else if (key == "renamed_files") {
            p.renamed_files = renamed_files_from_py(value);
        } else if (key == "file_priorities") {
            p.file_priorities = priorities_from_py(value);
#ifdef TORRENT_ABI_VERSION
        } else if (key == "piece_priorities") {
            p.piece_priorities = priorities_from_py(value);
        } else if (key == "have_pieces") {
            p.have_pieces = bitfield_from_list<lt::typed_bitfield<lt::piece_index_t>,
                                                lt::piece_index_t>(value);
        } else if (key == "verified_pieces") {
            p.verified_pieces = bitfield_from_list<lt::typed_bitfield<lt::piece_index_t>,
                                                    lt::piece_index_t>(value);
        } else if (key == "unfinished_pieces") {
            p.unfinished_pieces = pieces_from_py(value);
        } else if (key == "merkle_tree") {
            p.merkle_tree = hashes_from_py(value);
#endif
        } else {
            throw nb::key_error(("unknown name in torrent params: " + key).c_str());
        }
    }
}

lt::add_torrent_params params_from_py(nb::handle value) {
    if (nb::isinstance<nb::dict>(value)) {
        lt::add_torrent_params params;
        dict_to_add_torrent_params(nb::borrow<nb::dict>(value), params);
        return params;
    }
    return nb::cast<lt::add_torrent_params>(value);
}

lt::torrent_handle add_torrent_py(Session &session, nb::handle value) {
    lt::add_torrent_params params = params_from_py(value);
    if (params.ti)
        params.ti = std::make_shared<lt::torrent_info>(*params.ti);
    nb::gil_scoped_release release;
    return session->add_torrent(std::move(params));
}

lt::torrent_handle add_magnet_uri_py(Session &session, std::string uri,
                                     nb::dict values) {
    lt::add_torrent_params params;
    dict_to_add_torrent_params(values, params);
    if (params.ti)
        params.ti = std::make_shared<lt::torrent_info>(*params.ti);
    params.url = std::move(uri);
    nb::gil_scoped_release release;
    return session->add_torrent(std::move(params));
}

void async_add_torrent_py(Session &session, nb::handle value) {
    lt::add_torrent_params params = params_from_py(value);
    if (params.ti)
        params.ti = std::make_shared<lt::torrent_info>(*params.ti);
    nb::gil_scoped_release release;
    session->async_add_torrent(std::move(params));
}

nb::dict save_state_py(const Session &session, std::uint32_t flags) {
    lt::entry state;
    {
        nb::gil_scoped_release release;
        session->save_state(state, lt::save_state_flags_t(flags));
    }
    return nb::cast<nb::dict>(py_lt::entry_to_py(state));
}

void load_state_py(Session &session, nb::handle state, std::uint32_t flags) {
    lt::entry entry = py_lt::entry_from_py(state);
    std::vector<char> buffer;
    lt::bencode(std::back_inserter(buffer), entry);
    lt::bdecode_node node;
    lt::error_code error;
    lt::bdecode(buffer.data(), buffer.data() + buffer.size(), node, error);
    if (error)
        throw lt::system_error(error);
    nb::gil_scoped_release release;
    session->load_state(node, lt::save_state_flags_t(flags));
}

nb::list pop_alerts_py(Session &session) {
    std::vector<lt::alert *> alerts;
    {
        nb::gil_scoped_release release;
        session->pop_alerts(&alerts);
    }
    nb::list result;
    for (lt::alert *alert : alerts)
        result.append(nb::cast(alert, nb::rv_policy::reference));
    return result;
}

lt::alert *wait_for_alert_py(Session &session, int milliseconds) {
    lt::alert *result;
    {
        nb::gil_scoped_release release;
        result = session->wait_for_alert(lt::milliseconds(milliseconds));
    }
    return result;
}

struct PythonCallback {
    PythonCallback() = default;
    explicit PythonCallback(nb::object callback) : m_callback(callback.ptr()) {
        Py_INCREF(m_callback);
    }
    PythonCallback(const PythonCallback &other) : m_callback(other.m_callback) {
        Py_INCREF(m_callback);
    }
    PythonCallback &operator=(const PythonCallback &other) {
        if (this != &other) {
            Py_INCREF(other.m_callback);
            {
                nb::gil_scoped_acquire gil;
                Py_XDECREF(m_callback);
            }
            m_callback = other.m_callback;
        }
        return *this;
    }
    ~PythonCallback() {
        if (m_callback) {
            nb::gil_scoped_acquire gil;
            Py_DECREF(m_callback);
        }
    }
    void operator()() const {
        nb::gil_scoped_acquire gil;
        nb::object callback = nb::borrow<nb::object>(m_callback);
        callback();
    }
    PyObject *m_callback = nullptr;
};

void set_alert_notify_py(Session &session, nb::object callback) {
    PythonCallback holder(callback);
    session->set_alert_notify(holder);
}

void set_alert_fd_py(Session &session, std::intptr_t fd) {
    if (fd < 0) {
        session->set_alert_notify(nullptr);
        return;
    }
    session->set_alert_notify([fd] {
        std::uint8_t dummy = 0;
        while (::write(static_cast<int>(fd), &dummy, 1) < 0 && errno == EINTR) {
        }
    });
}

void add_extension_py(Session &session, nb::handle extension) {
    if (!nb::isinstance<nb::str>(extension) &&
        !nb::isinstance<nb::bytes>(extension) &&
        !nb::isinstance<nb::bytearray>(extension))
        return;
    std::string name = py_lt::as_string(extension);
    if (name == "ut_metadata")
        session->add_extension(lt::create_ut_metadata_plugin);
    else if (name == "ut_pex")
        session->add_extension(lt::create_ut_pex_plugin);
    else if (name == "smart_ban")
        session->add_extension(lt::create_smart_ban_plugin);
}

nb::dict get_peer_class_py(Session &session, int id) {
    lt::peer_class_info info;
    {
        nb::gil_scoped_release release;
        info = session->get_peer_class(lt::peer_class_t(id));
    }
    nb::dict result;
    result["ignore_unchoke_slots"] = info.ignore_unchoke_slots;
    result["connection_limit_factor"] = info.connection_limit_factor;
    result["label"] = info.label;
    result["upload_limit"] = info.upload_limit;
    result["download_limit"] = info.download_limit;
    result["upload_priority"] = info.upload_priority;
    result["download_priority"] = info.download_priority;
    return result;
}

void set_peer_class_py(Session &session, int id, nb::dict values) {
    lt::peer_class_info info;
    for (nb::handle item : values.items()) {
        auto pair = nb::borrow<nb::tuple>(item);
        std::string key = py_lt::as_string(pair[0]);
        nb::object value = nb::borrow<nb::object>(pair[1]);
        if (key == "ignore_unchoke_slots")
            info.ignore_unchoke_slots = nb::cast<bool>(value);
        else if (key == "connection_limit_factor")
            info.connection_limit_factor = py_lt::as_int(value);
        else if (key == "label")
            info.label = py_lt::as_string(value);
        else if (key == "upload_limit")
            info.upload_limit = py_lt::as_int(value);
        else if (key == "download_limit")
            info.download_limit = py_lt::as_int(value);
        else if (key == "upload_priority")
            info.upload_priority = py_lt::as_int(value);
        else if (key == "download_priority")
            info.download_priority = py_lt::as_int(value);
        else
            throw nb::key_error(("unknown name in peer_class_info: " + key).c_str());
    }
    nb::gil_scoped_release release;
    session->set_peer_class(lt::peer_class_t(id), info);
}

nb::list get_torrent_status_py(Session &session, nb::object predicate,
                               std::uint32_t flags) {
    std::vector<lt::torrent_status> statuses;
    {
        nb::gil_scoped_release release;
        statuses = session->get_torrent_status(
            [&](lt::torrent_status const &status) {
                nb::gil_scoped_acquire gil;
                return nb::cast<bool>(predicate(nb::cast(status)));
            },
            lt::status_flags_t(flags));
    }
    nb::list result;
    for (const auto &status : statuses)
        result.append(nb::cast(status));
    return result;
}

nb::list refresh_torrent_status_py(Session &session, nb::list statuses,
                                   std::uint32_t flags) {
    std::vector<lt::torrent_status> input;
    for (nb::handle item : statuses)
        input.push_back(nb::cast<lt::torrent_status>(item));
    session->refresh_torrent_status(&input, lt::status_flags_t(flags));
    nb::list result;
    for (const auto &status : input)
        result.append(nb::cast(status));
    return result;
}

nb::list cached_pieces_to_py(const std::vector<lt::cached_piece_info> &pieces) {
    nb::list result;
    auto now = lt::clock_type::now();
    for (const auto &piece : pieces) {
        nb::dict item;
        item["piece"] = static_cast<int>(piece.piece);
        item["last_use"] =
            lt::total_milliseconds(now - piece.last_use) / 1000.f;
        item["next_to_hash"] = piece.next_to_hash;
        item["kind"] = static_cast<int>(piece.kind);
        result.append(item);
    }
    return result;
}

lt::cache_status get_cache_info_py(Session &session, nb::object handle,
                                   int flags) {
    lt::cache_status status;
    lt::torrent_handle h = handle.is_none() ? lt::torrent_handle()
                                             : nb::cast<lt::torrent_handle>(handle);
    {
        nb::gil_scoped_release release;
        session->get_cache_info(&status, h, flags);
    }
    return status;
}

nb::list get_cache_info_hash_py(Session &session, const lt::sha1_hash &hash) {
    std::vector<lt::cached_piece_info> pieces;
    {
        nb::gil_scoped_release release;
        session->get_cache_info(hash, pieces);
    }
    return cached_pieces_to_py(pieces);
}

// Stats ---------------------------------------------------------------------

nb::list session_stats_metrics_py() {
    nb::list result;
    for (const auto &metric : lt::session_stats_metrics())
        result.append(nb::cast(metric));
    return result;
}

int find_metric_idx_py(const char *name) {
    return lt::find_metric_idx(name);
}

// Resume data ---------------------------------------------------------------

lt::add_torrent_params read_resume_data_py(nb::bytes data) {
    lt::error_code error;
    lt::add_torrent_params params = lt::read_resume_data(
        lt::span<const char>(data.c_str(), static_cast<std::ptrdiff_t>(data.size())),
        error);
    if (error)
        throw lt::system_error(error);
    return params;
}

nb::object write_resume_data_py(const lt::add_torrent_params &params) {
    return py_lt::entry_to_py(lt::write_resume_data(params));
}

nb::bytes write_resume_data_buf_py(const lt::add_torrent_params &params) {
    auto buffer = lt::write_resume_data_buf(params);
    return nb::bytes(buffer.data(), buffer.size());
}

// dht helpers ---------------------------------------------------------------

void dht_get_mutable_item_py(Session &session, std::string key, std::string salt) {
    if (key.size() != 32)
        throw nb::value_error("public key must be 32 bytes");
    std::array<char, 32> public_key{};
    std::copy(key.begin(), key.end(), public_key.begin());
    session->dht_get_item(public_key, salt);
}

void put_string(lt::entry &entry, std::array<char, 64> &signature,
                std::int64_t &sequence, const std::string &salt,
                std::string public_key, std::string private_key,
                std::string data) {
    entry = data;
    std::vector<char> buffer;
    lt::bencode(std::back_inserter(buffer), entry);
    ++sequence;
    lt::dht::signature sign = lt::dht::sign_mutable_item(
        buffer, salt, lt::dht::sequence_number(sequence),
        lt::dht::public_key(public_key.data()),
        lt::dht::secret_key(private_key.data()));
    signature = sign.bytes;
}

void dht_put_mutable_item_py(Session &session, std::string private_key,
                             std::string public_key, std::string data,
                             std::string salt) {
    if (private_key.size() != 64)
        throw nb::value_error("private key must be 64 bytes");
    if (public_key.size() != 32)
        throw nb::value_error("public key must be 32 bytes");
    std::array<char, 32> key{};
    std::copy(public_key.begin(), public_key.end(), key.begin());
    session->dht_put_item(
        key,
        [=](lt::entry &entry, std::array<char, 64> &signature,
            std::int64_t &sequence, std::string const &item_salt) {
            put_string(entry, signature, sequence, item_salt, public_key,
                       private_key, data);
        },
        salt);
}

} // namespace

void bind_session(nb::module_ &m) {
    nb::enum_<lt::storage_mode_t>(m, "storage_mode_t", nb::is_arithmetic())
        .value("storage_mode_allocate", lt::storage_mode_allocate)
        .value("storage_mode_sparse", lt::storage_mode_sparse);

    auto torrent_flags = nb::class_<TorrentFlags>(m, "torrent_flags")
        .def(nb::init<>());
#define TORRENT_FLAG(name) torrent_flags.attr(#name) = nb::int_(static_cast<std::uint64_t>(lt::torrent_flags::name))
    TORRENT_FLAG(seed_mode);
    TORRENT_FLAG(upload_mode);
    TORRENT_FLAG(share_mode);
    TORRENT_FLAG(apply_ip_filter);
    TORRENT_FLAG(paused);
    TORRENT_FLAG(auto_managed);
    TORRENT_FLAG(duplicate_is_error);
    TORRENT_FLAG(update_subscribe);
    TORRENT_FLAG(super_seeding);
    TORRENT_FLAG(sequential_download);
    TORRENT_FLAG(stop_when_ready);
    TORRENT_FLAG(override_trackers);
    TORRENT_FLAG(override_web_seeds);
    TORRENT_FLAG(disable_dht);
    TORRENT_FLAG(disable_lsd);
    TORRENT_FLAG(disable_pex);
    TORRENT_FLAG(no_verify_files);
    TORRENT_FLAG(default_flags);
#undef TORRENT_FLAG
    auto add_flags = nb::class_<AddTorrentFlags>(m, "add_torrent_params_flags_t")
        .def(nb::init<>());
#define ADD_FLAG(name) add_flags.attr(#name) = nb::int_(static_cast<std::uint64_t>(lt::add_torrent_params::flag_##name))
    ADD_FLAG(seed_mode);
    ADD_FLAG(upload_mode);
    ADD_FLAG(share_mode);
    ADD_FLAG(apply_ip_filter);
    ADD_FLAG(paused);
    ADD_FLAG(auto_managed);
    ADD_FLAG(duplicate_is_error);
    ADD_FLAG(update_subscribe);
    ADD_FLAG(super_seeding);
    ADD_FLAG(sequential_download);
    ADD_FLAG(stop_when_ready);
    ADD_FLAG(override_trackers);
    ADD_FLAG(override_web_seeds);
    ADD_FLAG(pinned);
    ADD_FLAG(override_resume_data);
    ADD_FLAG(merge_resume_trackers);
    ADD_FLAG(use_resume_save_path);
    ADD_FLAG(merge_resume_http_seeds);
    ADD_FLAG(default_flags);
#undef ADD_FLAG

    auto protocol_type = nb::class_<ProtocolType>(m, "protocol_type")
                             .def(nb::init<>());
    protocol_type.attr("udp") = static_cast<int>(lt::portmap_protocol::udp);
    protocol_type.attr("tcp") = static_cast<int>(lt::portmap_protocol::tcp);

    auto options = nb::class_<Options>(m, "options_t")
        .def(nb::init<>());
    options.attr("delete_files") = nb::int_(static_cast<std::uint64_t>(lt::session::delete_files));

    auto session_flags = nb::class_<SessionFlags>(m, "session_flags_t")
        .def(nb::init<>());
    session_flags.attr("add_default_plugins") =
        nb::int_(static_cast<std::uint64_t>(lt::session::add_default_plugins));
    session_flags.attr("paused") =
        nb::int_(static_cast<std::uint64_t>(lt::session::paused));
    session_flags.attr("start_default_features") =
        nb::int_(static_cast<std::uint64_t>(lt::session::start_default_features));

    auto save_flags = nb::class_<SaveStateFlags>(m, "save_state_flags_t")
        .def(nb::init<>());
    save_flags.attr("save_settings") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_settings));
    save_flags.attr("save_dht_settings") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_dht_settings));
    save_flags.attr("save_dht_state") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_dht_state));
    save_flags.attr("save_encryption_settings") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_encryption_settings));
    save_flags.attr("save_as_map") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_as_map));
    save_flags.attr("save_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_proxy));
    save_flags.attr("save_i2p_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_i2p_proxy));
    save_flags.attr("save_dht_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_dht_proxy));
    save_flags.attr("save_peer_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_peer_proxy));
    save_flags.attr("save_web_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_web_proxy));
    save_flags.attr("save_tracker_proxy") =
        nb::int_(static_cast<std::uint64_t>(lt::session::save_tracker_proxy));
    // add_torrent_params -----------------------------------------------------
    nb::class_<lt::add_torrent_params>(m, "add_torrent_params")
        .def(nb::init<>())
        .def_rw("version", &lt::add_torrent_params::version)
        .def_prop_rw("ti",
            [](const lt::add_torrent_params &params) { return params.ti; },
            [](lt::add_torrent_params &params, std::shared_ptr<lt::torrent_info> ti) {
                params.ti = std::move(ti);
            })
        .def_prop_rw("trackers",
            [](const lt::add_torrent_params &params) {
                return py_lt::string_vector_to_list(params.trackers);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.trackers = py_lt::string_vector_from_py(value);
            })
        .def_prop_rw("tracker_tiers",
            [](const lt::add_torrent_params &params) {
                return py_lt::int_vector_to_list(params.tracker_tiers);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.tracker_tiers = py_lt::int_vector_from_py(value);
            })
        .def_prop_rw("dht_nodes",
            [](const lt::add_torrent_params &params) {
                return nodes_to_py(params.dht_nodes);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.dht_nodes = nodes_from_py(value);
            })
        .def_rw("name", &lt::add_torrent_params::name)
        .def_rw("save_path", &lt::add_torrent_params::save_path)
        .def_rw("storage_mode", &lt::add_torrent_params::storage_mode)
        .def_prop_rw("file_priorities",
            [](const lt::add_torrent_params &params) {
                return priorities_to_py(params.file_priorities);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.file_priorities = priorities_from_py(value);
            })
        .def_rw("trackerid", &lt::add_torrent_params::trackerid)
        .def_prop_rw("flags",
            [](const lt::add_torrent_params &params) {
                return static_cast<std::uint64_t>(params.flags);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.flags = py_lt::flag_from_py<lt::torrent_flags_t>(value);
            })
        .def_rw("info_hash", &lt::add_torrent_params::info_hash)
        .def_rw("max_uploads", &lt::add_torrent_params::max_uploads)
        .def_rw("max_connections", &lt::add_torrent_params::max_connections)
        .def_rw("upload_limit", &lt::add_torrent_params::upload_limit)
        .def_rw("download_limit", &lt::add_torrent_params::download_limit)
        .def_rw("total_uploaded", &lt::add_torrent_params::total_uploaded)
        .def_rw("total_downloaded", &lt::add_torrent_params::total_downloaded)
        .def_rw("active_time", &lt::add_torrent_params::active_time)
        .def_rw("finished_time", &lt::add_torrent_params::finished_time)
        .def_rw("seeding_time", &lt::add_torrent_params::seeding_time)
        .def_rw("added_time", &lt::add_torrent_params::added_time)
        .def_rw("completed_time", &lt::add_torrent_params::completed_time)
        .def_rw("last_seen_complete", &lt::add_torrent_params::last_seen_complete)
        .def_rw("last_download", &lt::add_torrent_params::last_download)
        .def_rw("last_upload", &lt::add_torrent_params::last_upload)
        .def_rw("num_complete", &lt::add_torrent_params::num_complete)
        .def_rw("num_incomplete", &lt::add_torrent_params::num_incomplete)
        .def_rw("num_downloaded", &lt::add_torrent_params::num_downloaded)
        .def_prop_rw("http_seeds",
            [](const lt::add_torrent_params &params) {
                return py_lt::string_vector_to_list(params.http_seeds);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.http_seeds = py_lt::string_vector_from_py(value);
            })
        .def_prop_rw("url_seeds",
            [](const lt::add_torrent_params &params) {
                return py_lt::string_vector_to_list(params.url_seeds);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.url_seeds = py_lt::string_vector_from_py(value);
            })
        .def_prop_rw("peers",
            [](const lt::add_torrent_params &params) {
                return tcp_endpoints_to_py(params.peers);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.peers = py_lt::tcp_endpoints_from_py(value);
            })
        .def_prop_rw("banned_peers",
            [](const lt::add_torrent_params &params) {
                return tcp_endpoints_to_py(params.banned_peers);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.banned_peers = py_lt::tcp_endpoints_from_py(value);
            })
        .def_prop_rw("unfinished_pieces",
            [](const lt::add_torrent_params &params) {
                return pieces_to_py(params.unfinished_pieces);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.unfinished_pieces = pieces_from_py(value);
            })
        .def_prop_rw("have_pieces",
            [](const lt::add_torrent_params &params) {
                return bitfield_to_list(params.have_pieces);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.have_pieces =
                    bitfield_from_list<lt::typed_bitfield<lt::piece_index_t>,
                                       lt::piece_index_t>(value);
            })
        .def_prop_rw("verified_pieces",
            [](const lt::add_torrent_params &params) {
                return bitfield_to_list(params.verified_pieces);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.verified_pieces =
                    bitfield_from_list<lt::typed_bitfield<lt::piece_index_t>,
                                       lt::piece_index_t>(value);
            })
        .def_prop_rw("piece_priorities",
            [](const lt::add_torrent_params &params) {
                return priorities_to_py(params.piece_priorities);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.piece_priorities = priorities_from_py(value);
            })
        .def_prop_rw("merkle_tree",
            [](const lt::add_torrent_params &params) {
                return hashes_to_py(params.merkle_tree);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.merkle_tree = hashes_from_py(value);
            })
        .def_prop_rw("renamed_files",
            [](const lt::add_torrent_params &params) {
                return renamed_files_to_py(params.renamed_files);
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.renamed_files = renamed_files_from_py(value);
            })
        .def_rw("url", &lt::add_torrent_params::url)
        .def_rw("uuid", &lt::add_torrent_params::uuid)
        .def_prop_rw("resume_data",
            [](const lt::add_torrent_params &params) {
                nb::list result;
                for (char byte : params.resume_data)
                    result.append(static_cast<int>(static_cast<unsigned char>(byte)));
                return result;
            },
            [](lt::add_torrent_params &params, nb::handle value) {
                params.resume_data.clear();
                for (nb::handle byte : nb::borrow<nb::iterable>(value))
                    params.resume_data.push_back(
                        static_cast<char>(py_lt::as_int(byte)));
            });
    // stats metric -----------------------------------------------------------
    nb::class_<lt::dht_lookup>(m, "dht_lookup")
        .def(nb::init<>())
        .def_ro("type", &lt::dht_lookup::type)
        .def_ro("outstanding_requests", &lt::dht_lookup::outstanding_requests)
        .def_ro("timeouts", &lt::dht_lookup::timeouts)
        .def_ro("responses", &lt::dht_lookup::responses)
        .def_ro("response", &lt::dht_lookup::responses)
        .def_ro("branch_factor", &lt::dht_lookup::branch_factor)
        .def_ro("nodes_left", &lt::dht_lookup::nodes_left)
        .def_ro("last_sent", &lt::dht_lookup::last_sent)
        .def_ro("first_timeout", &lt::dht_lookup::first_timeout);

    nb::class_<lt::stats_metric>(m, "stats_metric")
        .def(nb::init<>())
        .def_ro("name", &lt::stats_metric::name)
        .def_ro("value_index", &lt::stats_metric::value_index)
        .def_ro("type", &lt::stats_metric::type);

    nb::enum_<lt::metric_type_t>(m, "metric_type_t", nb::is_arithmetic())
        .value("counter", lt::metric_type_t::counter)
        .value("gauge", lt::metric_type_t::gauge);

    m.def("session_stats_metrics", &session_stats_metrics_py);
    m.def("find_metric_idx", &find_metric_idx_py, "name"_a);
    // session ----------------------------------------------------------------
    auto session_cls = nb::class_<Session>(m, "session")
        .def(nb::init<>())
        .def("__init__",
             [](Session *self, nb::dict settings, std::uint32_t flags) {
                 init_session(self, settings, flags);
             },
             "settings"_a, "flags"_a = static_cast<std::uint32_t>(lt::session::add_default_plugins))
        .def("__init__",
             [](Session *self, const lt::fingerprint &print,
                std::uint32_t flags, std::uint32_t alert_mask) {
                 new (self) Session(
                     print, lt::session_flags_t(flags),
                     static_cast<lt::alert_category_t>(alert_mask));
             },
             "fingerprint"_a,
             "flags"_a = static_cast<std::uint32_t>(
                 lt::session::start_default_features |
                 lt::session::add_default_plugins),
             "alert_mask"_a = static_cast<std::uint32_t>(
                 lt::alert::error_notification))
        .def("add_torrent", &add_torrent_py, "params"_a)
        .def("add_torrent",
             [](Session &session, const lt::torrent_info &info,
                std::string save_path, nb::handle resume_data,
                lt::storage_mode_t storage_mode, bool paused) {
                 lt::entry resume = py_lt::entry_from_py(resume_data);
                 nb::gil_scoped_release release;
                 return session->add_torrent(info, save_path, resume, storage_mode, paused);
             },
             "ti"_a, "save_path"_a, "resume_data"_a = nb::none(),
             "storage_mode"_a = lt::storage_mode_sparse, "paused"_a = false)
        .def("async_add_torrent", &async_add_torrent_py, "params"_a)
        .def("remove_torrent",
             [](Session &session, const lt::torrent_handle &handle, nb::handle option) {
                 lt::remove_flags_t flags(py_lt::as_int(option));
                 nb::gil_scoped_release release;
                 session->remove_torrent(handle, flags);
             },
             "handle"_a, "option"_a = 0)
        .def("status",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->status();
             })
        .def("get_settings",
             [](const Session &session) {
                 lt::settings_pack pack;
                 {
                     nb::gil_scoped_release release;
                     pack = session->get_settings();
                 }
                 return settings_to_py(pack);
             })
        .def("apply_settings",
             [](Session &session, nb::dict settings) {
                 lt::settings_pack pack = settings_from_py(settings);
                 nb::gil_scoped_release release;
                 session->apply_settings(pack);
             })
        .def("load_state", &load_state_py, "entry"_a,
             "flags"_a = static_cast<std::uint32_t>(lt::save_state_flags_t::all()))
        .def("save_state", &save_state_py,
             "flags"_a = static_cast<std::uint32_t>(lt::save_state_flags_t::all()))
        .def("pop_alerts", &pop_alerts_py)
        .def("wait_for_alert", &wait_for_alert_py, "ms"_a,
             nb::rv_policy::reference)
        .def("set_alert_notify", &set_alert_notify_py, "callback"_a)
        .def("set_alert_fd", &set_alert_fd_py, "fd"_a)
        .def("add_extension", &add_extension_py, "extension"_a)
        .def("set_ip_filter",
             [](Session &session, const lt::ip_filter &filter) {
                 nb::gil_scoped_release release;
                 session->set_ip_filter(filter);
             })
        .def("get_ip_filter",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->get_ip_filter();
             })
        .def("find_torrent",
             [](Session &session, const lt::sha1_hash &hash) {
                 nb::gil_scoped_release release;
                 return session->find_torrent(hash);
             })
        .def("get_torrents",
             [](Session &session) {
                 std::vector<lt::torrent_handle> handles;
                 {
                     nb::gil_scoped_release release;
                     handles = session->get_torrents();
                 }
                 nb::list result;
                 for (const auto &handle : handles)
                     result.append(handle);
                 return result;
             })
        .def("get_torrent_status", &get_torrent_status_py, "pred"_a,
             "flags"_a = 0)
        .def("refresh_torrent_status", &refresh_torrent_status_py,
             "torrents"_a, "flags"_a = 0)
        .def("pause",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 session->pause();
             })
        .def("resume",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 session->resume();
             })
        .def("is_paused",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->is_paused();
             })
        .def("get_cache_info",
             [](Session &session, nb::object value, int flags) -> nb::object {
                 if (nb::isinstance<lt::sha1_hash>(value))
                     return nb::cast(get_cache_info_hash_py(
                         session, nb::cast<lt::sha1_hash>(value)));
                 lt::torrent_handle handle;
                 if (!value.is_none())
                     handle = nb::cast<lt::torrent_handle>(value);
                 lt::cache_status status;
                 {
                     nb::gil_scoped_release release;
                     session->get_cache_info(&status, handle, flags);
                 }
                 return nb::cast(status);
             },
             "handle"_a = nb::none(), "flags"_a = 0)
        .def("add_port_mapping",
             [](Session &session, lt::portmap_protocol protocol,
                int external_port, int local_port) {
                 std::vector<lt::port_mapping_t> mappings;
                 {
                     nb::gil_scoped_release release;
                     mappings = session->add_port_mapping(
                         protocol, external_port, local_port);
                 }
                 nb::list result;
                 for (auto mapping : mappings)
                     result.append(static_cast<int>(mapping));
                 return result;
             })
        .def("delete_port_mapping",
             [](Session &session, int mapping) {
                 nb::gil_scoped_release release;
                 session->delete_port_mapping(lt::port_mapping_t(mapping));
             })
        .def("reopen_network_sockets",
             [](Session &session, nb::handle flags) {
                 lt::reopen_network_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 session->reopen_network_sockets(parsed);
             },
             "flags"_a = 0)
        .def("set_peer_class_filter",
             [](Session &session, const lt::ip_filter &filter) {
                 session->set_peer_class_filter(filter);
             })
        .def("set_peer_class_type_filter",
             [](Session &session, const lt::peer_class_type_filter &filter) {
                 session->set_peer_class_type_filter(filter);
             })
        .def("create_peer_class",
             [](Session &session, std::string label) {
                 nb::gil_scoped_release release;
                 return static_cast<int>(session->create_peer_class(label.c_str()));
             })
        .def("delete_peer_class",
             [](Session &session, int id) {
                 nb::gil_scoped_release release;
                 session->delete_peer_class(lt::peer_class_t(id));
             })
        .def("get_peer_class", &get_peer_class_py, "id"_a)
        .def("set_peer_class", &set_peer_class_py, "id"_a, "info"_a)
        .def("post_torrent_updates",
             [](Session &session, std::uint32_t flags) {
                 nb::gil_scoped_release release;
                 session->post_torrent_updates(lt::status_flags_t(flags));
             },
             "flags"_a = 0xffffffff)
        .def("post_dht_stats",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 session->post_dht_stats();
             })
        .def("post_session_stats",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 session->post_session_stats();
             })
        .def("is_listening",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->is_listening();
             })
        .def("listen_port",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->listen_port();
             })
        .def("add_dht_node",
             [](Session &session, nb::handle node) {
                 auto [host, port] = nodes_from_py(nb::make_tuple(node))[0];
                 nb::gil_scoped_release release;
                 session->add_dht_node({host, port});
             })
        .def("add_dht_router",
             [](Session &session, std::string router, int port) {
                 nb::gil_scoped_release release;
                 session->add_dht_router({router, port});
             },
             "router"_a, "port"_a)
        .def("is_dht_running",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->is_dht_running();
             })
        .def("set_dht_settings",
             [](Session &session, const lt::dht::dht_settings &settings) {
                 nb::gil_scoped_release release;
                 session->set_dht_settings(settings);
             })
        .def("get_dht_settings",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->get_dht_settings();
             })
        .def("dht_get_immutable_item",
             [](Session &session, const lt::sha1_hash &target) {
                 nb::gil_scoped_release release;
                 session->dht_get_item(target);
             })
        .def("dht_get_mutable_item", &dht_get_mutable_item_py, "key"_a, "salt"_a)
        .def("dht_put_immutable_item",
             [](Session &session, nb::handle data) {
                 lt::entry entry = py_lt::entry_from_py(data);
                 nb::gil_scoped_release release;
                 return session->dht_put_item(std::move(entry));
             })
        .def("dht_put_mutable_item", &dht_put_mutable_item_py, "private_key"_a,
             "public_key"_a, "data"_a, "salt"_a)
        .def("dht_get_peers",
             [](Session &session, const lt::sha1_hash &hash) {
                 nb::gil_scoped_release release;
                 session->dht_get_peers(hash);
             })
        .def("dht_announce",
             [](Session &session, const lt::sha1_hash &hash, int port,
                nb::handle flags) {
                 lt::dht::announce_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 session->dht_announce(hash, port, parsed);
             },
             "info_hash"_a, "port"_a = 0, "flags"_a = 0)
        .def("dht_live_nodes",
             [](Session &session, const lt::sha1_hash &hash) {
                 nb::gil_scoped_release release;
                 session->dht_live_nodes(hash);
             })
        .def("dht_sample_infohashes",
             [](Session &session, nb::handle endpoint,
                const lt::sha1_hash &target) {
                 lt::udp::endpoint parsed =
                     py_lt::endpoint_from_py<lt::udp::endpoint>(endpoint);
                 nb::gil_scoped_release release;
                 session->dht_sample_infohashes(parsed, target);
             })
        .def("id",
             [](Session &session) {
                 nb::gil_scoped_release release;
                 return session->id();
             })
        .def("listen_on",
             [](Session &session, int min, int max, nb::object interface,
                int flags) {
                 lt::error_code error;
                 std::string interface_name =
                     interface.is_none() ? std::string() : py_lt::as_string(interface);
                 const char *interface_ptr =
                     interface.is_none() ? nullptr : interface_name.c_str();
                 nb::gil_scoped_release release;
                 session->listen_on({min, max}, error, interface_ptr, flags);
                 if (error)
                     throw lt::system_error(error);
             },
             "min"_a, "max"_a, "interface"_a = nb::none(), "flags"_a = 0)
        .def("outgoing_ports",
             [](Session &session, int min, int max) {
                 lt::settings_pack pack;
                 pack.set_int(lt::settings_pack::outgoing_port, min);
                 pack.set_int(lt::settings_pack::num_outgoing_ports, max - min);
                 nb::gil_scoped_release release;
                 session->apply_settings(pack);
             })
        .def("set_local_download_rate_limit",
             [](Session &session, int limit) { session->set_local_download_rate_limit(limit); })
        .def("local_download_rate_limit",
             [](Session &session) { return session->local_download_rate_limit(); })
        .def("set_local_upload_rate_limit",
             [](Session &session, int limit) { session->set_local_upload_rate_limit(limit); })
        .def("local_upload_rate_limit",
             [](Session &session) { return session->local_upload_rate_limit(); })
        .def("set_download_rate_limit",
             [](Session &session, int limit) { session->set_download_rate_limit(limit); })
        .def("download_rate_limit",
             [](Session &session) { return session->download_rate_limit(); })
        .def("set_upload_rate_limit",
             [](Session &session, int limit) { session->set_upload_rate_limit(limit); })
        .def("upload_rate_limit",
             [](Session &session) { return session->upload_rate_limit(); })
        .def("set_max_uploads",
             [](Session &session, int value) { session->set_max_uploads(value); })
        .def("set_max_connections",
             [](Session &session, int value) { session->set_max_connections(value); })
        .def("max_connections",
             [](Session &session) { return session->max_connections(); })
        .def("num_connections",
             [](Session &session) { return session->num_connections(); })
        .def("set_max_half_open_connections",
             [](Session &session, int value) { session->set_max_half_open_connections(value); })
        .def("set_severity_level",
             [](Session &session, int value) {
                 session->set_severity_level(
                     static_cast<lt::alert::severity_t>(value));
             })
        .def("set_alert_queue_size_limit",
             [](Session &session, int value) { session->set_alert_queue_size_limit(value); })
        .def("set_alert_mask",
             [](Session &session, std::uint32_t value) {
                 session->set_alert_mask(lt::alert_category_t(value));
             })
        .def("start_dht",
             [](Session &session) { session->start_dht(); })
        .def("start_dht",
             [](Session &session, nb::handle state) {
                 session->start_dht(py_lt::entry_from_py(state));
             })
        .def("stop_dht",
             [](Session &session) { session->stop_dht(); })
        .def("set_pe_settings",
             [](Session &session, const lt::pe_settings &settings) {
                 session->set_pe_settings(settings);
             })
        .def("get_pe_settings",
             [](Session &session) { return session->get_pe_settings(); })
        .def("dht_state",
             [](Session &session) { return py_lt::entry_to_py(session->dht_state()); })
        .def("set_dht_proxy",
             [](Session &session, const lt::proxy_settings &settings) {
                 session->set_dht_proxy(settings);
             })
        .def("dht_proxy",
             [](Session &session) { return session->dht_proxy(); })
        .def("set_peer_proxy",
             [](Session &session, const lt::proxy_settings &settings) {
                 session->set_peer_proxy(settings);
             })
        .def("peer_proxy",
             [](Session &session) { return session->peer_proxy(); })
        .def("set_tracker_proxy",
             [](Session &session, const lt::proxy_settings &settings) {
                 session->set_tracker_proxy(settings);
             })
        .def("tracker_proxy",
             [](Session &session) { return session->tracker_proxy(); })
        .def("set_web_seed_proxy",
             [](Session &session, const lt::proxy_settings &settings) {
                 session->set_web_seed_proxy(settings);
             })
        .def("web_seed_proxy",
             [](Session &session) { return session->web_seed_proxy(); })
        .def("set_proxy",
             [](Session &session, const lt::proxy_settings &settings) {
                 session->set_proxy(settings);
             })
        .def("proxy",
             [](Session &session) { return session->proxy(); })
        .def("start_upnp",
             [](Session &session) { session->start_upnp(); })
        .def("stop_upnp",
             [](Session &session) { session->stop_upnp(); })
        .def("start_lsd",
             [](Session &session) { session->start_lsd(); })
        .def("stop_lsd",
             [](Session &session) { session->stop_lsd(); })
        .def("start_natpmp",
             [](Session &session) { session->start_natpmp(); })
        .def("stop_natpmp",
             [](Session &session) { session->stop_natpmp(); })
        .def("get_cache_status",
             [](Session &session) {
                 lt::cache_status status;
                 {
                     nb::gil_scoped_release release;
                     session->get_cache_info(&status);
                 }
                 return status;
             })
        .def("set_peer_id",
             [](Session &session, const lt::sha1_hash &peer_id) {
                 session->set_peer_id(peer_id);
             });
    session_cls.attr("global_peer_class_id") =
        static_cast<int>(lt::session::global_peer_class_id);
    session_cls.attr("tcp_peer_class_id") =
        static_cast<int>(lt::session::tcp_peer_class_id);
    session_cls.attr("local_peer_class_id") =
        static_cast<int>(lt::session::local_peer_class_id);
    session_cls.attr("reopen_map_ports") =
        static_cast<std::uint64_t>(lt::session::reopen_map_ports);
    session_cls.attr("delete_files") =
        static_cast<std::uint64_t>(lt::session::delete_files);
    session_cls.attr("delete_partfile") =
        static_cast<std::uint64_t>(lt::session::delete_partfile);
    nb::enum_<lt::session::listen_on_flags_t>(m, "listen_on_flags_t", nb::is_arithmetic())
        .value("listen_reuse_address", lt::session::listen_reuse_address)
        .value("listen_no_system_port", lt::session::listen_no_system_port);

    nb::enum_<lt::portmap_protocol>(m, "portmap_protocol", nb::is_arithmetic())
        .value("none", lt::portmap_protocol::none)
        .value("udp", lt::portmap_protocol::udp)
        .value("tcp", lt::portmap_protocol::tcp);

    nb::enum_<lt::portmap_transport>(m, "portmap_transport", nb::is_arithmetic())
        .value("natpmp", lt::portmap_transport::natpmp)
        .value("upnp", lt::portmap_transport::upnp);

    session_cls.attr("tcp") = nb::cast(lt::portmap_protocol::tcp);
    session_cls.attr("udp") = nb::cast(lt::portmap_protocol::udp);

    nb::enum_<lt::peer_class_type_filter::socket_type_t>(
        m, "peer_class_type_filter_socket_type_t", nb::is_arithmetic())
        .value("tcp_socket", lt::peer_class_type_filter::tcp_socket)
        .value("utp_socket", lt::peer_class_type_filter::utp_socket)
        .value("ssl_tcp_socket", lt::peer_class_type_filter::ssl_tcp_socket)
        .value("ssl_utp_socket", lt::peer_class_type_filter::ssl_utp_socket)
        .value("i2p_socket", lt::peer_class_type_filter::i2p_socket);

    {
        auto filter = nb::class_<lt::peer_class_type_filter>(m, "peer_class_type_filter")
            .def(nb::init<>())
            .def("add",
                 [](lt::peer_class_type_filter &filter, nb::handle socket_type,
                    int peer_class) {
                     filter.add(
                         py_lt::enum_from_py<
                             lt::peer_class_type_filter::socket_type_t>(socket_type),
                         lt::peer_class_t(peer_class));
                 })
            .def("remove",
                 [](lt::peer_class_type_filter &filter, nb::handle socket_type,
                    int peer_class) {
                     filter.remove(
                         py_lt::enum_from_py<
                             lt::peer_class_type_filter::socket_type_t>(socket_type),
                         lt::peer_class_t(peer_class));
                 })
            .def("disallow",
                 [](lt::peer_class_type_filter &filter, nb::handle socket_type,
                    int peer_class) {
                     filter.disallow(
                         py_lt::enum_from_py<
                             lt::peer_class_type_filter::socket_type_t>(socket_type),
                         lt::peer_class_t(peer_class));
                 })
            .def("allow",
                 [](lt::peer_class_type_filter &filter, nb::handle socket_type,
                    int peer_class) {
                     filter.allow(
                         py_lt::enum_from_py<
                             lt::peer_class_type_filter::socket_type_t>(socket_type),
                         lt::peer_class_t(peer_class));
                 })
            .def("apply",
                 [](lt::peer_class_type_filter &filter, nb::handle socket_type,
                    std::uint32_t peer_class_mask) {
                     return filter.apply(
                         py_lt::enum_from_py<
                             lt::peer_class_type_filter::socket_type_t>(socket_type),
                         peer_class_mask);
                 });
        filter.attr("tcp_socket") =
            static_cast<int>(lt::peer_class_type_filter::tcp_socket);
        filter.attr("utp_socket") =
            static_cast<int>(lt::peer_class_type_filter::utp_socket);
        filter.attr("ssl_tcp_socket") =
            static_cast<int>(lt::peer_class_type_filter::ssl_tcp_socket);
        filter.attr("ssl_utp_socket") =
            static_cast<int>(lt::peer_class_type_filter::ssl_utp_socket);
        filter.attr("i2p_socket") =
            static_cast<int>(lt::peer_class_type_filter::i2p_socket);
    }
    // session_status ---------------------------------------------------------
    nb::class_<lt::session_status>(m, "session_status")
        .def(nb::init<>())
        .def_ro("has_incoming_connections", &lt::session_status::has_incoming_connections)
        .def_ro("upload_rate", &lt::session_status::upload_rate)
        .def_ro("download_rate", &lt::session_status::download_rate)
        .def_ro("total_download", &lt::session_status::total_download)
        .def_ro("total_upload", &lt::session_status::total_upload)
        .def_ro("payload_upload_rate", &lt::session_status::payload_upload_rate)
        .def_ro("payload_download_rate", &lt::session_status::payload_download_rate)
        .def_ro("total_payload_download", &lt::session_status::total_payload_download)
        .def_ro("total_payload_upload", &lt::session_status::total_payload_upload)
        .def_ro("ip_overhead_upload_rate", &lt::session_status::ip_overhead_upload_rate)
        .def_ro("ip_overhead_download_rate", &lt::session_status::ip_overhead_download_rate)
        .def_ro("total_ip_overhead_download", &lt::session_status::total_ip_overhead_download)
        .def_ro("total_ip_overhead_upload", &lt::session_status::total_ip_overhead_upload)
        .def_ro("dht_upload_rate", &lt::session_status::dht_upload_rate)
        .def_ro("dht_download_rate", &lt::session_status::dht_download_rate)
        .def_ro("total_dht_download", &lt::session_status::total_dht_download)
        .def_ro("total_dht_upload", &lt::session_status::total_dht_upload)
        .def_ro("tracker_upload_rate", &lt::session_status::tracker_upload_rate)
        .def_ro("tracker_download_rate", &lt::session_status::tracker_download_rate)
        .def_ro("total_tracker_download", &lt::session_status::total_tracker_download)
        .def_ro("total_tracker_upload", &lt::session_status::total_tracker_upload)
        .def_ro("total_redundant_bytes", &lt::session_status::total_redundant_bytes)
        .def_ro("total_failed_bytes", &lt::session_status::total_failed_bytes)
        .def_ro("num_peers", &lt::session_status::num_peers)
        .def_ro("num_unchoked", &lt::session_status::num_unchoked)
        .def_ro("allowed_upload_slots", &lt::session_status::allowed_upload_slots)
        .def_ro("up_bandwidth_queue", &lt::session_status::up_bandwidth_queue)
        .def_ro("down_bandwidth_queue", &lt::session_status::down_bandwidth_queue)
        .def_ro("up_bandwidth_bytes_queue", &lt::session_status::up_bandwidth_bytes_queue)
        .def_ro("down_bandwidth_bytes_queue", &lt::session_status::down_bandwidth_bytes_queue)
        .def_ro("optimistic_unchoke_counter", &lt::session_status::optimistic_unchoke_counter)
        .def_ro("unchoke_counter", &lt::session_status::unchoke_counter)
        .def_ro("dht_nodes", &lt::session_status::dht_nodes)
        .def_ro("dht_node_cache", &lt::session_status::dht_node_cache)
        .def_ro("dht_torrents", &lt::session_status::dht_torrents)
        .def_ro("dht_global_nodes", &lt::session_status::dht_global_nodes)
        .def_ro("dht_total_allocations", &lt::session_status::dht_total_allocations)
        .def_prop_ro("active_requests", [](const lt::session_status &status) {
            nb::list result;
            for (const auto &lookup : status.active_requests)
                result.append(nb::cast(lookup));
            return result;
        })
        .def_prop_ro("dht_routing_table", [](const lt::session_status &status) {
            nb::list result;
            for (const auto &bucket : status.dht_routing_table) {
                nb::dict item;
                item["num_nodes"] = bucket.num_nodes;
                item["num_replacements"] = bucket.num_replacements;
                result.append(item);
            }
            return result;
        })
        .def_prop_ro("utp_stats", [](const lt::session_status &status) {
            nb::dict result;
            result["num_idle"] = status.utp_stats.num_idle;
            result["num_syn_sent"] = status.utp_stats.num_syn_sent;
            result["num_connected"] = status.utp_stats.num_connected;
            result["num_fin_sent"] = status.utp_stats.num_fin_sent;
            result["num_close_wait"] = status.utp_stats.num_close_wait;
            return result;
        });

    nb::class_<lt::cache_status>(m, "cache_status")
        .def(nb::init<>())
        .def_prop_ro("pieces", [](const lt::cache_status &status) {
            return cached_pieces_to_py(status.pieces);
        })
        .def_ro("blocks_written", &lt::cache_status::blocks_written)
        .def_ro("writes", &lt::cache_status::writes)
        .def_ro("blocks_read", &lt::cache_status::blocks_read)
        .def_ro("blocks_read_hit", &lt::cache_status::blocks_read_hit)
        .def_ro("reads", &lt::cache_status::reads)
        .def_ro("queued_bytes", &lt::cache_status::queued_bytes)
        .def_ro("cache_size", &lt::cache_status::cache_size)
        .def_ro("write_cache_size", &lt::cache_status::write_cache_size)
        .def_ro("read_cache_size", &lt::cache_status::read_cache_size)
        .def_ro("pinned_blocks", &lt::cache_status::pinned_blocks)
        .def_ro("total_used_buffers", &lt::cache_status::total_used_buffers)
        .def_ro("average_read_time", &lt::cache_status::average_read_time)
        .def_ro("average_write_time", &lt::cache_status::average_write_time)
        .def_ro("average_hash_time", &lt::cache_status::average_hash_time)
        .def_ro("average_job_time", &lt::cache_status::average_job_time)
        .def_ro("cumulative_job_time", &lt::cache_status::cumulative_job_time)
        .def_ro("cumulative_read_time", &lt::cache_status::cumulative_read_time)
        .def_ro("cumulative_write_time", &lt::cache_status::cumulative_write_time)
        .def_ro("cumulative_hash_time", &lt::cache_status::cumulative_hash_time)
        .def_ro("total_read_back", &lt::cache_status::total_read_back)
        .def_ro("read_queue_size", &lt::cache_status::read_queue_size)
        .def_ro("blocked_jobs", &lt::cache_status::blocked_jobs)
        .def_ro("queued_jobs", &lt::cache_status::queued_jobs)
        .def_ro("peak_queued", &lt::cache_status::peak_queued)
        .def_ro("pending_jobs", &lt::cache_status::pending_jobs)
        .def_ro("num_jobs", &lt::cache_status::num_jobs)
        .def_ro("num_read_jobs", &lt::cache_status::num_read_jobs)
        .def_ro("num_write_jobs", &lt::cache_status::num_write_jobs)
        .def_ro("arc_mru_size", &lt::cache_status::arc_mru_size)
        .def_ro("arc_mru_ghost_size", &lt::cache_status::arc_mru_ghost_size)
        .def_ro("arc_mfu_size", &lt::cache_status::arc_mfu_size)
        .def_ro("arc_mfu_ghost_size", &lt::cache_status::arc_mfu_ghost_size);
    // settings enums and presets --------------------------------------------
    nb::enum_<lt::settings_pack::choking_algorithm_t>(m, "choking_algorithm_t", nb::is_arithmetic())
        .value("fixed_slots_choker", lt::settings_pack::fixed_slots_choker)
        .value("auto_expand_choker", lt::settings_pack::rate_based_choker)
        .value("rate_based_choker", lt::settings_pack::rate_based_choker)
        .value("bittyrant_choker", lt::settings_pack::bittyrant_choker);

    nb::enum_<lt::settings_pack::seed_choking_algorithm_t>(m, "seed_choking_algorithm_t", nb::is_arithmetic())
        .value("round_robin", lt::settings_pack::round_robin)
        .value("fastest_upload", lt::settings_pack::fastest_upload)
        .value("anti_leech", lt::settings_pack::anti_leech);

    nb::enum_<lt::settings_pack::suggest_mode_t>(m, "suggest_mode_t", nb::is_arithmetic())
        .value("no_piece_suggestions", lt::settings_pack::no_piece_suggestions)
        .value("suggest_read_cache", lt::settings_pack::suggest_read_cache);

    nb::enum_<lt::settings_pack::io_buffer_mode_t>(m, "io_buffer_mode_t", nb::is_arithmetic())
        .value("enable_os_cache", lt::settings_pack::enable_os_cache)
        .value("disable_os_cache_for_aligned_files",
               lt::settings_pack::disable_os_cache_for_aligned_files)
        .value("disable_os_cache", lt::settings_pack::disable_os_cache);

    nb::enum_<lt::settings_pack::bandwidth_mixed_algo_t>(m, "bandwidth_mixed_algo_t", nb::is_arithmetic())
        .value("prefer_tcp", lt::settings_pack::prefer_tcp)
        .value("peer_proportional", lt::settings_pack::peer_proportional);

    nb::enum_<lt::settings_pack::enc_policy>(m, "enc_policy", nb::is_arithmetic())
        .value("pe_forced", lt::settings_pack::pe_forced)
        .value("pe_enabled", lt::settings_pack::pe_enabled)
        .value("pe_disabled", lt::settings_pack::pe_disabled)
        .value("forced", lt::settings_pack::pe_forced)
        .value("enabled", lt::settings_pack::pe_enabled)
        .value("disabled", lt::settings_pack::pe_disabled);

    nb::enum_<lt::settings_pack::enc_level>(m, "enc_level", nb::is_arithmetic())
        .value("pe_rc4", lt::settings_pack::pe_rc4)
        .value("pe_plaintext", lt::settings_pack::pe_plaintext)
        .value("pe_both", lt::settings_pack::pe_both)
        .value("rc4", lt::settings_pack::pe_rc4)
        .value("plaintext", lt::settings_pack::pe_plaintext)
        .value("both", lt::settings_pack::pe_both);

    auto proxy_type = nb::enum_<lt::settings_pack::proxy_type_t>(
        m, "proxy_type_t", nb::is_arithmetic())
        .value("none", lt::settings_pack::none)
        .value("socks4", lt::settings_pack::socks4)
        .value("socks5", lt::settings_pack::socks5)
        .value("socks5_pw", lt::settings_pack::socks5_pw)
        .value("http", lt::settings_pack::http)
        .value("http_pw", lt::settings_pack::http_pw)
        .value("i2p_proxy", lt::settings_pack::i2p_proxy);

    m.attr("proxy_type") = proxy_type;

    m.def("high_performance_seed", [] {
        return settings_to_py(lt::high_performance_seed());
    });
    m.def("min_memory_usage", [] {
        return settings_to_py(lt::min_memory_usage());
    });
    m.def("default_settings", [] {
        return settings_to_py(lt::default_settings());
    });

    m.def("add_magnet_uri", &add_magnet_uri_py, "session"_a, "uri"_a,
          "params"_a);
    m.def("read_resume_data", &read_resume_data_py, "buffer"_a);
    m.def("write_resume_data", &write_resume_data_py, "params"_a);
    m.def("write_resume_data_buf", &write_resume_data_buf_py, "params"_a);
    // DH settings and proxy settings ----------------------------------------
    nb::class_<lt::dht::dht_settings>(m, "dht_settings")
        .def(nb::init<>())
        .def_rw("max_peers_reply", &lt::dht::dht_settings::max_peers_reply)
        .def_rw("search_branching", &lt::dht::dht_settings::search_branching)
        .def_rw("service_port", &lt::dht::dht_settings::service_port)
        .def_rw("max_fail_count", &lt::dht::dht_settings::max_fail_count)
        .def_rw("max_torrents", &lt::dht::dht_settings::max_torrents)
        .def_rw("max_dht_items", &lt::dht::dht_settings::max_dht_items)
        .def_rw("restrict_routing_ips", &lt::dht::dht_settings::restrict_routing_ips)
        .def_rw("restrict_search_ips", &lt::dht::dht_settings::restrict_search_ips)
        .def_rw("max_torrent_search_reply", &lt::dht::dht_settings::max_torrent_search_reply)
        .def_rw("extended_routing_table", &lt::dht::dht_settings::extended_routing_table)
        .def_rw("aggressive_lookups", &lt::dht::dht_settings::aggressive_lookups)
        .def_rw("privacy_lookups", &lt::dht::dht_settings::privacy_lookups)
        .def_rw("enforce_node_id", &lt::dht::dht_settings::enforce_node_id)
        .def_rw("ignore_dark_internet", &lt::dht::dht_settings::ignore_dark_internet)
        .def_rw("block_timeout", &lt::dht::dht_settings::block_timeout)
        .def_rw("block_ratelimit", &lt::dht::dht_settings::block_ratelimit)
        .def_rw("read_only", &lt::dht::dht_settings::read_only)
        .def_rw("item_lifetime", &lt::dht::dht_settings::item_lifetime);

    nb::class_<lt::proxy_settings>(m, "proxy_settings")
        .def(nb::init<>())
        .def_rw("hostname", &lt::proxy_settings::hostname)
        .def_rw("port", &lt::proxy_settings::port)
        .def_rw("password", &lt::proxy_settings::password)
        .def_rw("username", &lt::proxy_settings::username)
        .def_rw("type", &lt::proxy_settings::type)
        .def_rw("proxy_peer_connections", &lt::proxy_settings::proxy_peer_connections)
        .def_rw("proxy_hostnames", &lt::proxy_settings::proxy_hostnames);

    nb::class_<lt::pe_settings>(m, "pe_settings")
        .def(nb::init<>())
        .def_rw("out_enc_policy", &lt::pe_settings::out_enc_policy)
        .def_rw("in_enc_policy", &lt::pe_settings::in_enc_policy)
        .def_rw("allowed_enc_level", &lt::pe_settings::allowed_enc_level)
        .def_rw("prefer_rc4", &lt::pe_settings::prefer_rc4);

    m.attr("create_ut_metadata_plugin") = "ut_metadata";
    m.attr("create_ut_pex_plugin") = "ut_pex";
    m.attr("create_smart_ban_plugin") = "smart_ban";
}
