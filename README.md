# nanobind-libtorrent

Native nanobind bindings for the complete libtorrent 1.2.20 Python API. The
extension imports as `libtorrent` and is intended as a drop-in replacement for
the upstream Boost.Python binding. Use a fresh virtual environment because the
upstream binding uses the same module name.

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

Sessions, torrent handles, status snapshots, alerts, settings packs, torrent
creation, resume data, IP filters, peer information, error codes, DHT settings,
and magnet links are all available:

```python
session = lt.session({
    "listen_interfaces": "127.0.0.1:0",
    "enable_dht": False,
    "alert_mask": lt.alert.category_t.all_categories,
})

params = lt.add_torrent_params()
params.ti = info
params.save_path = "downloads"
handle = session.add_torrent(params)

session.post_torrent_updates()
for alert in session.pop_alerts():
    print(alert.what(), alert.message())

print(handle.status().state, handle.status().progress)

resume = lt.write_resume_data_buf(params)
restored = lt.read_resume_data(resume)
```

`create_torrent` and `file_storage` cover torrent creation, including hashing
files from disk:

```python
files = lt.file_storage()
lt.add_files(files, "content")
torrent = lt.create_torrent(files)
lt.set_piece_hashes(torrent, ".")
info = lt.torrent_info(torrent.generate())
```

As in the upstream binding, every `std::string` parameter also accepts
`bytes`/`bytearray`, and timestamps use `datetime.datetime`/`timedelta` or
`None`. Flag groups such as `lt.torrent_flags` and `lt.alert.category_t`
expose the same integer constants and can be combined with normal bitwise
operators.

## Compatibility

The upstream 1.2.20 binding in `ext/libtorrent/bindings/python` is the
reference. The same `test.py` suite passes against this extension (75 tests),
including sessions, torrent handles, status, alerts, torrent creation, resume
data, magnet links, SSL tracker alerts and the deprecated ABI-v1 APIs.

The local tests additionally pin the exported API surface and exercise local
seeding, piece injection, resume-data round-trips, settings conversion,
alert lifetimes, peer classes and byte/string argument handling:

```sh
python -m unittest discover -s tests -v
```

The scope is libtorrent 1.2 (ABI version 1). BitTorrent v2 metadata and
libtorrent 2.x-only APIs are intentionally out of scope.
