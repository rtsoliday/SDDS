"""Regression coverage for binary SDDS readers, including compressed inputs."""

import gzip
import lzma
import struct
import subprocess

import pytest

from sdds_test_utils import BIN_DIR


FORMATS = [("", bytes), (".gz", gzip.compress), (".xz", lzma.compress)]
ORDERS = [("little", "<"), ("big", ">")]


def run(tool, *args, check=True):
  if not (BIN_DIR / tool).is_file():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True,
                          text=True, encoding="utf8", timeout=60)
  if check:
    assert result.returncode == 0, result.stderr
  return result


def corrupted(source, message=None):
  result = run("sddscheck", source, "-failOnError", "-printErrors", check=False)
  assert result.returncode == 1 and result.stdout.strip() == "corrupted", result
  if message:
    assert message in result.stderr


@pytest.mark.parametrize("suffix,compress", FORMATS)
@pytest.mark.parametrize("endian,order", ORDERS)
@pytest.mark.parametrize("kind,major", [("parameter", 0), ("array", 0), ("column", 0), ("column", 1)])
def test_invalid_binary_values(tmp_path, suffix, compress, endian, order, kind, major):
  """Never recover a shortened page after loss of a string."""
  source = tmp_path / ("invalid.sdds" + suffix)
  count = struct.pack(order + "i", 1)
  prefix = count + (count if kind == "array" else b"")

  def write(dtype, value):
    header = (f"SDDS4\n&{kind} name=x,type={dtype} &end\n"
              f"&data mode=binary,endian={endian},column_major_order={major},fixed_row_count=1 &end\n")
    source.write_bytes(compress(header.encode() + prefix + value))

  write("string", struct.pack(order + "i", 0))
  run("sddscheck", source, "-failOnError")
  for value in (b"a\0b", b"ab\0"):
    write("string", struct.pack(order + "i", len(value)) + value)
    corrupted(source, "Embedded NUL")


@pytest.mark.parametrize("suffix,compress", FORMATS)
@pytest.mark.parametrize("endian,order", ORDERS)
def test_discarded_binary_string_with_nul(tmp_path, suffix, compress, endian, order):
  source, output = tmp_path / ("skip.sdds" + suffix), tmp_path / "out.sdds"
  header = ("SDDS1\n&column name=x,type=string &end\n"
            f"&data mode=binary,endian={endian},fixed_row_count=1 &end\n").encode()
  skipped = b"z" * 4096 + b"\0more"
  wire = (header + struct.pack(order + "ii", 3, 1) + b"a" + struct.pack(order + "i", len(skipped))
          + skipped + struct.pack(order + "i", 1) + b"c")
  source.write_bytes(compress(wire))
  result = run("sddscombine", source, output, "-sparse=2", check=False)
  assert result.returncode != 0 and "Embedded NUL" in result.stderr, result


@pytest.mark.parametrize("endian,order", ORDERS)
def test_explicit_recovery_keeps_only_complete_string_rows(tmp_path, endian, order):
  source, output = tmp_path / "bad.sdds", tmp_path / "prefix.sdds"
  header = (f"SDDS1\n&column name=x,type=string &end\n"
            f"&data mode=binary,endian={endian},fixed_row_count=1 &end\n").encode()
  source.write_bytes(header + struct.pack(order + "ii", 2, 2) + b"ok" +
                     struct.pack(order + "i", 7) + b"abc\0def")
  corrupted(source, "Embedded NUL")
  run("sddsconvert", source, output, "-recover", "-ascii")
  assert run("sdds2stream", output, "-column=x", "-noquotes").stdout.splitlines() == ["ok"]
