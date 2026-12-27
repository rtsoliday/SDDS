"""Reject invalid SDDS ASCII values before the toolkit can rewrite them."""

import gzip
import lzma
import subprocess

import pytest

from sdds_test_utils import BIN_DIR

CHECK = BIN_DIR / "sddscheck"
STREAM = BIN_DIR / "sdds2stream"
pytestmark = pytest.mark.skipif(not (CHECK.exists() and STREAM.exists()), reason="SDDS tools not built")
COMPRESS = {"": bytes, ".gz": gzip.compress, ".xz": lzma.compress}
FIXED = (b"SDDS5\n&column name=x,type=long &end\n&column name=y,type=long &end\n"
         b"&data mode=ascii,fixed_row_count=1 &end\n4\n1 11\n2 22\n")
MULTILINE = (b"SDDS5\n&column name=x,type=long &end\n&column name=y,type=long &end\n"
             b"&data mode=ascii,fixed_row_count=1,lines_per_row=2 &end\n4\n1\n11\n2\n22\n")


def check_invalid(path, data, message=None, *, gzip_error=False):
  path.write_bytes(data)
  result = subprocess.run([str(CHECK), str(path), "-failOnError", "-printErrors"], capture_output=True)
  # Some zlib versions detect a damaged stream while reading the header.
  statuses = (b"badHeader", b"corrupted") if gzip_error else (b"corrupted",)
  assert result.returncode == 1 and result.stdout.strip() in statuses, result
  if message is not None:
    assert message in result.stderr


@pytest.mark.parametrize("kind,minimum,maximum", [
  ("short", -32768, 32767), ("ushort", 0, 65535),
  ("long", -2**31, 2**31 - 1), ("ulong", 0, 2**32 - 1),
  ("long64", -2**63, 2**63 - 1), ("ulong64", 0, 2**64 - 1),
])
def test_integer_bounds(tmp_path, kind, minimum, maximum):
  path = tmp_path / "integers.sdds"
  header = f"SDDS5\n&column name=x,type={kind} &end\n&data mode=ascii &end\n".encode()
  path.write_bytes(header + f"2\n{minimum}\n{maximum}\n".encode())
  result = subprocess.run([str(STREAM), str(path), "-column=x"], capture_output=True, check=True)
  assert list(map(int, result.stdout.split())) == [minimum, maximum]
  for value in (minimum - 1, maximum + 1):
    check_invalid(path, header + f"1\n{value}\n".encode(), b"value out of range")


@pytest.mark.parametrize("kind,bad,reason", [
  ("short", "32768", b"out of range"), ("long", "-2147483649", b"out of range"),
  ("float", "1e80", b"out of range"), ("float", "-1e-80", b"out of range"),
  ("double", "-1e400", b"out of range"), ("double", "1e-400", b"out of range"),
  ("longdouble", "1e+", b"Invalid SDDS"), ("double", "1e-", b"Invalid SDDS"),
  ("float", "1.0x", b"Invalid SDDS"), ("ulong64", "1junk", b"Invalid SDDS"),
  ("string", r"abc\000def", b"NUL"), ("string", r"\00tail", b"NUL"),
  ("string", r"abc\400", b"NUL"), ("string", r"abc\380def", b"NUL"),
])
def test_invalid_value_in_all_sections(tmp_path, kind, bad, reason):
  for layout in (
    "&parameter name=x,type={kind} &end\n&data mode=ascii &end\n{bad}\n",
    '&parameter name=x,type={kind},fixed_value="{bad}" &end\n&data mode=ascii &end\n',
    "&array name=x,type={kind} &end\n&data mode=ascii &end\n2\n1 {bad}\n",
    "&column name=x,type={kind} &end\n&data mode=ascii,fixed_row_count=1 &end\n2\n1\n{bad}\n",
  ):
    wire = "SDDS5\n" + layout.format(kind=kind, bad=bad)
    check_invalid(tmp_path / "bad.sdds", wire.encode(), reason)


def test_fixed_width_padding_and_signed_subnormals(tmp_path):
  path = tmp_path / "padding.sdds"
  path.write_bytes(b"SDDS1\n&column name=x,type=short,field_length=5 &end\n"
                   b"&column name=y,type=double &end\n&data mode=ascii &end\n2\n"
                   b"  23 -5e-324\n -42 0.0\n")
  result = subprocess.run([str(STREAM), str(path), "-column=x,y"], capture_output=True, check=True)
  assert list(map(float, result.stdout.split())) == [23, -5e-324, -42, 0]


@pytest.mark.parametrize("layout,token", [("column", "1junk"), ("array", "4294967297")])
def test_invalid_count(tmp_path, layout, token):
  wire = f"SDDS1\n&{layout} name=x,type=long &end\n&data mode=ascii &end\n{token}\n42\n"
  check_invalid(tmp_path / "bad-count.sdds", wire.encode(), b"SDDS_ReadAscii")


def test_fixed_header_is_not_tokenized_twice(tmp_path):
  path = tmp_path / "fixed.sdds"
  path.write_bytes(b'SDDS6\n&parameter name=x,type=string,fixed_value="\\"abc\\" xyz" &end\n'
                   b'&parameter name=y,type=string,fixed_value="abc\r" &end\n'
                   b'&data mode=ascii &end\n')
  result = subprocess.run([str(STREAM), str(path), "-parameter=x,y", "-noquotes", "-delimiter=:"],
                          capture_output=True, check=True)
  assert result.stdout.rstrip(b"\r\n") == b'"abc" xyz:abc\r:'


@pytest.mark.parametrize("dimensions,counts", [(1, "1 2"), (2, "65536 65536")])
def test_invalid_array_shape(tmp_path, dimensions, counts):
  wire = (f"SDDS1\n&array name=x,type=long,dimensions={dimensions} &end\n"
          f"&data mode=ascii &end\n{counts}\n42\n")
  check_invalid(tmp_path / "bad-shape.sdds", wire.encode(), b"Unable to read array")


@pytest.mark.parametrize("kind", ["long", 'enum,enum_values="1:ON,2:OFF"'])
def test_extra_parameter_token(tmp_path, kind):
  wire = f"SDDS6\n&parameter name=p,type={kind} &end\n&data mode=ascii &end\n1 2\n"
  check_invalid(tmp_path / "bad-parameter.sdds", wire.encode(), b"Trailing data")


@pytest.mark.parametrize("extension", COMPRESS)
def test_fixed_row_recovery_rejects_data_after_gap(tmp_path, extension):
  """A gap followed by more data must never silently truncate a page."""
  path = tmp_path / ("gap.sdds" + extension)
  compress = COMPRESS[extension]
  for tail in (b"", b"\n! end\n \t\n", b"3\n\n! incomplete final row\n"):
    path.write_bytes(compress(FIXED + tail))
    result = subprocess.run([str(STREAM), str(path), "-column=x,y"], capture_output=True, check=True)
    assert result.stdout.split() == [b"1", b"11", b"2", b"22"]
  check_invalid(path, compress(FIXED + b" \n! gap\n\n4 44\n"), b"Unexpected data")
  for extra in (b" 4 44\n", b"\n4\n44\n"):
    check_invalid(path, compress(MULTILINE + b"3 33" + extra), b"line layout error")


@pytest.mark.parametrize("damage", ["truncated", "crc"])
@pytest.mark.parametrize("extension", [".gz", ".xz"])
@pytest.mark.parametrize("prefix", [
  FIXED + b"\n",
  FIXED + b"3\n\n",
  MULTILINE + b"3 33\n",
  b"SDDS5\n&parameter name=p,type=long,fixed_value=42 &end\n&data mode=ascii &end\n",
], ids=["blank", "partial", "line-layout", "fixed-parameter"])
def test_ascii_recovery_checks_compressed_trailer(tmp_path, extension, damage, prefix):
  """Trailing comments put the integrity check beyond the first gzip read buffer."""
  path = tmp_path / ("trailer.sdds" + extension)
  wire = bytearray(COMPRESS[extension](prefix + b"!" + b"x" * 65536 + b"\n"))
  path.write_bytes(wire)
  subprocess.run([str(CHECK), str(path), "-failOnError"], capture_output=True, check=True)
  if damage == "truncated":
    wire.pop()
  else:
    wire[-8 if extension == ".gz" else -12] ^= 1  # gzip data CRC or XZ footer CRC
  check_invalid(path, wire, gzip_error=extension == ".gz")


@pytest.mark.parametrize("extension", COMPRESS)
@pytest.mark.parametrize("mode,count", [
  (b"", b"3\n"), (b",fixed_row_count=1", b"100\n"), (b",no_row_counts=1", b""),
], ids=["counted", "fixed", "uncounted"])
def test_ascii_string_requires_closing_quote(tmp_path, extension, mode, count):
  """A final quoted field may lack a newline, but it must have a closing quote."""
  path = tmp_path / ("quote.sdds" + extension)
  compress = COMPRESS[extension]
  prefix = (b"SDDS5\n&column name=x,type=long &end\n&column name=s,type=string &end\n"
            b"&data mode=ascii" + mode + b" &end\n" + count + b'1 "first row"\n2 ""\n3 ')
  path.write_bytes(compress(prefix + br'"last \"word\""'))
  result = subprocess.run([str(STREAM), str(path), "-column=s", "-noquotes"], capture_output=True, check=True)
  assert result.stdout.splitlines() == [b"first row", b"", b'last "word"']
  for partial in (b'"last row', br'"escaped \"', b'"last row\n', br'prefix\\"partial'):
    check_invalid(path, compress(prefix + partial), b"unterminated quote")


def test_ascii_embedded_quotes_after_backslashes(tmp_path):
  """An odd run escapes a quote. An even run leaves the quoted span intact."""
  path = tmp_path / "backslashes.sdds"
  path.write_bytes(b"SDDS5\n&column name=s,type=string &end\n&data mode=ascii &end\n2\n"
                   br'prefix\\\"literal' + b"\n" + br'prefix\\"two words"')
  result = subprocess.run([str(STREAM), str(path), "-column=s", "-noquotes"], capture_output=True, check=True)
  assert result.stdout.splitlines() == [br'prefix\"literal', br'prefix\"two words"']


@pytest.mark.parametrize("kind,prefix", [("parameter", b""), ("array", b"1\n")])
def test_unterminated_ascii_parameter_or_array(tmp_path, kind, prefix):
  header = f"SDDS5\n&{kind} name=s,type=string &end\n&data mode=ascii &end\n".encode()
  check_invalid(tmp_path / "bad.sdds", header + prefix + b'"partial field', b"unterminated quote")


def test_literal_string_fields(tmp_path):
  """Neither whole-line unquoted parameters nor fixed-width columns require tokenization."""
  path = tmp_path / "literal.sdds"
  path.write_bytes(b"SDDS5\n&parameter name=p,type=string &end\n"
                   b"&column name=s,type=string,field_length=4 &end\n&data mode=ascii &end\n"
                   b'plain "text\n1\n"abc\n')
  for option, expected in (("-parameter=p", b'plain "text'), ("-column=s", b'"abc')):
    result = subprocess.run([str(STREAM), str(path), option, "-noquotes"], capture_output=True, check=True)
    assert result.stdout.strip() == expected
