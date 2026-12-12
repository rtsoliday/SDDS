/**
 * @file test_sdds3_differential.cc
 * @brief Differential serial-format tests between the C and C++ SDDS libraries.
 *
 * @details Writes representative files with each implementation and verifies
 * that the other implementation reads the same layout and values.
 *
 * @copyright
 *   - (c) 2026 The University of Chicago
 *
 * @license
 * This file is distributed under the terms of the Software License Agreement
 * found in the file LICENSE included with this distribution.
 */

#include "SDDS.hpp"
#include "SDDS.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace {

std::vector<char> mutablePath(const std::filesystem::path &path);

/** @brief Match the native long-double representation used by the C library. */
sdds::LongDoubleEncoding cLongDoubleEncoding() {
  return sizeof(long double) == sizeof(double) &&
                 std::numeric_limits<long double>::digits == std::numeric_limits<double>::digits
             ? sdds::LongDoubleEncoding::LegacyFloat64
             : sdds::LongDoubleEncoding::Extended80;
}

sdds::Layout allTypesLayout(sdds::DataMode mode = sdds::DataMode::Binary,
                            sdds::MajorOrder major = sdds::MajorOrder::Row,
                            sdds::ByteOrder order = sdds::ByteOrder::Native) {
  sdds::DataOptions data;
  data.mode = mode;
  data.majorOrder = major;
  data.byteOrder = order;
  sdds::LayoutBuilder builder;
  builder.setDataOptions(data)
      .addParameter({{"p64", {}, {}, {}, {}, sdds::Type::Int64}, {}})
      .addArray({{"array", {}, {}, {}, {}, sdds::Type::Double}, 0, 1, {}})
      .addAssociate({"related", std::string("related.sdds"), std::string("."),
                     std::string("related data"), std::string("SDDS"), true})
      .addColumn({{"longdouble", {}, {}, {}, {}, sdds::Type::LongDouble}, 0})
      .addColumn({{"double", {}, {}, {}, {}, sdds::Type::Double}, 0})
      .addColumn({{"float", {}, {}, {}, {}, sdds::Type::Float}, 0})
      .addColumn({{"long64", {}, {}, {}, {}, sdds::Type::Int64}, 0})
      .addColumn({{"ulong64", {}, {}, {}, {}, sdds::Type::UInt64}, 0})
      .addColumn({{"long", {}, {}, {}, {}, sdds::Type::Int32}, 0})
      .addColumn({{"ulong", {}, {}, {}, {}, sdds::Type::UInt32}, 0})
      .addColumn({{"short", {}, {}, {}, {}, sdds::Type::Int16}, 0})
      .addColumn({{"ushort", {}, {}, {}, {}, sdds::Type::UInt16}, 0})
      .addColumn({{"string", {}, {}, {}, {}, sdds::Type::String}, 0})
      .addColumn({{"character", {}, {}, {}, {}, sdds::Type::Character}, 0});
  return builder.build();
}

sdds::Page allTypesPage(const std::shared_ptr<const sdds::Layout> &layout) {
  sdds::Page page(layout);
  page.setParameter("p64", std::int64_t{1234567890123});
  page.setArray("array", {{3}, std::vector<double>{1.25, 2.5, 5.0}});
  page.setColumn("longdouble", std::vector<long double>{1.25L, -2.5L});
  page.setColumn("double", std::vector<double>{3.25, -4.5});
  page.setColumn("float", std::vector<float>{5.25F, -6.5F});
  page.setColumn("long64", std::vector<std::int64_t>{-7, INT64_C(5000000000)});
  page.setColumn("ulong64", std::vector<std::uint64_t>{8, UINT64_C(9000000000)});
  page.setColumn("long", std::vector<std::int32_t>{-9, 10});
  page.setColumn("ulong", std::vector<std::uint32_t>{11, 12});
  page.setColumn("short", std::vector<std::int16_t>{-13, 14});
  page.setColumn("ushort", std::vector<std::uint16_t>{15, 16});
  page.setColumn("string", std::vector<std::string>{"alpha", "space value"});
  page.setColumn("character", std::vector<char>{'A', '!'});
  return page;
}

void cWrite(const std::filesystem::path &path) {
  SDDS_DATASET dataset{};
  auto filename = mutablePath(path);
  assert(SDDS_InitializeOutput(&dataset, SDDS_BINARY, 1, nullptr,
                               const_cast<char *>("C differential output"),
                               filename.data()));
  assert(SDDS_DefineSimpleParameter(&dataset, "p64", nullptr, SDDS_LONG64));
  assert(SDDS_DefineArray(&dataset, const_cast<char *>("array"), nullptr, nullptr, nullptr,
                          nullptr, SDDS_DOUBLE, 0, 1, nullptr) >= 0);
  const char *names[] = {"longdouble", "double", "float", "long64", "ulong64", "long",
                         "ulong", "short", "ushort", "string", "character"};
  const std::int32_t types[] = {SDDS_LONGDOUBLE, SDDS_DOUBLE, SDDS_FLOAT, SDDS_LONG64,
                                SDDS_ULONG64, SDDS_LONG, SDDS_ULONG, SDDS_SHORT,
                                SDDS_USHORT, SDDS_STRING, SDDS_CHARACTER};
  for (std::size_t index = 0; index < sizeof(types) / sizeof(types[0]); ++index)
    assert(SDDS_DefineSimpleColumn(&dataset, names[index], nullptr, types[index]));
  assert(SDDS_WriteLayout(&dataset));
  assert(SDDS_StartPage(&dataset, 2));
  assert(SDDS_SetParameters(&dataset, SDDS_SET_BY_NAME | SDDS_PASS_BY_VALUE,
                            "p64", INT64_C(1234567890123), nullptr));
  double array[] = {1.25, 2.5, 5.0};
  std::int32_t dimensions[] = {3};
  assert(SDDS_SetArray(&dataset, const_cast<char *>("array"), SDDS_CONTIGUOUS_DATA,
                       array, dimensions));
  long double longdoubleValues[] = {1.25L, -2.5L};
  double doubleValues[] = {3.25, -4.5};
  float floatValues[] = {5.25F, -6.5F};
  std::int64_t long64Values[] = {-7, INT64_C(5000000000)};
  std::uint64_t ulong64Values[] = {8, UINT64_C(9000000000)};
  std::int32_t longValues[] = {-9, 10};
  std::uint32_t ulongValues[] = {11, 12};
  std::int16_t shortValues[] = {-13, 14};
  std::uint16_t ushortValues[] = {15, 16};
  char alpha[] = "alpha";
  char spaced[] = "space value";
  char *stringValues[] = {alpha, spaced};
  char characterValues[] = {'A', '!'};
  void *values[] = {longdoubleValues, doubleValues, floatValues, long64Values, ulong64Values,
                    longValues, ulongValues, shortValues, ushortValues, stringValues,
                    characterValues};
  for (std::size_t index = 0; index < sizeof(values) / sizeof(values[0]); ++index)
    assert(SDDS_SetColumn(&dataset, SDDS_SET_BY_NAME, values[index], 2, names[index]));
  assert(SDDS_WritePage(&dataset));
  assert(SDDS_Terminate(&dataset));
}

void cppRead(const std::filesystem::path &path) {
  sdds::ReaderOptions options;
  options.longDoubleEncoding = cLongDoubleEncoding();
  auto reader = sdds::Reader::open(path, options);
  auto page = reader.next();
  assert(page && page->rowCount() == 2);
  assert(page->parameterAs<std::int64_t>("p64") == INT64_C(1234567890123));
  assert(page->arrayAs<double>("array")[2] == 5.0);
  assert(std::fabs(page->columnAs<long double>("longdouble")[1] + 2.5L) < 1e-12L);
  assert(page->columnAs<std::uint64_t>("ulong64")[1] == UINT64_C(9000000000));
  assert(page->columnAs<std::string>("string")[1] == "space value");
  assert(page->columnAs<char>("character")[1] == '!');
  reader.close();
}

void cppWrite(const std::filesystem::path &path, sdds::DataMode mode,
              sdds::MajorOrder major, sdds::ByteOrder order,
              sdds::Compression compression = sdds::Compression::None) {
  const auto layout = allTypesLayout(mode, major, order);
  sdds::WriterOptions options;
  options.compression = compression;
  options.longDoubleEncoding = cLongDoubleEncoding();
  auto writer = sdds::Writer::create(path, layout, options);
  writer.write(allTypesPage(std::make_shared<const sdds::Layout>(layout)));
  writer.close();
  sdds::ReaderOptions readerOptions;
  readerOptions.longDoubleEncoding = cLongDoubleEncoding();
  auto reader = sdds::Reader::open(path, readerOptions);
  assert(reader.layout().associates.size() == 1);
  assert(reader.layout().associates[0].name == "related");
  assert(reader.layout().associates[0].isSdds);
  reader.close();
  cppRead(path);
}

std::vector<char> mutablePath(const std::filesystem::path &path) {
  const std::string text = path.string();
  std::vector<char> result(text.begin(), text.end());
  result.push_back('\0');
  return result;
}

void cRead(const std::filesystem::path &path) {
  SDDS_DATASET dataset{};
  auto filename = mutablePath(path);
  assert(SDDS_InitializeInput(&dataset, filename.data()));
  assert(SDDS_ReadPage(&dataset) == 1);
  assert(SDDS_CountRowsOfInterest(&dataset) == 2);
  std::int64_t parameter = 0;
  assert(SDDS_GetParameter(&dataset, const_cast<char *>("p64"), &parameter));
  assert(parameter == INT64_C(1234567890123));
  auto *longdoubleValues = static_cast<long double *>(
      SDDS_GetColumn(&dataset, const_cast<char *>("longdouble")));
  assert(longdoubleValues && std::fabs(longdoubleValues[0] - 1.25L) < 1e-12L &&
         std::fabs(longdoubleValues[1] + 2.5L) < 1e-12L);
  SDDS_Free(longdoubleValues);
  auto *long64Values = static_cast<std::int64_t *>(
      SDDS_GetColumn(&dataset, const_cast<char *>("long64")));
  assert(long64Values && long64Values[1] == INT64_C(5000000000));
  SDDS_Free(long64Values);
  char **strings = SDDS_GetColumnInString(&dataset, const_cast<char *>("string"));
  assert(strings && std::string(strings[1]) == "space value");
  SDDS_FreeStringArray(strings, 2);
  SDDS_Free(strings);
  SDDS_ARRAY *array = SDDS_GetArray(&dataset, const_cast<char *>("array"), nullptr);
  assert(array && array->elements == 3 && static_cast<double *>(array->data)[2] == 5.0);
  SDDS_FreeArray(array);
  assert(SDDS_Terminate(&dataset));
}

void cWriteRowMode(const std::filesystem::path &path, sdds::DataMode dataMode,
                   sdds::RowCountMode rowCountMode) {
  SDDS_DATASET dataset{};
  auto filename = mutablePath(path);
  assert(SDDS_InitializeOutput(&dataset,
                               dataMode == sdds::DataMode::Ascii ? SDDS_ASCII : SDDS_BINARY,
                               1, nullptr, nullptr, filename.data()));
  assert(SDDS_DefineSimpleColumn(&dataset, "x", nullptr, SDDS_DOUBLE));
  const std::uint32_t cMode = rowCountMode == sdds::RowCountMode::Fixed ?
                                  SDDS_FIXEDROWCOUNT : SDDS_NOROWCOUNT;
  assert(SDDS_SetRowCountMode(&dataset, cMode));
  assert(SDDS_WriteLayout(&dataset));
  assert(SDDS_StartPage(&dataset, 2));
  double values[] = {1.0, 2.0};
  assert(SDDS_SetColumn(&dataset, SDDS_SET_BY_NAME, values, 2, "x"));
  assert(SDDS_WritePage(&dataset));
  assert(SDDS_Terminate(&dataset));
}

void cppReadRows(const std::filesystem::path &path, sdds::RowCountMode mode) {
  auto reader = sdds::Reader::open(path);
  assert(reader.layout().data.rowCountMode == mode);
  auto page = reader.next();
  assert(page && page->rowCount() == 2);
  assert(page->columnAs<double>("x")[1] == 2.0);
  reader.close();
}

void cppWriteRowMode(const std::filesystem::path &path, sdds::DataMode dataMode,
                     sdds::RowCountMode rowCountMode, int extraLines = 0) {
  sdds::DataOptions data;
  data.mode = dataMode;
  data.rowCountMode = rowCountMode;
  data.additionalHeaderLines = extraLines;
  sdds::LayoutBuilder builder;
  builder.setDataOptions(data).addColumn({{"x", {}, {}, {}, {}, sdds::Type::Double}, 0});
  const auto layout = builder.build();
  auto writer = sdds::Writer::create(path, layout);
  sdds::Page page(std::make_shared<const sdds::Layout>(layout));
  page.setColumn("x", std::vector<double>{1.0, 2.0});
  writer.write(std::move(page));
  writer.close();

  SDDS_DATASET dataset{};
  auto filename = mutablePath(path);
  assert(SDDS_InitializeInput(&dataset, filename.data()));
  assert(dataset.layout.data_mode.additional_header_lines == 0);
  assert(SDDS_ReadPage(&dataset) == 1);
  assert(SDDS_CountRowsOfInterest(&dataset) == 2);
  const auto *column = static_cast<const double *>(dataset.data[0]);
  assert(column[0] == 1.0 && column[1] == 2.0);
  assert(SDDS_Terminate(&dataset));
}

void rowCountMatrix(const std::filesystem::path &directory) {
  for (const auto dataMode : {sdds::DataMode::Ascii, sdds::DataMode::Binary}) {
    const std::string modeName = dataMode == sdds::DataMode::Ascii ? "ascii" : "binary";
    const auto cPath = directory / ("c-fixed-" + modeName + ".sdds");
    cWriteRowMode(cPath, dataMode, sdds::RowCountMode::Fixed);
    cppReadRows(cPath, sdds::RowCountMode::Fixed);
    const auto cppPath = directory / ("cpp-fixed-" + modeName + ".sdds");
    cppWriteRowMode(cppPath, dataMode, sdds::RowCountMode::Fixed);
    const auto copied = directory / ("cpp-extra-lines-" + modeName + ".sdds");
    cppWriteRowMode(copied, dataMode, sdds::RowCountMode::Variable, 2);
    cppReadRows(copied, sdds::RowCountMode::Variable);
  }
  const auto cNoCount = directory / "c-no-row-count.sdds";
  cWriteRowMode(cNoCount, sdds::DataMode::Ascii, sdds::RowCountMode::None);
  cppReadRows(cNoCount, sdds::RowCountMode::None);
  const auto cppNoCount = directory / "cpp-no-row-count.sdds";
  cppWriteRowMode(cppNoCount, sdds::DataMode::Ascii, sdds::RowCountMode::None);
}

void versionMatrix(const std::filesystem::path &directory) {
  sdds::LayoutBuilder builder;
  builder.addColumn({{"x", {}, {}, {}, {}, sdds::Type::Double}, 0});
  const auto layout = builder.build();
  for (std::int32_t version = 1; version <= 5; ++version) {
    const auto path = directory / ("version-" + std::to_string(version) + ".sdds");
    sdds::WriterOptions options;
    options.minimumVersion = version;
    auto writer = sdds::Writer::create(path, layout, options);
    sdds::Page page(std::make_shared<const sdds::Layout>(layout));
    page.setColumn("x", std::vector<double>{1.0, 2.0});
    writer.write(std::move(page));
    writer.close();
    SDDS_DATASET dataset{};
    auto filename = mutablePath(path);
    assert(SDDS_InitializeInput(&dataset, filename.data()));
    assert(dataset.layout.version == version);
    assert(SDDS_ReadPage(&dataset) == 1);
    assert(SDDS_Terminate(&dataset));
  }
}

void includeMatrix(const std::filesystem::path &directory) {
  const auto includePath = std::filesystem::absolute(directory / "included-layout.sdds");
  const auto rootPath = directory / "include-root.sdds";
  {
    std::ofstream included(includePath);
    included << "&column name=included, type=long &end\n";
    assert(included.good());
  }
  {
    std::ofstream root(rootPath);
    root << "SDDS1\n"
         << "&include filename=\"" << includePath.generic_string() << "\" &end\n"
         << "&data mode=ascii &end\n"
         << "0\n";
    assert(root.good());
  }

  auto reader = sdds::Reader::open(rootPath);
  assert(reader.layout().columns.size() == 1);
  assert(reader.layout().columns[0].name == "included");
  auto page = reader.next();
  assert(page && page->rowCount() == 0);
  reader.close();

  SDDS_DATASET dataset{};
  auto filename = mutablePath(rootPath);
  assert(SDDS_InitializeInput(&dataset, filename.data()));
  assert(dataset.layout.n_columns == 1);
  assert(std::string(dataset.layout.column_definition[0].name) == "included");
  assert(SDDS_ReadPage(&dataset) == 1);
  assert(SDDS_Terminate(&dataset));
}

/** @brief Reads a whole file as text. @param path Input path. @return File contents. */
std::string fileText(const std::filesystem::path &path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/** @brief Writes text to a file. @param path Output path. @param text File contents. */
void writeText(const std::filesystem::path &path, const std::string &text) {
  std::ofstream output(path, std::ios::binary);
  output << text;
  assert(output.good());
}

/**
 * @brief Checks that C++ reads quoted SDDS1-5 metadata the C library accepts (F-034).
 *
 * The C library keeps SDDS1-5 namelist text verbatim and ends a quoted value only
 * at a quote not preceded by a backslash. Its writer leaves an already escaped
 * quote as it is, so a C copy of a description holding \" keeps the source text,
 * and C++ reads the copy as it reads the source. Older C writers escaped such a
 * quote again, writing \\", which C reads but the C++ reader rejected; C++ must
 * still read those files. A C++-written value that ends with a backslash must
 * still read back.
 *
 * @param directory Artifact directory.
 */
void legacyQuotedMetadata(const std::filesystem::path &directory) {
  const auto source = directory / "quoted-metadata.sdds";
  writeText(source, "SDDS1\n"
                    "&description text=\"say \\\"hi\\\" now\", contents=\"c\" &end\n"
                    "&parameter name=p, type=double, description=\"a \\\"quoted\\\" value\" &end\n"
                    "&column name=x, type=double, units=\"in \\\"\" &end\n"
                    "&data mode=ascii &end\n"
                    "1.5\n2\n1\n2\n");
  const auto copy = directory / "quoted-metadata-copy.sdds";
  SDDS_DATASET input{};
  SDDS_DATASET output{};
  auto inputName = mutablePath(source);
  auto outputName = mutablePath(copy);
  assert(SDDS_InitializeInput(&input, inputName.data()));
  assert(std::string(input.layout.description) == "say \\\"hi\\\" now");
  assert(SDDS_InitializeCopy(&output, &input, outputName.data(), const_cast<char *>("w")));
  output.layout.data_mode.mode = SDDS_BINARY;
  assert(SDDS_WriteLayout(&output));
  while (SDDS_ReadPage(&input) > 0) {
    assert(SDDS_CopyPage(&output, &input));
    assert(SDDS_WritePage(&output));
  }
  assert(SDDS_Terminate(&input));
  assert(SDDS_Terminate(&output));
  assert(fileText(copy).find("say \\\"hi\\\" now") != std::string::npos);
  assert(fileText(copy).find("\\\\\"") == std::string::npos);

  // C++ unescapes \" in SDDS1-5 metadata, in the copy as in the source.
  for (const auto &path : {source, copy}) {
    auto reader = sdds::Reader::open(path);
    const auto &layout = reader.layout();
    assert(layout.description == std::optional<std::string>("say \"hi\" now"));
    assert(layout.contents == std::optional<std::string>("c"));
    assert(layout.parameters.at(0).description == std::optional<std::string>("a \"quoted\" value"));
    assert(layout.columns.at(0).units == std::optional<std::string>("in \""));
    auto page = reader.next();
    assert(page && page->parameterAs<double>("p") == 1.5);
    assert((page->columnAs<double>("x") == std::vector<double>{1.0, 2.0}));
    reader.close();
  }

  // The output of older C writers, which escaped \" again as \\".
  const auto older = directory / "quoted-metadata-older.sdds";
  writeText(older, "SDDS1\n&description text=\"say \\\\\"hi\\\\\" now\", contents=\"c\" &end\n&parameter name=p, type=double, description=\"a \\\\\"quoted\\\\\" value\" &end\n&column name=x, type=double, units=\"in \\\\\"\" &end\n&data mode=ascii &end\n1.5\n2\n1\n2\n");
  auto reader = sdds::Reader::open(older);
  const auto &layout = reader.layout();
  assert(layout.description == std::optional<std::string>("say \\\"hi\\\" now"));
  assert(layout.contents == std::optional<std::string>("c"));
  assert(layout.parameters.at(0).description ==
         std::optional<std::string>("a \\\"quoted\\\" value"));
  assert(layout.columns.at(0).units == std::optional<std::string>("in \\\""));
  auto page = reader.next();
  assert(page && page->parameterAs<double>("p") == 1.5);
  assert((page->columnAs<double>("x") == std::vector<double>{1.0, 2.0}));
  reader.close();

  const auto trailing = directory / "trailing-backslash.sdds";
  sdds::LayoutBuilder builder;
  builder.setDescription(std::string("ends in \\"), std::string("c"))
      .addParameter({{"p", {}, std::string("dir\\"), std::string("say \"hi\\\""), {},
                      sdds::Type::Double}, {}})
      .addColumn({{"x", {}, std::string("a\\"), {}, {}, sdds::Type::Double}, 0});
  auto writer = sdds::Writer::create(trailing, builder.build());
  writer.beginPage(1);
  writer.setParameter("p", 2.5);
  writer.setColumn("x", std::vector<double>{3.0});
  writer.commitPage();
  writer.close();
  reader = sdds::Reader::open(trailing);
  assert(reader.layout().version == 1);
  assert(reader.layout().description == std::optional<std::string>("ends in \\"));
  assert(reader.layout().contents == std::optional<std::string>("c"));
  assert(reader.layout().parameters.at(0).units == std::optional<std::string>("dir\\"));
  assert(reader.layout().parameters.at(0).description ==
         std::optional<std::string>("say \"hi\\\""));
  assert(reader.layout().columns.at(0).units == std::optional<std::string>("a\\"));
  page = reader.next();
  assert(page && page->parameterAs<double>("p") == 2.5);
  reader.close();
}

/**
 * @brief Checks that C++ ends quoted SDDS1-5 values where the C library does (F-043).
 *
 * C ends a quoted value only at a quote that no backslash precedes, so in the \\"
 * written by C copies of quoted metadata the quote never ends the value, even when
 * "word=" text follows it. C++ must read the same value, not stop at the first \\".
 * A C++-written value ending in a backslash ends in \\", which C cannot read; C++
 * must still read it back, also when the next value starts with "word=".
 *
 * @param directory Artifact directory.
 */
void legacyEscapedQuotes(const std::filesystem::path &directory) {
  struct Case {
    const char *headerValue;
    const char *expected;
  };
  const Case cases[] = {
      {R"("x=\\"1\\" y=\\"2\\"")", R"(x=\"1\" y=\"2\")"},
      {R"("Set \\"mode=fast\\"")", R"(Set \"mode=fast\")"},
      {R"(in\\")", R"(in\")"},
  };
  int index = 0;
  for (const auto &entry : cases) {
    const auto path = directory / ("escaped-quote-" + std::to_string(index++) + ".sdds");
    writeText(path, std::string("SDDS1\n&parameter name=p, type=string, fixed_value=") + entry.headerValue +
                        ", &end\n&column name=c, description=" + entry.headerValue +
                        ", type=double, &end\n&data mode=ascii, &end\n1\n1.5\n");
    SDDS_DATASET input{};
    auto name = mutablePath(path);
    assert(SDDS_InitializeInput(&input, name.data()));
    assert(SDDS_ReadPage(&input) == 1);
    char *cValue = nullptr;
    assert(SDDS_GetParameter(&input, const_cast<char *>("p"), &cValue));
    assert(std::string(cValue) == entry.expected);
    free(cValue);
    assert(SDDS_Terminate(&input));

    auto reader = sdds::Reader::open(path);
    const auto &layout = reader.layout();
    assert(layout.parameters.at(0).fixedValue == std::optional<std::string>(entry.expected));
    assert(layout.columns.at(0).description == std::optional<std::string>(entry.expected));
    auto page = reader.next();
    assert(page && page->parameterAs<std::string>("p") == entry.expected);
    assert((page->columnAs<double>("c") == std::vector<double>{1.5}));
    reader.close();
  }

  for (const char *description : {"x=1", "x=1 y"}) {
    const auto path = directory / (std::string("trailing-backslash-") +
                                   (std::string(description).find(' ') == std::string::npos ? "1" : "2") + ".sdds");
    sdds::LayoutBuilder builder;
    builder.addParameter({{"p", {}, std::string("dir\\"), std::string(description), {}, sdds::Type::Double}, {}})
        .addColumn({{"x", {}, std::string("a\\"), std::string(description), {}, sdds::Type::Double}, 0});
    auto writer = sdds::Writer::create(path, builder.build());
    writer.beginPage(1);
    writer.setParameter("p", 2.5);
    writer.setColumn("x", std::vector<double>{3.0});
    writer.commitPage();
    writer.close();
    auto reader = sdds::Reader::open(path);
    assert(reader.layout().version < 6);
    assert(reader.layout().parameters.at(0).units == std::optional<std::string>("dir\\"));
    assert(reader.layout().parameters.at(0).description == std::optional<std::string>(description));
    assert(reader.layout().columns.at(0).units == std::optional<std::string>("a\\"));
    assert(reader.layout().columns.at(0).description == std::optional<std::string>(description));
    auto page = reader.next();
    assert(page && page->parameterAs<double>("p") == 2.5);
    assert((page->columnAs<double>("x") == std::vector<double>{3.0}));
    reader.close();
  }
}

/** @brief Reads one long value with the C library. @param dataset Open dataset. @param name Parameter name. @return Value. */
std::int32_t cLongParameter(SDDS_DATASET *dataset, const char *name) {
  std::int32_t value = 0;
  assert(SDDS_GetParameter(dataset, const_cast<char *>(name), &value));
  return value;
}

/**
 * @brief Checks that C reads C++ ASCII output whose definitions carry a field length (F-040).
 *
 * The C++ writer writes free-format data, so it must not declare the field length: a C
 * reader would split the data at that width.  Covers SDDS1 and SDDS6 headers.
 *
 * @param directory Artifact directory.
 */
void fieldLengthNotDeclared(const std::filesystem::path &directory) {
  for (const std::int32_t version : {1, 6}) {
    sdds::DataOptions data;
    data.mode = sdds::DataMode::Ascii;
    sdds::LayoutBuilder builder;
    builder.setDataOptions(data)
        .addColumn({{"x", {}, {}, {}, {}, sdds::Type::Double}, 10})
        .addColumn({{"s", {}, {}, {}, {}, sdds::Type::String}, 5});
    const auto layout = builder.build();
    const auto path = directory / ("field-length-" + std::to_string(version) + ".sdds");
    sdds::WriterOptions options;
    options.minimumVersion = version;
    auto writer = sdds::Writer::create(path, layout, options);
    sdds::Page page(std::make_shared<const sdds::Layout>(layout));
    page.setColumn("x", std::vector<double>{123456.0, -2.5});
    page.setColumn("s", std::vector<std::string>{"ab   ", "c d"});
    writer.write(std::move(page));
    writer.close();
    assert(fileText(path).find("field_length") == std::string::npos);

    SDDS_DATASET dataset{};
    auto filename = mutablePath(path);
    assert(SDDS_InitializeInput(&dataset, filename.data()));
    assert(dataset.layout.version == version);
    assert(SDDS_ReadPage(&dataset) == 1);
    assert(SDDS_CountRowsOfInterest(&dataset) == 2);
    auto *x = static_cast<double *>(SDDS_GetColumn(&dataset, const_cast<char *>("x")));
    assert(x && x[0] == 123456.0 && x[1] == -2.5);
    SDDS_Free(x);
    char **strings = SDDS_GetColumnInString(&dataset, const_cast<char *>("s"));
    assert(strings && std::string(strings[0]) == "ab   " && std::string(strings[1]) == "c d");
    SDDS_FreeStringArray(strings, 2);
    SDDS_Free(strings);
    assert(SDDS_Terminate(&dataset));
  }
}

/**
 * @brief Checks that C++ accepts integers with a leading '+', as C sscanf does (F-034).
 *
 * Covers fixed values, parameter, array, and column tokens, array dimensions, row
 * counts, and SDDS1-5 namelist integers. Enum codes keep the stricter grammar
 * that both libraries share, so "+10" is still rejected there.
 *
 * @param directory Artifact directory.
 */
void plusSignedIntegers(const std::filesystem::path &directory) {
  const auto legacy = directory / "plus-signed-v5.sdds";
  writeText(legacy, "SDDS5\n"
                    "&parameter name=g, type=long, fixed_value=\"+7\" &end\n"
                    "&parameter name=s, type=short &end\n"
                    "&array name=a, type=long64, dimensions=+1 &end\n"
                    "&column name=l, type=long &end\n"
                    "&column name=u, type=ulong64 &end\n"
                    "&column name=us, type=ushort &end\n"
                    "&data mode=ascii, lines_per_row=+1 &end\n"
                    "+3\n"
                    "+2          ! 1-dimensional array a:\n"
                    "+5 -6\n"
                    "+2\n"
                    "+1 +8 +9\n"
                    "-2 +10 +11\n");
  const auto modern = directory / "plus-signed-v6.sdds";
  writeText(modern, "SDDS6\n"
                    "&parameter name=g, type=long, fixed_value=\"+7\" &end\n"
                    "&column name=l, type=long &end\n"
                    "&column name=e, type=enum, enum_values=\"0:A,10:B\" &end\n"
                    "&data mode=ascii &end\n"
                    "+2\n"
                    "+1 10\n"
                    "-2 0\n");
  for (const auto &path : {legacy, modern}) {
    SDDS_DATASET dataset{};
    auto filename = mutablePath(path);
    assert(SDDS_InitializeInput(&dataset, filename.data()));
    assert(SDDS_ReadPage(&dataset) == 1);
    assert(SDDS_RowCount(&dataset) == 2);
    assert(cLongParameter(&dataset, "g") == 7);
    assert(SDDS_Terminate(&dataset));
  }

  auto reader = sdds::Reader::open(legacy);
  assert(reader.layout().arrays.at(0).dimensions == 1);
  auto page = reader.next();
  assert(page && page->parameterAs<std::int32_t>("g") == 7);
  assert(page->parameterAs<std::int16_t>("s") == 3);
  assert(page->array("a").dimensions == std::vector<std::int32_t>{2});
  assert((std::get<std::vector<std::int64_t>>(page->array("a").values) ==
          std::vector<std::int64_t>{5, -6}));
  assert((page->columnAs<std::int32_t>("l") == std::vector<std::int32_t>{1, -2}));
  assert((page->columnAs<std::uint64_t>("u") == std::vector<std::uint64_t>{8, 10}));
  assert((page->columnAs<std::uint16_t>("us") == std::vector<std::uint16_t>{9, 11}));
  reader.close();
  reader = sdds::Reader::open(modern);
  page = reader.next();
  assert(page && page->parameterAs<std::int32_t>("g") == 7);
  assert((page->columnAs<std::int32_t>("l") == std::vector<std::int32_t>{1, -2}));
  reader.close();

  const auto enumCode = directory / "plus-signed-enum.sdds";
  writeText(enumCode, "SDDS6\n"
                      "&column name=e, type=enum, enum_values=\"0:A,10:B\" &end\n"
                      "&data mode=ascii &end\n"
                      "1\n"
                      "+10\n");
  SDDS_DATASET dataset{};
  auto filename = mutablePath(enumCode);
  assert(SDDS_InitializeInput(&dataset, filename.data()));
  assert(SDDS_ReadPage(&dataset) != 1);
  SDDS_ClearErrors();
  assert(SDDS_Terminate(&dataset));
  bool threw = false;
  try {
    reader = sdds::Reader::open(enumCode);
    (void)reader.next();
  } catch (const sdds::FormatError &) {
    threw = true;
  }
  assert(threw);
}

}  // namespace

int main(int argc, char **argv) {
  // The C library requires explicit opt-in on platforms whose long double is
  // an eight-byte double, including Apple Silicon and MSVC.
  if (cLongDoubleEncoding() == sdds::LongDoubleEncoding::LegacyFloat64) {
#if defined(_WIN32)
    if (_putenv_s("SDDS_LONGDOUBLE_64BITS", "1") != 0)
      return 1;
#else
    if (setenv("SDDS_LONGDOUBLE_64BITS", "1", 1) != 0)
      return 1;
#endif
  }
  if (argc != 2) return 2;
  const std::filesystem::path directory(argv[1]);
  std::filesystem::create_directories(directory);
  const auto cOutput = directory / "c-to-cpp.sdds";
  cWrite(cOutput);
  cppRead(cOutput);
  for (const auto mode : {sdds::DataMode::Ascii, sdds::DataMode::Binary}) {
    for (const auto major : {sdds::MajorOrder::Row, sdds::MajorOrder::Column}) {
      if (mode == sdds::DataMode::Ascii && major == sdds::MajorOrder::Column) continue;
      for (const auto order : {sdds::ByteOrder::Little, sdds::ByteOrder::Big}) {
        const auto path = directory / (std::string(mode == sdds::DataMode::Ascii ? "ascii" : "binary") +
                                       (major == sdds::MajorOrder::Row ? "-row" : "-column") +
                                       (order == sdds::ByteOrder::Little ? "-little.sdds" :
                                                                          "-big.sdds"));
        cppWrite(path, mode, major, order);
        cRead(path);
      }
    }
  }
  for (const auto compression : {sdds::Compression::Gzip, sdds::Compression::Xz,
                                 sdds::Compression::Lzma}) {
    const char *extension = compression == sdds::Compression::Gzip ? ".sdds.gz" :
                            compression == sdds::Compression::Xz ? ".sdds.xz" : ".sdds.lzma";
    const auto path = directory / (std::string("compressed") + extension);
    cppWrite(path, sdds::DataMode::Binary, sdds::MajorOrder::Row,
             sdds::ByteOrder::Little, compression);
    cRead(path);
  }
  versionMatrix(directory);
  rowCountMatrix(directory);
  includeMatrix(directory);
  legacyQuotedMetadata(directory);
  legacyEscapedQuotes(directory);
  plusSignedIntegers(directory);
  fieldLengthNotDeclared(directory);
  return 0;
}
