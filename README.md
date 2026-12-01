# nanobind-libtorrent

A small native extension for inspecting BitTorrent v1 metadata. It imports as
`libtorrent` and follows the Python API of libtorrent 1.2.20.
Use a fresh virtual environment because the upstream binding uses the same
module name.

## Build and test

Use Python 3.10 or newer with development headers, a C++17 compiler, Boost
headers (tested with 1.83), and OpenSSL development files. The Python build
backend installs nanobind 3.1.0 and supplies CMake 3.28+ if needed. CMake
downloads the pinned libtorrent 1.2.20 source archive, verifies its SHA-256,
and links libtorrent statically.

```sh
python -m venv .venv
. .venv/bin/activate
python -m pip install .
python -m unittest discover -s tests
```

For a local libtorrent checkout, pass its absolute path to FetchContent. This
also works when building from an sdist without access to the archive server.

```sh
python -m pip install . -Ccmake.define.FETCHCONTENT_SOURCE_DIR_LIBTORRENT="$PWD/ext/libtorrent"
```

## Wheels

The Linux workflow builds the sdist first, then uses cibuildwheel to build,
repair and test the installed manylinux x86-64 wheel. Pull requests exercise
CPython 3.12. Version tags select CPython 3.10 through 3.15.

## Supported workflow

```python
import libtorrent as lt

info = lt.torrent_info("example.torrent")
files = info.files()
for i in range(files.num_files()):
    print(files.file_path(i), files.file_size(i))

print(info.name(), info.total_size(), info.num_pieces(), info.piece_length())
print(str(info.info_hash()))          # 40 lowercase hexadecimal characters
print(info.info_hash().to_bytes())    # 20 raw bytes

params = lt.parse_magnet_uri(lt.make_magnet_uri(info))
print(params.name, params.info_hash, params.trackers)
```

`bdecode()` returns Python integers, bytes, lists and dictionaries with byte
keys. `bencode()` accepts those types and UTF-8 encodes Python strings.
The codec preserves embedded NULs in keys and round-trips signed 64-bit
integers, including large negative values that upstream 1.2 mishandles.

```python
from pathlib import Path

fields = lt.bdecode(Path("example.torrent").read_bytes())
info = lt.torrent_info(fields, {"max_pieces": 100_000})
assert lt.bdecode(info.metadata()) == fields[b"info"]
```

`torrent_info` accepts a filename, bytes, bytearray, a decoded dictionary,
an info hash, or another `torrent_info`. Filename, buffer and dictionary
overloads accept an optional load-limit dictionary. The native library
applies `max_buffer_size` when reading a filename.

The MVP covers read-only torrent metadata, bencoding, SHA-1 hashes and magnet links.
Sessions, transfers, alerts and v2 metadata are outside its scope.

## Compatibility milestones

Use the upstream 1.2.20 binding as the reference. Run shared fixtures in
separate environments because both extensions import as `libtorrent`.

1. Implemented bencode and bdecode, dictionary and bytearray metadata inputs,
   and constructor limits.
2. Add sessions, both forms of `add_torrent()`, handles and status. Check
   that a local, pre-seeded torrent reaches the seeding state.
3. Add alert polling and categories. Run upstream `simple_client.py`
   unchanged against a local fixture and check alert lifetimes across polls.
4. Add torrent creation and resume data. Round-trip both formats through the
   upstream and nanobind bindings.
