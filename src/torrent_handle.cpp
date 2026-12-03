#include "python_helpers.hpp"

#include <nanobind/operators.h>

#include <nanobind/stl/shared_ptr.h>
#include "string_caster.hpp"
#include <nanobind/stl/vector.h>

#include <libtorrent/announce_entry.hpp>
#include <libtorrent/bitfield.hpp>
#include <libtorrent/disk_interface.hpp>
#include <libtorrent/entry.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/storage.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace nb = nanobind;
namespace lt = libtorrent;
using namespace nb::literals;

namespace {

struct FileOpenMode {};
struct FileProgressFlags {};
struct AddPieceFlags {};
struct PauseFlags {};
struct SaveResumeFlags {};
struct ReannounceFlags {};
struct DeadlineFlags {};

std::time_t time_point_to_time_t(lt::time_point point) {
    using system_clock = std::chrono::system_clock;
    auto system_time = system_clock::now() +
        std::chrono::duration_cast<system_clock::duration>(
            point - lt::clock_type::now());
    return system_clock::to_time_t(system_time);
}

std::time_t time_point32_to_time_t(lt::time_point32 point) {
    return time_point_to_time_t(
        lt::time_point_cast<lt::time_point::duration>(point));
}

nb::dict last_error_to_dict(const lt::error_code &error) {
    nb::dict result;
    result["value"] = error.value();
    result["category"] = error.category().name();
    return result;
}

void announce_entry_from_dict(nb::dict values, lt::announce_entry &entry) {
    if (values.contains("url"))
        entry.url = py_lt::as_string(values["url"]);
    if (values.contains("tier"))
        entry.tier = static_cast<std::uint8_t>(py_lt::as_int(values["tier"]));
    if (values.contains("fail_limit"))
        entry.fail_limit =
            static_cast<std::uint8_t>(py_lt::as_int(values["fail_limit"]));
}

nb::dict announce_entry_to_dict(const lt::announce_entry &entry) {
    nb::dict result;
    result["url"] = entry.url;
    result["trackerid"] = entry.trackerid;
    result["tier"] = entry.tier;
    result["fail_limit"] = entry.fail_limit;
    result["source"] = static_cast<int>(entry.source);
    result["verified"] = entry.verified;

    if (!entry.endpoints.empty()) {
        const auto &endpoint = entry.endpoints.front();
        result["message"] = endpoint.message;
        result["last_error"] = last_error_to_dict(endpoint.last_error);
        if (endpoint.next_announce > lt::time_point32(lt::seconds32(0)))
            result["next_announce"] = time_point32_to_time_t(endpoint.next_announce);
        else
            result["next_announce"] = nb::none();
        if (endpoint.min_announce > lt::time_point32(lt::seconds32(0)))
            result["min_announce"] = time_point32_to_time_t(endpoint.min_announce);
        else
            result["min_announce"] = nb::none();
        result["scrape_incomplete"] = endpoint.scrape_incomplete;
        result["scrape_complete"] = endpoint.scrape_complete;
        result["scrape_downloaded"] = endpoint.scrape_downloaded;
        result["fails"] = static_cast<int>(endpoint.fails);
        result["updating"] = endpoint.updating;
        result["start_sent"] = endpoint.start_sent;
        result["complete_sent"] = endpoint.complete_sent;
    } else {
        result["message"] = "";
        nb::dict last_error;
        last_error["value"] = 0;
        last_error["category"] = "";
        result["last_error"] = last_error;
        result["next_announce"] = nb::none();
        result["min_announce"] = nb::none();
        result["scrape_incomplete"] = 0;
        result["scrape_complete"] = 0;
        result["scrape_downloaded"] = 0;
        result["fails"] = 0;
        result["updating"] = false;
        result["start_sent"] = false;
        result["complete_sent"] = false;
    }

    nb::list endpoints;
    for (const auto &endpoint : entry.endpoints) {
        nb::dict item;
        item["message"] = endpoint.message;
        item["local_address"] = py_lt::endpoint_to_tuple(endpoint.local_endpoint);
        item["last_error"] = last_error_to_dict(endpoint.last_error);
        if (endpoint.next_announce > lt::time_point32(lt::seconds32(0)))
            item["next_announce"] = time_point32_to_time_t(endpoint.next_announce);
        else
            item["next_announce"] = nb::none();
        if (endpoint.min_announce > lt::time_point32(lt::seconds32(0)))
            item["min_announce"] = time_point32_to_time_t(endpoint.min_announce);
        else
            item["min_announce"] = nb::none();
        item["scrape_incomplete"] = endpoint.scrape_incomplete;
        item["scrape_complete"] = endpoint.scrape_complete;
        item["scrape_downloaded"] = endpoint.scrape_downloaded;
        item["fails"] = static_cast<int>(endpoint.fails);
        item["updating"] = endpoint.updating;
        item["start_sent"] = endpoint.start_sent;
        item["complete_sent"] = endpoint.complete_sent;
        endpoints.append(item);
    }
    result["endpoints"] = endpoints;
    result["send_stats"] = entry.send_stats;
    return result;
}

nb::list trackers_py(lt::torrent_handle &handle) {
    std::vector<lt::announce_entry> entries;
    {
        nb::gil_scoped_release release;
        entries = handle.trackers();
    }
    nb::list result;
    for (const auto &entry : entries)
        result.append(announce_entry_to_dict(entry));
    return result;
}

void replace_trackers_py(lt::torrent_handle &handle, nb::handle trackers) {
    std::vector<lt::announce_entry> entries;
    for (nb::handle item : nb::borrow<nb::iterable>(trackers)) {
        if (nb::isinstance<lt::announce_entry>(item)) {
            entries.push_back(nb::cast<lt::announce_entry>(item));
        } else {
            lt::announce_entry entry;
            announce_entry_from_dict(nb::borrow<nb::dict>(item), entry);
            entries.push_back(std::move(entry));
        }
    }
    nb::gil_scoped_release release;
    handle.replace_trackers(entries);
}

void add_tracker_py(lt::torrent_handle &handle, nb::dict values) {
    lt::announce_entry entry;
    announce_entry_from_dict(values, entry);
    handle.add_tracker(entry);
}

nb::list file_progress_py(lt::torrent_handle &handle, int flags) {
    std::vector<std::int64_t> progress;
    {
        nb::gil_scoped_release release;
        auto info = handle.torrent_file();
        if (info) {
            progress.reserve(info->num_files());
            handle.file_progress(progress, flags);
        }
    }
    nb::list result;
    for (auto value : progress)
        result.append(value);
    return result;
}

nb::list get_peer_info_py(lt::torrent_handle &handle) {
    std::vector<lt::peer_info> peers;
    {
        nb::gil_scoped_release release;
        handle.get_peer_info(peers);
    }
    nb::list result;
    for (const auto &peer : peers)
        result.append(nb::cast(peer));
    return result;
}

void prioritize_pieces_py(lt::torrent_handle &handle, nb::handle pieces) {
    bool mapping = false;
    int checked = 0;
    for (nb::handle item : nb::borrow<nb::iterable>(pieces)) {
        if (nb::isinstance<nb::tuple>(item) || nb::isinstance<nb::list>(item))
            mapping = true;
        ++checked;
        break;
    }
    (void)checked;

    if (mapping) {
        std::vector<std::pair<lt::piece_index_t, lt::download_priority_t>> values;
        for (nb::handle item : nb::borrow<nb::iterable>(pieces)) {
            nb::tuple pair = nb::borrow<nb::tuple>(item);
            values.emplace_back(lt::piece_index_t(py_lt::as_int(pair[0])),
                                lt::download_priority_t(py_lt::as_int(pair[1])));
        }
        handle.prioritize_pieces(values);
    } else {
        std::vector<lt::download_priority_t> values;
        for (nb::handle item : nb::borrow<nb::iterable>(pieces))
            values.push_back(lt::download_priority_t(py_lt::as_int(item)));
        handle.prioritize_pieces(values);
    }
}

void prioritize_files_py(lt::torrent_handle &handle, nb::handle files) {
    std::vector<lt::download_priority_t> values;
    for (nb::handle item : nb::borrow<nb::iterable>(files))
        values.push_back(lt::download_priority_t(py_lt::as_int(item)));
    handle.prioritize_files(values);
}

nb::list file_priorities_py(lt::torrent_handle &handle) {
    std::vector<lt::download_priority_t> values = handle.get_file_priorities();
    nb::list result;
    for (auto value : values)
        result.append(static_cast<int>(value));
    return result;
}

nb::list piece_priorities_py(lt::torrent_handle &handle) {
    std::vector<lt::download_priority_t> values = handle.get_piece_priorities();
    nb::list result;
    for (auto value : values)
        result.append(static_cast<int>(value));
    return result;
}

nb::list piece_availability_py(lt::torrent_handle &handle) {
    std::vector<int> values;
    {
        nb::gil_scoped_release release;
        handle.piece_availability(values);
    }
    nb::list result;
    for (auto value : values)
        result.append(value);
    return result;
}

nb::list get_download_queue_py(lt::torrent_handle &handle) {
    std::vector<lt::partial_piece_info> pieces;
    {
        nb::gil_scoped_release release;
        handle.get_download_queue(pieces);
    }
    nb::list result;
    for (const auto &piece : pieces) {
        nb::dict item;
        item["piece_index"] = static_cast<int>(piece.piece_index);
        item["blocks_in_piece"] = piece.blocks_in_piece;
        nb::list blocks;
        for (int i = 0; i < piece.blocks_in_piece; ++i) {
            const auto &block = piece.blocks[i];
            nb::dict block_info;
            block_info["state"] = static_cast<int>(block.state);
            block_info["num_peers"] = block.num_peers;
            block_info["bytes_progress"] = block.bytes_progress;
            block_info["block_size"] = block.block_size;
            block_info["peer"] =
                py_lt::endpoint_to_tuple(block.peer());
            blocks.append(block_info);
        }
        item["blocks"] = blocks;
        result.append(item);
    }
    return result;
}

nb::list file_status_py(lt::torrent_handle &handle) {
    std::vector<lt::open_file_state> states;
    {
        nb::gil_scoped_release release;
        states = handle.file_status();
    }
    nb::list result;
    for (const auto &state : states)
        result.append(nb::cast(state));
    return result;
}

nb::object torrent_file_py(const lt::torrent_handle &handle) {
    auto info = handle.torrent_file();
    if (!info)
        return nb::none();
    return nb::cast(std::const_pointer_cast<lt::torrent_info>(info));
}

void add_piece_str(lt::torrent_handle &handle, int index, nb::handle data,
                   int flags) {
    std::string payload = py_lt::as_string(data);
    nb::gil_scoped_release release;
    handle.add_piece(lt::piece_index_t(index), payload.data(),
                     lt::add_piece_flags_t(flags));
}

void add_piece_bytes(lt::torrent_handle &handle, int index, nb::bytes data,
                     int flags) {
    const char *payload = data.c_str();
    nb::gil_scoped_release release;
    handle.add_piece(lt::piece_index_t(index), payload,
                     lt::add_piece_flags_t(flags));
}

// torrent_status conversion -------------------------------------------------

nb::class_<lt::torrent_status> bind_torrent_status(nb::module_ &m) {
    auto status = nb::class_<lt::torrent_status>(m, "torrent_status")
        .def(nb::init<>())
        .def(nb::self == nb::self)
        .def_ro("handle", &lt::torrent_status::handle)
        .def_ro("info_hash", &lt::torrent_status::info_hash)
        .def_prop_ro("torrent_file", [](const lt::torrent_status &value) -> nb::object {
            auto info = value.torrent_file.lock();
            if (!info)
                return nb::none();
            return nb::cast(std::const_pointer_cast<lt::torrent_info>(info));
        })
        .def_ro("state", &lt::torrent_status::state)
        .def_ro("paused", &lt::torrent_status::paused)
        .def_ro("stop_when_ready", &lt::torrent_status::stop_when_ready)
        .def_ro("auto_managed", &lt::torrent_status::auto_managed)
        .def_ro("sequential_download", &lt::torrent_status::sequential_download)
        .def_ro("is_seeding", &lt::torrent_status::is_seeding)
        .def_ro("is_finished", &lt::torrent_status::is_finished)
        .def_ro("has_metadata", &lt::torrent_status::has_metadata)
        .def_ro("progress", &lt::torrent_status::progress)
        .def_ro("progress_ppm", &lt::torrent_status::progress_ppm)
        .def_prop_ro("next_announce", [](const lt::torrent_status &value) {
            return py_lt::duration_to_py(value.next_announce);
        })
        .def_prop_ro("announce_interval", [](const lt::torrent_status &value) {
            return py_lt::duration_to_py(value.announce_interval);
        })
        .def_ro("current_tracker", &lt::torrent_status::current_tracker)
        .def_ro("total_download", &lt::torrent_status::total_download)
        .def_ro("total_upload", &lt::torrent_status::total_upload)
        .def_ro("total_payload_download", &lt::torrent_status::total_payload_download)
        .def_ro("total_payload_upload", &lt::torrent_status::total_payload_upload)
        .def_ro("total_failed_bytes", &lt::torrent_status::total_failed_bytes)
        .def_ro("total_redundant_bytes", &lt::torrent_status::total_redundant_bytes)
        .def_ro("download_rate", &lt::torrent_status::download_rate)
        .def_ro("upload_rate", &lt::torrent_status::upload_rate)
        .def_ro("download_payload_rate", &lt::torrent_status::download_payload_rate)
        .def_ro("upload_payload_rate", &lt::torrent_status::upload_payload_rate)
        .def_ro("num_seeds", &lt::torrent_status::num_seeds)
        .def_ro("num_peers", &lt::torrent_status::num_peers)
        .def_ro("num_complete", &lt::torrent_status::num_complete)
        .def_ro("num_incomplete", &lt::torrent_status::num_incomplete)
        .def_ro("list_seeds", &lt::torrent_status::list_seeds)
        .def_ro("list_peers", &lt::torrent_status::list_peers)
        .def_ro("connect_candidates", &lt::torrent_status::connect_candidates)
        .def_prop_ro("pieces", [](const lt::torrent_status &value) {
            nb::list result;
            for (auto bit : value.pieces)
                result.append(nb::bool_(bit));
            return result;
        })
        .def_prop_ro("verified_pieces", [](const lt::torrent_status &value) {
            nb::list result;
            for (auto bit : value.verified_pieces)
                result.append(nb::bool_(bit));
            return result;
        })
        .def_ro("num_pieces", &lt::torrent_status::num_pieces)
        .def_ro("total_done", &lt::torrent_status::total_done)
        .def_ro("total", &lt::torrent_status::total)
        .def_ro("total_wanted_done", &lt::torrent_status::total_wanted_done)
        .def_ro("total_wanted", &lt::torrent_status::total_wanted)
        .def_ro("distributed_full_copies", &lt::torrent_status::distributed_full_copies)
        .def_ro("distributed_fraction", &lt::torrent_status::distributed_fraction)
        .def_ro("distributed_copies", &lt::torrent_status::distributed_copies)
        .def_ro("block_size", &lt::torrent_status::block_size)
        .def_ro("num_uploads", &lt::torrent_status::num_uploads)
        .def_ro("num_connections", &lt::torrent_status::num_connections)
        .def_ro("uploads_limit", &lt::torrent_status::uploads_limit)
        .def_ro("connections_limit", &lt::torrent_status::connections_limit)
        .def_ro("storage_mode", &lt::torrent_status::storage_mode)
        .def_ro("up_bandwidth_queue", &lt::torrent_status::up_bandwidth_queue)
        .def_ro("down_bandwidth_queue", &lt::torrent_status::down_bandwidth_queue)
        .def_ro("all_time_upload", &lt::torrent_status::all_time_upload)
        .def_ro("all_time_download", &lt::torrent_status::all_time_download)
        .def_ro("seed_rank", &lt::torrent_status::seed_rank)
        .def_ro("has_incoming", &lt::torrent_status::has_incoming)
        .def_ro("seed_mode", &lt::torrent_status::seed_mode)
        .def_ro("upload_mode", &lt::torrent_status::upload_mode)
        .def_ro("share_mode", &lt::torrent_status::share_mode)
        .def_ro("super_seeding", &lt::torrent_status::super_seeding)
        .def_ro("active_time", &lt::torrent_status::active_time)
        .def_ro("finished_time", &lt::torrent_status::finished_time)
        .def_ro("seeding_time", &lt::torrent_status::seeding_time)
        .def_ro("last_scrape", &lt::torrent_status::last_scrape)
        .def_ro("error", &lt::torrent_status::error)
        .def_ro("priority", &lt::torrent_status::priority)
        .def_ro("time_since_upload", &lt::torrent_status::time_since_upload)
        .def_ro("time_since_download", &lt::torrent_status::time_since_download)
        .def_ro("errc", &lt::torrent_status::errc)
        .def_prop_ro("error_file", [](const lt::torrent_status &value) {
            return static_cast<int>(value.error_file);
        })
        .def_ro("name", &lt::torrent_status::name)
        .def_ro("save_path", &lt::torrent_status::save_path)
        .def_ro("added_time", &lt::torrent_status::added_time)
        .def_ro("completed_time", &lt::torrent_status::completed_time)
        .def_ro("last_seen_complete", &lt::torrent_status::last_seen_complete)
        .def_prop_ro("queue_position", [](const lt::torrent_status &value) {
            return static_cast<int>(value.queue_position);
        })
        .def_ro("need_save_resume", &lt::torrent_status::need_save_resume)
        .def_ro("ip_filter_applies", &lt::torrent_status::ip_filter_applies)
        .def_ro("moving_storage", &lt::torrent_status::moving_storage)
        .def_ro("is_loaded", &lt::torrent_status::is_loaded)
        .def_ro("announcing_to_trackers", &lt::torrent_status::announcing_to_trackers)
        .def_ro("announcing_to_lsd", &lt::torrent_status::announcing_to_lsd)
        .def_ro("announcing_to_dht", &lt::torrent_status::announcing_to_dht)
        .def_prop_ro("last_upload", [](const lt::torrent_status &value) {
            return py_lt::time_point_to_py(value.last_upload);
        })
        .def_prop_ro("last_download", [](const lt::torrent_status &value) {
            return py_lt::time_point_to_py(value.last_download);
        })
        .def_prop_ro("active_duration", [](const lt::torrent_status &value) {
            return py_lt::seconds_to_py(value.active_duration);
        })
        .def_prop_ro("finished_duration", [](const lt::torrent_status &value) {
            return py_lt::seconds_to_py(value.finished_duration);
        })
        .def_prop_ro("seeding_duration", [](const lt::torrent_status &value) {
            return py_lt::seconds_to_py(value.seeding_duration);
        })
        .def_prop_ro("flags", [](const lt::torrent_status &value) {
            return static_cast<std::uint64_t>(value.flags);
        });

    auto states = nb::enum_<lt::torrent_status::state_t>(status, "states", nb::is_arithmetic());
    states.value("queued_for_checking", lt::torrent_status::queued_for_checking);
    states.value("checking_files", lt::torrent_status::checking_files);
    states.value("downloading_metadata", lt::torrent_status::downloading_metadata);
    states.value("downloading", lt::torrent_status::downloading);
    states.value("finished", lt::torrent_status::finished);
    states.value("seeding", lt::torrent_status::seeding);
    states.value("allocating", lt::torrent_status::allocating);
    states.value("checking_resume_data", lt::torrent_status::checking_resume_data);
    status.attr("checking_files") = states.attr("checking_files");
    status.attr("downloading_metadata") = states.attr("downloading_metadata");
    status.attr("downloading") = states.attr("downloading");
    status.attr("finished") = states.attr("finished");
    status.attr("seeding") = states.attr("seeding");
    status.attr("queued_for_checking") = states.attr("queued_for_checking");
    status.attr("allocating") = states.attr("allocating");
    status.attr("checking_resume_data") = states.attr("checking_resume_data");
    return status;
}

} // namespace

void bind_torrent_handle(nb::module_ &m) {
    nb::class_<lt::open_file_state>(m, "open_file_state")
        .def(nb::init<>())
        .def_prop_ro("file_index", [](const lt::open_file_state &state) {
            return static_cast<int>(state.file_index);
        })
        .def_prop_ro("last_use", [](const lt::open_file_state &state) {
            return py_lt::time_point_to_py(state.last_use);
        })
        .def_prop_ro("open_mode", [](const lt::open_file_state &state) {
            return static_cast<std::uint32_t>(state.open_mode);
        });

    auto file_open_mode = nb::class_<FileOpenMode>(m, "file_open_mode")
        .def(nb::init<>());
    file_open_mode.attr("read_only") = nb::int_(py_lt::flag_value(lt::file_open_mode::read_only));
    file_open_mode.attr("write_only") = nb::int_(py_lt::flag_value(lt::file_open_mode::write_only));
    file_open_mode.attr("read_write") = nb::int_(py_lt::flag_value(lt::file_open_mode::read_write));
    file_open_mode.attr("rw_mask") = nb::int_(py_lt::flag_value(lt::file_open_mode::rw_mask));
    file_open_mode.attr("sparse") = nb::int_(py_lt::flag_value(lt::file_open_mode::sparse));
    file_open_mode.attr("no_atime") = nb::int_(py_lt::flag_value(lt::file_open_mode::no_atime));
    file_open_mode.attr("random_access") = nb::int_(py_lt::flag_value(lt::file_open_mode::random_access));
    file_open_mode.attr("locked") = 0;

    nb::enum_<lt::torrent_handle::file_progress_flags_t>(m, "file_progress_flags", nb::is_arithmetic())
        .value("piece_granularity", lt::torrent_handle::piece_granularity);

    auto add_piece_flags = nb::class_<AddPieceFlags>(m, "add_piece_flags_t")
        .def(nb::init<>());
    add_piece_flags.attr("overwrite_existing") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::overwrite_existing));

    auto pause_flags = nb::class_<PauseFlags>(m, "pause_flags_t")
        .def(nb::init<>());
    pause_flags.attr("graceful_pause") = nb::int_(py_lt::flag_value(lt::torrent_handle::graceful_pause));

    auto save_flags = nb::class_<SaveResumeFlags>(m, "save_resume_flags_t")
        .def(nb::init<>());
    save_flags.attr("flush_disk_cache") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::flush_disk_cache));
    save_flags.attr("save_info_dict") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::save_info_dict));
    save_flags.attr("only_if_modified") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::only_if_modified));

    auto reannounce_flags = nb::class_<ReannounceFlags>(m, "reannounce_flags_t")
        .def(nb::init<>());
    reannounce_flags.attr("ignore_min_interval") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::ignore_min_interval));

    auto deadline_flags = nb::class_<DeadlineFlags>(m, "deadline_flags_t")
        .def(nb::init<>());
    deadline_flags.attr("alert_when_available") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::alert_when_available));

    auto status_flags = nb::class_<FileProgressFlags>(m, "status_flags_t")
        .def(nb::init<>());
    status_flags.attr("query_distributed_copies") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_distributed_copies));
    status_flags.attr("query_accurate_download_counters") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_accurate_download_counters));
    status_flags.attr("query_last_seen_complete") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_last_seen_complete));
    status_flags.attr("query_pieces") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_pieces));
    status_flags.attr("query_verified_pieces") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_verified_pieces));

    auto status = bind_torrent_status(m);

    nb::enum_<lt::move_flags_t>(m, "move_flags_t", nb::is_arithmetic())
        .value("always_replace_files", lt::move_flags_t::always_replace_files)
        .value("fail_if_exist", lt::move_flags_t::fail_if_exist)
        .value("dont_replace", lt::move_flags_t::dont_replace)
        .value("reset_save_path", lt::move_flags_t::reset_save_path)
        .value("reset_save_path_unchecked", lt::move_flags_t::reset_save_path_unchecked);

    nb::enum_<lt::deprecated_move_flags_t>(m, "deprecated_move_flags_t", nb::is_arithmetic())
        .value("always_replace_files", lt::deprecated_move_flags_t::always_replace_files)
        .value("fail_if_exist", lt::deprecated_move_flags_t::fail_if_exist)
        .value("dont_replace", lt::deprecated_move_flags_t::dont_replace);

    auto handle = nb::class_<lt::torrent_handle>(m, "torrent_handle")
        .def(nb::init<>())
        .def(nb::self == nb::self)
        .def(nb::self != nb::self)
        .def(nb::self < nb::self)
        .def("__hash__", [](const lt::torrent_handle &value) {
            return static_cast<std::size_t>(lt::hash_value(value));
        })
        .def("get_peer_info", &get_peer_info_py)
        .def("status",
             [](lt::torrent_handle &handle, std::uint32_t flags) {
                 nb::gil_scoped_release release;
                 return handle.status(lt::status_flags_t(flags));
             },
             "flags"_a = 0xffffffff)
        .def("get_download_queue", &get_download_queue_py)
        .def("file_progress", &file_progress_py, "flags"_a = 0)
        .def("trackers", &trackers_py)
        .def("replace_trackers", &replace_trackers_py, "trackers"_a)
        .def("add_tracker", &add_tracker_py, "tracker"_a)
        .def("add_url_seed",
             [](lt::torrent_handle &handle, std::string url) {
                 nb::gil_scoped_release release;
                 handle.add_url_seed(url);
             })
        .def("remove_url_seed",
             [](lt::torrent_handle &handle, std::string url) {
                 nb::gil_scoped_release release;
                 handle.remove_url_seed(url);
             })
        .def("url_seeds",
             [](lt::torrent_handle &handle) {
                 std::set<std::string> seeds;
                 {
                     nb::gil_scoped_release release;
                     seeds = handle.url_seeds();
                 }
                 return py_lt::string_set_to_list(seeds);
             })
        .def("add_http_seed",
             [](lt::torrent_handle &handle, std::string url) {
                 nb::gil_scoped_release release;
                 handle.add_http_seed(url);
             })
        .def("remove_http_seed",
             [](lt::torrent_handle &handle, std::string url) {
                 nb::gil_scoped_release release;
                 handle.remove_http_seed(url);
             })
        .def("http_seeds",
             [](lt::torrent_handle &handle) {
                 std::set<std::string> seeds;
                 {
                     nb::gil_scoped_release release;
                     seeds = handle.http_seeds();
                 }
                 return py_lt::string_set_to_list(seeds);
             })
        .def("torrent_file", &torrent_file_py)
        .def("set_metadata",
             [](lt::torrent_handle &handle, std::string metadata) {
                 nb::gil_scoped_release release;
                 handle.set_metadata(metadata);
             })
        .def("is_valid", &lt::torrent_handle::is_valid)
        .def("pause",
             [](lt::torrent_handle &handle, nb::handle flags) {
                 lt::pause_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 handle.pause(parsed);
             },
             "flags"_a = 0)
        .def("resume",
             [](lt::torrent_handle &handle) {
                 nb::gil_scoped_release release;
                 handle.resume();
             })
        .def("clear_error", &lt::torrent_handle::clear_error)
        .def("queue_position", [](const lt::torrent_handle &handle) {
            return static_cast<int>(handle.queue_position());
        })
        .def("queue_position_up", &lt::torrent_handle::queue_position_up)
        .def("queue_position_down", &lt::torrent_handle::queue_position_down)
        .def("queue_position_top", &lt::torrent_handle::queue_position_top)
        .def("queue_position_bottom", &lt::torrent_handle::queue_position_bottom)
        .def("add_piece", &add_piece_str)
        .def("add_piece", &add_piece_bytes)
        .def("read_piece",
             [](lt::torrent_handle &handle, int index) {
                 nb::gil_scoped_release release;
                 handle.read_piece(lt::piece_index_t(index));
             },
             "index"_a)
        .def("have_piece",
             [](lt::torrent_handle &handle, int index) {
                 nb::gil_scoped_release release;
                 return handle.have_piece(lt::piece_index_t(index));
             })
        .def("set_piece_deadline",
             [](lt::torrent_handle &handle, int index, int deadline,
                nb::handle flags) {
                 lt::deadline_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 handle.set_piece_deadline(lt::piece_index_t(index), deadline,
                                           parsed);
             },
             "index"_a, "deadline"_a, "flags"_a = 0)
        .def("reset_piece_deadline",
             [](lt::torrent_handle &handle, int index) {
                 nb::gil_scoped_release release;
                 handle.reset_piece_deadline(lt::piece_index_t(index));
             },
             "index"_a)
        .def("clear_piece_deadlines",
             [](lt::torrent_handle &handle) {
                 nb::gil_scoped_release release;
                 handle.clear_piece_deadlines();
             })
        .def("piece_availability", &piece_availability_py)
        .def("piece_priority",
             [](lt::torrent_handle &handle, int index) {
                 return static_cast<int>(handle.piece_priority(lt::piece_index_t(index)));
             })
        .def("piece_priority",
             [](lt::torrent_handle &handle, int index, int priority) {
                 handle.piece_priority(lt::piece_index_t(index),
                                       lt::download_priority_t(priority));
             })
        .def("prioritize_pieces", &prioritize_pieces_py)
        .def("get_piece_priorities", &piece_priorities_py)
        .def("prioritize_files", &prioritize_files_py)
        .def("get_file_priorities", &file_priorities_py)
        .def("file_priority",
             [](lt::torrent_handle &handle, int index) {
                 return static_cast<int>(handle.file_priority(lt::file_index_t(index)));
             })
        .def("file_priority",
             [](lt::torrent_handle &handle, int index, int priority) {
                 handle.file_priority(lt::file_index_t(index),
                                      lt::download_priority_t(priority));
             })
        .def("file_status", &file_status_py)
        .def("save_resume_data",
             [](lt::torrent_handle &handle, nb::handle flags) {
                 lt::resume_data_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 handle.save_resume_data(parsed);
             },
             "flags"_a = 0)
        .def("need_save_resume_data", &lt::torrent_handle::need_save_resume_data)
        .def("force_reannounce",
             [](lt::torrent_handle &handle, int seconds, int tracker_index,
                nb::handle flags) {
                 lt::reannounce_flags_t parsed(py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 handle.force_reannounce(seconds, tracker_index, parsed);
             },
             "seconds"_a = 0, "tracker_idx"_a = -1, "flags"_a = 0)
        .def("force_dht_announce",
             [](lt::torrent_handle &handle) {
                 nb::gil_scoped_release release;
                 handle.force_dht_announce();
             })
        .def("scrape_tracker",
             [](lt::torrent_handle &handle, int index) {
                 nb::gil_scoped_release release;
                 return handle.scrape_tracker(index);
             },
             "index"_a = -1)
        .def("flush_cache", &lt::torrent_handle::flush_cache)
        .def("set_upload_limit",
             [](lt::torrent_handle &handle, int limit) {
                 handle.set_upload_limit(limit);
             })
        .def("upload_limit", &lt::torrent_handle::upload_limit)
        .def("set_download_limit",
             [](lt::torrent_handle &handle, int limit) {
                 handle.set_download_limit(limit);
             })
        .def("download_limit", &lt::torrent_handle::download_limit)
        .def("connect_peer",
             [](lt::torrent_handle &handle, nb::handle endpoint, int source,
                int flags) {
                 lt::tcp::endpoint parsed =
                     py_lt::endpoint_from_py<lt::tcp::endpoint>(endpoint);
                 nb::gil_scoped_release release;
                 handle.connect_peer(parsed, lt::peer_source_flags_t(source),
                                     lt::pex_flags_t(flags));
             },
             "endpoint"_a, "source"_a = 0, "flags"_a = 0xd)
        .def("set_max_uploads",
             [](lt::torrent_handle &handle, int value) {
                 handle.set_max_uploads(value);
             })
        .def("max_uploads", &lt::torrent_handle::max_uploads)
        .def("set_max_connections",
             [](lt::torrent_handle &handle, int value) {
                 handle.set_max_connections(value);
             })
        .def("max_connections", &lt::torrent_handle::max_connections)
        .def("move_storage",
             [](lt::torrent_handle &handle, nb::handle path,
                nb::handle flags) {
                 std::string target = py_lt::as_string(path);
                 auto parsed = static_cast<lt::move_flags_t>(
                     py_lt::as_int(flags));
                 nb::gil_scoped_release release;
                 handle.move_storage(target, parsed);
             },
             "path"_a, "flags"_a = static_cast<int>(lt::move_flags_t::always_replace_files))
        .def("info_hash", &lt::torrent_handle::info_hash)
        .def("force_recheck",
             [](lt::torrent_handle &handle) {
                 nb::gil_scoped_release release;
                 handle.force_recheck();
             })
        .def("rename_file",
             [](lt::torrent_handle &handle, int index, std::string name) {
                 nb::gil_scoped_release release;
                 handle.rename_file(lt::file_index_t(index), name);
             })
        .def("set_ssl_certificate",
             [](lt::torrent_handle &handle, std::string cert,
                std::string private_key, std::string dh_params,
                std::string passphrase) {
                 handle.set_ssl_certificate(cert, private_key, dh_params, passphrase);
             },
             "cert"_a, "private_key"_a, "dh_params"_a, "passphrase"_a = "")
        .def("flags", [](const lt::torrent_handle &handle) {
            return static_cast<std::uint64_t>(handle.flags());
        })
        .def("set_flags",
             [](lt::torrent_handle &handle, nb::handle flags) {
                 handle.set_flags(py_lt::flag_from_py<lt::torrent_flags_t>(flags));
             })
        .def("set_flags",
             [](lt::torrent_handle &handle, nb::handle flags, nb::handle mask) {
                 handle.set_flags(py_lt::flag_from_py<lt::torrent_flags_t>(flags),
                                  py_lt::flag_from_py<lt::torrent_flags_t>(mask));
             })
        .def("unset_flags",
             [](lt::torrent_handle &handle, nb::handle flags) {
                 handle.unset_flags(py_lt::flag_from_py<lt::torrent_flags_t>(flags));
             })
        .def("piece_priorities", &piece_priorities_py)
        .def("file_priorities", &file_priorities_py)
        .def("stop_when_ready",
             [](lt::torrent_handle &handle, bool value) {
                 handle.stop_when_ready(value);
             })
        .def("super_seeding",
             [](lt::torrent_handle &handle, bool value) {
                 handle.super_seeding(value);
             })
        .def("super_seeding",
             [](lt::torrent_handle &handle) {
                 return handle.super_seeding();
             })
        .def("auto_managed",
             [](lt::torrent_handle &handle, bool value) {
                 handle.auto_managed(value);
             })
        .def("set_priority",
             [](lt::torrent_handle &handle, int priority) {
                 handle.set_priority(priority);
             })
        .def("get_torrent_info", &torrent_file_py)
        .def("write_resume_data",
             [](lt::torrent_handle &handle) {
                 lt::entry data;
                 {
                     nb::gil_scoped_release release;
                     data = handle.write_resume_data();
                 }
                 return py_lt::entry_to_py(data);
             })
        .def("is_seed", &lt::torrent_handle::is_seed)
        .def("is_finished", &lt::torrent_handle::is_finished)
        .def("has_metadata", &lt::torrent_handle::has_metadata)
        .def("use_interface",
             [](lt::torrent_handle &handle, std::string name) {
                 handle.use_interface(name.c_str());
             })
        .def("name", &lt::torrent_handle::name)
        .def("is_paused", &lt::torrent_handle::is_paused)
        .def("is_auto_managed", &lt::torrent_handle::is_auto_managed)
        .def("set_upload_mode",
             [](lt::torrent_handle &handle, bool value) {
                 handle.set_upload_mode(value);
             })
        .def("set_share_mode",
             [](lt::torrent_handle &handle, bool value) {
                 handle.set_share_mode(value);
             })
        .def("apply_ip_filter",
             [](lt::torrent_handle &handle, bool value) {
                 handle.apply_ip_filter(value);
             })
        .def("set_sequential_download",
             [](lt::torrent_handle &handle, bool value) {
                 handle.set_sequential_download(value);
             })
        .def("set_peer_upload_limit",
             [](lt::torrent_handle &handle, nb::handle endpoint, int limit) {
                 handle.set_peer_upload_limit(
                     py_lt::endpoint_from_py<lt::tcp::endpoint>(endpoint), limit);
             })
        .def("set_peer_download_limit",
             [](lt::torrent_handle &handle, nb::handle endpoint, int limit) {
                 handle.set_peer_download_limit(
                     py_lt::endpoint_from_py<lt::tcp::endpoint>(endpoint), limit);
             })
        .def("set_ratio",
             [](lt::torrent_handle &handle, float ratio) {
                 handle.set_ratio(ratio);
             })
        .def("save_path", &lt::torrent_handle::save_path)
        .def("set_tracker_login",
             [](lt::torrent_handle &handle, std::string username,
                std::string password) {
                 handle.set_tracker_login(username, password);
             });

    handle.attr("ignore_min_interval") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::ignore_min_interval));
    handle.attr("overwrite_existing") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::overwrite_existing));
    handle.attr("piece_granularity") =
        nb::int_(static_cast<int>(lt::torrent_handle::piece_granularity));
    handle.attr("graceful_pause") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::graceful_pause));
    handle.attr("flush_disk_cache") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::flush_disk_cache));
    handle.attr("save_info_dict") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::save_info_dict));
    handle.attr("only_if_modified") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::only_if_modified));
    handle.attr("alert_when_available") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::alert_when_available));
    handle.attr("query_distributed_copies") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_distributed_copies));
    handle.attr("query_accurate_download_counters") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_accurate_download_counters));
    handle.attr("query_last_seen_complete") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_last_seen_complete));
    handle.attr("query_pieces") = nb::int_(py_lt::flag_value(lt::torrent_handle::query_pieces));
    handle.attr("query_verified_pieces") =
        nb::int_(py_lt::flag_value(lt::torrent_handle::query_verified_pieces));
}
