import subprocess
from pathlib import Path
import pytest

from sdds_test_utils import BIN_DIR
SDDSINTERP = BIN_DIR / "sddsinterp"
PLAINDATA2SDDS = BIN_DIR / "plaindata2sdds"
SDDSPRINTOUT = BIN_DIR / "sddsprintout"

REQUIRED_TOOLS = [SDDSINTERP, PLAINDATA2SDDS, SDDSPRINTOUT]
pytestmark = pytest.mark.skipif(
  not all(tool.exists() for tool in REQUIRED_TOOLS),
  reason="sdds tools not built",
)


def create_input_sdds(tmp_path):
  x_vals = [0, 1, 3]
  y_vals = [0, 2, 6]
  plain = tmp_path / "input.txt"
  plain.write_text("\n".join(f"{x} {y}" for x, y in zip(x_vals, y_vals)) + "\n")
  sdds = tmp_path / "input.sdds"
  subprocess.run(
    [
      str(PLAINDATA2SDDS),
      str(plain),
      str(sdds),
      "-column=x,double",
      "-column=y,double",
      "-inputMode=ascii",
      "-outputMode=ascii",
      "-noRowCount",
    ],
    check=True,
  )
  return sdds


def read_output(path):
  result = subprocess.run(
    [
      str(SDDSPRINTOUT),
      str(path),
      "-columns=x",
      "-columns=y",
      "-noTitle",
    ],
    capture_output=True,
    text=True,
    check=True,
  )
  xs, ys = [], []
  for line in result.stdout.strip().splitlines():
    parts = line.split()
    if len(parts) == 2:
      try:
        xs.append(float(parts[0]))
        ys.append(float(parts[1]))
      except ValueError:
        pass
  return xs, ys


def create_values_sdds(values, tmp_path):
  plain = tmp_path / "values.txt"
  plain.write_text("\n".join(str(v) for v in values) + "\n")
  sdds = tmp_path / "values.sdds"
  subprocess.run(
    [
      str(PLAINDATA2SDDS),
      str(plain),
      str(sdds),
      "-column=x,double",
      "-inputMode=ascii",
      "-outputMode=ascii",
      "-noRowCount",
    ],
    check=True,
  )
  return sdds


def test_at_values(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "at.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-atValues=0.5,2.5",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([0.5, 2.5])
  assert y == pytest.approx([1.0, 5.0])


def test_sequence(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "seq.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-sequence=4",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([0, 1, 2, 3])
  assert y == pytest.approx([0, 2, 4, 6])


def test_equispaced(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "eq.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-equispaced=0.5",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([0, 0.5, 1, 1.5, 2, 2.5, 3])
  assert y == pytest.approx([0, 1, 2, 3, 4, 5, 6])


def test_fillin(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "fill.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-fillIn",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([0, 1, 2, 3])
  assert y == pytest.approx([0, 2, 4, 6])


def test_file_values(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  values = create_values_sdds([0.5, 2.5], tmp_path)
  output = tmp_path / "file.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      f"-fileValues={values},column=x",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([0.5, 2.5])
  assert y == pytest.approx([1.0, 5.0])


@pytest.mark.skipif(not (BIN_DIR / "sdds2stream").exists(), reason="sdds2stream not built")
@pytest.mark.parametrize("mode", ["", ",parallelPages"], ids=["sequential", "parallel"])
def test_file_values_with_no_input_pages(tmp_path, mode):
  source, output = tmp_path / "empty.sdds", tmp_path / "out.sdds"
  source.write_text("SDDS1\n&column name=x, type=double &end\n&column name=y, type=double &end\n&data mode=ascii &end\n")
  values = create_values_sdds([0.5, 2.5], tmp_path)
  subprocess.run([str(SDDSINTERP), str(source), str(output), "-columns=x,y",
                  f"-fileValues={values},column=x{mode}"], check=True)
  count = subprocess.run([str(BIN_DIR / "sdds2stream"), str(output), "-npages"],
                         check=True, capture_output=True, text=True)
  assert count.stdout.split()[0] == "0"


def test_file_values_read_error(tmp_path):
  source = create_input_sdds(tmp_path)
  values, output = tmp_path / "points.sdds", tmp_path / "out.sdds"
  values.write_text("SDDS1\n&column name=x, type=double &end\n&data mode=ascii &end\n1\n0.5\n2\n1.5\n")
  result = subprocess.run([str(SDDSINTERP), str(source), str(output), "-columns=x,y",
                           f"-fileValues={values},column=x"], capture_output=True)
  assert result.returncode > 0
  assert result.stderr
  assert read_output(output) == ([0.5], [1.0])


def test_printout_and_force_monotonic(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "printout.sdds"
  result = subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-sequence=4",
      "-printout=bare,stdout",
      "-forceMonotonic=increasing",
      "-majorOrder=column",
    ],
    capture_output=True,
    text=True,
    check=True,
  )
  assert "0 0" in result.stdout or "0.000000" in result.stdout
  x, y = read_output(output)
  assert x == pytest.approx([0, 1, 2, 3])
  assert y == pytest.approx([0, 2, 4, 6])


def test_below_and_above_range_controls(tmp_path):
  input_sdds = create_input_sdds(tmp_path)
  output = tmp_path / "range.sdds"
  subprocess.run(
    [
      str(SDDSINTERP),
      str(input_sdds),
      str(output),
      "-columns=x,y",
      "-atValues=-1,0.5,4",
      "-belowRange=value=-9,warn",
      "-aboveRange=value=99,warn",
    ],
    check=True,
  )
  x, y = read_output(output)
  assert x == pytest.approx([-1, 0.5, 4])
  assert y == pytest.approx([-9, 1, 99])
