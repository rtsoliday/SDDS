"""Regressions for the SDDS 6.0.0 release-audit blockers."""

import gzip
import lzma
import struct
import subprocess
from pathlib import Path

import pytest

from sdds_test_utils import BIN_DIR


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
