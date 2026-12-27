"""Regression coverage for binary SDDS readers, including compressed inputs."""

import gzip
import lzma
import math
import struct
import subprocess
import zlib

import pytest

from sdds_test_utils import BIN_DIR, IS_DARWIN_ARM64, IS_WINDOWS


FORMATS = [("", bytes), (".gz", gzip.compress), (".xz", lzma.compress)]
ORDERS = [("little", "<"), ("big", ">")]
NARROW_LONG_DOUBLE = pytest.mark.skipif(
  not (IS_WINDOWS or IS_DARWIN_ARM64), reason="requires 64-bit native long doubles")


def run(tool, *args, check=True):
  if not (BIN_DIR / tool).is_file():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True,
                          text=True, encoding="utf8", timeout=60)
  if check:
    assert result.returncode == 0, result.stderr
  return result


def corrupted(source, message=None, gzip_error=False):
  result = run("sddscheck", source, "-failOnError", "-printErrors", check=False)
  # zlib 1.3.2 requires checking the stream at open, before reading pages.
  statuses = ("badHeader", "corrupted") if gzip_error else ("corrupted",)
  assert result.returncode == 1 and result.stdout.strip() in statuses, result
  if message:
    assert message in result.stderr


def extended(order, significand, exponent, negative=False):
  """SDDS reverses the first 12 bytes of each padded x87 value."""
  value = struct.pack("<QHxx", significand, exponent + 16383 + (0x8000 if negative else 0))
  return (value if order == "<" else value[::-1]) + bytes(4)


@NARROW_LONG_DOUBLE
@pytest.mark.parametrize("suffix,compress", FORMATS)
@pytest.mark.parametrize("endian,order", ORDERS)
def test_x87_round_once(tmp_path, monkeypatch, suffix, compress, endian, order):
  monkeypatch.delenv("SDDS_LONGDOUBLE_64BITS", raising=False)
  source = tmp_path / ("round.sdds" + suffix)
  smallest = math.ldexp(1.0, -1074)
  cases = [
    (1 << 63, 3, 8.0),
    (0, -16383, 0.0),
    (1 << 63, -1074, smallest),
    ((1 << 63) + 1, -1075, smallest),  # just above half a subnormal unit
    ((3 << 62) - 1, -1074, smallest),  # just below the next midpoint
    (3 << 62, -1074, 2 * smallest),  # exact tie to even
    ((1 << 63) + 2049, -1023, float.fromhex("0x0.8000000000001p-1022")),
    (1 << 63, 16384, math.inf),
    (3 << 62, 16384, math.nan),
  ]
  data = b"".join(extended(order, m, e, neg) for neg in (False, True) for m, e, _ in cases)
  expected = [(-x if neg else x) for neg in (False, True) for _, _, x in cases]
  count = struct.pack(order + "i", len(expected))
  for major in (0, 1):
    header = ("SDDS4\n&parameter name=p,type=longdouble &end\n"
              "&array name=a,type=longdouble &end\n&column name=x,type=longdouble &end\n"
              f"&data mode=binary,endian={endian},column_major_order={major} &end\n").encode()
    source.write_bytes(compress(header + count + data[:16] + count + data + data))
    assert float(run("sdds2stream", source, "-parameter=p").stdout) == 8
    for option in ("-array=a", "-column=x"):
      actual = list(map(float, run("sdds2stream", source, option).stdout.split()))
      assert len(actual) == len(expected)
      assert [x.hex() for x in actual] == [x.hex() for x in expected]


@pytest.mark.parametrize("suffix,compress", FORMATS)
@pytest.mark.parametrize("endian,order", ORDERS)
@pytest.mark.parametrize("kind,major", [("parameter", 0), ("array", 0), ("column", 0), ("column", 1)])
def test_invalid_binary_values(tmp_path, monkeypatch, suffix, compress, endian, order, kind, major):
  """Never recover a shortened page after loss of a string or long double."""
  monkeypatch.delenv("SDDS_LONGDOUBLE_64BITS", raising=False)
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
  if IS_WINDOWS or IS_DARWIN_ARM64:
    for exponent, negative in [(1200, False), (-1200, True), (-1075, False)]:
      write("longdouble", extended(order, 1 << 63, exponent, negative))
      corrupted(source, "SDDS_LONGDOUBLE value out of range")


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


@pytest.mark.parametrize("rows", [(1,), (65535,), (32767, 32767)])
def test_binary_gzip_termination(tmp_path, rows):
  """The complete page data may exactly fill a 262144-byte read buffer."""
  source = tmp_path / "pages.sdds.gz"
  header = b"SDDS1\n&column name=x,type=long &end\n&data mode=binary,endian=little &end\n"
  payload = b"".join(struct.pack("<i", n) + struct.pack("<i", 3) * n for n in rows)
  last = struct.pack("<iii", 2, 4, 5)
  encoder = zlib.compressobj(wbits=31)
  prefix = encoder.compress(header + payload) + encoder.flush(zlib.Z_SYNC_FLUSH)
  full = prefix + encoder.compress(last) + encoder.flush()
  for data in (full, gzip.compress(header + payload), gzip.compress(header + payload) + gzip.compress(last)):
    source.write_bytes(data)
    run("sddscheck", source, "-failOnError")
  for data in (prefix, full[:-1], full[:-8] + bytes(8)):
    source.write_bytes(data)
    corrupted(source, gzip_error=True)


def test_gzip_fixed_row_recovery_and_partial_counts(tmp_path):
  source = tmp_path / "fixed.sdds.gz"
  header = (b"SDDS1\n&column name=x,type=long &end\n"
            b"&data mode=binary,endian=little,fixed_row_count=1 &end\n")
  source.write_bytes(gzip.compress(header))
  run("sddscheck", source, "-failOnError")
  partial = gzip.compress(header + struct.pack("<ii", 2, 42))
  source.write_bytes(partial)
  assert run("sdds2stream", source, "-column=x").stdout.split() == ["42"]
  source.write_bytes(partial[:-1])
  corrupted(source, gzip_error=True)
  for count in (b"\1", b"\1\0\0", struct.pack("<i", -(1 << 31)) + bytes(7)):
    source.write_bytes(gzip.compress(header + count))
    corrupted(source)


@pytest.mark.parametrize("endian,order", ORDERS)
def test_xz_fixed_row_recovery_requires_clean_stream(tmp_path, endian, order):
  """A decoder error after a full input buffer must not look like a short page."""
  source = tmp_path / "fixed.sdds.xz"
  header = ("SDDS5\n&column name=x,type=long &end\n"
            f"&data mode=binary,endian={endian},fixed_row_count=1 &end\n").encode()
  # The count and the first 65535 rows exactly fill the 256 KiB SDDS buffer.
  prefix = header + struct.pack(order + "i", 65536) + struct.pack(order + "i", 3) * 65535
  complete = lzma.compress(prefix + struct.pack(order + "i", 99))
  for data in (lzma.compress(prefix), complete):
    source.write_bytes(data)
    run("sddscheck", source, "-failOnError")
  run("sddscombine", source, tmp_path / "sparse.sdds", "-sparse=2")

  bad_footer = bytearray(complete)
  bad_footer[-12] ^= 1  # XZ footer CRC32
  for label, data in (("truncated", complete[:-1]), ("crc", bad_footer)):
    source.write_bytes(data)
    corrupted(source)
    result = run("sddscombine", source, tmp_path / f"{label}.sdds", "-sparse=2", check=False)
    assert result.returncode != 0, result


def test_transparent_gzip_and_member_errors(tmp_path):
  source = tmp_path / "members.sdds.gz"
  header = b"SDDS1\n&column name=x,type=long &end\n&data mode=binary,endian=little &end\n"
  page = struct.pack("<ii", 1, 42)
  # gzopen also accepts a plain SDDS file carrying a .gz suffix.
  source.write_bytes(header + page)
  assert run("sdds2stream", source, "-column=x").stdout.split() == ["42"]
  first, last = gzip.compress(header + page), gzip.compress(page)
  source.write_bytes(first + last)
  assert run("sdds2stream", source, "-column=x").stdout.split() == ["42", "42"]
  for data in (first[:-8] + bytes(8) + last, first + last[:-1], first + last[:-8] + bytes(8)):
    source.write_bytes(data)
    corrupted(source, gzip_error=True)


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
