# tests/data -- managed test fixtures

Everything under this folder is committed, small and deterministic. CTest cases read it through
the `VERSE_TEST_DATA_DIR` environment variable (set by `ADD_VERSE_TEST` in
`tests/CMakeLists.txt`, overridable with `--data <dir>`); artifacts they produce go to
`VERSE_TEST_OUT_DIR` (`<build>/Testing/artifacts/<test>`, overridable with `--out <dir>`).

Rules:

- **Only synthetic or freely redistributable data.** No vendor exports, no customer scenes, no
  files whose license is unclear. Large real-world samples stay outside the repository and are
  passed in with an environment variable instead (see `VERSE_GPKG_TEST_FILE` below).
- **Small.** A fixture should stay well under a few hundred kilobytes; prefer a generator script
  over a big binary. Keep one folder per format family.
- **Used by a test.** Do not park files here "for later": a fixture without a test rots.
- **Document it.** Add a row to the table below with the file, its origin and the case using it.

| Fixture | Origin | Used by |
|---|---|---|
| `vector/cities.geojson` | Hand written for this repository (WGS84, 2 points + 1 line + 1 polygon) | `osgVerse_Test_IO_roundtrip` (`io_roundtrip_test.cpp`) |

Fixtures that are too large or not redistributable are provided by the developer instead:

| Environment variable | Content | Used by |
|---|---|---|
| `VERSE_GPKG_TEST_FILE` | Any real `.gpkg` with at least one feature table | `osgVerse_Test_GPKG` (registered only when the variable is set at configure time) |

Adding a new case: register it with `ADD_VERSE_TEST(<name> <target> <labels> [args...])`, use
`verse_test::Context` from `tests/verse_test_utils.h` for `--out` / `--data` / `check()` /
`finish()`, and return `77` for a missing optional dependency so CTest reports a skip instead of
a failure.
