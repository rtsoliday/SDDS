"""Regressions for the SDDS 6.0.0 release-audit blockers."""

import ctypes
import gzip
import lzma
import math
import platform
import struct
import subprocess
from decimal import Decimal
from pathlib import Path

import pytest

from sdds_test_utils import BIN_DIR, IS_DARWIN_ARM64, IS_WINDOWS


def run(tool, *args, check=True):
  if not (BIN_DIR / tool).exists():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True,
                          text=True, encoding="utf8", timeout=60)
  if check:
    assert result.returncode == 0, result.stderr
  return result


def stream(path, *args):
  return run("sdds2stream", path, *args).stdout.split()


COMPRESSIONS = [("", bytes), (".gz", gzip.compress), (".xz", lzma.compress)]


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
def test_blank_array_dimension_is_not_eof(tmp_path, suffix, compress):
  source = tmp_path / f"arrays.sdds{suffix}"
  first = b"SDDS1\n&array name=a, type=long &end\n&data mode=ascii &end\n1\n5\n"
  source.write_bytes(compress(first + b"1\n6\n"))
  assert stream(source, "-array=a") == ["5", "6"]
  source.write_bytes(compress(first + b"\n1\n6\n"))
  result = run("sddscheck", source, "-failOnError", check=False)
  assert result.returncode == 1 and result.stdout.strip() == "corrupted"


@pytest.mark.parametrize("mode", ["ascii", "binary"])
@pytest.mark.parametrize("padding", [0, 8, 40960])
def test_concatenated_xz(tmp_path, mode, padding):
  """A stream boundary may split a value or fall exactly at an input refill."""
  source = tmp_path / "pages.sdds.xz"
  header = f"SDDS6\n&column name=x, type=long &end\n&data mode={mode}, endian=little &end\n"
  data = b"1\n42\n1\n73\n" if mode == "ascii" else struct.pack("<iiii", 1, 42, 1, 73)
  first = lzma.compress(header.encode() + data[:-2])
  if padding == 40960:  # LZMA_BUF_SIZE
    padding -= len(first)
  first += bytes(padding)
  second = lzma.compress(data[-2:])
  source.write_bytes(first + second + bytes(4))
  assert stream(source, "-column=x") == ["42", "73"]
  for tail in (second + b"junk", second + b"\0", second[:-1], second[:-12]):
    source.write_bytes(first + tail)
    assert run("sddscheck", source, "-failOnError", check=False).returncode == 1


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
@pytest.mark.parametrize("definitions,counts,page,partial", [
  ("&parameter name=p, type=long &end\n", "", "5\n1\n42\n", "6\n"),
  ("&array name=a, type=long &end\n", "", "1\n5\n1\n42\n", "1\n6\n"),
  ("&parameter name=p, type=long &end\n&array name=a, type=long &end\n",
   "", "5\n1\n10\n1\n42\n", "6\n"),
  ("&column name=y, type=long &end\n", ", no_row_counts=1, lines_per_row=0", "5 42\n\n", "6\n"),
], ids=["before-count", "after-array", "before-array", "uncounted-row"])
def test_ascii_partial_page(tmp_path, suffix, compress, definitions, counts, page, partial):
  source = tmp_path / f"input.sdds{suffix}"
  header = (f"SDDS1\n{definitions}&column name=x, type=long &end\n"
            f"&data mode=ascii{counts} &end\n")
  source.write_bytes(compress((header + page).encode()))
  assert stream(source, "-column=x") == ["42"]
  damaged = compress((header + page + partial).encode())
  source.write_bytes(damaged)
  result = run("sddscheck", source, "-failOnError", check=False)
  assert result.stdout.strip() == "corrupted" and result.returncode == 1
  outputs = [tmp_path / "converted.sdds"] if suffix else []
  result = run("sddsconvert", source, *outputs, "-binary", "-noWarnings", check=False)
  assert result.returncode == 1
  assert source.read_bytes() == damaged


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
def test_missing_additional_header_line(tmp_path, suffix, compress):
  source = tmp_path / f"input.sdds{suffix}"
  header = (b"SDDS1\n&column name=x, type=long &end\n"
            b"&data mode=ascii, additional_header_lines=2 &end\nfirst line\n")
  source.write_bytes(compress(header))
  assert run("sddscheck", source, "-failOnError", check=False).returncode == 1
  source.write_bytes(compress(header + b"second line\n1\n42\n"))
  assert stream(source, "-column=x") == ["42"]


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
@pytest.mark.parametrize("ending", [b"", b"\r\n", b"\n"])
def test_ascii_last_parameter(tmp_path, suffix, compress, ending):
  source = tmp_path / f"input.sdds{suffix}"
  source.write_bytes(compress(b"SDDS1\n&parameter name=p, type=long &end\n"
                              b"&data mode=ascii &end\n42" + ending))
  assert stream(source, "-parameter=p") == ["42"]


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS[1:])
@pytest.mark.parametrize("mode", ["ascii", "binary"])
def test_incomplete_compressed_stream(tmp_path, suffix, compress, mode):
  source = tmp_path / f"input.sdds{suffix}"
  header = f"SDDS6\n&column name=x, type=long &end\n&data mode={mode}, endian=little &end\n"
  page = b"1\n42\n" if mode == "ascii" else struct.pack("<ii", 1, 42)
  data = compress(header.encode() + page)
  source.write_bytes(data)
  assert stream(source, "-column=x") == ["42"]
  source.write_bytes(data[:-4])
  assert run("sddscheck", source, "-failOnError", check=False).returncode == 1


@pytest.mark.parametrize("tool,options", [
  ("sddsconvert", ["-binary"]),
  ("sddscombine", ["-overWrite"]),
  ("sddscombine", ["-append"]),
])
def test_output_cannot_alias_input(tmp_path, tool, options):
  source = tmp_path / "input.sdds"
  run("sddsmakedataset", source, "-column=x,type=long", "-data=1,2", "-ascii")
  before = source.read_bytes()
  alternate = tmp_path.as_posix() + "/./input.sdds"
  result = run(tool, source, alternate, *options, check=False)
  assert result.returncode == 1
  assert source.read_bytes() == before


def test_repeated_in_place_backup_with_spaces(tmp_path):
  source = tmp_path / "data with spaces.sdds"
  run("sddsmakedataset", source, "-column=x,type=long", "-data=1,2", "-ascii")
  for option in ["-binary", "-ascii"]:
    before = source.read_bytes()
    run("sddsconvert", source, option)
    assert Path(str(source) + "~").read_bytes() == before
    assert stream(source, "-column=x") == ["1", "2"]


@pytest.mark.skipif(not IS_WINDOWS, reason="Windows MoveFileEx rejects a directory at the backup path")
def test_failed_backup_preserves_original(tmp_path):
  source = tmp_path / "values.sdds"
  run("sddsmakedataset", source, "-column=x,type=long", "-data=1,2")
  before = source.read_bytes()
  Path(str(source) + "~").mkdir()
  assert run("sddsconvert", source, "-ascii", check=False).returncode != 0
  assert source.read_bytes() == before


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
def test_legacy_header_quoted_comment(tmp_path, suffix, compress):
  """Legacy header values retain backslashes before an embedded quote."""
  source = tmp_path / ("legacy.sdds" + suffix)
  description = r'a \\" ! b'
  source.write_bytes(compress((f'SDDS1\n&column name=x,type=long,description="{description}" &end\n'
                               '&data mode=ascii &end\n1\n42\n').encode("ascii")))
  assert stream(source, "-column=x") == ["42"]
  summary = tmp_path / "summary.sdds"
  run("sddsquery", source, f"-sddsOutput={summary}", "-column")
  assert run("sdds2stream", summary, "-column=Description", "-noquotes").stdout == description + "\n"


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
def test_ascii_quoted_comment_across_buffers(tmp_path, suffix, compress):
  """A quoted field may extend past the initial SDDS_MAXLINE buffer."""
  source = tmp_path / ("long.sdds" + suffix)
  label = "x" * 1024 + " ! y"
  source.write_bytes(compress(('SDDS1\n&column name=s,type=string &end\n&column name=i,type=long &end\n'
                               f'&data mode=ascii &end\n1\n"{label}" 42 ! comment\n').encode("ascii")))
  assert run("sdds2stream", source, "-column=s,i", "-noquotes", "-delimiter=:").stdout == label + ":42\n"


@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
def test_ascii_quoted_backslash_runs(tmp_path, suffix, compress):
  """Both token readers must distinguish an escaped quote from the end of a field."""
  source = tmp_path / ("quotes.sdds" + suffix)
  header = ("SDDS1\n&parameter name=p,type=string &end\n"
            "&column name=s,type=string &end\n&column name=label,type=string &end\n"
            "&column name=id,type=long &end\n"
            "&data mode=ascii &end\n")
  for count in (1, 2, 3, 4):
    value = "a b" + "\\" * count + '"c' + "\\" * count
    token = '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'
    # The comment scanner must agree on where the next quoted field starts.
    source.write_bytes(compress((header + f'{token}\n1\n{token} "b ! c" 42 ! comment\n').encode("ascii")))
    assert run("sdds2stream", source, "-parameter=p", "-noquotes").stdout == value + "\n"
    assert run("sdds2stream", source, "-column=s,label,id", "-noquotes", "-delimiter=:").stdout == value + ":b ! c:42\n"


@pytest.mark.parametrize("layout", [
  "&parameter name=p, type=longdouble &end\n&data mode=ascii &end\n{value}\n",
  "&parameter name=p, type=longdouble, fixed_value={value} &end\n&data mode=ascii &end\n",
  "&array name=a, type=longdouble &end\n&data mode=ascii &end\n2\n1 {value}\n",
  "&column name=x, type=longdouble &end\n&data mode=ascii &end\n2\n1\n{value}\n",
  "&column name=x, type=longdouble &end\n&data mode=ascii, fixed_row_count=1 &end\n2\n1\n{value}\n",
], ids=["parameter", "fixed", "array", "column", "auto-recovery"])
def test_ascii_longdouble_range_loss(tmp_path, layout):
  source = tmp_path / "range.sdds"
  exponent = 400 if ctypes.sizeof(ctypes.c_longdouble) == 8 else 6000
  for value in (f"1e{exponent}", f"-1e-{exponent}"):
    source.write_text("SDDS4\n" + layout.format(value=value))
    result = run("sddscheck", source, "-failOnError", "-printErrors", check=False)
    assert result.returncode == 1 and result.stdout.strip() == "corrupted"
    assert "SDDS_LONGDOUBLE value out of range" in result.stderr


def test_ascii_longdouble_valid_extremes(tmp_path):
  source = tmp_path / "valid.sdds"
  header = "SDDS4\n&parameter name=p, type=longdouble &end\n&column name=x, type=longdouble &end\n&data mode=ascii &end\n"
  source.write_text(header + "5e-324\n5\n5e-324\n-0.0\ninf\n-inf\nnan\n")
  assert float(stream(source, "-parameter=p")[0]) > 0
  values = list(map(float, stream(source, "-column=x")))
  assert values[0] > 0 and values[1:4] == [0, math.inf, -math.inf] and math.isnan(values[4])
  if ctypes.sizeof(ctypes.c_longdouble) == 16 and platform.machine().lower() in ("x86_64", "amd64"):
    # x87 has a wider exponent range than double.
    source.write_text(header + "1e400\n1\n-1e-400\n")
    assert Decimal("9e399") < Decimal(stream(source, "-parameter=p")[0]) < Decimal("2e400")
    assert Decimal("-2e-400") < Decimal(stream(source, "-column=x")[0]) < Decimal("-9e-401")


@pytest.mark.skipif(ctypes.sizeof(ctypes.c_longdouble) != 16 or platform.machine().lower() not in ("x86_64", "amd64"),
                    reason="requires padded x87 long doubles")
@pytest.mark.parametrize("suffix,compress", COMPRESSIONS + [(".lzma", lambda b: lzma.compress(b, format=lzma.FORMAT_ALONE))])
@pytest.mark.parametrize("endian,order", [("little", "<"), ("big", ">")])
@pytest.mark.parametrize("column_major", [0, 1])
def test_x87_significand_bytes(tmp_path, monkeypatch, suffix, compress, endian, order, column_major):
  """The last two bytes of a reversed x87 value contain the low significand bits."""
  source = tmp_path / f"extended.sdds{suffix}"
  header = ("SDDS4\n&parameter name=p, type=longdouble &end\n"
            "&array name=a, type=longdouble &end\n&column name=x, type=longdouble &end\n"
            "&column name=y, type=long &end\n"
            f"&data mode=binary, endian={endian}, column_major_order={column_major} &end\n")

  def extended(low):
    raw = struct.pack("<QHxx", (1 << 63) | low, 0x3fff)
    return (raw if endian == "little" else raw[::-1]) + bytes(4)

  one, precise = extended(0), extended(0x1234)
  count = struct.pack(order + "i", 2)
  columns = one + precise + count * 2 if column_major else one + count + precise + count
  source.write_bytes(compress(header.encode() + count + precise + count + one + precise + columns))
  expected = ["1.000000000000000000e+00", "1.000000000000000505e+00"]
  assert stream(source, "-parameter=p") == expected[1:]
  assert stream(source, "-array=a") == expected
  assert stream(source, "-column=x") == expected

  # Compare the exact 80-bit payloads independently of decimal formatting.
  monkeypatch.setenv("SDDS_OUTPUT_ENDIANESS", "little")
  output = tmp_path / "little.sdds"
  run("sddsconvert", source, output, "-binary", "-majorOrder=column")
  page = output.read_bytes()[-96:]
  for offset, low in [(4, 0x1234), (24, 0), (40, 0x1234), (56, 0), (72, 0x1234)]:
    assert page[offset:offset + 10] == struct.pack("<QH", (1 << 63) | low, 0x3fff)


@pytest.mark.skipif(not (IS_WINDOWS or IS_DARWIN_ARM64), reason="requires 64-bit native long doubles")
@pytest.mark.parametrize("suffix,compress", COMPRESSIONS)
@pytest.mark.parametrize("endian,order", [("little", "<"), ("big", ">")])
def test_read_extended_precision_vectors(tmp_path, monkeypatch, suffix, compress, endian, order):
  """An x87 array and column span multiple buffer fills at unaligned offsets."""
  monkeypatch.delenv("SDDS_LONGDOUBLE_64BITS", raising=False)
  source = tmp_path / f"extended.sdds{suffix}"
  header = ("SDDS4\n&array name=a, type=longdouble &end\n"
            "&column name=x, type=longdouble &end\n"
            f"&data mode=binary, endian={endian}, column_major_order=1 &end\n").encode()

  def extended(mantissa, exponent):
    raw = struct.pack("<QHxx", mantissa, exponent)
    return (raw if endian == "little" else raw[::-1]) + bytes(4)

  values = [extended(1 << 63, 0x3fff), extended(3 << 62, 0xc000), extended(5 << 61, 0x4000)]
  count = 17001
  source.write_bytes(compress(header + struct.pack(order + "ii", count, len(values))
                              + b"".join(values) + b"".join(values) * (count // 3)))
  expected = [1.0, -3.0, 2.5]
  assert list(map(float, stream(source, "-array=a"))) == expected
  assert list(map(float, stream(source, "-column=x"))) == expected * (count // 3)


@pytest.mark.skipif(not IS_WINDOWS, reason="native Windows path separators")
def test_windows_positional_filenames(tmp_path, monkeypatch):
  monkeypatch.chdir(tmp_path)
  Path("test").mkdir()
  source = Path("test") / "new.sdds"
  run("sddsmakedataset", source, "-column=x,type=long", "-data=3,4")
  assert source.exists()
  assert stream(source, "-column=x") == ["3", "4"]


@pytest.mark.parametrize("kind,keys", [
  ("long", ("11", "12")), ("string", ("one", "two")),
  ("long64", ("-9223372036854775808", "9223372036854775807")),
])
@pytest.mark.parametrize("ascii_mode", [True, False])
def test_append_merge_group_boundaries(tmp_path, kind, keys, ascii_mode):
  dest, same, other = [tmp_path / name for name in ("dest.sdds", "same.sdds", "other.sdds")]
  for path, key, value in [(dest, keys[0], 1), (same, keys[0], 2), (other, keys[1], 3)]:
    run("sddsmakedataset", path, f"-parameter=key,type={kind}", f"-data={key}",
        "-column=x,type=long", f"-data={value}", *(["-ascii"] if ascii_mode else []))
  run("sddscombine", dest, other, other, same, "-append", "-merge=key")
  assert stream(dest, "-parameter=key", "-noquotes") == [keys[0], keys[1], keys[0]]
  assert stream(dest, "-column=x", "-page=2") == ["3", "3"]


def test_merge_long_double_keys(tmp_path):
  files = [tmp_path / f"page{i}.sdds" for i in range(3)]
  for i, key in enumerate(["1.5", "1.5", "-0.25"]):
    run("sddsmakedataset", files[i], "-parameter=key,type=longdouble", f"-data={key}",
        "-column=x,type=long", f"-data={i}", "-ascii")
  output = tmp_path / "out.sdds"
  run("sddscombine", *files, output, "-merge=key")
  assert stream(output, "-column=x", "-page=1") == ["0", "1"]
  assert stream(output, "-column=x", "-page=2") == ["2"]


@pytest.mark.parametrize("kind,fixed,other", [("long", "11", "12"), ("string", "one", "two")])
@pytest.mark.parametrize("tool", ["sddscombine", "sddsmakedataset"])
@pytest.mark.parametrize("merge", [False, True])
def test_append_rejects_conflicting_fixed_value(tmp_path, kind, fixed, other, tool, merge):
  dest = tmp_path / "dest.sdds"
  dest.write_bytes((f"SDDS1\n&parameter name=key, type={kind}, fixed_value={fixed} &end\n"
                    f"&column name=x, type=long &end\n&data mode=ascii &end\n{1:20d}\n42\n").encode())
  for key in [other, fixed]:
    before = dest.read_bytes()
    fields = [f"-parameter=key,type={kind}", f"-data={key}", "-column=x,type=long", "-data=43"]
    if tool == "sddscombine":
      source = tmp_path / "source.sdds"
      run("sddsmakedataset", source, *fields)
      args = [source, "-append"] + (["-merge=key"] if merge else [])
    else:
      args = ["-append=merge" if merge else "-append", *fields]
    result = run(tool, dest, *args, check=False)
    if key != fixed:
      assert result.returncode == 1 and "fixed" in result.stderr
      assert dest.read_bytes() == before
    else:
      assert result.returncode == 0, result.stderr
      assert stream(dest, "-column=x") == ["42", "43"]


@pytest.mark.parametrize("kind", ["column", "parameter", "array"])
def test_append_rejects_duplicate_names(tmp_path, kind):
  dest = tmp_path / "dest.sdds"
  fields = ["-column=x,type=long", "-data=42"] if kind != "column" else []
  first = [f"-{kind}=a,type=long", "-data=1"]
  run("sddsmakedataset", dest, *fields, *first, f"-{kind}=b,type=long", "-data=2")
  before = dest.read_bytes()
  result = run("sddsmakedataset", dest, "-append", *fields, *first, *first, check=False)
  assert result.returncode == 1
  assert dest.read_bytes() == before


@pytest.mark.parametrize("suffix", ["", ".gz", ".xz"])
@pytest.mark.skipif(not Path("/dev/full").exists(), reason="requires the /dev/full test device")
def test_output_failure_is_reported(tmp_path, suffix):
  """Buffered writes may fail only when the layout is flushed or the stream closes."""
  output = tmp_path / f"full.sdds{suffix}"
  output.symlink_to("/dev/full")
  result = run("sddsmakedataset", output, "-column=x,type=double", "-data=1,2", "-ascii", check=False)
  assert result.returncode > 0
  assert result.stderr


@pytest.mark.skipif(not Path("/dev/full").exists(), reason="requires the /dev/full test device")
@pytest.mark.parametrize("schema", [False, True])
def test_printout_reports_write_failure(tmp_path, schema):
  source = tmp_path / "values.sdds"
  run("sddsmakedataset", source, "-column=x,type=long", "-data=1,2")
  output = tmp_path / "report.csv" if schema else "/dev/full"
  options = ["-spreadsheet=csv,schfile=/dev/full"] if schema else []
  result = run("sddsprintout", source, output, "-columns=x", *options, check=False)
  assert result.returncode > 0
  assert "write" in result.stderr.lower()


@pytest.mark.parametrize("suffix,compress", [("", bytes), (".gz", gzip.compress), (".xz", lzma.compress)])
@pytest.mark.parametrize("endian,order", [("little", "<"), ("big", ">")])
@pytest.mark.parametrize("partial", [1, 3, 4, 11])
def test_partial_binary_row_count_is_not_eof(tmp_path, suffix, compress, endian, order, partial):
  source = tmp_path / f"partial.sdds{suffix}"
  header = ("SDDS6\n&column name=x, type=long &end\n"
            f"&data mode=binary, endian={endian} &end\n").encode()
  first = struct.pack(order + "ii", 1, 42)
  second = struct.pack(order + "iqi", -(2**31), 1, 43)
  source.write_bytes(compress(header + first + second))
  assert stream(source, "-column=x") == ["42", "43"]
  damaged = compress(header + first + second[:partial])
  source.write_bytes(damaged)
  assert run("sddscheck", source, "-failOnError", check=False).returncode > 0
  result = run("sddsconvert", source, "-ascii", "-noWarnings", check=False)
  assert result.returncode > 0
  assert source.read_bytes() == damaged


@pytest.mark.parametrize("endian,order", [("little", "<"), ("big", ">")])
@pytest.mark.parametrize("tail", ["count", "first-row", "skipped-row", "extended"])
def test_merge_checks_the_whole_last_page(tmp_path, endian, order, tail):
  source = tmp_path / "merge.sdds"
  header = ("SDDS6\n&column name=x, type=long &end\n"
            f"&data mode=binary, endian={endian} &end\n").encode()
  first = struct.pack(order + "ii", 1, 42)
  second = {"count": b"\x01", "first-row": struct.pack(order + "i", 1),
            "skipped-row": struct.pack(order + "ii", 2, 43),
            "extended": struct.pack(order + "iqi", -(2**31), 1, 43)}[tail]
  original = header + first + second
  source.write_bytes(original)
  result = run("sddsmakedataset", source, "-append=merge", "-column=x,type=long", "-data=99", check=False)
  if tail == "extended":
    assert result.returncode == 0, result.stderr
    assert source.read_bytes() == header + first + struct.pack(order + "iqii", -(2**31), 2, 43, 99)
    assert stream(source, "-column=x") == ["42", "43", "99"]
  else:
    assert result.returncode > 0
    assert source.read_bytes() == original


@pytest.mark.parametrize("mode", ["-append", "-append=merge"])
@pytest.mark.parametrize("kind", ["column", "parameter", "array"])
def test_append_rejects_mismatched_primitive_types(tmp_path, mode, kind):
  source = tmp_path / "existing.sdds"
  extra = [] if kind == "column" else ["-column=y,type=long", "-data=1"]
  run("sddsmakedataset", source, f"-{kind}=x,type=long", "-data=2", *extra)
  original = source.read_bytes()
  result = run("sddsmakedataset", source, mode, f"-{kind}=x,type=double", "-data=3", *extra, check=False)
  assert result.returncode > 0
  assert f"{kind} types" in result.stderr
  assert source.read_bytes() == original


def test_append_rejects_wrong_array_rank(tmp_path):
  source = tmp_path / "matrix.sdds"
  original = (b"SDDS1\n&array name=x, type=long, dimensions=2 &end\n"
              b"&column name=y, type=long &end\n&data mode=ascii &end\n2 1\n10 20\n1\n42\n")
  source.write_bytes(original)
  result = run("sddsmakedataset", source, "-append", "-array=x,type=long", "-data=3,4",
               "-column=y,type=long", "-data=1", check=False)
  assert result.returncode > 0
  assert "one-dimensional" in result.stderr
  assert source.read_bytes() == original


@pytest.mark.parametrize("suffix,compress", [("", bytes), (".gz", gzip.compress), (".xz", lzma.compress)])
@pytest.mark.parametrize("endian,order", [("little", "<"), ("big", ">")])
def test_sparse_large_discarded_string(tmp_path, suffix, compress, endian, order):
  source, output = tmp_path / ("strings.sdds" + suffix), tmp_path / "sample.sdds"
  header = ("SDDS6\n&column name=s, type=string &end\n"
            f"&data mode=binary, endian={endian} &end\n").encode()
  first = header + struct.pack(order + "ii", 3, 1) + b"a"
  skipped = struct.pack(order + "i", 400000) + b"x" * 400000
  last = struct.pack(order + "i", 1) + b"c"
  source.write_bytes(compress(first + skipped + last))
  run("sddscombine", source, output, "-sparse=2")
  assert stream(output, "-column=s", "-noquotes") == ["a", "c"]
  source.write_bytes(compress(header + struct.pack(order + "ii", 2, 1) + b"a" + skipped[:-1]))
  result = run("sddscombine", source, output, "-sparse=2", "-overWrite", check=False)
  assert result.returncode > 0


@pytest.mark.parametrize("suffix", ["", ".gz"])
def test_sdds6_copy_does_not_declare_inherited_header_lines(tmp_path, suffix):
  """F-001: a copied layout must not declare additional header lines it never writes."""
  source, output = tmp_path / "legacy.sdds", tmp_path / f"enum.sdds{suffix}"
  source.write_text("SDDS1\n&parameter name=gain, type=double &end\n"
                    "&parameter name=offset, type=double &end\n"
                    "&column name=state, type=long &end\n&column name=x, type=double &end\n"
                    "&data mode=ascii, additional_header_lines=1 &end\n"
                    "instrument banner line\n1.5\n2.5\n3\n0 10.0\n1 20.0\n0 30.0\n",
                    encoding="utf8")
  run("sddscast", source, output, "-cast=column,state,long,enum",
      "-enumValues=column,state,0:OFF,1:ON")
  assert [float(v) for v in stream(output, "-parameters=gain,offset")] == [1.5, 2.5]
  assert stream(output, "-rows") == ["3", "rows"]
  assert stream(output, "-columns=state", "-noquotes") == ["OFF", "ON", "OFF"]
  assert [float(v) for v in stream(output, "-columns=x")] == [10.0, 20.0, 30.0]


def lines(path, *args):
  return run("sdds2stream", path, *args).stdout.split("\n")[:-1]


FIXED_WIDTH_ROWS = ['"ab   " 1.234560000000000e+05', '"c d  " -2.500000000000000e+00']


@pytest.mark.parametrize("suffix", ["", ".gz"])
def test_sdds6_output_does_not_declare_field_length(tmp_path, suffix):
  """F-040: fixed-width input copied to SDDS6 ASCII must read back unchanged."""
  source, output = tmp_path / "fixed.sdds", tmp_path / f"enum.sdds{suffix}"
  source.write_text("SDDS1\n&column name=s, type=string, field_length=5 &end\n"
                    "&column name=x, type=double, field_length=10 &end\n"
                    "&column name=state, type=long &end\n"
                    "&data mode=ascii, no_row_counts=1 &end\n"
                    "ab     123456.0 1\nc d        -2.5 0\n", encoding="utf8")
  assert lines(source, "-columns=s,x") == FIXED_WIDTH_ROWS
  run("sddscast", source, output, "-cast=column,state,long,enum",
      "-enumValues=column,state,0:OFF,1:ON")
  assert lines(output, "-columns=s,x") == FIXED_WIDTH_ROWS
  assert lines(output, "-columns=state", "-noquotes") == ["ON", "OFF"]
  if not suffix:
    assert "field_length" not in output.read_text(encoding="utf8").split("&data")[0]


@pytest.mark.parametrize("route", [["-ascii"], ["-binary"]])
def test_sdds6_fixed_width_input_converts_exactly(tmp_path, route):
  """F-040: a fixed-width SDDS6 input written back as ASCII (directly or via binary) keeps its values."""
  source, middle, output = tmp_path / "fixed.sdds", tmp_path / "middle.sdds", tmp_path / "out.sdds"
  source.write_text("SDDS6\n&parameter name=state, type=enum, enum_values=\"0:OFF,10:ON\", fixed_value=10 &end\n"
                    "&column name=x, type=double, field_length=10 &end\n"
                    "&column name=n, type=long, field_length=4 &end\n"
                    "&data mode=ascii &end\n2\n  123456.0  12\n      -2.5-345\n", encoding="utf8")
  expected = ["1.234560000000000e+05 12", "-2.500000000000000e+00 -345"]
  assert lines(source, "-columns=x,n") == expected
  run("sddsconvert", source, middle, *route)
  run("sddsconvert", middle, output, "-ascii")
  assert lines(output, "-columns=x,n") == expected
  assert "field_length" not in output.read_text(encoding="utf8").split("&data")[0]
  run("sddscheck", output)


@pytest.mark.parametrize("mode,pages", [("-append", 2), ("-append=merge", 1)])
def test_append_keeps_byte_order_of_non_native_file(tmp_path, mode, pages):
  """F-005: pages appended to a non-native SDDS1 file must use that file's byte order."""
  native, swapped = tmp_path / "native.sdds", tmp_path / "swapped.sdds"
  run("sddsmakedataset", native, "-column=x,type=double", "-data=1,2,3")
  run("sddsendian", native, swapped)
  run("sddsmakedataset", swapped, mode, "-column=x,type=double", "-data=4,5")
  assert [float(v) for v in stream(swapped, "-columns=x")] == [1, 2, 3, 4, 5]
  assert stream(swapped, "-npages", "-noquotes")[0] == str(pages)


@pytest.mark.parametrize("mode", ["-append", "-append=merge"])
@pytest.mark.parametrize("endian,order,override", [("little", "<", "big"), ("big", ">", "little")])
def test_append_ignores_conflicting_output_byte_order(tmp_path, monkeypatch, mode, endian, order, override):
  source = tmp_path / "existing.sdds"
  header = (f"SDDS1\n!# {endian}-endian\n&column name=x, type=long &end\n"
            "&data mode=binary &end\n").encode()
  source.write_bytes(header + struct.pack(order + "iii", 2, 1, 2))
  monkeypatch.setenv("SDDS_OUTPUT_ENDIANESS", override)
  run("sddsmakedataset", source, mode, "-column=x,type=long", "-data=3")
  expected = (2, 1, 2, 1, 3) if mode == "-append" else (3, 1, 2, 3)
  assert source.read_bytes() == header + struct.pack(order + "i" * len(expected), *expected)


@pytest.mark.parametrize("fit_range", [None, "-fitRange=-5,5"])
def test_lorentzian_fit_column_follows_curve(tmp_path, fit_range):
  """F-035: with -fitRange the fit column used freed, filtered abscissa values."""
  source, output = tmp_path / "lorentzian.sdds", tmp_path / "fit.sdds"
  run("sddssequence", source, "-define=x,type=double", "-sequence=begin=-10,end=10,number=41")
  run("sddsprocess", source, "-noWarnings",
      "-define=column,y,1 2 x 0.5 - 1.5 / sqr 1 + / +,type=double")
  run("sddslorentzianfit", source, output, "-columns=x,y", *([fit_range] if fit_range else []))
  x = [float(v) for v in stream(output, "-columns=x")]
  fit = [float(v) for v in stream(output, "-columns=yFit")]
  assert len(fit) == 41
  expected = [1 + 2 / (1 + ((value - 0.5) / 1.5) ** 2) for value in x]
  assert max(abs(a - b) for a, b in zip(fit, expected)) < 1e-3


TRUNCATED_INPUT_PROGRAMS = {
  "sddshist": ["-dataColumn=y", "-bins=20"],
  "sddsderiv": ["-differentiate=y", "-versus=x"],
  "sddscorrelate": ["-columns=x,y"],
  "sddsrowstats": ["-mean=average,x,y"],
  "sddsoutlier": ["-columns=y", "-stDevLimit=100"],
  "sddssmooth": ["-columns=y"],
  "sddslorentzianfit": ["-columns=x,y"],
  "sddsbreak": ["-rowlimit=400"],
}

TRUNCATED_SEPARATE_OUTPUT = {
  **TRUNCATED_INPUT_PROGRAMS,
  "sddsinterp": ["-columns=x,y", "-atValues=1,2"],
  "sddsfdfilter": ["-columns=x,y", "-lowpass=start=1,end=2"],
  "sddscombine": [],
  "sddsderef": ["-constant=z,columnSource=y,2"],
}


@pytest.fixture
def truncated_pages(tmp_path):
  """Four binary pages of a Lorentzian whose last page is cut short, as a live logger leaves it."""
  page, combined = tmp_path / "page.sdds", tmp_path / "combined.sdds"
  run("sddssequence", page, "-define=x,type=double", "-sequence=begin=-10,end=10,number=400")
  run("sddsprocess", page, "-noWarnings",
      "-define=column,y,1 2 x 0.5 - 1.5 / sqr 1 + / +,type=double")
  run("sddscombine", page, page, page, page, combined)
  assert stream(combined, "-npages", "-noquotes")[0] == "4"
  data = combined.read_bytes()
  truncated = tmp_path / "truncated.sdds"
  truncated.write_bytes(data[:-300])
  return truncated


@pytest.mark.parametrize("program", sorted(TRUNCATED_SEPARATE_OUTPUT))
@pytest.mark.parametrize("suffix", ["", ".gz"])
def test_truncated_input_keeps_complete_output_pages(tmp_path, truncated_pages, program, suffix):
  """F-002: a read error still fails, but the pages already written stay readable."""
  output = tmp_path / f"out.sdds{suffix}"
  result = run(program, truncated_pages, output, *TRUNCATED_SEPARATE_OUTPUT[program], check=False)
  assert result.returncode == 1, result.stderr
  assert result.stderr
  assert stream(output, "-npages", "-noquotes")[0] == "3"


def test_threaded_combine_finalizes_output_on_read_error(tmp_path, truncated_pages):
  output = tmp_path / "out.sdds.gz"
  result = run("sddscombine", truncated_pages, truncated_pages, output, "-threads=2", check=False)
  assert result.returncode == 1, result.stderr
  assert stream(output, "-npages", "-noquotes")[0] == "3"


@pytest.mark.parametrize("program,args", [("sddscollapse", []), ("sddshist2d", ["-columns=x,y"])])
def test_aggregate_read_error_closes_compressed_stream(tmp_path, truncated_pages, program, args):
  output = tmp_path / "out.sdds.gz"
  result = run(program, truncated_pages, output, *args, check=False)
  assert result.returncode == 1, result.stderr
  assert gzip.decompress(output.read_bytes()).startswith(b"SDDS")


def test_matrixop_does_not_replace_truncated_input(tmp_path, truncated_pages):
  before = truncated_pages.read_bytes()
  result = run("sddsmatrixop", truncated_pages, "-transpose", check=False)
  assert result.returncode == 1, result.stderr
  assert truncated_pages.read_bytes() == before
  assert not Path(str(truncated_pages) + "~").exists()


@pytest.mark.parametrize("program", sorted(TRUNCATED_INPUT_PROGRAMS))
def test_truncated_input_never_replaces_file_in_place(tmp_path, truncated_pages, program):
  """F-002: in-place mode must leave the input and its directory untouched on a read error."""
  before = truncated_pages.read_bytes()
  names = sorted(path.name for path in tmp_path.iterdir())
  result = run(program, truncated_pages, *TRUNCATED_INPUT_PROGRAMS[program], check=False)
  assert result.returncode == 1, result.stderr
  assert truncated_pages.read_bytes() == before
  assert sorted(path.name for path in tmp_path.iterdir()) == names


def test_mpfit_compressed_output_is_complete(tmp_path):
  """F-038: sddsmpfit never closed its outputs, so compressed output was left empty."""
  source, output = tmp_path / "line.sdds", tmp_path / "fit.sdds.gz"
  run("sddssequence", source, "-define=x,type=double", "-sequence=begin=0,end=10,number=11")
  run("sddsprocess", source, "-noWarnings", "-define=column,y,x 2 * 1 +,type=double")
  run("sddsmpfit", source, output, "-independent=x", "-dependent=y", "-terms=2")
  assert stream(output, "-rows") == ["11", "rows"]


IN_PLACE_PROGRAMS = {
  "sddsshift": ["-columns=y", "-shift=1"],
  "sddsdigfilter": ["-columns=x,y", "-proportional=2"],
  "elegant2genesis": ["-totalCharge=1e-9", "-slices=10"],
}


@pytest.mark.parametrize("program", sorted(IN_PLACE_PROGRAMS))
def test_in_place_run_replaces_input(tmp_path, program):
  """F-039: given one file name, the result replaces the input and the input is kept as a backup."""
  source = tmp_path / "beam.sdds"
  run("sddssequence", source, "-define=i,type=double", "-sequence=begin=0,end=99,number=100")
  run("sddsprocess", source, "-noWarnings", "-define=column,x,i 1e-6 *,type=double",
      "-define=column,y,i 0.53 * sin 1e-4 *,type=double", "-define=column,xp,i 0.71 * cos 1e-5 *,type=double",
      "-define=column,yp,i 0.29 * cos 1e-5 *,type=double", "-define=column,t,i 1e-15 *,type=double",
      "-define=column,p,1000 i 100 / +,type=double", "-define=column,particleID,i 1 +,type=long")
  (tmp_path / "beam.sdds~").unlink()
  before = source.read_bytes()
  run(program, source, *IN_PLACE_PROGRAMS[program])
  assert sorted(path.name for path in tmp_path.iterdir()) == ["beam.sdds", "beam.sdds~"]
  assert (tmp_path / "beam.sdds~").read_bytes() == before
  assert source.read_bytes() != before
