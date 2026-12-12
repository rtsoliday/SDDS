import subprocess
from pathlib import Path
import pytest

from sdds_test_utils import BIN_DIR
SDDSMATRIXMULT = BIN_DIR / "sddsmatrixmult"
PLAINDATA2SDDS = BIN_DIR / "plaindata2sdds"
SDDS2PLAINDATA = BIN_DIR / "sdds2plaindata"

REQUIRED = [SDDSMATRIXMULT, PLAINDATA2SDDS, SDDS2PLAINDATA]



def create_matrix(tmp_path, name, data, cols):
  text = tmp_path / f"{name}.txt"
  lines = [str(len(data))]
  for i, row in enumerate(data):
    lines.append("r%d %s" % (i, " ".join(str(x) for x in row)))
  text.write_text("\n".join(lines) + "\n")
  sdds = tmp_path / f"{name}.sdds"
  cmd = [
    str(PLAINDATA2SDDS),
    str(text),
    str(sdds),
    "-inputMode=ascii",
    "-separator= ",
    "-column=row,string",
  ]
  cmd.extend([f"-column={c},double" for c in cols])
  subprocess.run(cmd, check=True)
  return sdds


def read_matrix(path, tmp_path, cols):
  out = tmp_path / "matrix.txt"
  cmd = [
    str(SDDS2PLAINDATA),
    str(path),
    str(out),
    *[f"-column={c}" for c in cols],
    "-outputMode=ascii",
    "-separator= ",
    "-noRowCount",
  ]
  subprocess.run(cmd, check=True)
  lines = out.read_text().strip().splitlines()
  return [[float(x) for x in line.split()] for line in lines]


@pytest.mark.skipif(not all(p.exists() for p in REQUIRED), reason="sddsmatrixmult not built")
def test_basic_multiplication(tmp_path):
  a = create_matrix(tmp_path, "a", [[1, 2], [3, 4]], ["a1", "a2"])
  b = create_matrix(tmp_path, "b", [[5, 6], [7, 8]], ["b1", "b2"])
  out = tmp_path / "out.sdds"
  subprocess.run([str(SDDSMATRIXMULT), str(a), str(b), str(out), "-threads=2"], check=True)
  result = read_matrix(out, tmp_path, ["b1", "b2"])
  assert result == [[19.0, 22.0], [43.0, 50.0]]


@pytest.mark.skipif(not all(p.exists() for p in REQUIRED), reason="sddsmatrixmult not built")
def test_commute(tmp_path):
  a = create_matrix(tmp_path, "a", [[1, 2], [3, 4]], ["a1", "a2"])
  b = create_matrix(tmp_path, "b", [[5, 6], [7, 8]], ["b1", "b2"])
  out = tmp_path / "out.sdds"
  subprocess.run([str(SDDSMATRIXMULT), "-commute", str(a), str(b), str(out)], check=True)
  result = read_matrix(out, tmp_path, ["a1", "a2"])
  assert result == [[23.0, 34.0], [31.0, 46.0]]


@pytest.mark.skipif(not all(p.exists() for p in REQUIRED), reason="sddsmatrixmult not built")
def test_commute_keeps_in_place_target(tmp_path):
  a = create_matrix(tmp_path, "a", [[1, 2], [3, 4]], ["a1", "a2"])
  b = create_matrix(tmp_path, "b", [[5, 6], [7, 8]], ["b1", "b2"])
  original_a, original_b = a.read_bytes(), b.read_bytes()
  subprocess.run([str(SDDSMATRIXMULT), str(a), str(b), "-commute"], check=True)
  assert b.read_bytes() == original_b
  assert Path(str(a) + "~").read_bytes() == original_a
  assert read_matrix(a, tmp_path, ["a1", "a2"]) == [[23.0, 34.0], [31.0, 46.0]]


@pytest.mark.skipif(not SDDSMATRIXMULT.exists(), reason="sddsmatrixmult not built")
@pytest.mark.parametrize("options", [[], ["-commute"], ["-reuse"], ["-commute", "-reuse"]],
                         ids=["normal", "commute", "reuse", "commute-reuse"])
@pytest.mark.parametrize("empty", ["first", "second", "both"])
def test_empty_matrix_preserves_inputs(tmp_path, empty, options):
  a, b = tmp_path / "a.sdds", tmp_path / "b.sdds"
  header = "SDDS1\n&column name=x, type=double &end\n&data mode=ascii &end\n"
  a.write_text(header + ("1\n2\n" if empty == "second" else ""))
  b.write_text(header + ("1\n3\n" if empty == "first" else ""))
  originals = {path: path.read_bytes() for path in (a, b)}
  result = subprocess.run([str(SDDSMATRIXMULT), str(a), str(b), *options], capture_output=True, text=True)
  assert result.returncode > 0
  assert "empty matrix input" in result.stderr
  assert {path: path.read_bytes() for path in tmp_path.iterdir()} == originals


@pytest.mark.skipif(not SDDSMATRIXMULT.exists(), reason="sddsmatrixmult not built")
def test_empty_matrix_preserves_existing_output(tmp_path):
  a, b, out = (tmp_path / name for name in ("a.sdds", "b.sdds", "out.sdds"))
  header = "SDDS1\n&column name=x, type=double &end\n&data mode=ascii &end\n"
  a.write_text(header + "1\n2\n")
  b.write_text(header)
  out.write_bytes(b"previous output")
  result = subprocess.run([str(SDDSMATRIXMULT), str(a), str(b), str(out)], capture_output=True)
  assert result.returncode > 0
  assert out.read_bytes() == b"previous output"


@pytest.mark.skipif(not all(p.exists() for p in REQUIRED), reason="sddsmatrixmult not built")
def test_ascii_verbose_and_major_order(tmp_path):
  a = create_matrix(tmp_path, "a", [[1, 0], [0, 1]], ["a1", "a2"])
  b = create_matrix(tmp_path, "b", [[2, 3], [4, 5]], ["b1", "b2"])
  out = tmp_path / "ascii.sdds"
  result = subprocess.run(
    [str(SDDSMATRIXMULT), str(a), str(b), str(out), "-ascii", "-verbose", "-majorOrder=column"],
    capture_output=True,
    text=True,
    check=True,
  )
  assert "Using page" in result.stderr
  assert out.read_text().startswith("SDDS")
  matrix = read_matrix(out, tmp_path, ["b1", "b2"])
  assert matrix == [[2.0, 3.0], [4.0, 5.0]]


@pytest.mark.skipif(not all(p.exists() for p in REQUIRED), reason="sddsmatrixmult not built")
def test_reuse_last_page(tmp_path):
  a = create_matrix(tmp_path, "a", [[1, 2], [3, 4]], ["a1", "a2"])
  b = create_matrix(tmp_path, "b", [[5, 6], [7, 8]], ["b1", "b2"])
  out = tmp_path / "reuse.sdds"
  subprocess.run([str(SDDSMATRIXMULT), "-reuse", str(a), str(b), str(out)], check=True)
  result = read_matrix(out, tmp_path, ["b1", "b2"])
  assert result == [[19.0, 22.0], [43.0, 50.0]]
