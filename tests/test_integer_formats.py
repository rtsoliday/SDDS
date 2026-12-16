"""Integers are shown correctly if the length in their format differs from the data type.

Columns of type long with format_string="%ld" are common.  printf then read 8 bytes of a 4-byte
value, and showed -1 as 4294967295.  With "%d" for long64, large values lost their upper half.
"""
import subprocess

import pytest

from sdds_test_utils import BIN_DIR

TOOLS = [BIN_DIR / name for name in ("sdds2stream", "sddsprintout", "sddsprocess")]
pytestmark = pytest.mark.skipif(not all(tool.exists() for tool in TOOLS), reason="SDDS tools not built")

COLUMNS = [
  ("long", "%ld", "-1"),
  ("long", "%d", "-1"),
  ("long", "%hd", "-70000"),
  ("ulong", "%lu", "4294967295"),
  ("long64", "%d", "-5000000000"),
  ("long64", "%ld", "-5000000000"),
  ("ulong64", "%u", "5000000000"),
  ("short", "%hd", "-1"),
  ("ushort", "%hu", "65535"),
]
VALUES = [value for _, _, value in COLUMNS]


@pytest.fixture
def source(tmp_path):
  path = tmp_path / "integers.sdds"
  header = ["SDDS5", '&parameter name=p, type=long, format_string="%ld", &end']
  header += [f'&column name=c{i}, type={kind}, format_string="{form}", &end' for i, (kind, form, _) in enumerate(COLUMNS)]
  path.write_text("\n".join(header + ["&data mode=ascii, &end", "-3", "1", " ".join(VALUES)]) + "\n")
  return path


def run(tool, *args):
  return subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True, text=True, check=True).stdout


def test_sdds2stream(source):
  names = ",".join(f"c{i}" for i in range(len(COLUMNS)))
  assert run("sdds2stream", source, f"-columns={names}").split() == VALUES
  assert run("sdds2stream", source, "-parameters=p").split() == ["-3"]


def test_sddsprintout(source):
  assert run("sddsprintout", source, "-columns=c*", "-noTitle", "-noLabels", "-width=200").split() == VALUES
  assert run("sddsprintout", source, "-parameters=p", "-noTitle").split() == ["p", "=", "-3"]
  assert run("sddsprintout", source, "-columns=c4,format=%d", "-noTitle", "-noLabels").split() == [VALUES[4]]


def test_sddsprocess_print(source, tmp_path):
  output = tmp_path / "output.sdds"
  options = [f"-print=column,s{i},<{form}>,c{i}" for i, (_, form, _) in enumerate(COLUMNS)]
  run("sddsprocess", source, output, *options, "-print=column,several,%6ld|%-4ld|%d%%,c0,p,c4",
      "-print=parameter,text,%ld,p", "-print=parameter,padded,%%%05ld,p")
  names = ",".join(f"s{i}" for i in range(len(COLUMNS)))
  assert run("sdds2stream", output, f"-columns={names}").split() == [f"<{value}>" for value in VALUES]
  assert run("sdds2stream", output, "-columns=several").rstrip("\n").strip('"') == "    -1|-3  |-5000000000%"
  assert run("sdds2stream", output, "-parameters=text,padded").split() == ["-3", "%-0003"]


@pytest.mark.parametrize("kind,source_name", [("column", "c0"), ("parameter", "p")])
def test_sddsprocess_print_refuses_too_long_results(source, tmp_path, kind, source_name):
  """The result can have 1023 characters."""
  for width, okay in ((1023, True), (1024, False), (20000, False)):
    output = tmp_path / f"{width}.sdds"
    result = subprocess.run([str(BIN_DIR / "sddsprocess"), str(source), str(output), f"-print={kind},text,%{width}ld,{source_name}"],
                            capture_output=True, text=True)
    assert (result.returncode == 0) == okay, result.stderr
    if okay:
      assert run("sdds2stream", output, f"-{kind}s=text").split()[-1].strip('"') == ("-1" if kind == "column" else "-3")
    else:
      assert "Print output buffer too small" in result.stderr
