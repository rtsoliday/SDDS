"""Regressions for the SDDS 6.0.0 library fixes F-031 and F-034."""

import gzip
import lzma
import os
import platform
import shlex
import shutil
import struct
import subprocess

import pytest

from sdds_test_utils import (
  BIN_DIR,
  IS_WINDOWS,
  LIB_DIR,
  ROOT_DIR,
  built_library,
  external_include_args,
  external_library_args,
  openmp_link_args,
)


HELPER_SOURCE = ROOT_DIR / "tests" / "test_sdds6_library_fixes_helper.c"
REQUIRED_LIBS = [built_library(name) for name in ("SDDS1", "rpnlib", "mdbmth", "mdblib")]


def compiler_command():
  command = shlex.split(os.environ.get("CC", "gcc"))
  if not command or not shutil.which(command[0]):
    pytest.skip("C compiler not available")
  return command


@pytest.fixture(scope="module")
def helper(tmp_path_factory):
  """Build the C driver against the SDDS library of this tree."""
  if IS_WINDOWS:
    pytest.skip("the helper uses POSIX descriptors and heap statistics")
  if not all(path.exists() for path in REQUIRED_LIBS):
    pytest.skip("SDDS libraries not built")
  executable = tmp_path_factory.mktemp("sdds6_library_fixes") / "test_sdds6_library_fixes_helper"
  command = [*compiler_command(), "-std=gnu99", "-Wall", "-I", str(ROOT_DIR / "include"),
             *external_include_args("gsl", "lzma"), str(HELPER_SOURCE), "-L", str(LIB_DIR)]
  libraries = ["-lSDDS1", "-lrpnlib", "-lmdbmth", "-lmdblib"]
  if platform.system() == "Linux":
    libraries = ["-Wl,--start-group", *libraries, "-Wl,--end-group"]
  command += [*libraries, *external_library_args("gsl", "gslcblas", "lzma", "z"),
              *openmp_link_args(), "-lpthread", "-lm", "-o", str(executable)]
  subprocess.run(command, check=True)
  return executable


def run_helper(helper, *args, check=True):
  result = subprocess.run([str(helper), *map(str, args)], capture_output=True, text=True, timeout=120)
  if check:
    assert result.returncode == 0, result.stdout + result.stderr
  return result


def values(result):
  return dict(line.split("=", 1) for line in result.stdout.splitlines() if "=" in line)


def run_tool(tool, *args):
  if not (BIN_DIR / tool).exists():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True, text=True, timeout=60)
  assert result.returncode == 0, result.stderr
  return result


def write_compressed(path, data):
  if path.suffix == ".gz":
    path.write_bytes(gzip.compress(data))
  elif path.suffix == ".xz":
    path.write_bytes(lzma.compress(data))
  else:
    path.write_bytes(data)


@pytest.mark.parametrize("suffix", [".sdds", ".gz", ".xz"])
def test_unsupported_version_closes_layout_stream(tmp_path, helper, suffix):
  """F-031: the protocol-version check must close the file it rejects."""
  source = tmp_path / f"future{suffix}"
  write_compressed(source, b"SDDS7\n&column name=x, type=double, &end\n&data mode=ascii, &end\n1\n1\n")
  result = values(run_helper(helper, "open-fail-fds", source, 40))
  assert result["after"] == result["before"]


@pytest.mark.parametrize("suffix", [".sdds", ".gz", ".xz"])
@pytest.mark.parametrize("mode,endian,order", [("ascii", "little", None),
                                               ("binary", "little", "<"), ("binary", "big", ">")])
def test_last_rows_after_fixed_count_recovery(tmp_path, helper, suffix, mode, endian, order):
  """Select the tail of each page, including a last page with a placeholder count."""
  source = tmp_path / f"tail{suffix}"
  header = ("SDDS5\n&column name=x,type=long &end\n"
            f"&data mode={mode},endian={endian},fixed_row_count=1 &end\n").encode()
  rows = [3, 11, 22, 33, 4, 44, 55, 66]
  data = struct.pack(order + "8i", *rows) if order else b"".join(f"{n}\n".encode() for n in rows)
  write_compressed(source, header + data)
  for count, first, last in ((1, "33", "66"), (2, "22,33", "55,66"), (5, "11,22,33", "44,55,66")):
    result = values(run_helper(helper, "last-rows", source, count))
    assert result == {"page1": first, "page2": last}


@pytest.fixture(params=["native", "big", "little"])
def invalid_enum_file(request, tmp_path, helper):
  source = tmp_path / f"enum-{request.param}.sdds"
  run_helper(helper, "write-enum-binary", source, request.param)
  return source


@pytest.mark.parametrize("compression", ["", ".gz", ".xz"])
@pytest.mark.parametrize("mode", ["page", "sparse", "statistics"])
def test_invalid_binary_enum_keeps_auto_recovery_and_reports_row(tmp_path, helper, invalid_enum_file, compression, mode):
  """F-031: an unmapped code fails the read, names its row and leaves auto-recovery set."""
  source = invalid_enum_file
  if compression:
    source = tmp_path / (invalid_enum_file.name + compression)
    write_compressed(source, invalid_enum_file.read_bytes())
  result = values(run_helper(helper, "read-enum", source, mode))
  assert result["result"] == "0"
  assert result["autoRecover"] == "1"
  assert "Unmapped enum code 7 at value 2" in result["errors"]


@pytest.mark.parametrize("mode", ["page", "sparse", "statistics"])
def test_invalid_ascii_enum_reports_row(tmp_path, helper, mode):
  """F-031: the ASCII reader names the row of an unmapped code, counting skipped rows."""
  source = tmp_path / "enum.sdds"
  source.write_text('SDDS6\n&column name=x, type=double &end\n'
                    '&column name=s, type=enum, enum_values="0:A,1:B" &end\n'
                    '&data mode=ascii &end\n4\n1 0\n2 1\n3 7\n4 1\n', encoding="ascii")
  result = values(run_helper(helper, "read-enum", source, mode))
  assert result["result"] == "0"
  assert result["autoRecover"] == "1"
  assert "Unmapped enum code 7 at value 2" in result["errors"]


ASCII_HEADER = "SDDS1\n&column name=x, type=double, &end\n&column name=y, type=double, &end\n&data mode=ascii, &end\n"
ASCII_FAILURES = {
  "truncated": ASCII_HEADER + "10\n1 2\n3 4\n5 6\n",
  "scan": ASCII_HEADER + "3\n1 2\n3 abc\n5 6\n",
  "enum": ('SDDS6\n&column name=x, type=double &end\n&column name=y, type=double &end\n'
           '&column name=s, type=enum, enum_values="0:A,1:B" &end\n&data mode=ascii &end\n'
           '3\n1 2 0\n3 4 7\n5 6 1\n'),
}


def binary_truncated():
  header = ("SDDS1\n!# little-endian\n&column name=x, type=double, &end\n"
            "&column name=y, type=double, &end\n&data mode=binary, &end\n").encode("ascii")
  return header + struct.pack("<i", 10) + struct.pack("<6d", 1, 2, 3, 4, 5, 6)


@pytest.mark.parametrize("recover", [0, 1])
@pytest.mark.parametrize("failure", [*ASCII_FAILURES, "binary-truncated"])
def test_failed_sparse_statistics_read_releases_buffers(tmp_path, helper, failure, recover):
  """F-031: sparse-statistics buffers are freed when a read fails or auto-recovers."""
  source = tmp_path / f"{failure}.sdds"
  if failure == "binary-truncated":
    source.write_bytes(binary_truncated())
  else:
    source.write_text(ASCII_FAILURES[failure], encoding="ascii")
  result = values(run_helper(helper, "sparse-statistics-memory", source, 60, recover))
  if result["growth"] == "unknown":
    pytest.skip("heap statistics are not available on this platform")
  # Each leaked read held two 1000-element buffers (16 kB); 60 reads would leak about 1 MB.
  assert int(result["growth"]) < 100000, result


@pytest.mark.parametrize("mode", ["ascii", "binary", "big"])
def test_set_array_on_input_then_read_next_page(tmp_path, helper, mode):
  """F-034: SDDS_SetArray borrows the layout definition, which SDDS_ReadPage must not free."""
  source = tmp_path / f"arrays-{mode}.sdds"
  run_helper(helper, "write-array-pages", source, mode)
  result = run_helper(helper, "setarray-reread", source, check=False)
  assert result.returncode == 0, result.stdout + result.stderr
  assert values(result)["page2"] == "4,5,6"
  assert "terminated" in result.stdout


def test_unset_string_parameter_as_string_sets_error(tmp_path, helper):
  """F-034: SDDS_GetParameterAsString reports why it returns NULL."""
  result = values(run_helper(helper, "getparameter-unset-string", tmp_path / "unset.sdds"))
  assert result["value"] == "<NULL>"
  assert "string parameter S has no value (SDDS_GetParameterAsString)" in result["errors"]


def test_small_error_stack_output_is_unchanged(helper):
  """F-034: below the bound, the error stack prints exactly as before."""
  result = run_helper(helper, "error-stack", 3)
  assert result.stdout == ("count=6\nError:\nmessage 0\nmessage 1\nmessage 2\nafter=0\n")


def test_error_stack_is_bounded(helper):
  """F-034: a caller that never clears errors keeps only the most recent ones."""
  result = run_helper(helper, "error-stack", 100000)
  lines = result.stdout.splitlines()
  count = int(lines[0].split("=")[1])
  assert 0 < count <= 10000
  assert lines[1] == "Error:"
  assert lines[2].startswith("(") and "earlier error messages were discarded" in lines[2]
  dropped = int(lines[2][1:].split()[0])
  assert dropped + (count // 2) == 100000
  assert lines[3] == f"message {dropped}"
  assert lines[-2] == "message 99999"
  assert lines[-1] == "after=0"


def description(path):
  return run_tool("sddsquery", path).stdout


def test_quoted_metadata_round_trip_is_stable(tmp_path):
  """F-034: a legacy header value with an escaped quote is written back unchanged."""
  original = tmp_path / "original.sdds"
  original.write_text('SDDS1\n&description text="say \\"hi\\"", &end\n'
                      '&column name=x, type=double, description="a \\"quoted\\" word", &end\n'
                      '&data mode=ascii, &end\n1\n1.5\n', encoding="ascii")
  first, second = tmp_path / "first.sdds", tmp_path / "second.sdds"
  run_tool("sddsconvert", original, first, "-ascii")
  run_tool("sddsconvert", first, second, "-ascii")
  assert first.read_bytes() == second.read_bytes()
  # Readers see the same values as before: the escape stays part of the value.
  for path in (original, first, second):
    assert 'a \\"quoted\\" word' in description(path)
  assert 'description="a \\"quoted\\" word"' in first.read_text(encoding="ascii")
