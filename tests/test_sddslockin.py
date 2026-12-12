"""Tests for sddslockin: its options, degenerate pages, and argument validation."""

import math
import subprocess

import pytest

from sdds_test_utils import BIN_DIR

LOCKIN = BIN_DIR / "sddslockin"
REQUIRED = ("sddslockin", "sdds2stream", "sddsquery")

pytestmark = pytest.mark.skipif(not all((BIN_DIR / tool).exists() for tool in REQUIRED),
                                reason="sddslockin, sdds2stream or sddsquery not built")


def run(tool, *args, check=True, stdin=None):
  result = subprocess.run([str(BIN_DIR / tool), *map(str, args)], input=stdin, capture_output=True,
                          timeout=60)
  if check:
    assert result.returncode == 0, result.stderr.decode(errors="replace")
  return result


def lockin(*args, check=True, stdin=None):
  return run("sddslockin", *args, check=check, stdin=stdin)


def column(path, name, page=None):
  extra = [f"-page={page}"] if page else []
  # MSVC also prints NaNs as nan(ind), which Python's float() does not accept.
  return [math.nan if value.lower() in (b"nan(ind)", b"-nan(ind)") else float(value)
          for value in run("sdds2stream", path, f"-columns={name}", *extra).stdout.split()]


def parameter(path, name):
  return run("sdds2stream", path, f"-parameters={name}", "-noquotes").stdout.decode().split()


def page_rows(path):
  lines = run("sdds2stream", path, "-rows").stdout.decode().splitlines()
  return [int(line.split()[0]) for line in lines]


def write_sdds(path, pages, columns, parameters=(), units=None, strings=()):
  """Write an ASCII SDDS file; each page is (parameter values, rows)."""
  units = units or {}
  lines = ["SDDS1"]
  lines += [f"&parameter name={name}, type=double &end" for name in parameters]
  for name in columns:
    kind = "string" if name in strings else "double"
    unit = f", units={units[name]}" if name in units else ""
    lines.append(f"&column name={name}, type={kind}{unit} &end")
  lines.append("&data mode=ascii &end")
  for values, rows in pages:
    lines += [repr(float(value)) for value, _ in zip(values, parameters)]
    lines.append(str(len(rows)))
    lines += [" ".join(f'"{value}"' if isinstance(value, str) else repr(float(value)) for value in row)
              for row in rows]
  path.write_text("\n".join(lines) + "\n")


def reference(rows, frequency, remove_mean=False):
  """Amplitude, phase and mean of column 1 versus column 0, computed as sddslockin documents."""
  mean = sum(row[1] for row in rows) / len(rows) if remove_mean else 0
  s = sum((row[1] - mean) * math.sin(2 * math.pi * frequency * row[0]) for row in rows) / len(rows)
  c = sum((row[1] - mean) * math.cos(2 * math.pi * frequency * row[0]) for row in rows) / len(rows)
  return 2 * math.hypot(s, c), math.atan2(c, s), mean


def sine_rows(count, terms, offset=0.0, spacing=1.0):
  """Rows (x, y1, y2, ...) with y = offset + sum A sin(2 pi f x + phi) for each column's terms."""
  rows = []
  for i in range(count):
    x = i * spacing
    rows.append([x] + [offset + sum(a * math.sin(2 * math.pi * f * x + phi) for a, f, phi in column_terms)
                       for column_terms in terms])
  return rows


@pytest.fixture
def two_tones(tmp_path):
  """200 rows: y has amplitude 3, phase 0.3 at 0.05; z has amplitude 2, phase -1 at 0.1."""
  source = tmp_path / "tones.sdds"
  write_sdds(source, [([7.5], sine_rows(200, [[(3, 0.05, 0.3)], [(2, 0.1, -1.0)]]))],
             ["x", "y", "z"], parameters=["Gain"], units={"x": "s", "y": "m"})
  return source


def test_at_values_recover_amplitude_and_phase(tmp_path, two_tones):
  output = tmp_path / "out.sdds"
  lockin(two_tones, output, "-column=x,y,z", "-atValues=0.05,0.1")
  assert column(output, "Frequency") == [0.05, 0.1]
  assert column(output, "yAmplitude") == pytest.approx([3, 0], abs=1e-12)
  assert column(output, "yPhase")[0] == pytest.approx(0.3, abs=1e-12)
  assert column(output, "zAmplitude") == pytest.approx([0, 2], abs=1e-12)
  assert column(output, "zPhase")[1] == pytest.approx(-1.0, abs=1e-12)
  assert parameter(output, "LockinIndependentVariable") == ["x"]
  assert parameter(output, "LockinRows") == ["200"]
  assert float(parameter(output, "Gain")[0]) == 7.5
  assert float(parameter(output, "yMeanRemoved")[0]) == 0


@pytest.mark.parametrize("amplitude", [1e200, 1e-200])
def test_finite_amplitude_across_scales(tmp_path, amplitude):
  source, output = tmp_path / "tone.sdds", tmp_path / "out.sdds"
  rows = [[0, 0], [1, amplitude], [2, 0], [3, -amplitude]]
  write_sdds(source, [((), rows)], ["x", "y"])
  lockin(source, output, "-column=x,y", "-atValues=0.25")
  assert math.isclose(column(output, "yAmplitude")[0], amplitude, rel_tol=1e-12)


def test_long_sdds6_dependent_name(tmp_path):
  source, output = tmp_path / "long.sdds", tmp_path / "out.sdds"
  name = "Signal" + "x" * 1200
  source.write_text('SDDS6\n&parameter name=state, type=enum, enum_values="1:ON" &end\n'
                    '&column name=t, type=double &end\n'
                    f'&column name={name}, type=double &end\n'
                    '&data mode=ascii &end\n1\n4\n0 0\n1 2\n2 0\n3 -2\n')
  lockin(source, output, "-column=t,Signal*", "-atValues=0.25")
  assert run("sddsquery", output, "-columnlist").stdout.decode().split() == [
      "Frequency", name + "Amplitude", name + "Phase"]
  assert column(output, name + "Amplitude") == pytest.approx([2])


def test_output_units_and_layout(tmp_path, two_tones):
  output = tmp_path / "out.sdds"
  lockin(two_tones, output, "-column=x,y", "-atValues=0.05")
  query = run("sddsquery", output).stdout.decode()
  assert "1/(s)" in query
  assert run("sddsquery", output, "-columnlist").stdout.decode().split() == [
      "Frequency", "yAmplitude", "yPhase"]


def test_wildcards_select_each_numeric_column_once(tmp_path):
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  rows = [row + [f"r{i}"] for i, row in enumerate(sine_rows(40, [[(1, 0.25, 0)], [(2, 0.25, 0)]]))]
  write_sdds(source, [((), rows)], ["x", "Cy", "Cz", "Label"], strings=["Label"])
  lockin(source, output, "-column=x,Cz,C*,*", "-atValues=0.25")
  assert run("sddsquery", output, "-columnlist").stdout.decode().split() == [
      "Frequency", "CzAmplitude", "CzPhase", "CyAmplitude", "CyPhase"]
  assert column(output, "CzAmplitude") == pytest.approx([2], abs=1e-12)


def test_remove_mean_reports_and_removes_the_offset(tmp_path):
  source = tmp_path / "in.sdds"
  # 10.5 periods: without -removeMean, the offset of 5 leaks into the result.
  rows = sine_rows(210, [[(1, 0.05, 0.2)]], offset=5)
  write_sdds(source, [((), rows)], ["x", "y"])
  plain, removed = tmp_path / "plain.sdds", tmp_path / "removed.sdds"
  lockin(source, plain, "-column=x,y", "-atValues=0.05")
  lockin(source, removed, "-column=x,y", "-atValues=0.05", "-removeMean")
  for path, remove_mean in ((plain, False), (removed, True)):
    amplitude, phase, mean = reference(rows, 0.05, remove_mean)
    assert float(parameter(path, "yMeanRemoved")[0]) == pytest.approx(mean, abs=1e-12)
    assert column(path, "yAmplitude") == pytest.approx([amplitude], abs=1e-12)
    assert column(path, "yPhase") == pytest.approx([phase], abs=1e-12)
  assert abs(column(plain, "yAmplitude")[0] - 1) > 0.05
  assert column(removed, "yAmplitude")[0] == pytest.approx(1, abs=0.02)


def test_file_values_take_frequencies_from_a_column(tmp_path, two_tones):
  values, output = tmp_path / "freq.sdds", tmp_path / "out.sdds"
  write_sdds(values, [((), [[0.1], [0.05]])], ["nu"])
  lockin(two_tones, output, "-column=x,y", f"-fileValues={values},nu")
  assert column(output, "Frequency") == [0.1, 0.05]
  assert column(output, "yAmplitude") == pytest.approx([0, 3], abs=1e-12)


@pytest.mark.parametrize("option,expected", [
    ("-sequence=5,0,0.1", [0, 0.025, 0.05, 0.075, 0.1]),
    ("-equispaced=0.025,0,0.1", [0, 0.025, 0.05, 0.075, 0.1]),
    ("-equispaced=0.04,0,0.1", [0, 0.04, 0.08]),
    ("-equispaced=0.03,0,0.1", [0, 0.03, 0.06, 0.09]),
    ("-equispaced=0.1,0,0.3", [0, 0.1, 0.2, 0.3]),
])
def test_explicit_ranges_stay_within_the_range(tmp_path, two_tones, option, expected):
  output = tmp_path / "out.sdds"
  lockin(two_tones, output, "-column=x,y", option)
  frequencies = column(output, "Frequency")
  assert frequencies == pytest.approx(expected, abs=1e-15)
  assert max(frequencies) <= expected[-1]


@pytest.mark.parametrize("option,expected", [
    ("-sequence=3", [0, 0.125, 0.25]),
    ("-equispaced=0.1", [0, 0.1, 0.2]),
    ("-equispaced=0.125", [0, 0.125, 0.25]),
])
def test_default_range_is_zero_to_nyquist(tmp_path, option, expected):
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  write_sdds(source, [((), sine_rows(101, [[(1, 0.05, 0)]], spacing=2))], ["x", "y"])
  lockin(source, output, "-column=x,y", option)
  assert column(output, "Frequency") == pytest.approx(expected, abs=1e-15)


def test_threads_match_a_single_thread(tmp_path, two_tones):
  serial, threaded = tmp_path / "serial.sdds", tmp_path / "threaded.sdds"
  lockin(two_tones, serial, "-column=x,y,z", "-sequence=101,0,0.2")
  lockin(two_tones, threaded, "-column=x,y,z", "-sequence=101,0,0.2", "-threads=4")
  few = tmp_path / "few.sdds"
  lockin(two_tones, few, "-column=x,y,z", "-atValues=0.05,0.1", "-threads=4")
  for name in ("yAmplitude", "yPhase", "zAmplitude", "zPhase"):
    assert column(threaded, name) == pytest.approx(column(serial, name), abs=1e-12)
  assert column(few, "yAmplitude") == pytest.approx([3, 0], abs=1e-12)


def test_pipes(two_tones):
  piped = lockin("-pipe", "-column=x,y", "-atValues=0.05", stdin=two_tones.read_bytes()).stdout
  assert piped.startswith(b"SDDS")
  assert b"yAmplitude" in piped


DEGENERATE_PAGES = [((1,), sine_rows(16, [[(1, 0.25, 0)]])),
                    ((2,), []),
                    ((3,), [[0.0, 1.0]]),
                    ((4,), [[1.0, 1.0], [1.0, 2.0]]),
                    ((5,), sine_rows(16, [[(1, 0.25, 0)]]))]


@pytest.mark.parametrize("option", ["-sequence=3", "-equispaced=0.25"])
def test_default_range_skips_pages_without_a_range(tmp_path, option):
  """F-012: an empty, 1-row or constant-abscissa page must not abort the whole run."""
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  write_sdds(source, DEGENERATE_PAGES, ["x", "y"], parameters=["P"])
  result = lockin(source, output, "-column=x,y", option)
  stderr = result.stderr.decode()
  for page in (2, 3, 4):
    assert f"page {page}" in stderr
  assert page_rows(output) == [3, 0, 0, 0, 3]
  assert parameter(output, "LockinRows") == ["16", "0", "1", "2", "16"]
  assert [float(value) for value in parameter(output, "P")] == [1, 2, 3, 4, 5]
  assert column(output, "Frequency", page=5) == pytest.approx([0, 0.25, 0.5])
  assert column(output, "yAmplitude", page=5)[1] == pytest.approx(1, abs=1e-12)


@pytest.mark.parametrize("option", ["-atValues=0.25,0.5", "-sequence=2,0.25,0.5", "-equispaced=0.25,0.25,0.5"])
def test_frequencies_given_explicitly_are_analyzed_on_every_page(tmp_path, option):
  """An empty page gives NaN (there is no data); a 1-row page gives a finite result."""
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  write_sdds(source, DEGENERATE_PAGES, ["x", "y"])
  result = lockin(source, output, "-column=x,y", option)
  assert not result.stderr
  assert page_rows(output) == [2] * 5
  assert all(math.isnan(value) for value in column(output, "yAmplitude", page=2))
  assert all(math.isnan(value) for value in column(output, "yPhase", page=2))
  assert all(math.isfinite(value) for value in column(output, "yAmplitude", page=3))
  assert column(output, "yAmplitude", page=1)[0] == pytest.approx(1, abs=1e-12)


@pytest.mark.parametrize("option", [
    "-equispaced=1e-300,0,1", "-equispaced=0", "-equispaced=-0.1", "-equispaced=nan", "-equispaced=inf",
    "-equispaced=nan,0,1", "-equispaced=0.1,0,inf", "-equispaced=0.1,1,0", "-equispaced=0.1,0",
    "-sequence=1", "-sequence=3,1,0", "-sequence=3,0,nan", "-sequence=100000000000,0,1",
])
def test_invalid_sequences_are_clean_errors(tmp_path, two_tones, option):
  """F-034: invalid -equispaced/-sequence values are reported, not aborted on."""
  output = tmp_path / "out.sdds"
  result = lockin(two_tones, output, "-column=x,y", option, check=False)
  assert result.returncode == 1, result.stderr
  assert option.split("=")[0] in result.stderr.decode()
  assert not output.exists()


def test_spacing_too_small_for_a_page_range_is_a_clean_error(tmp_path, two_tones):
  output = tmp_path / "out.sdds"
  result = lockin(two_tones, output, "-column=x,y", "-equispaced=1e-300", check=False)
  assert result.returncode == 1
  assert "-equispaced" in result.stderr.decode()


@pytest.mark.parametrize("args,message", [
    (["-atValues=0.1"], "-column"),
    (["-column=x,y"], "one and only one"),
    (["-column=x,y", "-atValues=0.1", "-sequence=3"], "one and only one"),
    (["-column=x,missing", "-atValues=0.1"], "must exist"),
    (["-column=missing,y", "-atValues=0.1"], "independent column"),
    (["-column=x,nomatch*", "-atValues=0.1"], "no numeric dependent columns"),
    (["-column=x,y", "-atValues=0.1", "-threads=0"], "-threads"),
    (["-column=x,y", "-atValues=abc"], "-atValues"),
])
def test_argument_errors(tmp_path, two_tones, args, message):
  result = lockin(two_tones, tmp_path / "out.sdds", *args, check=False)
  assert result.returncode == 1
  assert message in result.stderr.decode()


def test_read_error_is_reported_and_earlier_pages_are_kept(tmp_path):
  source, output = tmp_path / "in.sdds", tmp_path / "out.sdds"
  write_sdds(source, [((), sine_rows(16, [[(1, 0.25, 0)]]))] * 3, ["x", "y"])
  text = source.read_text()
  source.write_text(text[:text.rindex("\n16\n") + 20])
  result = lockin(source, output, "-column=x,y", "-atValues=0.25", check=False)
  assert result.returncode == 1
  assert page_rows(output) == [1, 1]
