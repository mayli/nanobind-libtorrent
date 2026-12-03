#pragma once

// A drop-in replacement for nanobind's std::string caster that also accepts
// bytes and bytearray. libtorrent's Boost.Python binding accepts both for
// every std::string parameter, so mirroring that behavior keeps the two
// bindings interchangeable.

#include <nanobind/nanobind.h>

#include <string>

NAMESPACE_BEGIN(NB_NAMESPACE)
NAMESPACE_BEGIN(detail)

template <> struct type_caster<std::string> {
    NB_TYPE_CASTER(std::string, const_name("str"))

    bool from_python(handle src, uint32_t, cleanup_list *) noexcept {
        if (str_check(src.ptr())) {
            Py_ssize_t size = 0;
            const char *text = PyUnicode_AsUTF8AndSize(src.ptr(), &size);
            if (!text) {
                PyErr_Clear();
                return false;
            }
            value.assign(text, static_cast<std::size_t>(size));
            return true;
        }
        if (PyBytes_Check(src.ptr())) {
            char *data = nullptr;
            Py_ssize_t size = 0;
            if (PyBytes_AsStringAndSize(src.ptr(), &data, &size) < 0) {
                PyErr_Clear();
                return false;
            }
            value.assign(data, static_cast<std::size_t>(size));
            return true;
        }
        if (PyByteArray_Check(src.ptr())) {
            value.assign(PyByteArray_AsString(src.ptr()),
                         static_cast<std::size_t>(PyByteArray_Size(src.ptr())));
            return true;
        }
        return false;
    }

    static handle from_cpp(const std::string &value, rv_policy,
                           cleanup_list *) noexcept {
        return PyUnicode_FromStringAndSize(value.c_str(),
                                           static_cast<Py_ssize_t>(value.size()));
    }
};

NAMESPACE_END(detail)
NAMESPACE_END(NB_NAMESPACE)
