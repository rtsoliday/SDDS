"""Regressions for SDDS 6.0.0 toolkit fixes: sddscast, sddsgroupedenvelope, sddspseudoinverse,
hdf2sdds, sddssort and sddsprintout (findings F-009, F-013 and F-034)."""

import re
import shutil
import subprocess

import pytest

from sdds_test_utils import BIN_DIR


def run(tool, *args, check=True, cwd=None):
  if not (BIN_DIR / tool).exists():
    pytest.skip(f"{tool} not built")
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], capture_output=True, text=True,
                          encoding="utf8", errors="replace", timeout=60, cwd=cwd)
  if check:
    assert result.returncode == 0, result.stdout + result.stderr
  return result


def stream(path, *args):
  return run("sdds2stream", path, *args).stdout.split()


def field_type(path, name, kind="column"):
  """Type of a column or parameter, from the tables that sddsquery prints."""
  section = None
  for line in run("sddsquery", path).stdout.splitlines():
    if re.match(r"\d+ columns of data:", line):
      section = "column"
    elif re.match(r"\d+ parameters:", line):
      section = "parameter"
    elif re.match(r"\d+ arrays", line):
      section = "array"
    fields = line.split()
    if section == kind and len(fields) > 4 and fields[0] == name:
      return fields[4 if kind == "column" else 3]
  raise AssertionError(f"{kind} {name} not found in {path}")


# ---------------------------------------------------------------- F-009: sddscast type names

@pytest.fixture
def cast_source(tmp_path):
  source = tmp_path / "cast.sdds"
  source.write_text("SDDS1\n&parameter name=p, type=long &end\n&column name=x, type=double &end\n"
                    "&column name=k, type=long &end\n&data mode=ascii &end\n7\n3\n1.5 0\n2.5 1\n3.5 0\n")
  return source


@pytest.mark.parametrize("args", [
    ["-cast=column,x,double,Float"],
    ["-cast=column,x,Double,FLOAT"],
    ["-noWarnings", "-cast=column,x,DOUBLE,float"],
    ["-noWarnings", "-cast=column,x,*,Float"],
    ["-cast=column,x,double,float"],
])
def test_cast_type_names_ignore_case(tmp_path, cast_source, args):
  """F-009: -cast=column,x,double,Float used to warn, exit 0 and leave x as double."""
  output = tmp_path / "out.sdds"
  result = run("sddscast", cast_source, output, *args)
  assert "unsupported" not in result.stderr and "does not match" not in result.stderr
  assert field_type(output, "x") == "float"
  assert [float(value) for value in stream(output, "-columns=x")] == [1.5, 2.5, 3.5]


def test_cast_parameter_and_enum_type_names_ignore_case(tmp_path, cast_source):
  output = tmp_path / "out.sdds"
  run("sddscast", cast_source, output, "-cast=parameter,p,LONG,Short", "-cast=column,k,Long,ENUM",
      "-enumValues=column,k,0:OFF,1:ON")
  assert field_type(output, "p", "parameter") == "short"
  assert field_type(output, "k") == "enum"
  assert stream(output, "-columns=k", "-noquotes") == ["OFF", "ON", "OFF"]


@pytest.mark.parametrize("cast", ["column,x,double,Flaot", "column,x,double,flt", "column,x,dbl,float",
                                  "column,x,double;float,float", "parameter,p,Integer,double"])
@pytest.mark.parametrize("quiet", [False, True])
def test_invalid_cast_type_names_are_errors(tmp_path, cast_source, cast, quiet):
  """F-009: a type name that is not valid in any case is an error (exit 1), even with -noWarnings."""
  output = tmp_path / "out.sdds"
  result = run("sddscast", cast_source, output, *(["-noWarnings"] if quiet else []), f"-cast={cast}",
               check=False)
  assert result.returncode == 1, result.stderr
  assert "type" in result.stderr.lower()
  assert not output.exists()


# ---------------------------------------------------------------- F-013: sddsgroupedenvelope -groupValue

def write_group_file(path, pages, columns):
  """pages: list of (group, rows); every page has parameter Group and the given double columns."""
  lines = ["SDDS1", "&parameter name=Group, type=string &end"]
  lines += [f"&column name={name}, type=double &end" for name in columns]
  lines.append("&data mode=ascii &end")
  for group, rows in pages:
    lines += [group, str(len(rows))] + [" ".join(map(str, row)) for row in rows]
  path.write_text("\n".join(lines) + "\n")


def envelope(input_dir, output, threads, *args, check=True):
  return run("sddsgroupedenvelope", "-inputDir", input_dir, "-pattern=test-*.sdds", "-groupBy=Group",
             "-copy=x", "-mean=y", f"-threads={threads}", "-output", output, *args, check=check)


@pytest.mark.parametrize("threads", [1, 2])
@pytest.mark.parametrize("other_pages", [[("C", [[5], [6]])], [("A", [])]])
def test_group_value_ignores_files_without_the_copy_column(tmp_path, threads, other_pages):
  """F-013: a file lacking the -copy column is fine if none of its pages is used."""
  input_dir, output = tmp_path / "input", tmp_path / "envelope.sdds"
  input_dir.mkdir()
  write_group_file(input_dir / "test-01.sdds", [("A", [[1, 10], [2, 20]]), ("B", [[1, 30], [2, 40]])],
                   ["x", "y"])
  write_group_file(input_dir / "test-02.sdds", [("A", [[3, 14], [4, 22]]), ("B", [[3, 0], [4, 0]])],
                   ["x", "y"])
  write_group_file(input_dir / "test-03.sdds", other_pages, ["y"])
  envelope(input_dir, output, threads, "-groupValue", "A")
  assert stream(output, "-parameters=Group") == ["A"]
  assert [float(value) for value in stream(output, "-columns=x")] == [1, 2]
  assert [float(value) for value in stream(output, "-columns=yMean")] == [12, 21]


@pytest.mark.parametrize("threads", [1, 2])
@pytest.mark.parametrize("group_value", [[], ["-groupValue", "A"]])
def test_file_without_the_copy_column_that_is_used_is_an_error(tmp_path, threads, group_value):
  input_dir, output = tmp_path / "input", tmp_path / "envelope.sdds"
  input_dir.mkdir()
  write_group_file(input_dir / "test-01.sdds", [("A", [[1, 10], [2, 20]])], ["x", "y"])
  write_group_file(input_dir / "test-02.sdds", [("A", [[5], [6]])], ["y"])
  result = envelope(input_dir, output, threads, *group_value, check=False)
  assert result.returncode != 0
  assert "copy column x" in result.stderr and "test-02.sdds" in result.stderr
  assert not output.exists()


# ---------------------------------------------------------------- F-013: sddspseudoinverse -newColumnNames

@pytest.fixture
def response(tmp_path):
  source = tmp_path / "resp.sdds"
  run("sddsmakedataset", source, "-column=BPM,type=string", "-data=B1,B2,B3,B4,B5",
      "-column=C1,type=double", "-data=1,2,0.5,0.3,0.1", "-column=C2,type=double", "-data=0.2,1,2,0.4,0.6",
      "-column=C3,type=double", "-data=0.3,0.1,1,2,0.7")
  return source


def multiply_file(path, label=None):
  labels = [f"-column={label},type=string", "-data=R1,R2"] if label else []
  run("sddsmakedataset", path, *labels, "-column=n1,type=double", "-data=1,0", "-column=n2,type=double",
      "-data=0,1", "-column=n3,type=double", "-data=1,1")
  return path


@pytest.mark.parametrize("quiet", [False, True])
def test_new_column_names_with_inverted_multiply_and_no_row_labels(tmp_path, response, quiet):
  """F-013: in 5.12 this gave the product with a blank BPM column; 6.0 exited with an unclear error."""
  multiply = multiply_file(tmp_path / "mult.sdds")
  plain, named = tmp_path / "plain.sdds", tmp_path / "named.sdds"
  run("sddspseudoinverse", response, plain, f"-multiplyMatrix={multiply},invert")
  result = run("sddspseudoinverse", response, named, f"-multiplyMatrix={multiply},invert",
               "-newColumnNames=BPM", *(["-noWarnings"] if quiet else []))
  assert ("BPM" in result.stderr) != quiet
  assert stream(named, "-columns=BPM", "-noquotes") == []
  assert stream(named, "-rows") == ["2", "rows"]
  assert run("sddsquery", named, "-columnlist").stdout.split() == ["BPM", "B1", "B2", "B3", "B4", "B5"]
  for name in ("B1", "B3", "B5"):
    assert stream(named, f"-columns={name}") == stream(plain, f"-columns={name}")


@pytest.mark.parametrize("label", ["BPM", "Name"])
def test_new_column_names_with_inverted_multiply_and_row_labels(tmp_path, response, label):
  multiply = multiply_file(tmp_path / "mult.sdds", label)
  output = tmp_path / "out.sdds"
  result = run("sddspseudoinverse", response, output, f"-multiplyMatrix={multiply},invert", "-newColumnNames=BPM")
  assert not result.stderr
  assert run("sddsquery", output, "-columnlist").stdout.split() == ["BPM", "B1", "B2", "B3", "B4", "B5"]
  assert stream(output, "-columns=BPM", "-noquotes") == ["R1", "R2"]


def test_multiply_without_invert_keeps_old_column_names(tmp_path, response):
  multiply, output = tmp_path / "mult.sdds", tmp_path / "out.sdds"
  run("sddsmakedataset", multiply, "-column=m1,type=double", "-data=1,0,0,1,0", "-column=m2,type=double",
      "-data=0,1,0,0,1")
  run("sddspseudoinverse", response, output, f"-multiplyMatrix={multiply}", "-newColumnNames=BPM")
  assert stream(output, "-columns=OldColumnNames", "-noquotes") == ["C1", "C2", "C3"]
  assert run("sddsquery", output, "-columnlist").stdout.split() == ["OldColumnNames", "m1", "m2"]


# ---------------------------------------------------------------- F-034: hdf2sdds one-dimensional datasets

@pytest.fixture
def mixed_hdf(tmp_path):
  """An HDF5 group with double, long, string and 1-byte integer (character) datasets."""
  source, hdf = tmp_path / "mixed.sdds", tmp_path / "mixed.h5"
  source.write_text("SDDS1\n&column name=d, type=double &end\n&column name=name, type=string &end\n"
                    "&column name=n, type=long &end\n&column name=c, type=character &end\n"
                    "&data mode=ascii &end\n3\n1.5 a 1 x\n2.5 b 2 y\n3.5 c 3 z\n")
  run("sdds2hdf", source, hdf)
  return hdf


def test_unsupported_datasets_are_skipped_with_a_warning(tmp_path, mixed_hdf):
  output = tmp_path / "out.sdds"
  result = run("hdf2sdds", mixed_hdf, output, "-group=/page1/columns")
  assert re.search(r"warning.*\bname\b", result.stderr, re.IGNORECASE)
  assert re.search(r"warning.*\bc\b", result.stderr, re.IGNORECASE)
  assert sorted(run("sddsquery", output, "-columnlist").stdout.split()) == ["d", "n"]
  assert [float(value) for value in stream(output, "-columns=d")] == [1.5, 2.5, 3.5]
  assert stream(output, "-columns=n") == ["1", "2", "3"]


@pytest.mark.parametrize("dataset", ["name", "c"])
def test_unsupported_dataset_requested_by_name_is_an_error(tmp_path, mixed_hdf, dataset):
  output = tmp_path / "out.sdds"
  result = run("hdf2sdds", mixed_hdf, output, "-group=/page1/columns", f"-dataset={dataset}", check=False)
  assert result.returncode == 1
  assert dataset in result.stderr and "unsupported" in result.stderr
  assert not output.exists()


def test_group_with_only_unsupported_datasets_is_an_error(tmp_path):
  source, hdf, output = tmp_path / "s.sdds", tmp_path / "s.h5", tmp_path / "out.sdds"
  source.write_text("SDDS1\n&column name=name, type=string &end\n&data mode=ascii &end\n2\na\nb\n")
  run("sdds2hdf", source, hdf)
  result = run("hdf2sdds", hdf, output, "-group=/page1/columns", check=False)
  assert result.returncode == 1
  assert "name" in result.stderr
  assert not output.exists()


@pytest.fixture
def numeric_hdf(tmp_path):
  source, hdf = tmp_path / "num.sdds", tmp_path / "num.h5"
  source.write_text("SDDS1\n&column name=d, type=double &end\n&column name=n, type=long &end\n"
                    "&data mode=ascii &end\n3\n1.5 1\n2.5 2\n3.5 3\n")
  run("sdds2hdf", source, hdf)
  return hdf


@pytest.mark.skipif(not shutil.which("h5copy"), reason="HDF5 h5copy tool not installed")
@pytest.mark.parametrize("name", ["my data", "Index"])
def test_invalid_column_name_is_a_clean_error(tmp_path, numeric_hdf, name):
  """F-034: an invalid name (or one clashing with -withIndex) used to leave a 0-byte output file."""
  hdf, output = tmp_path / "names.h5", tmp_path / "out.sdds"
  subprocess.run(["h5copy", "-p", "-i", str(numeric_hdf), "-o", str(hdf), "-s", "/page1/columns/d",
                  "-d", f"/page1/columns/{name}"], check=True, capture_output=True)
  result = run("hdf2sdds", hdf, output, "-group=/page1/columns", "-withIndex", check=False)
  assert result.returncode == 1
  assert name in result.stderr
  assert not output.exists()


@pytest.mark.skipif(not shutil.which("h5import"), reason="HDF5 h5import tool not installed")
@pytest.mark.parametrize("output_class,expected_type", [("IN", "long64"), ("UIN", "ulong64")])
def test_64_bit_integer_datasets_are_converted(tmp_path, numeric_hdf, output_class, expected_type):
  hdf, output = tmp_path / "big.h5", tmp_path / "out.sdds"
  shutil.copy(numeric_hdf, hdf)
  (tmp_path / "big.txt").write_text("5000000000 3 7\n")
  (tmp_path / "big.cfg").write_text("PATH /page1/columns/big\nINPUT-CLASS TEXTIN\nINPUT-SIZE 64\nRANK 1\n"
                                    f"DIMENSION-SIZES 3\nOUTPUT-CLASS {output_class}\nOUTPUT-SIZE 64\n"
                                    "OUTPUT-ARCHITECTURE NATIVE\n")
  subprocess.run(["h5import", str(tmp_path / "big.txt"), "-c", str(tmp_path / "big.cfg"), "-o", str(hdf)],
                 check=True, capture_output=True)
  run("hdf2sdds", hdf, output, "-group=/page1/columns")
  assert field_type(output, "big") == expected_type
  assert stream(output, "-columns=big") == ["5000000000", "3", "7"]


@pytest.mark.skipif(not shutil.which("h5import"), reason="HDF5 h5import tool not installed")
@pytest.mark.parametrize("grid", ["zgrid", "agrid"])
def test_group_mixing_ranks_converts_its_one_dimensional_datasets(tmp_path, numeric_hdf, grid):
  """F-034: a 2-D dataset after the 1-D ones gave "unable to convert HDF file of 1 dimensions".  When the
  2-D dataset is the group's first object, the multidimensional converter still takes it, as in 5.12."""
  hdf, output = tmp_path / "mixed.h5", tmp_path / "out.sdds"
  shutil.copy(numeric_hdf, hdf)
  (tmp_path / "grid.txt").write_text("1 2 3\n4 5 6\n")
  (tmp_path / "grid.cfg").write_text(f"PATH /page1/columns/{grid}\nINPUT-CLASS TEXTFP\nRANK 2\n"
                                     "DIMENSION-SIZES 2 3\nOUTPUT-CLASS FP\nOUTPUT-SIZE 64\n")
  subprocess.run(["h5import", str(tmp_path / "grid.txt"), "-c", str(tmp_path / "grid.cfg"), "-o", str(hdf)],
                 check=True, capture_output=True)
  result = run("hdf2sdds", hdf, output, "-group=/page1/columns", check=False)
  if grid == "zgrid":
    assert result.returncode == 0, result.stderr
    assert re.search(r"warning: skipping 2-dimensional dataset zgrid", result.stderr)
    assert sorted(run("sddsquery", output, "-columnlist").stdout.split()) == ["d", "n"]
  else:
    assert "skipping" not in result.stderr


# ---------------------------------------------------------------- F-034: sddssort missing column

@pytest.mark.parametrize("columns", [["-column=Nope"], ["-column=x", "-column=Nope,decr"]])
def test_sort_missing_column_error_names_the_column(tmp_path, columns):
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  run("sddsmakedataset", source, "-column=x,type=double", "-data=3,1,2")
  result = run("sddssort", source, output, *columns, check=False)
  assert result.returncode == 1
  assert '"Nope"' in result.stderr
  assert not output.exists()


# ---------------------------------------------------------------- F-034: sddsprintout TeX escaping

@pytest.mark.parametrize("value,expected", [
    ("a&b", r"a\&b"),
    ("c~d", r"c\textasciitilde{}d"),
    ("e\\f", r"e\textbackslash{}f"),
    ("x^2", r"x\textasciicircum{}2"),
    ("$x\\alpha~y&z_1$ 100%", r"$x\alpha~y\&z_1$ 100\%"),
    ("x_1 #2 {3}", r"x\_1 \#2 \{3\}"),
    ("<<<", "$<$$<$$<$"),
    ("<" * 30 + "\\" * 30 + "a" + "&" * 30, "$<$" * 30 + r"\textbackslash{}" * 30 + "a" + r"\&" * 30),
    # Text already escaped for TeX is copied unchanged, and an escaped \$ does not start or end math (F-045).
    ("price \\$5", r"price \$5"),
    ("\\$x_1", r"\$x\_1"),
    ("$a\\$b$ c_d", r"$a\$b$ c\_d"),
    ("50\\% \\& \\#1 \\_ \\{\\}", r"50\% \& \#1 \_ \{\}"),
    ("x\\", r"x\textbackslash{}"),
    # Wrote 1 byte past the old buffer (seen with AddressSanitizer).
    ("<" * 99, "$<$" * 99),
])
def test_latex_cells_escape_tex_specials(tmp_path, value, expected):
  source, output = tmp_path / "in.sdds", tmp_path / "out.tex"
  quoted = value.replace("\\", "\\\\").replace('"', '\\"')
  source.write_text(f'SDDS1\n&column name=s, type=string &end\n&data mode=ascii &end\n1\n"{quoted}"\n')
  assert stream(source, "-columns=s", "-noquotes") == value.split()
  run("sddsprintout", source, output, "-columns=s", "-latexFormat", "-noTitle")
  cells = [line.split("\\\\")[0].strip() for line in output.read_text().splitlines() if line.endswith(r"\\ \hline")]
  assert cells[-1] == expected
