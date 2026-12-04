# SDDS Tests

This directory holds a pytest suite for the SDDS command-line programs and
support libraries. Each `test_<program>.py` runs the built binaries from
`bin/<OS>-<ARCH>/` with `subprocess`, writes its output into a pytest
temporary directory, and checks the result (often with `sddscheck` or
`sddsquery`).

## Requirements

- A completed build (`make -j` from the SDDS root). The tests run against
  the installed binaries and do not rebuild anything.
- Python 3 with `pytest`.

## Running tests

Always run from the SDDS root, not from inside `tests/`. `pytest.ini` lives
there, and some tests use root-relative paths such as
`SDDSlib/demo/example.sdds`.

```bash
cd SDDS                     # repository root
make -j                     # rebuild after any source change

pytest -q tests/test_sddsconvert.py                            # one program
pytest -q tests/test_sddsconvert.py::test_sddsconvert_options  # one test
pytest -q tests/test_sddsconvert.py -k enum                    # by name match
pytest -q                                                      # whole Python suite
```

Make targets (from the root):

| Target            | What it does                                                   |
|-------------------|----------------------------------------------------------------|
| `make test-quick` | Builds `SDDSaps` and the library tests, then runs a short smoke subset (`QUICK_TESTS` in `Makefile`). |
| `make test`       | Full build, C++ library tests, test driver programs, then the whole pytest suite. |

Set `PYTEST` to change the pytest command, for example
`make test PYTEST="pytest -q -x"`.

## Skipped tests

If a binary is missing, its tests are skipped (`reason="tools not built"`),
not failed. Use `pytest -rs` to see the reasons for skipped tests.

## Helper files

- `conftest.py`: platform setup (macOS arm64, Windows). Loaded automatically.
- `sdds_test_utils.py`: `BIN_DIR`, `sdds_binary()`, and library and linker
  paths for tests that compile small programs.
- `msvc_gcc_wrapper.py`: Windows only. Turns GCC-style compile commands
  into MSVC commands.
- `sddsplot_zoom_wrapper.py`, `mpl_qt_zoom_probe.cc`: used only by the
  opt-in Qt zoom test `test_sddsplot_mpl_qt_regression.py`.
