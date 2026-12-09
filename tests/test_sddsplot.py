import gzip
import json
import lzma
import struct
import subprocess
import zlib

import pytest

from sdds_test_utils import BIN_DIR, ROOT_DIR


SDDSPLOT = BIN_DIR / "sddsplot"
SDDSMAKEDATASET = BIN_DIR / "sddsmakedataset"
EXAMPLE = ROOT_DIR / "SDDSlib/demo/example.sdds"


def run_png_sddsplot(tmp_path, rootname, extra_args=None, device_args=None):
  args = [
    str(SDDSPLOT),
    str(EXAMPLE),
    "-columnnames=shortCol,doubleCol",
  ]
  if extra_args:
    args.extend(extra_args)
  device_arg = f"-device=png,rootname={rootname}"
  if device_args:
    device_arg = f"{device_arg},{','.join(device_args)}"
  args.append(device_arg)
  subprocess.run(args, cwd=tmp_path, check=True)

  pngs = sorted(tmp_path.glob(f"{rootname}*"))
  if not pngs:
    pngs = sorted(tmp_path.iterdir())
  assert pngs, "No output files were generated"
  png_signature = b"\x89PNG\r\n\x1a\n"
  png_candidates = []
  for png_file in pngs:
    if not png_file.is_file():
      continue
    if png_file.stat().st_size <= 0:
      continue
    with png_file.open("rb") as handle:
      if handle.read(8) == png_signature:
        png_candidates.append(png_file)
  assert png_candidates, "No PNG output files were generated"
  return png_candidates


def run_json_sddsplot(tmp_path, output_name, extra_args, input_file=EXAMPLE):
  out = tmp_path / output_name
  subprocess.run(
    [str(SDDSPLOT), str(input_file), *extra_args, "-device=json", f"-output={out}"],
    check=True,
  )
  assert out.exists()
  return json.loads(out.read_text(encoding="utf8"))


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_json_output(tmp_path):
  doc = run_json_sddsplot(tmp_path, "plot.json", ["-columnnames=shortCol,doubleCol"])
  assert doc.get("schemaVersion") == "sddsplot-json-1"
  assert isinstance(doc.get("plots"), list)
  assert len(doc["plots"]) > 0


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_json_parameter_plot(tmp_path):
  doc = run_json_sddsplot(tmp_path, "params.json", ["-parameterNames=shortParam,doubleParam"])
  assert doc.get("schemaVersion") == "sddsplot-json-1"
  assert len(doc["plots"]) >= 1


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_json_array_plot(tmp_path):
  doc = run_json_sddsplot(tmp_path, "arrays.json", ["-arrayNames=shortArray,ushortArray"])
  assert doc.get("schemaVersion") == "sddsplot-json-1"
  assert len(doc["plots"]) >= 1


@pytest.mark.skipif(not all(tool.exists() for tool in (SDDSPLOT, SDDSMAKEDATASET)), reason="sddsplot tools not built")
def test_sddsplot_sort_by_independent_column(tmp_path):
  data = tmp_path / "sort_input.sdds"
  subprocess.run(
    [
      str(SDDSMAKEDATASET),
      str(data),
      "-ascii",
      "-column=x,type=double", "-data=30,10,20,40",
      "-column=y,type=double", "-data=3,1,2,4",
      "-column=rank,type=double", "-data=3,1,2,0",
    ],
    check=True,
  )

  doc = run_json_sddsplot(tmp_path, "sort.json", ["-columnnames=x,y", "-sort=rank"], input_file=data)
  trace = doc["plots"][0]["traces"][0]
  assert trace["x"] == pytest.approx([40, 10, 20, 30])
  assert trace["y"] == pytest.approx([4, 1, 2, 3])


@pytest.mark.skipif(not all(tool.exists() for tool in (SDDSPLOT, SDDSMAKEDATASET)), reason="sddsplot tools not built")
def test_sddsplot_sort_request_override_does_not_change_previous_request(tmp_path):
  data = tmp_path / "sort_override_input.sdds"
  subprocess.run(
    [
      str(SDDSMAKEDATASET),
      str(data),
      "-ascii",
      "-column=x,type=double", "-data=30,10,20,40",
      "-column=y,type=double", "-data=3,1,2,4",
      "-column=z,type=double", "-data=300,100,200,400",
      "-column=rank,type=double", "-data=3,1,2,0",
      "-column=zrank,type=double", "-data=1,3,0,2",
    ],
    check=True,
  )

  doc = run_json_sddsplot(
    tmp_path,
    "sort_override.json",
    ["-sort=rank", "-columnnames=x,y", "-columnnames=x,z", "-sort=zrank"],
    input_file=data,
  )
  first, second = doc["plots"][0]["traces"]
  assert first["name"] == "y"
  assert first["x"] == pytest.approx([40, 10, 20, 30])
  assert first["y"] == pytest.approx([4, 1, 2, 3])
  assert second["name"] == "z"
  assert second["x"] == pytest.approx([20, 30, 40, 10])
  assert second["y"] == pytest.approx([200, 300, 400, 100])


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_png_basic(tmp_path):
  run_png_sddsplot(tmp_path, "basic")


@pytest.mark.skipif(not all(tool.exists() for tool in (SDDSPLOT, SDDSMAKEDATASET)), reason="sddsplot tools not built")
@pytest.mark.parametrize("time_end", [1788282000, 1790874000, 4080322800])
@pytest.mark.parametrize("plane", ["x", "y"])
def test_sddsplot_time_ticks_multi_decade_range(tmp_path, time_end, plane):
  # The first two endpoints straddle 30 years after automatic plot margins.
  # Previously the longer range selected millisecond ticks and did not finish.
  data = tmp_path / "time_range.sdds"
  subprocess.run(
    [
      str(SDDSMAKEDATASET), str(data), "-ascii",
      "-column=Time,type=double", f"-data=928256400,{time_end}",
      "-column=value,type=double", "-data=1,2",
    ],
    check=True,
    timeout=10,
  )
  columns = "Time,value" if plane == "x" else "value,Time"
  subprocess.run(
    [
      str(SDDSPLOT), str(data), f"-column={columns}",
      "-legend", "-graph=line,vary", f"-tick={plane}time",
      "-device=png,rootname=time_range",
    ],
    cwd=tmp_path,
    check=True,
    timeout=10,
  )
  assert any(
    path.is_file() and path.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    for path in tmp_path.glob("time_range*")
  )


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_png_common_options(tmp_path):
  run_png_sddsplot(
    tmp_path,
    "labels",
    [
      "-title=SDDS Plot",
      "-topline=Example",
      "-xlabel=shortCol",
      "-ylabel=doubleCol",
      "-legend=filename",
    ],
    device_args=["onwhite", "dashes"],
  )


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_page_range_options(tmp_path):
  run_png_sddsplot(
    tmp_path,
    "pagefilter",
    [
      "-fromPage=2",
      "-toPage=2",
    ],
  )


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_separate_and_mode_options(tmp_path):
  run_png_sddsplot(
    tmp_path,
    "separate",
    [
      "-separate=page",
      "-mode=y=log",
      "-sameScale=y",
    ],
    device_args=["onwhite"],
  )


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_layout_and_tick_options(tmp_path):
  pngs = run_png_sddsplot(
    tmp_path,
    "layout",
    [
      "-columnnames=shortCol,longCol",
      "-layout=2,1,limitPerPage=2",
      "-tickSettings=xgrid,ygrid",
      "-subTickSettings=xdivisions=2,ydivisions=2",
      "-axes=x,y",
      "-split=pages",
      "-separate=page",
    ],
    device_args=["onwhite"],
  )
  assert len(pngs) >= 1


@pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")
def test_sddsplot_wildcard_exclude_and_scaling_options(tmp_path):
  pngs = run_png_sddsplot(
    tmp_path,
    "exclude",
    [
      "-columnnames=shortCol,*Col",
      "-yExclude=stringCol,charCol",
      "-factor=xMultiplier=2,yMultiplier=0.5",
      "-offset=xChange=1,yChange=-1",
      "-zoom=xFactor=1.1,yFactor=1.1",
      "-legend=specified=demo",
    ],
    device_args=["onwhite", "dashes"],
  )
  assert len(pngs) >= 1


# SDDS6 enum plotting, categorical labels, and invalid-input regressions.

MAPPING = "-17:FAULT,6:RUN,42:IDLE"
ENCODINGS = ("ascii", "little-row", "little-column", "big-row", "big-column")
requires_enum_plot = pytest.mark.skipif(not SDDSPLOT.exists(), reason="sddsplot not built")


def write_enum_dataset(path, encoding="ascii", pages=(6,), invalid_kind=None,
                       fixed=False, parameter_mapping=MAPPING, column_mapping=MAPPING,
                       column_codes=(42, -17, 42)):
  """Write independently encoded data so a tool's writer cannot hide read bugs."""
  binary = encoding != "ascii"
  endian = ">" if encoding.startswith("big") else "<"
  column_major = encoding.endswith("column")
  header = ("SDDS6\n"
            f'&parameter name=stateParameter, type=enum, units=state, enum_values="{parameter_mapping}"' +
            (", fixed_value=6" if fixed else "") + " &end\n"
            "&parameter name=px, type=double &end\n"
            "&parameter name=py, type=double &end\n"
            f'&array name=stateArray, type=enum, units=state, enum_values="{MAPPING}" &end\n'
            "&array name=ax, type=double &end\n"
            "&array name=ay, type=double &end\n"
            "&column name=x, type=double &end\n"
            "&column name=y, type=double &end\n"
            f'&column name=state, type=enum, units=state, enum_values="{column_mapping}" &end\n'
            f'&column name=otherState, type=enum, units=state, enum_values="{MAPPING}" &end\n'
            "&column name=textState, type=string &end\n" +
            (f'&data mode=binary, endian={"big" if endian == ">" else "little"}, '
             f'column_major_order={int(column_major)} &end\n' if binary else
             "&data mode=ascii &end\n"))
  body = []
  for page, code in enumerate(pages):
    bad_page = invalid_kind is not None and page == len(pages) - 1
    parameter = 999 if bad_page and invalid_kind == "parameter" else code
    states = list(column_codes)
    if bad_page and invalid_kind == "column":
      states[1] = 999
    arrays = [42, 999 if bad_page and invalid_kind == "array" else -17, 42]
    x = [1 + 3 * page, 2 + 3 * page, 3 + 3 * page]
    y = [4 + 3 * page, 8 + 3 * page, 16 + 3 * page]
    columns = [x, y, states, [6, 42, 6], ["IDLE", "FAULT", "IDLE"]]
    if binary:
      pack = lambda fmt, *values: struct.pack(endian + fmt, *values)
      data = pack("i", 3)
      if not fixed:
        data += pack("i", parameter)
      data += pack("dd", page + 1, (page + 1) * 10)
      for values, value_type in ((arrays, "i"), (x, "d"), (y, "d")):
        data += pack("i", 3) + pack(value_type * 3, *values)
      if column_major:
        values = ((value, i) for i, column in enumerate(columns) for value in column)
      else:
        values = ((value, i) for row in zip(*columns) for i, value in enumerate(row))
      for value, i in values:
        if i == 4:
          text = value.encode("utf8")
          data += pack("i", len(text)) + text
        else:
          data += pack("d" if i < 2 else "i", value)
      body.append(data)
    else:
      data = ([] if fixed else [str(parameter)]) + [str(page + 1), str((page + 1) * 10)]
      for values in (arrays, x, y):
        data.extend(("3", " ".join(map(str, values))))
      data.append("3")
      data.extend(" ".join(map(str, row)) for row in zip(*columns))
      body.append(("\n".join(data) + "\n").encode("utf8"))
  path.write_bytes(header.encode("utf8") + b"".join(body))


def run_plot(source, output, *options, check=True):
  args = [str(SDDSPLOT), str(source), *options, "-device=json", f"-output={output}"]
  result = subprocess.run(args, capture_output=True, text=True, timeout=20)
  if check:
    assert result.returncode == 0, f"{args!r}\n{result.stderr}"
    return json.loads(output.read_text(encoding="utf8"))
  return result


def native_png_data(tmp_path, name, sources, *options):
  """Return PNG pixel data and palette while ignoring command-line metadata."""
  args = [str(SDDSPLOT), *map(str, sources), *options,
          f"-device=png,rootname={name},onwhite"]
  result = subprocess.run(args, cwd=tmp_path, capture_output=True, text=True, timeout=20)
  assert result.returncode == 0, f"{args!r}\n{result.stderr}"
  pngs = [path for path in tmp_path.glob(f"{name}*")
          if path.is_file() and path.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")]
  assert len(pngs) == 1, f"Expected one PNG from {args!r}, found {pngs!r}"
  data = pngs[0].read_bytes()
  offset, image_chunks, compressed = 8, [], []
  while offset < len(data):
    length = struct.unpack_from(">I", data, offset)[0]
    kind = data[offset + 4:offset + 8]
    payload = data[offset + 8:offset + 8 + length]
    if kind in (b"IHDR", b"PLTE", b"tRNS"):
      image_chunks.append((kind, payload))
    elif kind == b"IDAT":
      compressed.append(payload)
    offset += length + 12
  assert compressed
  return image_chunks, zlib.decompress(b"".join(compressed))


def traces(doc):
  return [trace for plot in doc["plots"] for trace in plot["traces"]]


def assert_category_ticks(axis, labels):
  assert axis["tickmode"] == "array"
  assert axis["tickvals"] == list(range(len(labels)))
  assert axis["ticktext"] == labels


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("selection,expected_x,expected_y", [
    ("-column=x,y", [1, 2, 3, 4, 5, 6], [4, 8, 16, 7, 11, 19]),
    ("-parameter=px,py", [1, 2], [10, 20]),
    ("-array=ax,ay", [1, 2, 3, 4, 5, 6], [4, 8, 16, 7, 11, 19]),
])
def test_numeric_plots_accept_unrelated_enum_fields(tmp_path, encoding, selection,
                                                   expected_x, expected_y):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding, pages=(6, 42))
  doc = run_plot(source, tmp_path / "numeric.json", selection)
  assert len(traces(doc)) == 1
  assert traces(doc)[0]["x"] == expected_x
  assert traces(doc)[0]["y"] == expected_y
  assert "ticktext" not in doc["plots"][0]["layout"]["xaxis"]
  assert "ticktext" not in doc["plots"][0]["layout"]["yaxis"]


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("axis", ["x", "y"])
def test_enum_column_uses_labels_as_categories(tmp_path, encoding, axis):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source, encoding)
  selection = "state,y" if axis == "x" else "x,state"
  doc = run_plot(source, tmp_path / "categories.json", f"-column={selection}")
  trace = traces(doc)[0]
  assert trace[axis] == [0, 1, 0]
  assert trace["y" if axis == "x" else "x"] == ([4, 8, 16] if axis == "x" else [1, 2, 3])
  assert_category_ticks(doc["plots"][0]["layout"][f"{axis}axis"], ["IDLE", "FAULT"])
  if axis == "y":
    assert_category_ticks(doc["plots"][0]["layout"]["yaxes"][0], ["IDLE", "FAULT"])

  # A string column with the same labels must produce exactly the same categories.
  selection = "textState,y" if axis == "x" else "x,textState"
  string_doc = run_plot(source, tmp_path / "strings.json", f"-column={selection}")
  assert traces(string_doc)[0]["x"] == trace["x"]
  assert traces(string_doc)[0]["y"] == trace["y"]
  assert_category_ticks(string_doc["plots"][0]["layout"][f"{axis}axis"], ["IDLE", "FAULT"])


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("axis", ["x", "y"])
def test_numeric_sort_and_swap_preserve_enum_categories(tmp_path, encoding, axis):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source, encoding, column_codes=(-17, 42, 6))
  selection = "state,y" if axis == "x" else "y,state"
  doc = run_plot(source, tmp_path / "sorted.json", f"-column={selection}",
                 "-sort=y,decreasing")
  other_axis = "y" if axis == "x" else "x"
  assert traces(doc)[0][axis] == [0, 1, 2]
  assert traces(doc)[0][other_axis] == [16, 8, 4]
  assert_category_ticks(doc["plots"][0]["layout"][f"{axis}axis"],
                        ["RUN", "IDLE", "FAULT"])

  swapped = run_plot(source, tmp_path / "swapped.json", f"-column={selection}",
                     "-sort=y,decreasing", "-swap")
  assert traces(swapped)[0][axis] == traces(doc)[0][other_axis]
  assert traces(swapped)[0][other_axis] == traces(doc)[0][axis]
  assert_category_ticks(swapped["plots"][0]["layout"][f"{other_axis}axis"],
                        ["RUN", "IDLE", "FAULT"])


@requires_enum_plot
@pytest.mark.skipif(not (BIN_DIR / "sddscast").exists(), reason="sddscast not built")
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("kind,name,selection,expected_x,expected_y", [
    ("column", "state", "-column=state,y", [42, -17, 42] * 2,
     [4, 8, 16, 7, 11, 19]),
    ("parameter", "stateParameter", "-parameter=stateParameter,py", [6, 42], [10, 20]),
    ("array", "stateArray", "-array=stateArray,ay", [42, -17, 42] * 2,
     [4, 8, 16, 7, 11, 19]),
])
def test_explicit_cast_allows_enum_codes_on_numeric_axes(tmp_path, encoding, kind,
                                                        name, selection,
                                                        expected_x, expected_y):
  source, converted = tmp_path / "categories.sdds", tmp_path / "codes.sdds"
  write_enum_dataset(source, encoding, pages=(6, 42))
  result = subprocess.run([str(BIN_DIR / "sddscast"), str(source), str(converted),
                           f"-cast={kind},{name},enum,long"],
                          capture_output=True, text=True, timeout=20)
  assert result.returncode == 0, result.stderr
  doc = run_plot(converted, tmp_path / "codes.json", selection)
  assert traces(doc)[0]["x"] == expected_x
  assert traces(doc)[0]["y"] == expected_y
  assert "ticktext" not in doc["plots"][0]["layout"]["xaxis"]


@requires_enum_plot
@pytest.mark.parametrize("second_mapping,second_codes,expected", [
    ("-17:IDLE,6:RUN,42:FAULT", (42, -17, 42), [1, 0, 1]),
    (MAPPING, (6, -17, 6), [2, 1, 2]),
    ("-17:RUN,6:IDLE,42:FAULT", (-17, 42, -17), [2, 1, 2]),
])
def test_enum_categories_merge_by_label_across_files(tmp_path, second_mapping,
                                                    second_codes, expected):
  sources = [tmp_path / "first.sdds", tmp_path / "second.sdds"]
  write_enum_dataset(sources[0])
  write_enum_dataset(sources[1], column_mapping=second_mapping, column_codes=second_codes)
  output = tmp_path / "categories.json"
  args = [str(SDDSPLOT), *map(str, sources), "-column=state,y",
          "-device=json", f"-output={output}"]
  result = subprocess.run(args, capture_output=True, text=True, timeout=20)
  assert result.returncode == 0, result.stderr
  doc = json.loads(output.read_text(encoding="utf8"))
  first, second = traces(doc)
  assert first["x"] == [0, 1, 0]
  assert second["x"] == expected
  assert first["y"] == second["y"] == [4, 8, 16]
  labels = ["IDLE", "FAULT"] + (["RUN"] if 2 in expected else [])
  assert_category_ticks(doc["plots"][0]["layout"]["xaxis"], labels)


@requires_enum_plot
def test_enum_json_labels_follow_independent_y_scale_groups(tmp_path):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source)
  doc = run_plot(source, tmp_path / "scales.json", "-column=x,state",
                 "-yScalesGroup=id=states", "-column=x,otherState",
                 "-yScalesGroup=id=others,right")
  first, second = traces(doc)
  assert first["y"] == second["y"] == [0, 1, 0]
  layout = doc["plots"][0]["layout"]
  assert len(layout["yaxes"]) == 2
  groups = {axis["id"]: axis for axis in layout["yaxes"]}
  assert_category_ticks(groups[first["meta"]["yAxisId"]], ["IDLE", "FAULT"])
  assert_category_ticks(groups[second["meta"]["yAxisId"]], ["RUN", "IDLE"])
  assert_category_ticks(layout["yaxis"], layout["yaxes"][0]["ticktext"])


@requires_enum_plot
@pytest.mark.parametrize("axis", ["x", "y"])
@pytest.mark.parametrize("field_type", ["enum", "string"])
def test_native_category_labels_include_all_files(tmp_path, axis, field_type):
  sources = [tmp_path / name for name in ("first.sdds", "second.sdds", "combined.sdds")]
  first, second = [42, -17, 42], [6, -17, 6]
  labels = {42: "IDLE", -17: "FAULT", 6: "RUN"}
  for source, codes in zip(sources, (first, second, first + second)):
    definition = (f'&column name=state, type=enum, enum_values="{MAPPING}" &end\n'
                  if field_type == "enum" else '&column name=state, type=string &end\n')
    values = (4, 8, 16) * (len(codes) // 3)
    rows = "".join(f"{code if field_type == 'enum' else labels[code]} {value}\n"
                   for code, value in zip(codes, values))
    source.write_text(("SDDS6\n" if field_type == "enum" else "SDDS1\n") +
                      definition + "&column name=value, type=double &end\n"
                      "&data mode=ascii &end\n" + f"{len(codes)}\n" + rows,
                      encoding="utf8")
  selection = "state,value" if axis == "x" else "value,state"
  options = (f"-column={selection}", "-graphic=symbol", "-title=CategoryUnion",
             "-topline=", "-xlabel=State", "-ylabel=Value")
  multiple = native_png_data(tmp_path, "multiple", sources[:2], *options)
  combined = native_png_data(tmp_path, "combined", sources[2:], *options)
  assert multiple == combined


@requires_enum_plot
@pytest.mark.parametrize("axis", ["x", "y"])
def test_native_enum_labels_match_string_and_literal_labels(tmp_path, axis):
  source = tmp_path / "labels.sdds"
  source.write_text("SDDS6\n" +
                    f'&parameter name=stateParameter, type=enum, enum_values="{MAPPING}" &end\n' +
                    "&parameter name=textParameter, type=string &end\n" +
                    f'&column name=state, type=enum, enum_values="{MAPPING}" &end\n' +
                    "&column name=textState, type=string &end\n"
                    "&column name=value, type=double &end\n"
                    "&data mode=ascii &end\n6\nRUN\n3\n42 IDLE 4\n-17 FAULT 8\n42 IDLE 16\n",
                    encoding="utf8")
  images = []
  for kind in ("enum", "string", "literal"):
    field = "state" if kind == "enum" else "textState"
    selection = f"{field},value" if axis == "x" else f"value,{field}"
    options = [f"-column={selection}", "-graphic=symbol", "-topline=",
               "-xlabel=State", "-ylabel=Value", f"-pointLabel={field}"]
    if kind == "literal":
      options.extend(("-title=[RUN]", "-legend=specified=State:RUN",
                      "-string=Annotation:RUN,pCoordinate=0.4,qCoordinate=0.5"))
    else:
      parameter = "stateParameter" if kind == "enum" else "textParameter"
      options.extend((f"-title=@{parameter},format=[%s]",
                      f"-legend=parameter={parameter},format=State:%s",
                      f"-string=@{parameter},pCoordinate=0.4,qCoordinate=0.5,format=Annotation:%s"))
    images.append(native_png_data(tmp_path, kind, [source], *options))
  assert images[0] == images[1] == images[2]


@requires_enum_plot
@pytest.mark.parametrize("axis", ["x", "y"])
@pytest.mark.parametrize("categorical_first", [False, True])
@pytest.mark.parametrize("field", ["state", "textState"])
def test_mixed_categorical_and_numeric_scale_is_rejected(tmp_path, axis,
                                                         categorical_first, field):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source)
  numeric = "-column=x,y"
  categorical = f"-column={field},y" if axis == "x" else f"-column=x,{field}"
  selections = (categorical, numeric) if categorical_first else (numeric, categorical)
  result = run_plot(source, tmp_path / "invalid.json", *selections, check=False)
  assert result.returncode > 0
  assert "enumerated and non-enumerated" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-column"))
@pytest.mark.parametrize("compression", ("gz", "xz"))
def test_compressed_enum_columns_are_categorical(tmp_path, encoding, compression):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source, encoding)
  compressed = source.with_suffix(f".sdds.{compression}")
  compress = gzip.compress if compression == "gz" else lzma.compress
  compressed.write_bytes(compress(source.read_bytes()))
  doc = run_plot(compressed, tmp_path / "compressed.json", "-column=state,y")
  assert traces(doc)[0]["x"] == [0, 1, 0]
  assert traces(doc)[0]["y"] == [4, 8, 16]
  assert_category_ticks(doc["plots"][0]["layout"]["xaxis"], ["IDLE", "FAULT"])


@requires_enum_plot
@pytest.mark.parametrize("axis", ("x", "y"))
def test_enum_png_render_with_parameter_and_point_labels(tmp_path, axis):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source, "little-row")
  selection = "state,y" if axis == "x" else "x,state"
  args = [str(SDDSPLOT), str(source), f"-column={selection}",
          "-graphic=symbol", "-pointLabel=state", "-title=@stateParameter,format=[%s]",
          "-legend=parameter=stateParameter,format=State:%s",
          "-device=png,rootname=enum,onwhite"]
  result = subprocess.run(args, cwd=tmp_path, capture_output=True, text=True, timeout=20)
  assert result.returncode == 0, result.stderr
  pngs = [path for path in tmp_path.glob("enum*")
          if path.is_file() and path.read_bytes().startswith(b"\x89PNG\r\n\x1a\n")]
  assert pngs, "No enum plot PNG was generated"
  assert all(all(size > 0 for size in struct.unpack(">II", path.read_bytes()[16:24]))
             for path in pngs)


@requires_enum_plot
@pytest.mark.parametrize("encoding", ["ascii", "little-row"])
def test_numeric_parameter_error_bars_match_column_values(tmp_path, encoding):
  source, reference = tmp_path / "parameters.sdds", tmp_path / "columns.sdds"
  write_enum_dataset(source, encoding, pages=(6, 42))
  reference.write_text("SDDS1\n&column name=px, type=double &end\n"
                       "&column name=py, type=double &end\n"
                       "&data mode=ascii &end\n2\n1 10\n2 20\n", encoding="utf8")
  options = ("-graphic=errorbar", "-title=ParameterErrors", "-topline=",
             "-xlabel=X", "-ylabel=Y")
  parameters = native_png_data(tmp_path, "parameters", [source],
                               "-parameter=px,py,px,py", *options)
  columns = native_png_data(tmp_path, "columns", [reference],
                            "-column=px,py,px,py", *options)
  assert parameters == columns


@requires_enum_plot
@pytest.mark.parametrize("selection", ["state,y", "x,state", "textState,y", "x,textState"])
def test_categorical_transpose_requires_explicit_conversion(tmp_path, selection):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source)
  result = run_plot(source, tmp_path / "invalid.json", f"-column={selection}",
                    "-transpose", check=False)
  assert result.returncode > 0
  assert "categorical" in result.stderr.lower()
  assert "transpose" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("selection", ["state,otherState", "state,textState", "textState,state"])
def test_two_categorical_axes_are_rejected(tmp_path, selection):
  source = tmp_path / "categories.sdds"
  write_enum_dataset(source)
  result = run_plot(source, tmp_path / "invalid.json", f"-column={selection}", check=False)
  assert result.returncode > 0
  assert "both" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
@pytest.mark.parametrize("selection", [
    "-parameter=stateParameter,py", "-parameter=px,stateParameter",
    "-array=stateArray,ay", "-array=ax,stateArray",
])
def test_numeric_parameter_and_array_plots_reject_enums(tmp_path, encoding, selection):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding, pages=(6, 42))
  result = run_plot(source, tmp_path / "invalid.json", selection, check=False)
  assert result.returncode > 0
  assert "enum" in result.stderr.lower() or "numeric" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
@pytest.mark.parametrize("options", [
    ("-column=x,y", "-sort=state"),
    ("-column=x,y,state", "-graphic=errorbar"),
    ("-column=x,y,state,state", "-graphic=errorbar"),
    ("-parameter=px,py,stateParameter", "-graphic=errorbar"),
    ("-parameter=px,py,stateParameter,px", "-graphic=errorbar"),
    ("-parameter=px,py,px,stateParameter", "-graphic=errorbar"),
    ("-array=ax,ay,stateArray", "-graphic=errorbar"),
    ("-array=ax,ay,stateArray,ax", "-graphic=errorbar"),
    ("-array=ax,ay,ax,stateArray", "-graphic=errorbar"),
    ("-column=x,y", "-filter=column,state,-20,50"),
    ("-column=x,y", "-split=parameterChange=stateParameter,width=1"),
    ("-column=x,y", "-split=columnBin=state,width=1"),
    ("-column=x,y", "-factor=xparameter=stateParameter"),
    ("-column=x,y", "-offset=yparameter=stateParameter"),
    ("-column=x,y", "-modulus=xparameter=stateParameter"),
    ("-column=x,y", "-graphic=symbol,type=@state"),
    ("-column=x,y", "-graphic=symbol,subtype=@state"),
    ("-column=x,y", "-string=State,xCoordinate=@stateParameter,yCoordinate=1"),
    ("-column=x,y", "-drawLine=x0parameter=stateParameter,y0value=0,x1value=1,y1value=1"),
])
def test_numeric_operations_reject_enums(tmp_path, encoding, options):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding)
  result = run_plot(source, tmp_path / "invalid.json", *options, check=False)
  assert result.returncode > 0
  assert "enum" in result.stderr.lower() or "numeric" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
@pytest.mark.parametrize("kind,name", [
    ("column", "state"), ("parameter", "stateParameter"), ("array", "stateArray"),
])
@pytest.mark.parametrize("wildcard", [False, True])
def test_unit_conversion_rejects_enums(tmp_path, encoding, kind, name, wildcard):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding)
  selection = "state*" if wildcard else name
  result = run_plot(source, tmp_path / "invalid.json", "-column=x,y",
                    f"-convertUnits={kind},{selection},scaled,state,2", check=False)
  assert result.returncode > 0
  assert "enum" in result.stderr.lower() or "numeric" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("second_column", ["z", "y"])
def test_unit_conversion_allows_heterogeneous_inputs(tmp_path, second_column):
  first, second, output = (tmp_path / name for name in ("first.sdds", "second.sdds", "plot.json"))
  for path, name, units in [(first, "y", "m"), (second, second_column, "s")]:
    path.write_text(f"SDDS1\n&column name=x,type=double &end\n"
                    f"&column name={name},type=double,units={units} &end\n"
                    "&data mode=ascii &end\n2\n1 2\n2 3\n")
  result = subprocess.run([str(BIN_DIR / "sddsplot"), "-device=json", f"-output={output}",
                           "-convertUnits=column,y,cm,m,100", "-column=x,y", str(first),
                           f"-column=x,{second_column}", str(second)],
                          capture_output=True, text=True, timeout=30)
  assert result.returncode == 0, result.stderr
  assert [trace["y"] for trace in traces(json.loads(output.read_text(encoding="utf8")))] == [[200, 300], [2, 3]]


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("kind", ("column", "parameter"))
def test_enum_matching_uses_labels(tmp_path, encoding, kind):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding, pages=(6, 42))
  match = "-match=column,state=I*" if kind == "column" else "-match=parameter,stateParameter=I*"
  doc = run_plot(source, tmp_path / "matched.json", "-column=x,y", match)
  trace = traces(doc)[0]
  assert trace["x"] == ([1, 3, 4, 6] if kind == "column" else [4, 5, 6])
  assert trace["y"] == ([4, 16, 7, 19] if kind == "column" else [7, 11, 19])


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
@pytest.mark.parametrize("pattern,expected_x", [
    ("01", [1, 2, 3]), ("0*", [1, 2, 3]), ("01,!", [4, 5, 6]),
])
def test_enum_parameter_match_keeps_numeric_looking_labels_distinct(tmp_path, encoding,
                                                                   pattern, expected_x):
  source = tmp_path / "numeric_labels.sdds"
  write_enum_dataset(source, encoding, pages=(-17, 6),
                     parameter_mapping="-17:01,6:1,42:IDLE")
  doc = run_plot(source, tmp_path / "matched.json", "-column=x,y",
                 f"-match=parameter,stateParameter={pattern}")
  assert traces(doc)[0]["x"] == expected_x


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
def test_enum_parameter_match_accepts_long_labels(tmp_path, encoding):
  source = tmp_path / "long_label.sdds"
  label = "long-label-" + "a" * 4096
  write_enum_dataset(source, encoding, parameter_mapping=f"6:{label}")
  doc = run_plot(source, tmp_path / "matched.json", "-column=x,y",
                 "-match=parameter,stateParameter=long-label-*")
  assert traces(doc)[0]["x"] == [1, 2, 3]


@requires_enum_plot
@pytest.mark.parametrize("encoding", ("ascii", "little-row"))
@pytest.mark.parametrize("fixed", [False, True])
@pytest.mark.parametrize("format,expected", [(None, "RUN"), ("[%8s]", "[     RUN]")])
def test_enum_parameter_title_and_legend_display_labels(tmp_path, encoding, fixed,
                                                       format, expected):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source, encoding, fixed=fixed)
  suffix = f",format={format}" if format else ""
  doc = run_plot(source, tmp_path / "labels.json", "-column=x,y",
                 f"-title=@stateParameter{suffix}",
                 f"-legend=parameter=stateParameter{suffix}")
  assert doc["plots"][0]["layout"]["title"] == expected
  assert traces(doc)[0]["name"] == expected


@requires_enum_plot
@pytest.mark.parametrize("target", ("title", "legend"))
@pytest.mark.parametrize("format,expected", [
    ("%.2s", "RU"), ("[%-5.2s]", "[RU   ]"), ("%% %.2s %%", "% RU %"),
])
def test_enum_display_string_format_accepts_precision_and_literal_percent(tmp_path,
                                                                         target,
                                                                         format,
                                                                         expected):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source)
  option = (f"-title=@stateParameter,format={format}" if target == "title" else
            f"-legend=parameter=stateParameter,format={format}")
  doc = run_plot(source, tmp_path / "formatted.json", "-column=x,y", option)
  actual = (doc["plots"][0]["layout"]["title"] if target == "title" else
            traces(doc)[0]["name"])
  assert actual == expected


@requires_enum_plot
@pytest.mark.parametrize("target", ("title", "legend"))
@pytest.mark.parametrize("format,expected", [
    ("%s", "RUN"), ("[%8s]", "[     RUN]"), ("[%-5.2s]", "[RU   ]"),
    ("%% %.2s %%", "% RU %"), ("%s%s", None), ("%s%d", None),
    ("%s%", None), ("%*s", None), ("%.*s", None), ("%ls", None),
])
def test_legacy_string_parameter_display_formats(tmp_path, target, format, expected):
  source = tmp_path / "strings.sdds"
  source.write_text("SDDS1\n"
                    "&parameter name=state, type=string, fixed_value=RUN &end\n"
                    "&column name=x, type=double &end\n"
                    "&column name=y, type=double &end\n"
                    "&data mode=ascii &end\n2\n1 4\n2 8\n", encoding="utf8")
  option = (f"-title=@state,format={format}" if target == "title" else
            f"-legend=parameter=state,format={format}")
  output = tmp_path / "formatted.json"
  if expected is None:
    result = run_plot(source, output, "-column=x,y", option, check=False)
    assert result.returncode > 0
    assert "format" in result.stderr.lower()
  else:
    doc = run_plot(source, output, "-column=x,y", option)
    actual = (doc["plots"][0]["layout"]["title"] if target == "title" else
              traces(doc)[0]["name"])
    assert actual == expected


@requires_enum_plot
@pytest.mark.parametrize("target", ("title", "legend"))
@pytest.mark.parametrize("format", ("%s%s", "%d", "%*s", "%.*s", "%ls"))
def test_enum_display_string_format_rejects_unsupported_conversions(tmp_path, target,
                                                                   format):
  source = tmp_path / "enums.sdds"
  write_enum_dataset(source)
  option = (f"-title=@stateParameter,format={format}" if target == "title" else
            f"-legend=parameter=stateParameter,format={format}")
  result = run_plot(source, tmp_path / "invalid.json", "-column=x,y", option, check=False)
  assert result.returncode > 0
  assert "format" in result.stderr.lower()


@requires_enum_plot
def test_long_enum_labels_display_without_editing(tmp_path):
  source = tmp_path / "long_labels.sdds"
  label = "a" * 4096
  write_enum_dataset(source, parameter_mapping=f"6:{label}",
                     column_mapping=f"-17:{label},6:RUN,42:IDLE")
  doc = run_plot(source, tmp_path / "long_labels.json", "-column=state,y",
                 "-title=@stateParameter", "-legend=parameter=stateParameter",
                 "-string=@stateParameter,xCoordinate=0,yCoordinate=1")
  assert doc["plots"][0]["layout"]["title"] == label
  assert traces(doc)[0]["name"] == label
  assert_category_ticks(doc["plots"][0]["layout"]["xaxis"], ["IDLE", label])


@requires_enum_plot
@pytest.mark.parametrize("target", [
    "title", "topline", "xlabel", "ylabel", "legend", "string",
    "pointLabel", "enumeratedScales",
])
def test_long_enum_label_edit_is_rejected(tmp_path, target):
  source = tmp_path / "long_labels.sdds"
  label = "a" * 4096
  write_enum_dataset(source, parameter_mapping=f"6:{label}",
                     column_mapping=f"-17:{label},6:RUN,42:IDLE")
  selection = "-column=x,y"
  if target == "legend":
    option = "-legend=parameter=stateParameter,editCommand=u"
  elif target == "string":
    option = "-string=@stateParameter,xCoordinate=0,yCoordinate=1,edit=u"
  elif target == "pointLabel":
    option = "-pointLabel=state,edit=u"
  elif target == "enumeratedScales":
    selection = "-column=state,y"
    option = "-enumeratedScales=editCommand=u"
  else:
    option = f"-{target}=@stateParameter,edit=u"
  result = run_plot(source, tmp_path / "invalid.json", selection, option, check=False)
  assert result.returncode > 0
  assert "label is too long to edit" in result.stderr


@requires_enum_plot
def test_short_enum_label_format_can_be_edited(tmp_path):
  source = tmp_path / "long_label.sdds"
  write_enum_dataset(source, parameter_mapping=f"6:{'a' * 4096}")
  doc = run_plot(source, tmp_path / "short_labels.json", "-column=x,y",
                 "-title=@stateParameter,format=%.16s,edit=u",
                 "-topline=@stateParameter,format=%.16s,edit=u",
                 "-xlabel=@stateParameter,format=%.16s,edit=u",
                 "-ylabel=@stateParameter,format=%.16s,edit=u",
                 "-legend=parameter=stateParameter,format=%.16s,editCommand=u",
                 "-string=@stateParameter,xCoordinate=0,yCoordinate=1,format=%.16s,edit=u")
  expected = "A" + "a" * 15
  layout = doc["plots"][0]["layout"]
  assert layout["title"] == layout["topline"] == expected
  assert layout["xaxis"]["title"] == layout["yaxis"]["title"] == expected
  assert traces(doc)[0]["name"] == expected


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
@pytest.mark.parametrize("kind", ("column", "parameter", "array"))
@pytest.mark.parametrize("valid_prefix", [False, True])
def test_invalid_enum_page_is_not_silent_end_of_file(tmp_path, encoding, kind,
                                                    valid_prefix):
  source, output = tmp_path / "invalid.sdds", tmp_path / "invalid.json"
  write_enum_dataset(source, encoding, pages=(6, 42) if valid_prefix else (6,),
                     invalid_kind=kind)
  result = run_plot(source, output, "-column=x,y", check=False)
  assert result.returncode > 0
  assert "enum" in result.stderr.lower()
  assert "999" in result.stderr


@requires_enum_plot
@pytest.mark.parametrize("encoding", ENCODINGS)
def test_sparse_read_still_rejects_unselected_invalid_enum_row(tmp_path, encoding):
  source = tmp_path / "invalid.sdds"
  write_enum_dataset(source, encoding, invalid_kind="column")
  result = run_plot(source, tmp_path / "invalid.json", "-column=x,y",
                    "-presparse=2", check=False)
  assert result.returncode > 0
  assert "enum" in result.stderr.lower()
  assert "999" in result.stderr


@requires_enum_plot
@pytest.mark.parametrize("valid_prefix", [False, True])
def test_malformed_enum_token_is_not_recovered_as_partial_page(tmp_path, valid_prefix):
  source = tmp_path / "malformed.sdds"
  write_enum_dataset(source, pages=(6, 42) if valid_prefix else (6,),
                     invalid_kind="column")
  source.write_text(source.read_text().replace("999", "not-an-integer"))
  result = run_plot(source, tmp_path / "invalid.json", "-column=x,y", check=False)
  assert result.returncode > 0
  assert "scanning" in result.stderr.lower() or "enum" in result.stderr.lower()


# Plot label edits must fit the workspace throughout the edit, including NUL.

TARGETS = ("title", "topline", "xlabel", "ylabel", "legend", "string",
           "pointLabel", "enumeratedScales")


def label_input(path, value_type, label):
  mapping = (f', enum_values={json.dumps("6:" + label, ensure_ascii=False)}'
             if value_type == "enum" else "")
  value = "6" if value_type == "enum" else json.dumps(label, ensure_ascii=False)
  path.write_text(("SDDS6\n" if value_type == "enum" else "SDDS1\n") +
                  f'&parameter name=stateParameter, type={value_type}{mapping} &end\n'
                  '&column name=x, type=double &end\n'
                  '&column name=y, type=double &end\n'
                  f'&column name=state, type={value_type}{mapping} &end\n'
                  f'&data mode=ascii &end\n{value}\n3\n' +
                  ''.join(f'{x} {y} {value}\n' for x, y in ((1, 4), (2, 8), (3, 16))),
                  encoding="utf8")
  return path


def label_options(target, edit=None):
  selection = "-column=state,y" if target == "enumeratedScales" else "-column=x,y"
  if target == "enumeratedScales":
    return (selection, f"-enumeratedScales=editCommand={edit}") if edit else (selection,)
  if target == "legend":
    option, qualifier = "-legend=parameter=stateParameter", "editCommand"
  elif target == "string":
    option, qualifier = "-string=@stateParameter,xCoordinate=0,yCoordinate=1", "edit"
  elif target == "pointLabel":
    option, qualifier = "-pointLabel=state", "edit"
  else:
    option, qualifier = f"-{target}=@stateParameter", "edit"
  if edit is not None:
    option += f",{qualifier}={edit}"
  return selection, option


@requires_enum_plot
@pytest.mark.parametrize("target", TARGETS)
@pytest.mark.parametrize("value_type", ["enum", "string"])
@pytest.mark.parametrize("label,edit", [
    pytest.param("a" * 1000, "e24i/Z/", id="terminating-nul"),
    pytest.param("aa", "e1600i/Z/", id="large-insert"),
    pytest.param("a" * 600, "%g/a/aa/", id="replacement"),
    pytest.param("a" * 600, "a600k2y", id="yank"),
    pytest.param("a" * 1000, "e24(i/Z/)", id="repeated-sequence"),
    pytest.param("a" * 1000, "e24i/Z/a1024d", id="intermediate-overflow"),
    pytest.param("é" * 511, "e2i/Z/", id="utf8-bytes"),
])
def test_expanded_label_edit_is_rejected(tmp_path, target, value_type, label, edit):
  source = label_input(tmp_path / "source.sdds", value_type, label)
  result = run_plot(source, tmp_path / "invalid.json", *label_options(target, edit),
                    check=False)
  assert result.returncode > 0, result.stdout + result.stderr
  assert "unable to edit label" in result.stderr.lower()
  assert "too long" in result.stderr.lower()


@requires_enum_plot
@pytest.mark.parametrize("target", TARGETS)
@pytest.mark.parametrize("value_type", ["enum", "string"])
@pytest.mark.parametrize("label,edit,expected", [
    pytest.param("a" * 1000, "e23i/Z/", "a" * 1000 + "Z" * 23, id="insert"),
    pytest.param("a" * 511, "%g/a/aa/ei/Z/", "a" * 1022 + "Z", id="replacement"),
    pytest.param("a" * 341, "a341k3y", "a" * 1023, id="yank"),
    pytest.param("a" * 1000, "e23(i/Z/)", "a" * 1000 + "Z" * 23, id="repeated-sequence"),
    pytest.param("é" * 511, "ei/Z/", "é" * 511 + "Z", id="utf8-bytes"),
])
def test_label_edit_at_workspace_limit_succeeds(tmp_path, target, value_type,
                                               label, edit, expected):
  assert len(expected.encode("utf8")) == 1023
  source = label_input(tmp_path / "source.sdds", value_type, label)
  doc = run_plot(source, tmp_path / "boundary.json", *label_options(target, edit))
  layout = doc["plots"][0]["layout"]
  if target in ("title", "topline"):
    assert layout[target] == expected
  elif target in ("xlabel", "ylabel"):
    assert layout[target[0] + "axis"]["title"] == expected
  elif target == "legend":
    assert traces(doc)[0]["name"] == expected
  elif target == "enumeratedScales":
    assert layout["xaxis"]["ticktext"] == [expected]


@requires_enum_plot
@pytest.mark.parametrize("target", ["string", "pointLabel"])
@pytest.mark.parametrize("value_type", ["enum", "string"])
def test_native_label_edit_matches_literal_at_workspace_limit(tmp_path, target, value_type):
  # These labels are rendered natively but are not included by the JSON driver.
  source = label_input(tmp_path / "source.sdds", value_type, "a" * 1000)
  expected = label_input(tmp_path / "expected.sdds", value_type, "a" * 1000 + "Z" * 23)
  fixed_labels = ("-title=Boundary control", "-topline=Boundary control")
  edited = native_png_data(tmp_path, "edited", [source], *fixed_labels,
                           *label_options(target, "e23i/Z/"))
  literal = native_png_data(tmp_path, "literal", [expected], *fixed_labels,
                            *label_options(target))
  assert edited == literal


@requires_enum_plot
@pytest.mark.parametrize("target", TARGETS)
@pytest.mark.parametrize("value_type", ["enum", "string"])
@pytest.mark.parametrize("edit,expected", [
    pytest.param("i", "aa", id="missing-delimiter"),
    pytest.param("%/a/A/%/a/B", "Aa", id="unterminated-second-replace"),
])
def test_malformed_label_edit_warns_and_keeps_legacy_result(tmp_path, target, value_type,
                                                            edit, expected):
  # Legacy sddsplot ignored edit_string() failures and plotted the partially edited label.
  source = label_input(tmp_path / "source.sdds", value_type, "aa")
  output = tmp_path / "malformed.json"
  result = run_plot(source, output, *label_options(target, edit), check=False)
  assert result.returncode == 0, result.stdout + result.stderr
  assert "warning: invalid label edit command" in result.stderr
  doc = json.loads(output.read_text(encoding="utf8"))
  layout = doc["plots"][0]["layout"]
  if target in ("title", "topline"):
    assert layout[target] == expected
  elif target in ("xlabel", "ylabel"):
    assert layout[target[0] + "axis"]["title"] == expected
  elif target == "legend":
    assert traces(doc)[0]["name"] == expected
  elif target == "enumeratedScales":
    assert layout["xaxis"]["ticktext"] == [expected]


@requires_enum_plot
def test_expanded_filename_label_edit_is_rejected(tmp_path):
  source = label_input(tmp_path / "source.sdds", "enum", "aa")
  result = run_plot(source, tmp_path / "invalid.json", "-column=x,y",
                    "-filenamesOnTopline=editCommand=e1600i/Z/", check=False)
  assert result.returncode > 0, result.stdout + result.stderr
  assert "unable to edit label" in result.stderr.lower()


@requires_enum_plot
def test_filename_label_edit_succeeds(tmp_path):
  source = label_input(tmp_path / "source.sdds", "enum", "aa")
  doc = run_plot(source, tmp_path / "filename.json", "-column=x,y",
                 "-filenamesOnTopline=editCommand=ei/_suffix/")
  assert source.as_posix() + "_suffix" in doc["plots"][0]["layout"]["topline"].replace(chr(92), "/")
