#pragma once

#include <nanobind/nanobind.h>

nanobind::bytes encode_entry(nanobind::handle value);
void bind_bencode(nanobind::module_ &module);
