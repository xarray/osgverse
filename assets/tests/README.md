# assets/tests -- test-only companions

CTest cases read sample data through the `VERSE_TEST_DATA_DIR` environment variable, which
`ADD_VERSE_TEST` (`tests/CMakeLists.txt`) points at the whole `assets/` folder (overridable with
`--data <dir>`); artifacts they produce go to `VERSE_TEST_OUT_DIR`
(`<build>/Testing/artifacts/<test>`, overridable with `--out <dir>`).

This folder only holds support files that are not sample data: the WebRTC viewer page
(`webrtc/`, `vconsole.min.js`) and `multimodel_server.py`, the Python server that
`osgVerse::MultiModelClient` (`readerwriter/Utilities.h`) talks to. Sample data itself lives
with the regular assets, so examples can load it too -- for example
`models/VectorData/WorldCities.geojson` is used by `osgVerse_Test_IO_roundtrip`
(`tests/misc/io_roundtrip_test.cpp`).

Rules for new sample data:

- **Only synthetic or freely redistributable data.** No vendor exports, no customer scenes, no
  files whose license is unclear. Large real-world samples stay outside the repository and are
  passed in with an environment variable instead (see `VERSE_GPKG_TEST_FILE` below).
- **Small.** A sample should stay well under a few hundred kilobytes; prefer a generator script
  over a big binary. Keep one folder per format family under `assets/models` or `assets/misc`.
- **Used by a test or an example.** Do not park files here "for later": a file without a user rots.
- **Document it.** Mention the file where its users are documented (`AGENTS.md` section
  "CTest", or the example that loads it).

Data that is too large or not redistributable is provided by the developer instead:

| Environment variable | Content | Used by |
|---|---|---|
| `VERSE_GPKG_TEST_FILE` | Any real `.gpkg` with at least one feature table | `osgVerse_Test_GPKG` (registered only when the variable is set at configure time) |

Adding a new case: register it with `ADD_VERSE_TEST(<name> <target> <labels> [args...])`, use
`osgVerse::Test::Context` from `readerwriter/Utilities.h` for `--out` / `--data` / `check()` /
`finish()`, and return `77` for a missing optional dependency so CTest reports a skip instead of
a failure.
