#include "bencode.hpp"
#include "python_helpers.hpp"

#include <libtorrent/bdecode.hpp>
#include <libtorrent/bencode.hpp>
#include "string_caster.hpp"

#include <charconv>
#include <iterator>
#include <map>
#include <limits>
#include <stdexcept>
#include <utility>

namespace nb = nanobind;

namespace {
class RecursionGuard {
public:
    RecursionGuard() {
        if (Py_EnterRecursiveCall(" while bencoding a Python object"))
            throw nb::python_error();
    }
    ~RecursionGuard() { Py_LeaveRecursiveCall(); }
};

std::string entry_string(nb::handle value) {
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
    throw nb::type_error("bencode dictionary keys must be str or bytes");
}

lt::entry python_to_entry(nb::handle value) {
    RecursionGuard guard;
    if (nb::isinstance<nb::dict>(value)) {
        lt::entry result(lt::entry::dictionary_t);
        // Conversion may call Python warning handlers. Snapshot mutable inputs.
        for (nb::handle item : nb::borrow<nb::dict>(value).items()) {
            auto pair = nb::borrow<nb::tuple>(item);
            result.dict().emplace(entry_string(pair[0]), python_to_entry(pair[1]));
        }
        return result;
    }
    if (nb::isinstance<nb::list>(value)) {
        lt::entry result(lt::entry::list_t);
        for (nb::handle item : nb::tuple(value))
            result.list().push_back(python_to_entry(item));
        return result;
    }
    if (nb::isinstance<nb::str>(value) || nb::isinstance<nb::bytes>(value)
        || nb::isinstance<nb::bytearray>(value))
        return lt::entry(entry_string(value));
    if (PyLong_Check(value.ptr())) {
        auto number = PyLong_AsLongLong(value.ptr());
        if (number == -1 && PyErr_Occurred())
            throw nb::python_error();
        // libtorrent 1.2's integer formatter truncates 19-digit negatives and
        // negates INT64_MIN. Supply the complete token for this range.
        if (number <= -1'000'000'000'000'000'000LL) {
            auto token = "i" + std::to_string(number) + "e";
            return lt::entry(lt::entry::preformatted_type(token.begin(), token.end()));
        }
        return lt::entry(number);
    }
    if (nb::isinstance<nb::tuple>(value)) {
        lt::entry::preformatted_type raw;
        for (nb::handle item : nb::borrow<nb::tuple>(value)) {
            long number = PyLong_AsLong(item.ptr());
            if (number == -1 && PyErr_Occurred())
                throw nb::python_error();
            if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max())
                throw std::overflow_error("preformatted integer exceeds int range");
            raw.push_back(static_cast<char>(number));
        }
        return lt::entry(std::move(raw));
    }
    if (PyErr_WarnEx(PyExc_DeprecationWarning, "unsupported bencode value becomes an empty string", 1))
        throw nb::python_error();
    return lt::entry();
}

nb::object node_to_python(const lt::bdecode_node &node) {
    switch (node.type()) {
    case lt::bdecode_node::int_t: {
        // int_value() parses the magnitude first, which overflows for INT64_MIN.
        const auto token = node.data_section();
        std::int64_t value{};
        auto parsed = std::from_chars(token.data() + 1, token.data() + token.size() - 1, value);
        return nb::int_(parsed.ec == std::errc{} ? value : node.int_value());
    }
    case lt::bdecode_node::string_t:
        return nb::bytes(node.string_ptr(), node.string_length());
    case lt::bdecode_node::list_t: {
        nb::list result;
        for (int i = 0; i < node.list_size(); ++i)
            result.append(node_to_python(node.list_at(i)));
        return result;
    }
    case lt::bdecode_node::dict_t: {
        // The upstream binding also returns keys sorted and keeps the last duplicate.
        std::map<lt::string_view, lt::bdecode_node> items;
        for (int i = 0; i < node.dict_size(); ++i) {
            auto [key, value] = node.dict_at(i);
            items.insert_or_assign(key, value);
        }
        nb::dict result;
        for (const auto &[key, value] : items)
            result[nb::bytes(key.data(), key.size())] = node_to_python(value);
        return result;
    }
    default:
        throw std::logic_error("unexpected bdecode node type");
    }
}

nb::object decode_bytes(nb::bytes data) {
    lt::span<const char> buffer{data.c_str(), static_cast<std::ptrdiff_t>(data.size())};
    return node_to_python(lt::bdecode(buffer));
}
}

nb::bytes encode_entry(nb::handle value) {
    std::string encoded;
    lt::bencode(std::back_inserter(encoded), python_to_entry(value));
    return nb::bytes(encoded.data(), encoded.size());
}

lt::entry py_lt::entry_from_py(nb::handle value) {
    return python_to_entry(value);
}

nb::object py_lt::entry_to_py(const lt::entry &value) {
    switch (value.type()) {
    case lt::entry::int_t:
        return nb::int_(value.integer());
    case lt::entry::string_t:
        return nb::bytes(value.string().data(), value.string().size());
    case lt::entry::list_t: {
        nb::list result;
        for (const auto &item : value.list())
            result.append(entry_to_py(item));
        return result;
    }
    case lt::entry::dictionary_t: {
        nb::dict result;
        for (const auto &[key, item] : value.dict())
            result[nb::bytes(key.data(), key.size())] = entry_to_py(item);
        return result;
    }
    case lt::entry::preformatted_t: {
        nb::list result;
        for (char byte : value.preformatted())
            result.append(static_cast<int>(static_cast<unsigned char>(byte)));
        return nb::tuple(result);
    }
    default:
        return nb::none();
    }
}

void bind_bencode(nb::module_ &module) {
    module.def("bencode", &encode_entry, nb::arg("value").none());
    module.def("bdecode", &decode_bytes);
    module.def("bdecode", [](nb::bytearray data) { return decode_bytes(nb::bytes(data)); });
}
