#pragma once

#include <nanobind/nanobind.h>
#include "string_caster.hpp"

#include <libtorrent/address.hpp>
#include <libtorrent/entry.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/time.hpp>
#include <libtorrent/units.hpp>

#include <chrono>
#include <cstdint>
#include <ctime>
#include <limits>
#include <set>
#include <string>
#include <vector>

namespace nb = nanobind;

namespace py_lt {

// Strings and bytes ---------------------------------------------------------

inline std::string as_string(nb::handle value) {
    if (nb::isinstance<nb::str>(value))
        return nb::cast<std::string>(value);
    if (nb::isinstance<nb::bytes>(value)) {
        auto data = nb::borrow<nb::bytes>(value);
        return {data.c_str(), data.size()};
    }
    if (nb::isinstance<nb::bytearray>(value)) {
        auto data = nb::borrow<nb::bytearray>(value);
        return {data.c_str(), data.size()};
    }
    throw nb::type_error("expected a str or bytes object");
}

inline nb::bytes as_bytes(nb::handle value) {
    if (nb::isinstance<nb::bytes>(value))
        return nb::borrow<nb::bytes>(value);
    if (nb::isinstance<nb::bytearray>(value))
        return nb::bytes(nb::borrow<nb::bytearray>(value));
    throw nb::type_error("expected a bytes object");
}

// Integers ------------------------------------------------------------------

inline long long as_int64(nb::handle value) {
    long long result = PyLong_AsLongLong(value.ptr());
    if (result == -1 && PyErr_Occurred()) {
        PyErr_Clear();
        nb::object converted = nb::steal(PyNumber_Long(value.ptr()));
        if (!converted)
            throw nb::python_error();
        result = PyLong_AsLongLong(converted.ptr());
        if (result == -1 && PyErr_Occurred())
            throw nb::python_error();
    }
    return result;
}

[[noreturn]] inline void raise_overflow(const char *message) {
    PyErr_SetString(PyExc_OverflowError, message);
    throw nb::python_error();
}

inline int as_int(nb::handle value) {
    long long result = as_int64(value);
    if (result < std::numeric_limits<int>::min() ||
        result > std::numeric_limits<int>::max())
        raise_overflow("integer does not fit in a C int");
    return static_cast<int>(result);
}

inline std::uint32_t as_uint32(nb::handle value) {
    long long result = as_int64(value);
    if (result < 0 || result > std::numeric_limits<std::uint32_t>::max())
        raise_overflow("integer does not fit in an unsigned 32-bit int");
    return static_cast<std::uint32_t>(result);
}

template <typename T>
inline T flag_from_py(nb::handle value) {
    using underlying = typename T::underlying_type;
    return T(static_cast<underlying>(as_int64(value)));
}

template <typename T>
inline auto flag_value(T value) -> typename T::underlying_type {
    return static_cast<typename T::underlying_type>(value);
}

template <typename T>
inline T enum_from_py(nb::handle value) {
    return static_cast<T>(as_int(value));
}

// Endpoints -----------------------------------------------------------------

inline nb::tuple endpoint_to_tuple(const lt::tcp::endpoint &endpoint) {
    return nb::make_tuple(endpoint.address().to_string(), endpoint.port());
}

inline nb::tuple endpoint_to_tuple(const lt::udp::endpoint &endpoint) {
    return nb::make_tuple(endpoint.address().to_string(), endpoint.port());
}

template <typename Endpoint>
inline Endpoint endpoint_from_py(nb::handle value) {
    nb::tuple item = nb::borrow<nb::tuple>(value);
    if (nb::len(item) != 2)
        throw nb::value_error("expected an (address, port) tuple");
    std::string address = as_string(item[0]);
    int port = as_int(item[1]);
    if (port < 0 || port > 65535)
        throw nb::value_error("port out of range");
    lt::error_code error;
    auto parsed = lt::make_address(address, error);
    if (error)
        throw nb::value_error(error.message().c_str());
    return Endpoint(parsed, static_cast<std::uint16_t>(port));
}

inline std::vector<lt::tcp::endpoint> tcp_endpoints_from_py(nb::handle value) {
    std::vector<lt::tcp::endpoint> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(endpoint_from_py<lt::tcp::endpoint>(item));
    return result;
}

inline std::vector<lt::udp::endpoint> udp_endpoints_from_py(nb::handle value) {
    std::vector<lt::udp::endpoint> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(endpoint_from_py<lt::udp::endpoint>(item));
    return result;
}

// Time ----------------------------------------------------------------------

inline nb::object time_point_to_py(lt::time_point point) {
    if (point <= lt::time_point())
        return nb::none();
    using system_clock = std::chrono::system_clock;
    auto system_time = system_clock::now() +
        std::chrono::duration_cast<system_clock::duration>(
            point - lt::clock_type::now());
    std::time_t seconds = system_clock::to_time_t(system_time);
    std::tm broken_down{};
#if defined(_WIN32)
    localtime_s(&broken_down, &seconds);
#else
    localtime_r(&seconds, &broken_down);
#endif
    nb::object datetime = nb::module_::import_("datetime").attr("datetime");
    return datetime(1900 + broken_down.tm_year, 1 + broken_down.tm_mon,
                    broken_down.tm_mday, broken_down.tm_hour,
                    broken_down.tm_min, broken_down.tm_sec);
}

inline nb::object time_point32_to_py(lt::time_point32 point) {
    return time_point_to_py(lt::time_point_cast<lt::seconds>(point));
}

inline nb::object duration_to_py(lt::time_duration duration) {
    auto microseconds = lt::total_microseconds(duration);
    nb::object timedelta = nb::module_::import_("datetime").attr("timedelta");
    return timedelta(0, 0, microseconds);
}

template <typename Rep>
inline nb::object seconds_to_py(std::chrono::duration<Rep> duration) {
    auto microseconds = std::chrono::duration_cast<std::chrono::microseconds>(duration);
    nb::object timedelta = nb::module_::import_("datetime").attr("timedelta");
    return timedelta(0, 0, microseconds.count());
}

// Containers ----------------------------------------------------------------

inline std::vector<std::string> string_vector_from_py(nb::handle value) {
    std::vector<std::string> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(as_string(item));
    return result;
}

inline nb::list string_vector_to_list(const std::vector<std::string> &items) {
    nb::list result;
    for (const auto &item : items)
        result.append(nb::cast(item));
    return result;
}

inline nb::list string_set_to_list(const std::set<std::string> &items) {
    nb::list result;
    for (const auto &item : items)
        result.append(nb::cast(item));
    return result;
}

inline nb::list int_vector_to_list(const std::vector<int> &items) {
    nb::list result;
    for (int item : items)
        result.append(item);
    return result;
}

inline std::vector<int> int_vector_from_py(nb::handle value) {
    std::vector<int> result;
    for (nb::handle item : nb::borrow<nb::iterable>(value))
        result.push_back(as_int(item));
    return result;
}

// Bencode entries -----------------------------------------------------------

lt::entry entry_from_py(nb::handle value);
nb::object entry_to_py(const lt::entry &value);

} // namespace py_lt
