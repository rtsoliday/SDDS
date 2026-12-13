"""Regressions for the SDDS 6.0.0 plotting fixes (release-audit finding F-034).

The plots are written with -device=postscript, which draws text with vector
strokes ("x y M" moves and "x y L" lines), so the checks read the stroke
coordinates instead of needing an image library or a display.
"""

import math
import re
import subprocess

import pytest

from sdds_test_utils import BIN_DIR


SDDSCONTOUR = BIN_DIR / "sddscontour"
SDDSPLOT = BIN_DIR / "sddsplot"
SDDSMAKEDATASET = BIN_DIR / "sddsmakedataset"
needs_contour = pytest.mark.skipif(not SDDSCONTOUR.exists(), reason="sddscontour not built")
needs_plot = pytest.mark.skipif(not all(tool.exists() for tool in (SDDSPLOT, SDDSMAKEDATASET)),
                                reason="sddsplot tools not built")


def run(*args, check=True):
  result = subprocess.run([str(arg) for arg in args], capture_output=True, text=True, timeout=60)
  if check:
    assert result.returncode == 0, f"{args!r}\n{result.stdout}\n{result.stderr}"
  return result


def stroke_segments(path):
  """Return the (x0, y0, x1, y1) line segments drawn in a PostScript plot."""
  segments, current = [], None
  for line in path.read_text().splitlines():
    match = re.fullmatch(r"(-?\d+) (-?\d+) ([ML])", line.strip())
    if not match:
      continue
    point = (int(match.group(1)), int(match.group(2)))
    if match.group(3) == "L" and current is not None:
      segments.append((*current, *point))
    current = point
  return segments


def write_peak(path, size=21):
  """Write a 2-D array holding a single round peak of height 100 at the centre."""
  centre = (size - 1) / 2
  values = [100 * math.exp(-((i - centre) ** 2 + (j - centre) ** 2) / (2 * (size / 5) ** 2))
            for i in range(size) for j in range(size)]
  axis = " ".join(str(i) for i in range(size))
  path.write_text("SDDS1\n&array name=z, type=double, dimensions=2 &end\n"
                  "&array name=x, type=double &end\n&array name=y, type=double &end\n"
                  "&data mode=ascii, no_row_counts=1 &end\n"
                  f"{size} {size}\n" + " ".join(f"{v:.6g}" for v in values) + "\n"
                  f"{size}\n{axis}\n{size}\n{axis}\n")


def contour_strokes(tmp_path, name, *options):
  source, output = tmp_path / "peak.sdds", tmp_path / f"{name}.ps"
  write_peak(source)
  result = run(SDDSCONTOUR, source, "-array=z,x,y", *options, "-device=postscript", f"-output={output}")
  return stroke_segments(output), result.stdout + result.stderr


@needs_contour
@pytest.mark.parametrize("levels", ["-levelList=50", "-contours=1,40,60"])
@pytest.mark.parametrize("label", ["label", "label,format=%.0f"])
def test_single_contour_level_is_labelled(tmp_path, levels, label):
  """F-034: with one contour level the label search tolerance was zero, so nothing was labelled."""
  plain, _ = contour_strokes(tmp_path, "plain", levels)
  labelled, messages = contour_strokes(tmp_path, "labelled", f"{levels},{label}")
  assert "failed to find acceptable contour" not in messages
  assert "outside plot region" not in messages
  # The label adds the strokes of at least two digits.
  assert len(labelled) >= len(plain) + 10, (len(plain), len(labelled), messages)


@needs_contour
def test_several_contour_levels_are_still_labelled(tmp_path):
  plain, _ = contour_strokes(tmp_path, "plain", "-levelList=25,50,75")
  labelled, messages = contour_strokes(tmp_path, "labelled", "-levelList=25,50,75,label")
  assert "failed to find acceptable contour" not in messages
  assert len(labelled) >= len(plain) + 30


@needs_contour
@pytest.mark.parametrize("option", ["-contours=5", "-levelList=25,50,75"])
@pytest.mark.parametrize("format", ["%Lg", "%.3Le", "%llg", "%hg", "%l.3f", "%5.2.1f"])
def test_contour_label_format_must_match_a_double(tmp_path, option, format):
  """F-034: label formats for long double or other argument types were accepted (undefined behaviour)."""
  source, output = tmp_path / "peak.sdds", tmp_path / "plot.ps"
  write_peak(source)
  result = run(SDDSCONTOUR, source, "-array=z,x,y", f"{option},label,format={format}",
               "-device=postscript", f"-output={output}", check=False)
  assert result.returncode != 0, result.stdout + result.stderr
  assert f'label format "{format}"' in result.stderr
  assert "double" in result.stderr


@needs_contour
@pytest.mark.parametrize("format", ["%g", "%.3lf", "%lg", "%-8.2e", "%+#10.4G", "z=%.1f%%", "%%%.2E"])
def test_contour_label_formats_for_a_double_are_accepted(tmp_path, format):
  plain, _ = contour_strokes(tmp_path, "plain", "-levelList=25,50,75")
  labelled, messages = contour_strokes(tmp_path, "labelled", f"-levelList=25,50,75,label,format={format}")
  assert len(labelled) > len(plain), messages


def time_label_height(path, plane, ticks):
  """Minimum height of a major tick label as a fraction of the plot height."""
  segments = stroke_segments(path)
  horizontal = [s for s in segments if s[1] == s[3] and abs(s[2] - s[0]) > 1000]
  vertical = [s for s in segments if s[0] == s[2] and abs(s[3] - s[1]) > 1000]
  left, right = min(s[0] for s in vertical), max(s[0] for s in vertical)
  bottom, top = min(s[1] for s in horizontal), max(s[1] for s in horizontal)
  if plane == "x":
    near = [s for s in segments if max(s[1], s[3]) < bottom and min(s[0], s[2]) >= left - 200
            and max(s[0], s[2]) <= right + 200]
  else:
    near = [s for s in segments if max(s[0], s[2]) < left and min(s[1], s[3]) >= bottom - 200
            and max(s[1], s[3]) <= top + 200]
  # Keep the group of strokes nearest the border, excluding the axis title.
  axis = 0 if plane == "x" else 1
  points = [point for s in near for point in (s[:2], s[2:])]
  coordinates = sorted({p[1 - axis] for p in points}, reverse=True)
  assert coordinates, "missing tick labels"
  limit = coordinates[0]
  for value in coordinates[1:]:
    if limit - value > 40:
      break
    limit = value
  # A single-digit hour is narrower than a two-digit hour at the same size.
  # Measure each label separately so a missing label also fails the check.
  radius = min(b - a for a, b in zip(ticks, ticks[1:])) / 2
  heights = []
  for tick in ticks:
    ys = [p[1] for p in points if p[1 - axis] >= limit and abs(p[axis] - tick) < radius]
    assert ys, f"missing label at {tick}"
    heights.append(max(ys) - min(ys))
  return min(heights) / (top - bottom)


def major_ticks(path, plane):
  """Positions of the longest ticks on the lower (x) or left (y) border."""
  segments = stroke_segments(path)
  if plane == "x":
    border = min(s[1] for s in segments if s[1] == s[3] and abs(s[2] - s[0]) > 1000)
    ticks = [(s[0], abs(s[3] - s[1])) for s in segments
             if s[0] == s[2] and min(s[1], s[3]) == border and 0 < abs(s[3] - s[1]) < 300]
  else:
    border = min(s[0] for s in segments if s[0] == s[2] and abs(s[3] - s[1]) > 1000)
    ticks = [(s[1], abs(s[2] - s[0])) for s in segments
             if s[1] == s[3] and min(s[0], s[2]) == border and 0 < abs(s[2] - s[0]) < 300]
  longest = max(length for _, length in ticks)
  return sorted(position for position, length in ticks if length == longest)


@needs_plot
@pytest.mark.parametrize("start,years", [(1000000000, 40), (1000000000, 120), (1000000000, 600),
                                         (-2048000000, 100)])
@pytest.mark.parametrize("plane", ["x", "y"])
def test_long_time_axes_get_readable_year_labels(tmp_path, start, years, plane):
  """F-034: the coarsest time spacing was one year, so labels shrank until they vanished."""
  data, output = tmp_path / "time.sdds", tmp_path / "time.ps"
  run(SDDSMAKEDATASET, data, "-ascii", "-column=Time,type=double",
      f"-data={start},{start + int(years * 365.25 * 86400)}",
      "-column=value,type=double", "-data=1,2")
  columns = "Time,value" if plane == "x" else "value,Time"
  run(SDDSPLOT, data, f"-column={columns}", f"-ticks={plane}time",
      "-device=postscript", f"-output={output}")
  # Labelled ticks fall on whole multiples of a multi-year spacing.  An axis starting
  # in 1905 must not get a tick from a year before 1900, which mktime() may reject.
  ticks = major_ticks(output, plane)
  assert 3 <= len(ticks) <= 8, ticks
  assert time_label_height(output, plane, ticks) >= 0.02
  gaps = [b - a for a, b in zip(ticks, ticks[1:])]
  assert max(gaps) - min(gaps) <= 0.02 * max(gaps), ticks


@needs_plot
@pytest.mark.parametrize("plane", ["x", "y"])
@pytest.mark.parametrize("zone", ["UTC", "America/Chicago", "America/Los_Angeles"])
def test_short_time_axes_keep_their_labels(tmp_path, monkeypatch, plane, zone):
  """A few hours still uses the hour/minute labels."""
  monkeypatch.setenv("TZ", zone)
  start = 1000000000
  data, output = tmp_path / "time.sdds", tmp_path / "time.ps"
  run(SDDSMAKEDATASET, data, "-ascii", "-column=Time,type=double", f"-data={start},{start + 4 * 3600}",
      "-column=value,type=double", "-data=1,2")
  columns = "Time,value" if plane == "x" else "value,Time"
  run(SDDSPLOT, data, f"-column={columns}", f"-ticks={plane}time",
      "-device=postscript", f"-output={output}")
  ticks = major_ticks(output, plane)
  assert len(ticks) == 4, ticks
  assert time_label_height(output, plane, ticks) >= 0.02
