"""Numerical checks shared by the bundled and optional matrix backends."""

import subprocess

import pytest

from sdds_test_utils import BIN_DIR


def run(tool, *args):
  if not (BIN_DIR / tool).exists():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)],
                          capture_output=True, text=True, timeout=30)
  assert result.returncode == 0, result.stdout + result.stderr
  return result.stdout


def matrix(path, rows):
  columns = len(rows[0])
  path.write_text("SDDS1\n" + "".join(f"&column name=C{i},type=double &end\n" for i in range(columns)) +
                  "&data mode=ascii &end\n" + str(len(rows)) + "\n" +
                  "\n".join(" ".join(map(str, row)) for row in rows) + "\n", encoding="utf8")
  return path


@pytest.mark.parametrize("rows", [
    [[1, 2], [3, 5], [2, 1]],
    [[1, 3, 2], [2, 5, 1]],
    [[1, 2], [2, 4], [3, 6]],
])
def test_matrix_inverse_reconstructs_rectangular_and_rank_deficient_input(tmp_path, rows):
  source = matrix(tmp_path / "input.sdds", rows)
  inverse, rebuilt = tmp_path / "inverse.sdds", tmp_path / "rebuilt.sdds"
  run("sddsmatrixop", source, inverse, "-invert=minimumSingularValueRatio=1e-12")
  run("sddsmatrixop", source, rebuilt, f"-push={inverse}", "-multiply", f"-push={source}", "-multiply")
  columns = run("sddsquery", rebuilt, "-columnlist").split()
  values = [float(value) for value in run("sdds2stream", rebuilt, "-columns=" + ",".join(columns)).split()]
  assert values == pytest.approx([value for row in rows for value in row], abs=1e-10)


@pytest.mark.parametrize("invert", [False, True])
def test_pseudoinverse_matrix_product_has_expected_values(tmp_path, invert):
  source = matrix(tmp_path / "input.sdds", [[1, 0], [0, 1], [0, 0]])
  # A single multiply page must be reused for every input page.
  source.write_text(source.read_text(encoding="utf8") + "3\n2 0\n0 2\n0 0\n", encoding="utf8")
  multiplier = matrix(tmp_path / "multiply.sdds", [[2, 3]] if invert else [[2, 3], [4, 5], [6, 7]])
  output = tmp_path / "product.sdds"
  run("sddspseudoinverse", source, output, f"-multiplyMatrix={multiplier}" + (",invert" if invert else ""))
  columns = run("sddsquery", output, "-columnlist").split()[1:]
  # An unnamed left multiplier has no label column.
  if invert:
    columns = run("sddsquery", output, "-columnlist").split()
  values = [float(value) for value in run("sdds2stream", output, "-columns=" + ",".join(columns)).split()]
  expected = [2, 3, 0] if invert else [2, 3, 4, 5]
  assert values == pytest.approx(expected + [value / 2 for value in expected], abs=1e-10)
