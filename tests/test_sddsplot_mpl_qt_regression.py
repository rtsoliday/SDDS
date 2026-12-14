"""Regression and compatibility tests for sddsplot and mpl_qt.

The normal test run exercises the binaries in ``bin/<platform>``.  To run the
same tests against older builds as well, set ``SDDS_TEST_COMPAT_BIN_DIRS`` to a
path-separator-delimited list of additional binary directories.  Protocol tests
also cross-feed every sddsplot producer into every mpl_qt consumer.

The Linux UI-event integration test uses runtime symbol interposition and is
therefore disabled by default.  It may run only on an approved host with
``SDDS_RUN_SECURITY_SENSITIVE_TESTS=1``; executable artifacts are then built
under ``tests/.security-sensitive-artifacts`` and removed after the test.
"""

from dataclasses import dataclass
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

import pytest

from sdds_test_utils import BIN_DIR, IS_WINDOWS, ROOT_DIR


EXECUTABLE_SUFFIX = ".exe" if IS_WINDOWS else ""
EXAMPLE = ROOT_DIR / "SDDSlib" / "demo" / "example.sdds"
SDDSCONVERT = BIN_DIR / "sddsconvert"
SDDSMAKEDATASET = BIN_DIR / "sddsmakedataset"
SDDSSEQUENCE = BIN_DIR / "sddssequence"
ZOOM_PROBE_SOURCE = ROOT_DIR / "tests" / "mpl_qt_zoom_probe.cc"
ZOOM_WRAPPER_SOURCE = ROOT_DIR / "tests" / "sddsplot_zoom_wrapper.py"
SECURITY_SENSITIVE_TESTS_ENABLED = (
  os.environ.get("SDDS_RUN_SECURITY_SENSITIVE_TESTS") == "1"
)


@dataclass(frozen=True)
class Toolchain:
  name: str
  bin_dir: Path

  def executable(self, name):
    return self.bin_dir / f"{name}{EXECUTABLE_SUFFIX}"

  @property
  def sddsplot(self):
    return self.executable("sddsplot")

  @property
  def mpl_qt(self):
    return self.executable("mpl_qt")

def _discover_toolchains():
  directories = [("current", Path(os.fspath(BIN_DIR)))]
  configured = os.environ.get("SDDS_TEST_COMPAT_BIN_DIRS", "")
  directories.extend(
    (f"compat-{index}", Path(value).expanduser())
    for index, value in enumerate(configured.split(os.pathsep), start=1)
    if value
  )

  toolchains = []
  seen = set()
  for name, directory in directories:
    directory = directory.resolve()
    if directory in seen:
      continue
    seen.add(directory)
    toolchain = Toolchain(name, directory)
    missing = [
      path.name for path in (toolchain.sddsplot, toolchain.mpl_qt)
      if not path.exists()
    ]
    if name != "current" and missing:
      raise RuntimeError(
        f"{name} binary directory {directory} is missing: {', '.join(missing)}"
      )
    toolchains.append(toolchain)
  return toolchains


TOOLCHAINS = _discover_toolchains()
CURRENT_TOOLS_AVAILABLE = all(
  path.exists()
  for path in (
    TOOLCHAINS[0].sddsplot,
    TOOLCHAINS[0].mpl_qt,
    SDDSCONVERT,
    SDDSMAKEDATASET,
    SDDSSEQUENCE,
  )
)
requires_plot_tools = pytest.mark.skipif(
  not CURRENT_TOOLS_AVAILABLE,
  reason="sddsplot, mpl_qt, or SDDS data-generation tools not built",
)


@requires_plot_tools
@pytest.mark.parametrize("contents,diagnostic", [
  ("not json", "Invalid plot command argument array"),
  ("[]", "Invalid plot command argument array"),
  ('["sddsplot", 1]', "Plot command arguments must be strings"),
  ('[""]', "Plot command executable must not be empty"),
])
def test_mpl_qt_rejects_invalid_command_file(tmp_path, contents, diagnostic):
  command_file = tmp_path / "plot command.json"
  command_file.write_text(contents)
  env = os.environ.copy()
  env.setdefault("QT_QPA_PLATFORM", "offscreen")
  result = subprocess.run(
    [str(TOOLCHAINS[0].mpl_qt), "-commandFile", str(command_file)],
    stdin=subprocess.DEVNULL, capture_output=True, text=True, env=env, timeout=15,
  )
  assert result.returncode == 1
  assert diagnostic in result.stderr


def _run(command, **kwargs):
  return subprocess.run(command, check=True, **kwargs)


def _run_json(toolchain, tmp_path, inputs, plot_args, output_stem="plot"):
  output = tmp_path / f"{output_stem}-{toolchain.name}.json"
  _run([
    str(toolchain.sddsplot),
    *(str(path) for path in inputs),
    *plot_args,
    "-device=json",
    f"-output={output}",
  ])
  document = json.loads(output.read_text())
  assert document["schemaVersion"] == "sddsplot-json-1"
  return document


def _run_qt_producer(toolchain, tmp_path, inputs, plot_args, output_stem="plot"):
  output = tmp_path / f"{output_stem}-{toolchain.name}.mpl"
  _run([
    str(toolchain.sddsplot),
    *(str(path) for path in inputs),
    *plot_args,
    "-device=qt",
    f"-output={output}",
  ])
  stream = output.read_bytes()
  assert stream
  return stream


def _parse_mpl_stream(stream):
  """Validate record boundaries without depending on native byte order."""
  payload_sizes = {
    ord("V"): 4,
    ord("M"): 4,
    ord("P"): 4,
    ord("L"): 2,
    ord("W"): 2,
    ord("B"): 10,
    ord("U"): 32,
    ord("G"): 0,
    ord("R"): 0,
    ord("E"): 0,
    ord("C"): 6,
    ord("S"): 16,
  }
  commands = []
  offset = 0
  while offset < len(stream):
    command = stream[offset]
    assert command in payload_sizes, (
      f"unknown mpl_qt command 0x{command:02x} at byte {offset}"
    )
    commands.append(chr(command))
    offset += 1 + payload_sizes[command]
    assert offset <= len(stream), (
      f"truncated {chr(command)!r} record ending at byte {offset} "
      f"of {len(stream)}"
    )
  assert offset == len(stream)
  return commands


def _run_mpl_qt(toolchain, stream, extra_args=(), timeout=30):
  environment = os.environ.copy()
  environment.setdefault("QT_QPA_PLATFORM", "offscreen")
  completed = subprocess.run(
    [str(toolchain.mpl_qt), *extra_args],
    input=stream + b"R",
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    env=environment,
    timeout=timeout,
  )
  diagnostics = completed.stderr.decode(errors="replace")
  assert completed.returncode == 0, diagnostics
  assert "Unknown mpl_qt command" not in diagnostics
  assert "Unexpected end of mpl_qt input" not in diagnostics
  return completed


@pytest.mark.skipif(not IS_WINDOWS or not TOOLCHAINS[0].sddsplot.exists(),
                    reason="requires a Windows sddsplot build")
def test_windows_default_and_legacy_viewers(tmp_path):
  """Check the default device with data for which the two streams differ."""
  tools = TOOLCHAINS[0]
  assert tools.mpl_qt.is_file()
  assert tools.executable("mpl_motif").is_file()
  data = tmp_path / "repeated points.sdds"
  data.write_text(
    "SDDS1\n&column name=x,type=double &end\n&column name=y,type=double &end\n"
    "&data mode=ascii &end\n6\n0 0\n1 1\n1 1\n1 1\n1 1\n2 2\n"
  )
  env = os.environ.copy()
  env.pop("SDDS_DEVICE", None)
  env.pop("MPL_DEVICE", None)

  def render(*options):
    output = tmp_path / "plot.mpl"
    _run([str(tools.sddsplot), str(data), "-columnNames=x,y", "-graphic=line",
          *options, f"-output={output}"], env=env, timeout=15)
    return output.read_bytes()

  # Qt suppresses repeated vectors. A simple two-point line looks identical.
  qt = render("-device=qt")
  motif = render("-device=motif")
  assert qt and motif and qt != motif
  assert render() == qt
  env["MPL_DEVICE"] = "motif"
  assert render() == motif
  env["SDDS_DEVICE"] = "qt"
  assert render() == qt
  assert render("-device=motif") == motif
  _run_mpl_qt(tools, qt)


def _compile_zoom_probe(toolchain, output):
  linked_libraries = _run(
    ["ldd", str(toolchain.mpl_qt)],
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    text=True,
  ).stdout
  qt_package = "Qt6Widgets" if "libQt6Widgets" in linked_libraries else "Qt5Widgets"
  if not shutil.which("pkg-config"):
    pytest.skip("pkg-config is required for the mpl_qt zoom probe")
  if subprocess.run(
    ["pkg-config", "--exists", qt_package],
    stdout=subprocess.DEVNULL,
    stderr=subprocess.DEVNULL,
  ).returncode:
    pytest.skip(f"{qt_package} development files are unavailable")

  compiler = shlex.split(os.environ.get("CXX", "g++"))
  if not compiler or not shutil.which(compiler[0]):
    pytest.skip("a C++ compiler is required for the mpl_qt zoom probe")
  qt_flags = shlex.split(subprocess.check_output(
    ["pkg-config", "--cflags", "--libs", qt_package],
    text=True,
  ))
  _run([
    *compiler,
    "-std=c++17",
    "-fPIC",
    "-shared",
    str(ZOOM_PROBE_SOURCE),
    "-o",
    str(output),
    *qt_flags,
    "-ldl",
  ])


def _read_zoom_calls(path):
  calls = []
  current = None
  for line in path.read_text().splitlines():
    if line == "CALL":
      current = []
      calls.append(current)
    elif line.startswith("ARG=") and current is not None:
      current.append(line.removeprefix("ARG="))
  return calls


def _fixed_zoom_scales(toolchain, limits, transforms=(1, 1, 0, 0), logs=(0, 0)):
  completed = _run(
    [
      str(toolchain.mpl_qt),
      "-testZoomScales",
      *(str(value) for value in (*limits, *transforms, *logs)),
    ],
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    text=True,
  )
  argument = completed.stdout.strip()
  assert argument.startswith("-scales=")
  return [float(value) for value in argument[8:].split(",")]


def _traces(document):
  return [
    trace
    for plot in document["plots"]
    for trace in plot["traces"]
  ]


def _create_sequence(path, rows, pages=1, major_order="column"):
  command = [
    str(SDDSSEQUENCE),
    str(path),
    "-define=Time,type=double",
  ]
  if pages > 1:
    command.extend([f"-repeat={pages}", "-break"])
  command.append(f"-sequence=begin=0,delta=0.25,number={rows}")
  command.append("-define=y,type=double")
  if pages > 1:
    command.extend([f"-repeat={pages}", "-break"])
  command.extend([
    f"-sequence=begin=10,delta=2,number={rows}",
    f"-majorOrder={major_order}",
  ])
  _run(command)


@requires_plot_tools
def test_fixed_zoom_scales_keep_narrowing_with_one_visible_x_sample():
  toolchain = TOOLCHAINS[0]
  x_values = [index * 0.25 for index in range(17)]
  selections = [
    (1.875, 2.125, -1.0, 1.0),
    (1.95, 2.05, -0.5, 0.5),
    (1.98, 2.02, -0.25, 0.25),
  ]
  ranges = [_fixed_zoom_scales(toolchain, selection) for selection in selections]

  assert [values[:2] for values in ranges] == [
    list(selection[:2]) for selection in selections
  ]
  assert all(
    sum(minimum <= value <= maximum for value in x_values) == 1
    for minimum, maximum, *_ in ranges
  )
  spans = [maximum - minimum for minimum, maximum, *_ in ranges]
  assert all(later < earlier for earlier, later in zip(spans, spans[1:]))


@requires_plot_tools
@pytest.mark.skipif(
  not SECURITY_SENSITIVE_TESTS_ENABLED,
  reason=(
    "requires explicitly authorized runtime interposition; set "
    "SDDS_RUN_SECURITY_SENSITIVE_TESTS=1 on an approved test host"
  ),
)
@pytest.mark.skipif(
  not sys.platform.startswith("linux"),
  reason="the mpl_qt event probe uses Linux symbol interposition",
)
def test_security_sensitive_replot_zoom_event_path(tmp_path):
  toolchain = TOOLCHAINS[0]
  data = tmp_path / "zoom.sdds"
  _create_sequence(data, rows=17)
  plot_args = [
    "-columnNames=Time,y",
    "-graphic=symbol,type=1,subtype=0",
  ]
  stream = _run_qt_producer(
    toolchain,
    tmp_path,
    [data],
    plot_args,
    "zoom-initial",
  )

  artifact_root = ROOT_DIR / "tests" / ".security-sensitive-artifacts"
  artifact_root.mkdir(exist_ok=True)
  artifact_dir = Path(tempfile.mkdtemp(prefix="zoom-", dir=artifact_root))
  try:
    probe = artifact_dir / "mpl_qt_zoom_probe.so"
    _compile_zoom_probe(toolchain, probe)
    log = artifact_dir / "zoom-calls.log"
    original_command = " ".join([
      shlex.quote(sys.executable),
      shlex.quote(str(ZOOM_WRAPPER_SOURCE)),
      shlex.quote(str(log)),
      shlex.quote(str(toolchain.sddsplot)),
      shlex.quote(str(data)),
      *(shlex.quote(argument) for argument in plot_args),
      shlex.quote("-device=qt"),
    ])

    environment = os.environ.copy()
    environment["QT_QPA_PLATFORM"] = "offscreen"
    previous_preload = environment.get("LD_PRELOAD")
    environment["LD_PRELOAD"] = (
      f"{probe}:{previous_preload}" if previous_preload else str(probe)
    )
    completed = subprocess.run(
      [
        str(toolchain.mpl_qt),
        "-command",
        original_command,
        "-timeoutHours",
        "0.01",
      ],
      input=stream,
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
      env=environment,
      timeout=30,
    )
    calls = _read_zoom_calls(log)
  finally:
    shutil.rmtree(artifact_dir)
    try:
      artifact_root.rmdir()
    except OSError:
      pass

  diagnostics = completed.stderr.decode(errors="replace")
  assert completed.returncode == 0, diagnostics
  assert len(calls) == 6
  ranges = []
  for call in calls:
    scale_arguments = [
      argument for argument in call if argument.startswith("-scales=")
    ]
    assert len(scale_arguments) == 1, call
    values = [float(value) for value in scale_arguments[0][8:].split(",")]
    assert len(values) == 4
    ranges.append(values[:2])

  spans = [maximum - minimum for minimum, maximum in ranges]
  assert all(later < earlier for earlier, later in zip(spans, spans[1:]))
  x_values = [index * 0.25 for index in range(17)]
  visible_counts = [
    sum(minimum <= value <= maximum for value in x_values)
    for minimum, maximum in ranges
  ]
  one_sample_zoom = visible_counts.index(1)
  assert one_sample_zoom < len(spans) - 1
  assert visible_counts[one_sample_zoom + 1] == 1
  assert all(
    later < earlier
    for earlier, later in zip(spans[one_sample_zoom:], spans[one_sample_zoom + 1:])
  )


@pytest.fixture(scope="module")
def multipage_inputs(tmp_path_factory):
  directory = tmp_path_factory.mktemp("sddsplot-multipage")
  column_major = directory / "column-major.sdds"
  row_major = directory / "row-major.sdds"
  ascii_file = directory / "ascii.sdds"
  _create_sequence(column_major, rows=257, pages=8, major_order="column")
  _create_sequence(row_major, rows=257, pages=8, major_order="row")
  _run([str(SDDSCONVERT), str(column_major), str(ascii_file), "-ascii"])
  return column_major, row_major, ascii_file


@pytest.fixture(scope="module")
def filtered_input(tmp_path_factory):
  path = tmp_path_factory.mktemp("sddsplot-filter") / "filter.sdds"
  _run([
    str(SDDSMAKEDATASET),
    str(path),
    "-ascii",
    "-column=x,type=double",
    "-data=0,1,2,3,4,5,6,7,8,9",
    "-column=y,type=double",
    "-data=0,10,20,30,40,50,60,70,80,90",
    "-column=rank,type=double",
    "-data=9,8,7,6,5,4,3,2,1,0",
  ])
  return path


@pytest.fixture(scope="module")
def ten_large_files(tmp_path_factory):
  directory = tmp_path_factory.mktemp("sddsplot-ten-files")
  files = []
  for index in range(10):
    path = directory / f"trace-{index:02d}.sdds"
    _run([
      str(SDDSSEQUENCE),
      str(path),
      "-define=Time,type=double",
      "-sequence=begin=0,delta=0.1,number=10000",
      "-define=y,type=double",
      f"-sequence=begin={index * 1000},delta={index + 1},number=10000",
      "-majorOrder=column",
    ])
    files.append(path)
  return files


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_multipage_columns_append_all_rows(toolchain, tmp_path, multipage_inputs):
  document = _run_json(
    toolchain,
    tmp_path,
    [multipage_inputs[0]],
    ["-columnNames=Time,y"],
    "multipage",
  )
  trace, = _traces(document)
  expected_x = [index * 0.25 for index in range(257)] * 8
  expected_y = [10 + index * 2 for index in range(257)] * 8
  assert trace["x"] == pytest.approx(expected_x)
  assert trace["y"] == pytest.approx(expected_y)


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_implicit_index_restarts_for_each_page(toolchain, tmp_path, multipage_inputs):
  document = _run_json(
    toolchain,
    tmp_path,
    [multipage_inputs[0]],
    ["-columnNames=y"],
    "implicit-index",
  )
  trace, = _traces(document)
  assert trace["x"] == list(range(257)) * 8
  assert trace["y"] == pytest.approx(
    [10 + index * 2 for index in range(257)] * 8
  )


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_binary_major_orders_and_ascii_are_equivalent(
  toolchain, tmp_path, multipage_inputs
):
  traces = []
  for index, path in enumerate(multipage_inputs):
    document = _run_json(
      toolchain,
      tmp_path,
      [path],
      ["-columnNames=Time,y"],
      f"encoding-{index}",
    )
    trace, = _traces(document)
    traces.append((trace["x"], trace["y"]))
  assert traces[1] == traces[0]
  assert traces[2] == traces[0]


@requires_plot_tools
@pytest.mark.parametrize(
  ("plot_args", "expected_x", "expected_y"),
  [
    (["-columnNames=x,y", "-filter=column,x,2,8", "-sparse=2"],
     [2, 4, 6, 8], [20, 40, 60, 80]),
    (["-columnNames=x,y", "-sort=rank"],
     list(range(9, -1, -1)), list(range(90, -1, -10))),
  ],
  ids=("filter-and-sparse", "sort"),
)
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_data_selection_transformations(
  toolchain, tmp_path, filtered_input, plot_args, expected_x, expected_y
):
  document = _run_json(
    toolchain, tmp_path, [filtered_input], plot_args, "transform"
  )
  trace, = _traces(document)
  assert trace["x"] == pytest.approx(expected_x)
  assert trace["y"] == pytest.approx(expected_y)


@requires_plot_tools
@pytest.mark.parametrize(
  "plot_args",
  [
    ["-columnNames=shortCol,doubleCol"],
    ["-parameterNames=shortParam,doubleParam"],
    ["-arrayNames=shortArray,ushortArray"],
  ],
  ids=("columns", "parameters", "arrays"),
)
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_columns_parameters_and_arrays_have_finite_paired_data(
  toolchain, tmp_path, plot_args
):
  document = _run_json(toolchain, tmp_path, [EXAMPLE], plot_args, "data-class")
  traces = _traces(document)
  assert traces
  for trace in traces:
    assert trace["x"]
    assert len(trace["x"]) == len(trace["y"])
    assert all(isinstance(value, (int, float)) for value in trace["x"])
    assert all(isinstance(value, (int, float)) for value in trace["y"])


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_ten_files_with_ten_thousand_rows_each(toolchain, tmp_path, ten_large_files):
  document = _run_json(
    toolchain,
    tmp_path,
    ten_large_files,
    ["-columnNames=Time,y"],
    "ten-large-files",
  )
  traces = _traces(document)
  assert len(traces) == 10
  for index, trace in enumerate(traces):
    assert trace["meta"]["fileIndex"] == index
    assert len(trace["x"]) == 10000
    assert len(trace["y"]) == 10000
    assert trace["x"][0] == pytest.approx(0)
    assert trace["x"][-1] == pytest.approx(999.9)
    assert trace["y"][0] == pytest.approx(index * 1000)
    assert trace["y"][-1] == pytest.approx(
      index * 1000 + 9999 * (index + 1)
    )


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_repeated_multipage_loads_are_stable(toolchain, tmp_path, multipage_inputs):
  reference = None
  for iteration in range(5):
    document = _run_json(
      toolchain,
      tmp_path,
      [multipage_inputs[0]],
      ["-columnNames=Time,y", "-filter=column,Time,10,40"],
      f"repeat-{iteration}",
    )
    trace, = _traces(document)
    values = (trace["x"], trace["y"])
    if reference is None:
      reference = values
    else:
      assert values == reference


@requires_plot_tools
@pytest.mark.parametrize(
  ("graphic", "required_command"),
  [
    ("line", "V"),
    ("dot", "P"),
    ("symbol", None),
    ("impulse", "V"),
    ("bar", "V"),
  ],
)
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_qt_graphic_modes_produce_valid_consumable_protocol(
  toolchain, tmp_path, multipage_inputs, graphic, required_command
):
  stream = _run_qt_producer(
    toolchain,
    tmp_path,
    [multipage_inputs[0]],
    ["-columnNames=Time,y", f"-graphic={graphic}"],
    f"graphic-{graphic}",
  )
  commands = _parse_mpl_stream(stream)
  assert commands[0] == "G"
  assert "U" in commands
  assert commands[-1] == "E"
  if required_command:
    assert required_command in commands
  _run_mpl_qt(toolchain, stream)


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_qt_protocol_output_is_deterministic(toolchain, tmp_path, multipage_inputs):
  streams = [
    _run_qt_producer(
      toolchain,
      tmp_path,
      [multipage_inputs[0]],
      ["-columnNames=Time,y", "-graphic=line"],
      f"deterministic-{iteration}",
    )
    for iteration in range(3)
  ]
  assert streams[1:] == streams[:1] * 2


@requires_plot_tools
@pytest.mark.parametrize("toolchain", TOOLCHAINS, ids=lambda item: item.name)
def test_mpl_qt_keep_and_movie_read_multiple_frames(
  toolchain, tmp_path, multipage_inputs
):
  stream = _run_qt_producer(
    toolchain,
    tmp_path,
    [multipage_inputs[0]],
    ["-columnNames=Time,y"],
    "frames",
  )
  _run_mpl_qt(
    toolchain,
    stream * 3,
    extra_args=("-keep", "3", "-timeoutHours", "1"),
  )
  _run_mpl_qt(
    toolchain,
    stream * 3,
    extra_args=("-movie", "1", "-interval", "0", "-timeoutHours", "1"),
  )


@requires_plot_tools
def test_every_mpl_qt_reads_every_sddsplot_protocol(
  tmp_path, multipage_inputs
):
  streams = [
    _run_qt_producer(
      producer,
      tmp_path,
      [multipage_inputs[0]],
      ["-columnNames=Time,y", "-graphic=dot"],
      f"cross-producer-{index}",
    )
    for index, producer in enumerate(TOOLCHAINS)
  ]
  for stream in streams:
    _parse_mpl_stream(stream)
    for consumer in TOOLCHAINS:
      _run_mpl_qt(consumer, stream)


@requires_plot_tools
def test_current_and_compat_json_results_are_identical(
  tmp_path, multipage_inputs, ten_large_files
):
  scenarios = [
    ([multipage_inputs[0]], ["-columnNames=Time,y"], "multipage"),
    (ten_large_files, ["-columnNames=Time,y"], "ten-files"),
  ]
  for inputs, plot_args, name in scenarios:
    documents = [
      _run_json(toolchain, tmp_path, inputs, plot_args, f"compare-{name}")
      for toolchain in TOOLCHAINS
    ]
    assert documents[1:] == documents[:1] * (len(documents) - 1)


@requires_plot_tools
def test_large_protocol_cross_version_compatibility(tmp_path, ten_large_files):
  streams = [
    _run_qt_producer(
      producer,
      tmp_path,
      ten_large_files,
      ["-columnNames=Time,y", "-graphic=line"],
      f"large-producer-{index}",
    )
    for index, producer in enumerate(TOOLCHAINS)
  ]
  for stream in streams:
    commands = _parse_mpl_stream(stream)
    assert commands.count("G") >= 1
    assert commands.count("E") >= 1
    # The optimized producer coalesces repeated device coordinates, so the
    # protocol intentionally contains fewer vectors than source data points.
    assert commands.count("V") >= 30000
    assert len(stream) >= 150000
    for consumer in TOOLCHAINS:
      _run_mpl_qt(consumer, stream, timeout=60)


@requires_plot_tools
def test_3d_support_is_integrated_into_mpl_qt():
  toolchain = TOOLCHAINS[0]
  assert not toolchain.executable("mpl_qt_3d").exists()
  environment = os.environ.copy()
  environment.setdefault("QT_QPA_PLATFORM", "offscreen")
  completed = subprocess.run(
    [str(toolchain.mpl_qt), "-3d"],
    stdout=subprocess.PIPE,
    stderr=subprocess.PIPE,
    env=environment,
    timeout=10,
  )
  assert completed.returncode == 1
  assert b"requires an SDDS input file" in completed.stderr
