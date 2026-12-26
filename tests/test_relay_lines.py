"""Legacy namelists and complete physical lines in the ASCII data reader."""

import gzip
import lzma
import subprocess

import pytest

from sdds_test_utils import BIN_DIR


CONVERT = BIN_DIR / "sddsconvert"
STREAM = BIN_DIR / "sdds2stream"
pytestmark = pytest.mark.skipif(not (STREAM.exists() and CONVERT.exists()), reason="SDDS tools not built")
HEADER = b"SDDS1\n&column name=s, type=string &end\n&data mode=ascii &end\n"
COMPRESS = {"": bytes, ".gz": gzip.compress, ".xz": lzma.compress}


@pytest.mark.parametrize("extension", COMPRESS)
def test_comments_and_final_line(tmp_path, extension):
  """A continuation of a comment must never become a count or a row."""
  source = tmp_path / ("input.sdds" + extension)
  comment = b"!" + b"c" * 1022 + b"27\n"
  final = b"x" * 1023
  wire = (b"SDDS1\n" + comment + HEADER.split(b"\n", 1)[1] +
          comment + b"2\n" + comment + b"first\n" + comment + final)
  source.write_bytes(COMPRESS[extension](wire))
  result = subprocess.run([str(STREAM), str(source), "-columns=s", "-noquotes"],
                          capture_output=True, check=True)
  assert result.stdout.splitlines() == [b"first", final]


def test_comment_escape_parity(tmp_path):
  source = tmp_path / "input.sdds"
  source.write_bytes(HEADER + b"5\n" + b"\n".join([
    br'abc\!!ignored', br'abc\\!ignored', br'abc\\\!!ignored', br'abc\!\!kept',
    br'"quoted ! and \\"!ignored',
  ]) + b"\n")
  result = subprocess.run([str(STREAM), str(source), "-columns=s", "-noquotes"],
                          capture_output=True, check=True)
  assert result.stdout.splitlines() == [b"abc!", b"abc\\", b"abc\\!", b"abc!!kept", b"quoted ! and \\"]


@pytest.mark.parametrize("payload", [b"a\x00b\nnext\n", b"\x00", b"last\x00tail"])
def test_physical_nul_prevents_in_place_replacement(tmp_path, payload):
  source = tmp_path / "input.sdds"
  original = b"SDDS1\n&parameter name=s, type=string &end\n&data mode=ascii &end\n" + payload
  source.write_bytes(original)
  result = subprocess.run([str(CONVERT), str(source), "-ascii"], capture_output=True)
  assert result.returncode != 0
  assert source.read_bytes() == original


@pytest.mark.parametrize("extension", COMPRESS)
def test_legacy_field_whitespace(tmp_path, extension):
  source = tmp_path / "source.sdds"
  output = tmp_path / ("output.sdds" + extension)
  source.write_bytes(b'SDDS1\n&column name=x, type=long, description="   ", symbol="\t", units=" " &end\n'
                     b'&data mode=ascii &end\n1\n12\n')
  subprocess.run([str(CONVERT), str(source), str(output), "-binary"], capture_output=True, check=True)
  data = {"": bytes, ".gz": gzip.decompress, ".xz": lzma.decompress}[extension](output.read_bytes())
  for field in (b'description="   "', b'symbol="\t"', b'units=" "'):
    assert field in data.split(b"&data", 1)[0]
