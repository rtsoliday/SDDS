"""Reject invalid SDDS ASCII values before the toolkit can rewrite them."""

import subprocess

import pytest

from sdds_test_utils import BIN_DIR

CHECK = BIN_DIR / "sddscheck"
STREAM = BIN_DIR / "sdds2stream"
pytestmark = pytest.mark.skipif(not (CHECK.exists() and STREAM.exists()), reason="SDDS tools not built")


def check_invalid(path, data, message):
  path.write_bytes(data)
  result = subprocess.run([str(CHECK), str(path), "-failOnError", "-printErrors"], capture_output=True)
  assert result.returncode == 1 and result.stdout.strip() == b"corrupted", result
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
