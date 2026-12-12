/**
 * @file SDDSEditorTests.cc
 * @brief Offscreen regression tests for editor persistence and editing behavior.
 * @details Includes the implementation to test its internal models and parsers
 * without adding a diagnostic interface to the application.
 * @copyright Copyright (c) 2026 UChicago Argonne, LLC.
 * @license See LICENSE in the repository root.
 */
// Match SDDSlib's compression configuration when constructing malformed fixtures.
#ifndef zLib
#define zLib
#endif
#include "SDDSEditor.cc"
extern "C" {
#include "../../SDDSlib/SDDS_internal.h"
}
#undef QMessageBox
#undef QInputDialog
// mdb.h supplies a Windows sleep macro that conflicts with QThread::sleep.
#ifdef sleep
#undef sleep
#endif
#include <QElapsedTimer>
#include <QBrush>
#include <QCheckBox>
#include <QLibraryInfo>
#include <QtTest/QTest>
#include <clocale>
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

/** Fail with a named assertion that is attributable to this test program. */
static void require(bool condition, const char *message) {
  if (!condition) {
    fprintf(stderr, "FAIL sddseditor_tests: %s\n", message);
    std::exit(1);
  }
}

/** Read an artifact without changing it. */
static QByteArray readFile(const QString &path) {
  QFile file(path);
  require(file.open(QIODevice::ReadOnly), "open artifact for reading");
  return file.readAll();
}

/** Write a known fixture. */
static void putFile(const QString &path, const QByteArray &contents) {
  QFile file(path);
  require(file.open(QIODevice::WriteOnly), "open fixture for writing");
  require(file.write(contents) == contents.size(), "write fixture");
}

/** Write invalid headers through the compression APIs used by the SDDS reader. */
static void putCompressedFile(const QString &path, const QByteArray &contents) {
  const QByteArray name = path.toLocal8Bit();
  if (path.endsWith(".gz")) {
    gzFile file = gzopen(name.constData(), "wb");
    require(file && gzwrite(file, contents.constData(), static_cast<unsigned>(contents.size())) == contents.size(),
            "write gzip header fixture");
    require(gzclose(file) == Z_OK, "close gzip header fixture");
  } else if (path.endsWith(".xz")) {
    auto *file = static_cast<struct lzmafile *>(lzma_open(name.constData(), "wb"));
    require(file && lzma_write(file, contents.constData(), static_cast<size_t>(contents.size())) == contents.size(),
            "write xz header fixture");
    require(lzma_close(file) == 0, "close xz header fixture");
  } else {
    putFile(path, contents);
  }
}

/** Create a real symbolic link; Windows allows this with Developer Mode or elevation. */
static bool makeSymbolicLink(const QString &target, const QString &link) {
#ifdef _WIN32
  const std::wstring from = QDir::toNativeSeparators(link).toStdWString();
  const std::wstring to = QDir::toNativeSeparators(target).toStdWString();
  return CreateSymbolicLinkW(from.c_str(), to.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
#else
  return QFile::link(target, link);
#endif
}

/** Failed save checks; counted so that one run reports every one of them. */
static int saveCheckFailures = 0;

/** Report a save check without ending the run; main fails if any did not pass. */
static void checkSave(bool ok, const char *label) {
  fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
  if (!ok)
    ++saveCheckFailures;
}

#ifndef _WIN32
/** The text a symbolic link holds, read from the system rather than through Qt. */
static QByteArray linkTextOnDisk(const QString &link) {
  char text[4096];
  const ssize_t length = ::readlink(QFile::encodeName(link).constData(), text, sizeof(text));
  return length < 0 ? QByteArray() : QByteArray(text, static_cast<int>(length));
}

/** The status of a fixture, which must exist. */
static struct stat fileStatus(const QString &path) {
  struct stat status;
  require(::stat(QFile::encodeName(path).constData(), &status) == 0, "read fixture status");
  return status;
}

/** A group this account may give files other than its default group. */
static bool otherOwnGroup(gid_t *group) {
  gid_t groups[256];
  const int count = ::getgroups(256, groups);
  for (int i = 0; i < count; ++i)
    if (groups[i] != ::getegid()) {
      *group = groups[i];
      return true;
    }
  return false;
}
#endif

/** Accepts warnings so unattended tests never block; a test that answers a prompt itself pauses it. */
static QTimer *messageBoxAccepter = nullptr;

/** Operate a real editor dialog through Qt's event loop. */
static void acceptDialog(const QString &title, std::function<void(QDialog *)> configure) {
  QTimer::singleShot(0, [title, configure]() {
    for (QWidget *widget : QApplication::topLevelWidgets()) {
      QDialog *dialog = qobject_cast<QDialog *>(widget);
      if (dialog && dialog->windowTitle() == title) {
        configure(dialog);
        dialog->accept();
        return;
      }
    }
    require(false, "expected editor dialog exists");
  });
}

class SDDSEditorTests {
public:
  /** A nonmodal popup may outlive the window used for its queued placement. */
  static void popupOwnerLifetime() {
    QWidget *owner = new QWidget;
    QDialog popup;
    configureEditorPopupDialog(&popup, owner, Qt::NonModal);
    delete owner;
    QCoreApplication::processEvents();
    fprintf(stdout, "PASS popup placement after owner destruction\n");
  }
  /** Verify categorical editing, dictionary replacement and exact persistence. */
  static void enums(const QString &root) {
    fprintf(stdout, "sddseditor_tests: SDDS6 enums\n");
    SDDSEditor editor;
    setup(editor);
    const char *mapping = "0:OFF,10:ON,-1:FAULT";
    require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr, mapping, 0) == 1, "define editor enum column");
    require(SDDS_DefineEnumParameter(&editor.dataset, "StateParameter", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 0, "define editor enum parameter");
    require(SDDS_DefineEnumParameter(&editor.dataset, "FixedState", nullptr, nullptr, nullptr, nullptr, mapping, const_cast<char *>("-1")) == 1, "define fixed enum parameter");
    require(SDDS_DefineEnumArray(&editor.dataset, "StateArray", nullptr, nullptr, nullptr, nullptr, mapping, 0, 1, nullptr) == 1, "define editor enum array");
    require(SDDS_SaveLayout(&editor.dataset), "save enum layout");
    editor.pages[0].columns.append({"OFF", "ON", "FAULT"});
    editor.pages[0].parameters = {"ON", "FAULT"};
    editor.pages[0].arrays.append({{"OFF", "FAULT", "ON"}, {3}});
    editor.populateModels();
    const QModelIndex cell = editor.columnModel->index(1, 1);
    require(cell.data(Qt::EditRole).toString() == "ON" && cell.data(Qt::DisplayRole).toString() == "ON (10)", "enum display includes code without changing raw label");
    require(!editor.columnModel->setData(cell, "unknown") && editor.pages[0].columns[1][1] == "ON", "reject unmapped enum edit");
    SDDSItemDelegate delegate([](const QModelIndex &) { return SDDS_ENUM; }, editor.undoStack);
    QWidget parent;
    QWidget *widget = delegate.createEditor(&parent, QStyleOptionViewItem(), cell);
    QComboBox *combo = qobject_cast<QComboBox *>(widget);
    require(combo && combo->count() == 3, "enum editor offers only declared states");
    delegate.setEditorData(combo, cell);
    require(combo->currentData().toString() == "ON", "enum editor selects existing label");
    combo->setCurrentIndex(combo->findData("FAULT"));
    delegate.setModelData(combo, editor.columnModel, cell);
    require(editor.pages[0].columns[1][1] == "FAULT", "enum selection updates model");
    editor.undoStack->undo();
    require(editor.pages[0].columns[1][1] == "ON", "enum selection supports undo");
    delete widget;
    for (bool ascii : {false, true}) {
      editor.asciiSave = ascii;
      const QString path = root + (ascii ? "/enum-ascii.sdds" : "/enum-binary.sdds");
      require(editor.writeFile(path), "save all enum element kinds");
      SDDSEditor loaded;
      require(loaded.loadFile(path), "reopen enum document");
      require(loaded.pages[0].columns[1] == editor.pages[0].columns[1] && loaded.pages[0].parameters[0] == "ON" && loaded.pages[0].parameters[1] == "FAULT", "enum labels survive save/reopen");
      require(SDDS_EnumDefinitionsEqual(loaded.dataset.layout.column_definition[1].enum_definition, editor.dataset.layout.column_definition[1].enum_definition), "enum mapping survives save/reopen");
    }
    require(editor.replaceEnumMapping(0, 1, "7:OFF,8:ON,9:FAULT"), "replace mapping through a new layout");
    require(editor.pages[0].columns[1][1] == "ON" && cell.data(Qt::DisplayRole).toString() == "ON (8)", "dictionary replacement retains label meaning");
    require(!editor.replaceEnumMapping(0, 1, "7:OFF,9:FAULT"), "reject mapping that removes used labels");
    require(editor.writeFile(root + "/enum-remapped.sdds"), "save remapped document");
    SDDSEditor loaded;
    require(loaded.loadFile(root + "/enum-remapped.sdds") && SDDS_EnumCodeToLabel(loaded.dataset.layout.column_definition[1].enum_definition, 8), "reopen remapped enum codes");

    // Definitions in undo snapshots own independent dictionaries. Deleting an
    // enum must release the document's dictionary without invalidating either
    // its surviving fields or the snapshots restored by Undo/Redo.
    loaded.deleteParameterRows({0});
    require(loaded.dataset.layout.n_parameters == 1 &&
                QString::fromUtf8(SDDS_EnumCodeToLabel(loaded.dataset.layout.parameter_definition[0].enum_definition, -1)) == "FAULT",
            "deleting an enum parameter preserves the shifted fixed enum");
    loaded.undoStack->undo();
    require(loaded.dataset.layout.n_parameters == 2 && loaded.pages[0].parameters[0] == "ON" &&
                SDDS_EnumDefinitionsEqual(loaded.dataset.layout.parameter_definition[0].enum_definition,
                                           editor.dataset.layout.parameter_definition[0].enum_definition),
            "undo restores an independent enum parameter dictionary");
    loaded.undoStack->redo();
    require(loaded.dataset.layout.n_parameters == 1, "redo deletes the enum parameter");
    loaded.undoStack->undo();

    loaded.deleteColumnIndexes({1});
    require(loaded.dataset.layout.n_columns == 1 && loaded.pages[0].columns[0] == editor.pages[0].columns[0],
            "deleting an enum column preserves primitive columns");
    loaded.undoStack->undo();
    require(loaded.dataset.layout.n_columns == 2 && loaded.pages[0].columns[1][1] == "ON" &&
                QString::fromUtf8(SDDS_EnumCodeToLabel(loaded.dataset.layout.column_definition[1].enum_definition, 8)) == "ON",
            "undo restores the remapped enum column dictionary");
    loaded.undoStack->redo();
    require(loaded.dataset.layout.n_columns == 1, "redo deletes the enum column");
    loaded.undoStack->undo();

    loaded.deleteArrayIndexes({1});
    require(loaded.dataset.layout.n_arrays == 1 && loaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values,
            "deleting an enum array preserves primitive arrays");
    loaded.undoStack->undo();
    require(loaded.dataset.layout.n_arrays == 2 && loaded.pages[0].arrays[1].values[1] == "FAULT" &&
                SDDS_EnumDefinitionsEqual(loaded.dataset.layout.array_definition[1].enum_definition,
                                           editor.dataset.layout.array_definition[1].enum_definition),
            "undo restores an independent enum array dictionary");
    loaded.undoStack->redo();
    require(loaded.dataset.layout.n_arrays == 1, "redo deletes the enum array");
    loaded.deleteColumnIndexes({1});
    loaded.deleteParameterRows({0, 1});
    require(loaded.dataset.layout.n_parameters == 0, "delete the last enum parameter definitions");
    loaded.undoStack->clear();
    require(loaded.writeFile(root + "/enum-deleted.sdds"), "save after deleting enums and releasing undo snapshots");
    SDDSEditor primitive;
    require(primitive.loadFile(root + "/enum-deleted.sdds") && primitive.dataset.layout.n_parameters == 0 &&
                primitive.dataset.layout.n_columns == 1 && primitive.dataset.layout.n_arrays == 1,
            "reopen the surviving primitive fields after enum deletion");
  }
  /** Copy raw categorical labels even when another label matches their display text. */
  static void enumClipboard() {
    fprintf(stdout, "sddseditor_tests: enum clipboard labels\n");
    for (int kind = 0; kind < 3; ++kind) {
      SDDSEditor editor;
      setup(editor);
      const char *mapping = "0:OFF,10:ON,20:ON (10)";
      require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr, mapping, 0) == 1,
              "define clipboard enum column");
      require(SDDS_DefineEnumParameter(&editor.dataset, "SourceState", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 0 &&
                  SDDS_DefineEnumParameter(&editor.dataset, "TargetState", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 1,
              "define clipboard enum parameters");
      require(SDDS_DefineEnumArray(&editor.dataset, "StateArray", nullptr, nullptr, nullptr, nullptr, mapping, 0, 1, nullptr) == 1,
              "define clipboard enum array");
      require(SDDS_SaveLayout(&editor.dataset), "save clipboard enum layout");
      editor.pages[0].columns.append({"ON", "OFF", "ON (10)"});
      editor.pages[0].parameters = {"ON", "OFF"};
      editor.pages[0].arrays.append({{"ON", "OFF", "ON (10)"}, {3}});
      editor.populateModels();
      editor.show();
      QCoreApplication::processEvents();

      QTableView *view = kind == 0 ? editor.columnView : kind == 1 ? editor.paramView : editor.arrayView;
      const QModelIndex source = kind == 0 ? editor.columnModel->index(0, 1) :
          kind == 1 ? editor.parameterValueCell(0) : editor.arrayModel->index(0, 1);
      const QModelIndex target = kind == 0 ? editor.columnModel->index(1, 1) :
          kind == 1 ? editor.parameterValueCell(1) : editor.arrayModel->index(1, 1);
      auto selectCell = [&](const QModelIndex &index) {
        editor.activateWindow();
        QCoreApplication::processEvents();
        view->setCurrentIndex(index);
        view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
        view->setFocus();
        QCoreApplication::processEvents();
        require(editor.focusedTable() == view, "enum clipboard targets the selected main table");
      };
      for (const QString &label : {QStringLiteral("ON"), QStringLiteral("ON (10)")}) {
        view->model()->setData(source, label);
        view->model()->setData(target, "OFF");
        editor.undoStack->clear();
        selectCell(source);
        editor.copy();
        const QMimeData *mime = QApplication::clipboard()->mimeData();
        require(mime && mime->text() == label && mime->hasFormat(editorCellsMime),
                "enum copy uses the raw label in the text clipboard");
        const QJsonArray copied = QJsonDocument::fromJson(mime->data(editorCellsMime)).array();
        require(copied.size() == 1 && copied[0].toArray().size() == 1 && copied[0].toArray()[0].toString() == label,
                "enum copy uses the raw label in the private clipboard");
        selectCell(target);
        editor.paste();
        require(target.data(Qt::EditRole).toString() == label,
                "enum private clipboard paste preserves the original state");
        editor.undoStack->undo();
        require(target.data(Qt::EditRole).toString() == "OFF", "enum clipboard paste undoes as one edit");
        editor.undoStack->redo();
        require(target.data(Qt::EditRole).toString() == label, "enum clipboard paste redoes the original state");

        editor.undoStack->undo();
        QApplication::clipboard()->setText(label);
        editor.paste();
        require(target.data(Qt::EditRole).toString() == label,
                "enum plain-text clipboard paste preserves the original state");
      }
    }
  }

  /** Rejected categorical edits preserve the saved state and an existing Redo. */
  static void enumRejectedEdits() {
    fprintf(stdout, "sddseditor_tests: rejected enum edits preserve history\n");
    for (int kind = 0; kind < 3; ++kind) {
      SDDSEditor editor;
      setup(editor);
      const char *mapping = "0:OFF,10:ON,-1:FAULT,20:OFFX";
      require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr, mapping, 0) == 1,
              "define rejected-edit enum column");
      require(SDDS_DefineEnumParameter(&editor.dataset, "StateParameter", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 0,
              "define rejected-edit enum parameter");
      require(SDDS_DefineEnumArray(&editor.dataset, "StateArray", nullptr, nullptr, nullptr, nullptr, mapping, 0, 1, nullptr) == 1,
              "define rejected-edit enum array");
      require(SDDS_SaveLayout(&editor.dataset), "save rejected-edit enum layout");
      editor.pages[0].columns.append({"OFF", "ON", "FAULT"});
      editor.pages[0].parameters = {"OFF"};
      editor.pages[0].arrays.append({{"OFF", "ON", "FAULT"}, {3}});
      editor.populateModels();
      editor.show();
      QCoreApplication::processEvents();
      QTableView *view = kind == 0 ? editor.columnView : kind == 1 ? editor.paramView : editor.arrayView;
      const QModelIndex index = kind == 0 ? editor.columnModel->index(0, 1) :
          kind == 1 ? editor.parameterValueCell(0) : editor.arrayModel->index(0, 1);
      QAbstractItemModel *model = view->model();
      auto selectCell = [&]() {
        editor.activateWindow();
        QCoreApplication::processEvents();
        view->setCurrentIndex(index);
        view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
        view->setFocus();
        QCoreApplication::processEvents();
        require(editor.focusedTable() == view, "enum edit operation targets the selected main table");
      };
      require(applyCellEditWithUndo(editor.undoStack, model, index, "ON"), "create a valid enum edit");
      editor.undoStack->undo();
      editor.dirty = false;
      const int count = editor.undoStack->count();
      auto unchanged = [&]() {
        require(index.data(Qt::EditRole).toString() == "OFF" &&
                    editor.undoStack->count() == count && editor.undoStack->index() == 0 &&
                    editor.undoStack->canRedo() && !editor.dirty,
                "rejected enum edit leaves data, history, Redo and saved state unchanged");
      };
      require(!applyCellEditWithUndo(editor.undoStack, model, index, "UNKNOWN"),
              "shared undo helper rejects undeclared enum labels through every model");
      unchanged();
      selectCell();
      QApplication::clipboard()->setText("UNKNOWN");
      editor.paste();
      unchanged();
      selectCell();
      editor.deleteCells();
      unchanged();
      struct Pending { QModelIndex idx; QString value; };
      const QVector<Pending> rejected = {{index, "UNKNOWN"}};
      require(!applyCellEditsWithUndo(editor.undoStack, model, rejected, "Rejected enum edit"),
              "bulk undo helper rejects enum edits before opening its macro");
      unchanged();

      // OFFX is valid, but ONX is not. Validate the complete formula before
      // applying even the first cell in a selected enum column or array.
      selectCell();
      if (kind != 1)
        view->selectionModel()->select(model->index(1, 1), QItemSelectionModel::Select);
      acceptDialog("Apply Text Formula", [kind](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText(kind == 1 ? "UNKNOWN" : "${x}X");
      });
      editor.applyTextFormula(view);
      unchanged();

      if (kind == 0) {
        editor.searchColumn(1);
        QDialog *dialog = editor.searchColumnDialog;
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        require(fields.size() == 2, "enum search exposes query and replacement fields");
        fields[0]->setText("OFF");
        fields[1]->setText("UNKNOWN");
        for (const QString &action : {QString("Replace"), QString("Replace All"), QString("Replace Selected")}) {
          view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
          bool clicked = false;
          for (QPushButton *button : dialog->findChildren<QPushButton *>())
            if (button->text() == action) {
              button->click();
              clicked = true;
              break;
            }
          require(clicked, "enum search replacement action exists");
          unchanged();
        }
        dialog->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      } else if (kind == 2) {
        editor.openArrayViewer(1);
        auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
        viewer->table()->setCurrentIndex(viewer->sliceModel()->index(0, 0));
        require(!viewer->pasteText("UNKNOWN"), "array viewer preflights invalid enum paste");
        unchanged();
        require(!viewer->pasteText("OFFX\nUNKNOWN"), "array viewer rejects a mixed enum paste atomically");
        unchanged();
        viewer->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      }
      selectCell();
      QApplication::clipboard()->setText("ON");
      editor.paste();
      require(index.data(Qt::EditRole).toString() == "ON" && editor.dirty && editor.undoStack->canUndo(),
              "valid enum paste remains editable and undoable");
      editor.undoStack->undo();
      require(index.data(Qt::EditRole).toString() == "OFF", "Undo restores the enum label after a valid paste");
    }
  }

  /** Match the toolkit's exact UTF-8 enum order while retaining complete rows. */
  static void enumSorting(const QString &root) {
    fprintf(stdout, "sddseditor_tests: enum label sorting\n");
    SDDSEditor editor;
    setup(editor);
    const QString bmp = QString::fromUtf8("\xee\x80\x80"); // U+E000
    const QString astral = QString::fromUtf8("\xf0\x9f\x98\x80"); // U+1F600
    const QByteArray mapping = QByteArray("-5:") + bmp.toUtf8() + ",42:" + astral.toUtf8() +
        ",100:state2,0:state10";
    require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr,
                                  mapping.constData(), 0) == 1, "define enum sorting column");
    require(SDDS_SaveLayout(&editor.dataset), "save enum sorting layout");
    const QVector<QString> labels = {astral, "state2", bmp, "state10", "state2"};
    const QVector<QString> rowIds = {"1", "2", "3", "4", "5"};
    editor.pages[0].columns = {rowIds, labels};
    editor.populateModels();
    editor.sortColumn(1, Qt::AscendingOrder);
    require(editor.pages[0].columns[1] == QVector<QString>({"state10", "state2", "state2", bmp, astral}) &&
                editor.pages[0].columns[0] == QVector<QString>({"4", "2", "5", "3", "1"}),
            "ascending enum sort uses UTF-8 bytes instead of UTF-16 or natural digit order");
    editor.undoStack->undo();
    require(editor.pages[0].columns[1] == labels && editor.pages[0].columns[0] == rowIds,
            "undo restores all rows after enum sorting");
    editor.sortColumn(1, Qt::DescendingOrder);
    const QVector<QString> descending = {astral, bmp, "state2", "state2", "state10"};
    const QVector<QString> descendingIds = {"1", "3", "2", "5", "4"};
    require(editor.pages[0].columns[1] == descending && editor.pages[0].columns[0] == descendingIds,
            "descending enum sort reverses UTF-8 order and preserves equal-label row order");
    const QString path = root + "/enum-sorted.sdds";
    require(editor.writeFile(path), "save enum-sorted rows");
    SDDSEditor loaded;
    require(loaded.loadFile(path) && loaded.pages[0].columns[1] == descending &&
                loaded.pages[0].columns[0] == descendingIds,
            "enum sorting preserves label meanings and complete rows on save/reopen");
  }

  /** Row filters compare complete categorical labels without numeric coercion. */
  static void enumFiltering(const QString &root) {
    fprintf(stdout, "sddseditor_tests: enum label filtering\n");
    SDDSEditor source;
    setup(source);
    const QString bmp = QString::fromUtf8("\xee\x80\x80"); // U+E000
    const QString astral = QString::fromUtf8("\xf0\x9f\x98\x80"); // U+1F600
    const QByteArray mapping = QByteArray("0:01,1:1,2:1.0,3:1e0,4: 1,5:1 ,6:ON,7:on,8:") +
        bmp.toUtf8() + ",9:" + astral.toUtf8();
    for (const char *name : {"State", "OtherState"})
      require(SDDS_DefineEnumColumn(&source.dataset, name, nullptr, nullptr, nullptr, nullptr,
                                    mapping.constData(), 0) >= 0, "define enum filtering column");
    require(SDDS_DefineColumn(&source.dataset, "Text", nullptr, nullptr, nullptr, nullptr,
                              SDDS_STRING, 0) >= 0, "define primitive filtering column");
    require(SDDS_SaveLayout(&source.dataset), "save enum filtering layout");
    const QVector<QString> labels = {"01", "1", "1.0", "1e0", " 1", "1 ", "ON", "on", bmp, astral};
    const QVector<QString> ones(labels.size(), QStringLiteral("1"));
    source.pages[0].columns = {ones, labels, ones, ones};
    source.populateModels();
    const QString path = root + "/enum-filter.sdds";
    require(source.writeFile(path), "save enum filtering document");
    SDDSEditor editor;
    require(editor.loadFile(path) && editor.pages[0].columns[1] == labels,
            "load exact enum filtering labels from the native dictionary");

    auto checkFilter = [&](const QString &expression, const QVector<int> &expected) {
      editor.rowFilterExpression = expression;
      editor.rowFilterActive = true;
      int visible = -1;
      QString error;
      require(editor.applyColumnRowFilter(&error, &visible),
              qPrintable(QStringLiteral("evaluate enum row filter: %1 (%2)").arg(expression, error)));
      require(visible == expected.size(), qPrintable(QStringLiteral("enum row count: %1").arg(expression)));
      for (int row = 0; row < labels.size(); ++row)
        require(editor.columnView->isRowHidden(row) == !expected.contains(row),
                qPrintable(QStringLiteral("enum row identity: %1, row %2").arg(expression).arg(row)));
    };
    checkFilter("State == \"1\"", {1});
    checkFilter("\"1\" == State", {1});
    checkFilter("State != \"1\"", {0, 2, 3, 4, 5, 6, 7, 8, 9});
    checkFilter("State == 1", {1});
    checkFilter("State == 01", {0});
    checkFilter("[State] == \"01\"", {0});
    checkFilter("state == \"01\"", {0});
    checkFilter("State == \"1.0\"", {2});
    checkFilter("State == \"1e0\"", {3});
    checkFilter("State == \" 1\"", {4});
    checkFilter("State == \"1 \"", {5});
    checkFilter("State == \"ON\"", {6});
    checkFilter("State == \"on\"", {7});
    checkFilter("State == OtherState", {1});
    checkFilter("Text == State", {1});
    checkFilter("X == State", {1});
    checkFilter("(State == \"01\" || State == \"1\") && X == 1", {0, 1});
    checkFilter("State < \"1\"", {0, 4});
    checkFilter(QStringLiteral("State < \"%1\"").arg(astral), {0, 1, 2, 3, 4, 5, 6, 7, 8});
    // Primitive string and numeric filters retain their established numeric comparisons.
    checkFilter("Text == \"01\"", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    checkFilter("X == \"01\"", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
  }

  /** Cells the editor creates in enum fields start in a declared state, or Save names the cell. */
  /** The mapping syntax that Help documents, through the call the Attributes dialog makes. */
  static void enumMappingSyntax() {
    fprintf(stdout, "sddseditor_tests: documented enum mapping syntax\n");
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr,
                                  "0:OFF,10:ON,-1:FAULT", 0) == 1,
            "define mapping-syntax enum column");
    require(SDDS_SaveLayout(&editor.dataset), "save mapping-syntax layout");
    editor.pages[0].columns.append({"OFF", "ON", "FAULT"});
    editor.populateModels();
    require(editor.replaceEnumMapping(0, 1, "7:OFF,8:ON,9:FAULT,5:a\\,b\\:c\\\\d"),
            "a mapping with escaped delimiters is accepted");
    const SDDS_ENUM_DEFINITION *definition = editor.dataset.layout.column_definition[1].enum_definition;
    require(QString::fromUtf8(SDDS_EnumCodeToLabel(definition, 5)) == "a,b:c\\d",
            "escapes write a comma, colon and backslash in a label");
    require(editor.pages[0].columns[1] == QVector<QString>({"OFF", "ON", "FAULT"}) &&
                QString::fromUtf8(SDDS_EnumCodeToLabel(definition, 8)) == "ON",
            "renumbering the states keeps each value's label");
    fprintf(stdout, "PASS the documented enum mapping syntax\n");
  }

  static void enumCreatedCells(const QString &root) {
    fprintf(stdout, "sddseditor_tests: enum cells created by the editor\n");
    SDDSEditor editor;
    require(editor.ensureDataset(), "initialize created-cell enum document");
    const char *mapping = "0:OFF,10:ON,-1:FAULT";
    require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr, mapping, 0) == 0 &&
                SDDS_DefineEnumColumn(&editor.dataset, "NoZero", nullptr, nullptr, nullptr, nullptr, "1:A,2:B", 0) == 1,
            "define created-cell enum columns");
    require(SDDS_DefineEnumParameter(&editor.dataset, "StateParameter", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 0 &&
                SDDS_DefineEnumParameter(&editor.dataset, "FixedState", nullptr, nullptr, nullptr, nullptr, mapping,
                                         const_cast<char *>("-1")) == 1,
            "define created-cell enum parameters");
    require(SDDS_DefineEnumArray(&editor.dataset, "StateArray", nullptr, nullptr, nullptr, nullptr, mapping, 0, 1, nullptr) == 0,
            "define created-cell enum array");
    require(SDDS_SaveLayout(&editor.dataset), "save created-cell enum layout");
    editor.pages[0].columns = {{"ON", "FAULT"}, {"A", "B"}};
    editor.pages[0].parameters = {"ON", "FAULT"};
    editor.pages[0].arrays = {{{"ON"}, {1}}};
    editor.populateModels();
    editor.show();
    QCoreApplication::processEvents();

    // Insert Rows: code 0's state when it is declared, otherwise blank and named by Save.
    editor.columnView->setCurrentIndex(QModelIndex());
    acceptDialog("Insert Rows", [](QDialog *) {});
    editor.insertColumnRows();
    require(editor.pages[0].columns[0] == QVector<QString>({"ON", "FAULT", "OFF"}) &&
                editor.pages[0].columns[1] == QVector<QString>({"A", "B", ""}),
            "Insert Rows starts enum cells at the state of code 0");
    QString error;
    require(!validatePageForWrite(editor.dataset.layout, editor.pages[0], 0, &error) &&
                error.contains("column 'NoZero', row 3 has no enum state"),
            "Save names a blank enum cell that needs a state");
    fprintf(stdout, "PASS Insert Rows initializes enum cells and Save names blank ones\n");

    // Delete cannot blank an enum cell; it says so instead of doing nothing.
    editor.activateWindow();
    const QModelIndex stateCell = editor.columnModel->index(0, 0);
    editor.columnView->setCurrentIndex(stateCell);
    editor.columnView->selectionModel()->select(stateCell, QItemSelectionModel::ClearAndSelect);
    editor.columnView->setFocus();
    QCoreApplication::processEvents();
    require(editor.focusedTable() == editor.columnView, "Delete targets the enum column");
    const int history = editor.undoStack->count();
    editor.deleteCells();
    require(editor.pages[0].columns[0][0] == "ON" && editor.undoStack->count() == history &&
                editor.consoleEdit->toPlainText().contains("Delete left 1 enum cell(s) unchanged"),
            "Delete on an enum cell keeps its state and reports why");
    fprintf(stdout, "PASS Delete reports enum cells it cannot blank\n");

    // A blank in another element must not block a dictionary change, nor one in the remapped element.
    require(editor.replaceEnumMapping(0, 0, "0:OFF,10:ON,-1:FAULT,5:NEW"),
            "remap one enum column while another has a blank cell");
    require(editor.replaceEnumMapping(0, 1, "0:NONE,1:A,2:B"), "remap the enum column that holds the blank cell");
    require(!editor.replaceEnumMapping(0, 1, "0:NONE,1:A"), "remap still rejects a state that is in use");
    require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(2, 1), "NONE") &&
                validatePageForWrite(editor.dataset.layout, editor.pages[0], 0, &error),
            "the state added by remapping completes the inserted row");
    fprintf(stdout, "PASS enum remapping validates only the remapped element\n");

    // Resize Array and Insert Page create enum elements in the state of code 0.
    acceptDialog("Resize Array", [](QDialog *dialog) { dialog->findChildren<QSpinBox *>()[0]->setValue(3); });
    editor.resizeArray(0);
    require(editor.pages[0].arrays[0].values == QVector<QString>({"ON", "OFF", "OFF"}),
            "Resize Array starts new enum elements at the state of code 0");
    editor.insertPage();
    require(editor.pages.size() == 2 && editor.currentPage == 1, "insert a page after the enum page");
    editor.commitModels();
    const PageStore &added = editor.pages[1];
    require(added.columns[0] == QVector<QString>({"OFF", "OFF", "OFF"}) &&
                added.columns[1] == QVector<QString>({"NONE", "NONE", "NONE"}) &&
                added.parameters == QVector<QString>({"OFF", "FAULT"}) &&
                added.arrays[0].values == QVector<QString>({"OFF", "OFF", "OFF"}),
            "Insert Page starts enum cells at code 0 and keeps the fixed state");
    const QString path = root + "/enum-created-cells.sdds";
    require(editor.writeFile(path), "save pages, rows and elements created in enum fields");
    SDDSEditor loaded;
    require(loaded.loadFile(path) && loaded.pages.size() == 2 && loaded.pages[1].columns[0][2] == "OFF" &&
                loaded.pages[1].parameters[1] == "FAULT" && loaded.pages[0].arrays[0].values[2] == "OFF",
            "created enum cells survive save/reopen");
    fprintf(stdout, "PASS Resize Array and Insert Page initialize enum cells\n");

    // A fixed parameter changes state and drops its old label in one attribute edit.
    editor.pageChanged(0);
    editor.paramView->setCurrentIndex(editor.parameterValueCell(1));
    acceptDialog("Parameter Attributes", [](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      require(fields[5]->text() == "FAULT", "parameter attributes show the fixed enum state");
      fields[5]->setText("TRIP");
      dialog->findChild<QLineEdit *>("enumMapping")->setText("0:OFF,10:ON,20:TRIP");
    });
    editor.editParameterAttributes();
    const PARAMETER_DEFINITION &fixedDef = editor.dataset.layout.parameter_definition[1];
    require(fixedValueForDisplay(fixedDef) == "TRIP" && !SDDS_EnumCodeToLabel(fixedDef.enum_definition, -1) &&
                editor.pages[0].parameters[1] == "TRIP" && editor.pages[1].parameters[1] == "TRIP",
            "one attribute edit replaces the fixed state and its old label");
    editor.undoStack->undo();
    require(fixedValueForDisplay(editor.dataset.layout.parameter_definition[1]) == "FAULT" &&
                editor.pages[0].parameters[1] == "FAULT",
            "Undo restores the old fixed enum state");
    editor.undoStack->redo();
    const QString fixedPath = root + "/enum-fixed-one-step.sdds";
    require(editor.writeFile(fixedPath), "save the one-step fixed enum edit");
    SDDSEditor reloaded;
    require(reloaded.loadFile(fixedPath) && reloaded.pages[1].parameters[1] == "TRIP",
            "the new fixed enum state survives save/reopen");
    fprintf(stdout, "PASS fixed enum parameter changes state and mapping in one edit\n");
  }

  /** The enum editor ignores the wheel, and labels with placeholders display literally. */
  static void enumEditorText() {
    fprintf(stdout, "sddseditor_tests: enum editor wheel and label text\n");
    SDDSEditor editor;
    require(editor.ensureDataset(), "initialize enum editor text document");
    require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr,
                                  "0:%2 x,1:%1,2:plain", 0) == 0, "define enum column with placeholder labels");
    require(SDDS_SaveLayout(&editor.dataset), "save enum editor text layout");
    editor.pages[0].columns = {{"%2 x", "%1", "plain"}};
    editor.populateModels();
    editor.show();
    QCoreApplication::processEvents();
    require(editor.columnModel->index(0, 0).data(Qt::DisplayRole).toString() == "%2 x (0)" &&
                editor.columnModel->index(1, 0).data(Qt::DisplayRole).toString() == "%1 (1)",
            "enum cells display labels containing %1 and %2 literally");
    const QModelIndex cell = editor.columnModel->index(1, 0);
    editor.columnView->setCurrentIndex(cell);
    editor.columnView->edit(cell);
    QCoreApplication::processEvents();
    QComboBox *combo = editor.columnView->viewport()->findChild<QComboBox *>();
    require(combo && !combo->isHidden() && combo->currentData().toString() == "%1",
            "open the enum editor on a placeholder label");
    require(combo->itemText(0) == "%2 x (0)" && combo->itemText(1) == "%1 (1)",
            "enum editor choices show labels containing %1 and %2 literally");
    const QPoint center = combo->rect().center();
    for (int delta : {-120, 120}) {
      QWheelEvent wheel(QPointF(center), QPointF(combo->mapToGlobal(center)), QPoint(), QPoint(0, delta), Qt::NoButton,
                        Qt::NoModifier, Qt::NoScrollPhase, false);
      QApplication::sendEvent(combo, &wheel);
      QCoreApplication::processEvents();
      require(combo->currentData().toString() == "%1" && cell.data(Qt::EditRole).toString() == "%1",
              "the mouse wheel over an open enum editor leaves the state unchanged");
    }
    fprintf(stdout, "PASS enum editor ignores the wheel and shows placeholder labels literally\n");
  }

  /** Save, page changes and Undo must consume active categorical delegate editors. */
  static void enumPendingEdits(const QString &root) {
    fprintf(stdout, "sddseditor_tests: pending enum edits\n");
    auto setupEnums = [](SDDSEditor &editor) {
      setup(editor);
      const char *mapping = "0:OFF,10:ON,-1:FAULT";
      require(SDDS_DefineEnumColumn(&editor.dataset, "State", nullptr, nullptr, nullptr, nullptr, mapping, 0) == 1,
              "define pending enum column");
      require(SDDS_DefineEnumParameter(&editor.dataset, "StateParameter", nullptr, nullptr, nullptr, nullptr, mapping, nullptr) == 0,
              "define pending enum parameter");
      require(SDDS_DefineEnumArray(&editor.dataset, "StateArray", nullptr, nullptr, nullptr, nullptr, mapping, 0, 1, nullptr) == 1,
              "define pending enum array");
      editor.pages[0].columns.append({"OFF", "ON", "FAULT"});
      editor.pages[0].parameters = {"OFF"};
      editor.pages[0].arrays.append({{"OFF", "ON", "FAULT"}, {3}});
      editor.pages.append(editor.pages[0]);
      editor.populateModels();
      editor.show();
      QCoreApplication::processEvents();
    };
    auto selectNextState = [](QTableView *view, const QModelIndex &index) {
      view->setCurrentIndex(index);
      view->edit(index);
      QCoreApplication::processEvents();
      QComboBox *combo = view->viewport()->findChild<QComboBox *>();
      require(combo && !combo->isHidden() && combo->currentData().toString() == "OFF",
              "open an active enum delegate editor");
      QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
      QApplication::sendEvent(combo, &down);
      QCoreApplication::processEvents();
      require(combo->currentData().toString() == "ON" && index.data(Qt::EditRole).toString() == "OFF",
              "keyboard enum selection remains pending before the action");
    };

    // Each main table uses a different model/proxy path to the shared delegate.
    for (int kind = 0; kind < 3; ++kind) {
      SDDSEditor editor;
      setupEnums(editor);
      QTableView *view = kind == 0 ? editor.columnView : kind == 1 ? editor.paramView : editor.arrayView;
      const QModelIndex index = kind == 0 ? editor.columnModel->index(0, 1) :
          kind == 1 ? editor.parameterValueCell(0) : editor.arrayModel->index(0, 1);
      selectNextState(view, index);
      const QString path = root + QString("/pending-enum-%1.sdds").arg(kind);
      require(editor.writeFile(path), "save with a pending main-table enum selection");
      SDDSEditor loaded;
      require(loaded.loadFile(path), "reload the pending enum selection");
      const QString stored = kind == 0 ? loaded.pages[0].columns[1][0] :
          kind == 1 ? loaded.pages[0].parameters[0] : loaded.pages[0].arrays[1].values[0];
      require(stored == "ON", "Save commits the pending enum selection in every main table");
    }
    {
      SDDSEditor editor;
      setupEnums(editor);
      selectNextState(editor.columnView, editor.columnModel->index(0, 1));
      editor.pageChanged(1);
      require(editor.currentPage == 1 && editor.pages[0].columns[1][0] == "ON" &&
                  editor.pages[1].columns[1][0] == "OFF" && !editor.undoStack->canUndo(),
              "page changes commit enum selections to the old page before clearing Undo");
    }
    {
      SDDSEditor editor;
      setupEnums(editor);
      editor.openArrayViewer(1);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      selectNextState(viewer->table(), viewer->sliceModel()->index(0, 0));
      const QString path = root + "/pending-enum-viewer.sdds";
      require(editor.writeFile(path), "save with a pending array-viewer enum selection");
      SDDSEditor loaded;
      require(loaded.loadFile(path) && loaded.pages[0].arrays[1].values[0] == "ON",
              "Save commits enum selections from the array viewer");

      // Keep an older edit in the history so Undo is enabled before the pending edit is committed.
      selectNextState(editor.columnView, editor.columnModel->index(0, 1));
      QAction *undo = viewer->findChild<QAction *>("arrayViewerUndo");
      require(undo && undo->isEnabled(), "shared enum Undo action is available");
      undo->trigger();
      require(editor.pages[0].columns[1][0] == "OFF" && editor.pages[0].arrays[1].values[0] == "ON",
              "Undo commits the latest enum selection before undoing it");
      viewer->findChild<QAction *>("arrayViewerRedo")->trigger();
      require(editor.pages[0].columns[1][0] == "ON", "Redo restores the committed enum selection");
    }
  }

  /** Exercise Time-only menus, rendered dates and lossless numeric persistence. */
  static void timeDisplay(const QString &root) {
    fprintf(stdout, "sddseditor_tests: column time display\n");
    const TimeDisplayMode utc = TimeDisplayMode::UTC;
    require(epochTimeText("0", utc) == "1970-01-01 00:00:00.000 UTC", "epoch zero displays in UTC");
    require(epochTimeText("-0.001", utc) == "1969-12-31 23:59:59.999 UTC", "negative fractional epoch");
    require(epochTimeText("1700000000.1234567", utc) == "2023-11-14 22:13:20.123 UTC",
            "fractional seconds round only for display");
    require(epochTimeText("0.9999", utc) == "1970-01-01 00:00:01.000 UTC", "millisecond rounding carries seconds");
    for (const QString &value : {QString(), QString("bad"), QString("nan"), QString("inf"),
                                 QString("1e300"), QString("-1e300"), QString("253402300800")})
      require(epochTimeText(value, utc) == value, "unsupported timestamps retain their raw text");

    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineColumn(&editor.dataset, "Time", nullptr, "s", nullptr, nullptr, SDDS_DOUBLE, 0) >= 0,
            "define epoch Time column");
    require(SDDS_DefineColumn(&editor.dataset, "Starttime", nullptr, nullptr, nullptr, nullptr, SDDS_LONG64, 0) >= 0,
            "define lowercase time suffix");
    require(SDDS_DefineColumn(&editor.dataset, "TimeText", nullptr, nullptr, nullptr, nullptr, SDDS_STRING, 0) >= 0,
            "define nonnumeric Time column");
    require(SDDS_DefineParameter(&editor.dataset, "TimeParameter", nullptr, nullptr, nullptr, nullptr,
                                 SDDS_DOUBLE, nullptr) >= 0, "define Time parameter");
    require(SDDS_SaveLayout(&editor.dataset), "save Time fixture layout");
    editor.pages[0].columns = {{"3", "1", "2"}, {"1700000000.1234567", "0", "-0.001"},
                               {"0", "1", "2"}, {"0", "1", "2"}};
    editor.pages[0].parameters = {"1700000000.1234567"};
    editor.populateModels();
    editor.dirty = false;
    editor.undoStack->clear();
    editor.show();
    QCoreApplication::processEvents();
    require(!editor.columnModel->canDisplayTime(0) && editor.columnModel->canDisplayTime(1) &&
                editor.columnModel->canDisplayTime(2) && !editor.columnModel->canDisplayTime(3),
            "only numeric columns containing Time are eligible, case-insensitively");

    auto menuMode = [&](int column, const QString &label) {
      QTimer::singleShot(0, [&, column, label]() {
        QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        require(menu, "column context menu is open");
        QMenu *timeMenu = nullptr;
        for (QAction *action : menu->actions())
          if (action->text() == "Time display")
            timeMenu = action->menu();
        require(bool(timeMenu) == editor.columnModel->canDisplayTime(column), "Time submenu eligibility");
        if (timeMenu) {
          require(timeMenu->actions().size() == 3, "Time menu offers raw, local and UTC");
          int checked = 0;
          QAction *chosen = nullptr;
          for (QAction *action : timeMenu->actions()) {
            checked += action->isChecked();
            if (action->text() == label)
              chosen = action;
          }
          require(checked == 1 && chosen, "Time menu has one checked option and the requested action");
          chosen->trigger();
          require(chosen->isChecked(), "triggered Time action becomes checked");
        }
        menu->close();
      });
      editor.showColumnMenu(editor.columnView, column, editor.columnView->mapToGlobal(QPoint(5, 5)));
    };
    menuMode(0, QString());
    menuMode(3, QString());
    menuMode(1, "Date/time — UTC");
    const QModelIndex cell = editor.columnModel->index(0, 1);
    auto *delegate = dynamic_cast<SDDSItemDelegate *>(editor.columnView->itemDelegate());
    require(delegate, "column uses the SDDS delegate");
    auto rendered = [&](const QModelIndex &index) {
      QStyleOptionViewItem option;
      delegate->initStyleOption(&option, index);
      return option.text;
    };
    const QString raw = "1700000000.1234567";
    require(rendered(cell) == "2023-11-14 22:13:20.123 UTC", "delegate paints the UTC date");
    require(cell.data().toString() == raw && cell.data(Qt::EditRole).toString() == raw,
            "both model roles retain the precise epoch value");
    require(cell.data(Qt::ToolTipRole).toString().contains(raw) &&
                editor.columnModel->headerData(1, Qt::Horizontal, HeaderUnitsRole).toString().contains("UTC"),
            "cell tooltip exposes raw epoch and header identifies UTC display");
    require(QString::fromLocal8Bit(editor.dataset.layout.column_definition[1].units) == "s",
            "display label never changes saved units");
    editor.columnView->setCurrentIndex(cell);
    editor.columnView->selectionModel()->select(cell, QItemSelectionModel::ClearAndSelect);
    editor.activateWindow();
    QCoreApplication::processEvents();
    editor.columnView->setFocus();
    QCoreApplication::processEvents();
    require(editor.focusedTable() == editor.columnView, "Time column has focus for copying");
    editor.copy();
    require(QApplication::clipboard()->text() == raw, "copy uses exact epoch value while dates are displayed");
    editor.columnView->edit(cell);
    QCoreApplication::processEvents();
    QLineEdit *line = qobject_cast<QLineEdit *>(editor.columnView->indexWidget(cell));
    require(line && line->text() == raw, "active cell editor shows the exact raw epoch");
    editor.flushPendingEdits();

    menuMode(1, "Date/time — Local");
    const QDateTime local = QDateTime::fromMSecsSinceEpoch(1700000000123LL).toLocalTime();
    require(rendered(cell) == local.toString("yyyy-MM-dd HH:mm:ss.zzz t"), "local display uses the system time zone");
    menuMode(1, "Epoch (raw)");
    require(rendered(cell) == raw, "raw display restores the original numeric rendering");
    menuMode(1, "Date/time — UTC");
    menuMode(2, "Date/time — Local");
    require(editor.columnModel->timeDisplayMode(1) == utc &&
                editor.columnModel->timeDisplayMode(2) == TimeDisplayMode::Local,
            "Time columns have independent settings");
    editor.rowFilterExpression = "Time>=0";
    editor.rowFilterActive = true;
    editor.refreshColumnRowFilter(false);
    require(editor.visibleColumnRows == 2 && editor.columnView->isRowHidden(2),
            "row filters compare numeric epoch values with dates displayed");
    menuMode(1, "Epoch (raw)");
    menuMode(1, "Date/time — UTC");
    require(editor.visibleColumnRows == 2 && editor.columnView->isRowHidden(2),
            "time display toggles preserve the active numeric filter");
    editor.clearColumnRowFilter();
    require(!editor.dirty && editor.undoStack->count() == 0, "display toggles preserve saved state and undo history");
    require(editor.paramModel->index(0, 0).data(Qt::EditRole).toString() == raw &&
                editor.pages[0].arrays[0].values[0] == "10", "parameters and arrays remain unchanged");
    editor.grab().save(root + "/time-display.png");

    editor.sortColumn(1, Qt::AscendingOrder);
    require(editor.pages[0].columns[1] == QVector<QString>({"-0.001", "0", raw}),
            "sorting uses numeric epochs while dates are displayed");
    editor.undoStack->undo();
    require(editor.pages[0].columns[1] == QVector<QString>({raw, "0", "-0.001"}), "time sort undoes normally");

    editor.pages.append(editor.pages[0]);
    editor.pageChanged(1);
    require(editor.columnModel->timeDisplayMode(1) == utc, "time settings survive page switches");
    editor.columnView->horizontalHeader()->moveSection(1, 0);
    require(QString::fromLocal8Bit(editor.dataset.layout.column_definition[0].name) == "Time" &&
                editor.columnModel->timeDisplayMode(0) == utc, "time settings follow reordered column names");
    editor.undoStack->undo();
    require(editor.columnModel->timeDisplayMode(1) == utc, "structural undo preserves time settings");
    for (bool ascii : {false, true}) {
      editor.asciiSave = ascii;
      const QString path = root + (ascii ? "/time-display-ascii.sdds" : "/time-display-binary.sdds");
      require(editor.writeFile(path), "save Time fixture with dates displayed");
      SDDSEditor loaded;
      require(loaded.loadFile(path) && loaded.pages.size() == 2 &&
                  loaded.pages[0].columns == editor.pages[0].columns &&
                  loaded.pages[1].columns == editor.pages[1].columns &&
                  loaded.pages[0].parameters == editor.pages[0].parameters,
              "ASCII and binary saves preserve epoch values and full fractional precision");
      require(loaded.columnModel->timeDisplayMode(1) == TimeDisplayMode::Raw,
              "time display preferences are never saved in SDDS data");
      require(editor.loadFile(path) && editor.columnModel->timeDisplayMode(1) == TimeDisplayMode::Raw,
              "loading another document resets view-only time preferences");
      menuMode(1, "Date/time — UTC");
    }
  }

  /** Time display needs epoch-second units, explains raw cells, and lives as long as its column. */
  static void timeDisplayLifetime() {
    fprintf(stdout, "sddseditor_tests: column time display units, tooltips and lifetime\n");
    require(epochSecondsUnits(nullptr) && epochSecondsUnits("") && epochSecondsUnits(" s ") &&
                epochSecondsUnits("Seconds") && !epochSecondsUnits("h") && !epochSecondsUnits("ms"),
            "only blank or second units are epoch seconds");
#ifndef _WIN32
    // US Central time repeats 01:30 when clocks fall back on 2023-11-05.
    const bool hadTz = qEnvironmentVariableIsSet("TZ");
    const QByteArray oldTz = qgetenv("TZ");
    qputenv("TZ", "CST6CDT,M3.2.0,M11.1.0");
    tzset();
    const QString daylight = epochTimeText("1699165800", TimeDisplayMode::Local);
    const QString standard = epochTimeText("1699169400", TimeDisplayMode::Local);
    if (hadTz)
      qputenv("TZ", oldTz);
    else
      qunsetenv("TZ");
    tzset();
    require(daylight == "2023-11-05 01:30:00.000 CDT" && standard == "2023-11-05 01:30:00.000 CST",
            "local display tells apart the repeated fall-back hour");
#endif

    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineColumn(&editor.dataset, "Time", nullptr, "s", nullptr, nullptr, SDDS_DOUBLE, 0) >= 0,
            "define epoch Time column");
    require(SDDS_DefineColumn(&editor.dataset, "TimeOfDay", nullptr, "h", nullptr, nullptr, SDDS_FLOAT, 0) >= 0,
            "define TimeOfDay in hours");
    require(SDDS_SaveLayout(&editor.dataset), "save time lifetime layout");
    editor.pages[0].columns = {{"3", "1", "2"}, {"", "1e300", "0"}, {"1.5", "2", "3"}};
    editor.populateModels();
    editor.dirty = false;
    editor.undoStack->clear();
    ColumnPageModel *model = editor.columnModel;
    const TimeDisplayMode utc = TimeDisplayMode::UTC;
    auto name = [&](int column) { return QString::fromLocal8Bit(editor.dataset.layout.column_definition[column].name); };
    require(model->canDisplayTime(1) && !model->canDisplayTime(2), "TimeOfDay in hours does not offer dates");

    model->setTimeDisplayMode(1, utc);
    require(!model->index(0, 1).data(Qt::ToolTipRole).isValid(), "empty time cells have no tooltip");
    const QString rawTip = model->index(1, 1).data(Qt::ToolTipRole).toString();
    require(rawTip.contains("1e300") && rawTip.contains("Shown raw") && !rawTip.contains("Displayed"),
            "unconvertible time cells explain the raw display");
    require(model->index(2, 1).data(Qt::ToolTipRole).toString().contains("1970-01-01 00:00:00.000 UTC"),
            "converted time cells show the date in the tooltip");

    auto editAttributes = [&](int column, std::function<void(QDialog *)> configure) {
      acceptDialog("Column Attributes", configure);
      editor.editColumnAttributesAt(column);
    };
    editAttributes(1, [](QDialog *dialog) {
      dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[0]->setText("StartTime");
    });
    require(name(1) == "StartTime" && model->timeDisplayMode(1) == utc &&
                !model->allTimeDisplayModes().contains("Time"),
            "renaming keeps the column's date display under its new name");
    editor.undoStack->undo();
    require(name(1) == "Time" && model->timeDisplayMode(1) == utc, "undoing a rename keeps the date display");
    editor.undoStack->redo();
    require(name(1) == "StartTime" && model->timeDisplayMode(1) == utc, "redoing a rename keeps the date display");

    editAttributes(1, [](QDialog *dialog) {
      dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("ms");
    });
    require(!model->canDisplayTime(1) && model->allTimeDisplayModes().isEmpty(),
            "changing to non-second units forgets the date display");
    editor.undoStack->undo();
    require(model->timeDisplayMode(1) == utc, "undoing the units change restores the date display");

    editAttributes(1, [](QDialog *dialog) {
      for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
        if (button->text() == "string")
          button->setChecked(true);
    });
    require(editor.dataset.layout.column_definition[1].type == SDDS_STRING && model->allTimeDisplayModes().isEmpty(),
            "changing to a string type forgets the date display");
    editor.undoStack->undo();
    require(model->timeDisplayMode(1) == utc, "undoing the type change restores the date display");

    // Display choices are not undo steps, so one made after a structural edit survives its undo.
    editor.deleteColumnIndexes({0});
    require(name(0) == "StartTime" && model->timeDisplayMode(0) == utc, "deleting another column keeps settings");
    model->setTimeDisplayMode(0, TimeDisplayMode::Raw);
    editor.undoStack->undo();
    require(name(1) == "StartTime" && model->timeDisplayMode(1) == TimeDisplayMode::Raw,
            "undo does not bring back an older date choice");
    model->setTimeDisplayMode(1, utc);

    editor.deleteColumnIndexes({1});
    require(model->allTimeDisplayModes().isEmpty(), "deleting a Time column forgets its date display");
    editor.undoStack->undo();
    require(name(1) == "StartTime" && model->timeDisplayMode(1) == utc, "undoing the delete restores the date display");
    editor.undoStack->redo();
    require(model->allTimeDisplayModes().isEmpty(), "redoing the delete forgets the date display again");
    require(SDDS_DefineColumn(&editor.dataset, "StartTime", nullptr, "s", nullptr, nullptr, SDDS_DOUBLE, 0) >= 0 &&
                SDDS_SaveLayout(&editor.dataset), "define a new column with the deleted name");
    editor.pages[0].columns.append({"0", "1", "2"});
    editor.populateModels();
    require(name(2) == "StartTime" && model->canDisplayTime(2) && model->timeDisplayMode(2) == TimeDisplayMode::Raw,
            "a new column with a deleted column's name starts raw");
  }

  /** Drive New through its real buttons, including validation and save prompts. */
  static void newFiles(const QString &root) {
    auto configure = [](std::function<void(NewFileDialog *)> action) {
      QTimer::singleShot(0, [action]() {
        for (QWidget *widget : QApplication::topLevelWidgets())
          if (NewFileDialog *dialog = dynamic_cast<NewFileDialog *>(widget))
            if (dialog->isVisible()) {
              action(dialog);
              return;
            }
        require(false, "New opens its setup dialog");
      });
    };
    auto create = [](NewFileDialog *dialog) { dialog->createButton->click(); };
    // Rows hold widget pointers; copies stay valid as later rows are added.
    auto add = [](NewFileDialog *dialog, int kind) {
      dialog->findChild<QToolButton *>(QString("newFileAdd%1").arg(kind))->click();
      return dialog->sections[kind].rows.last();
    };
    auto setType = [](const NewFileDialog::Row &row, int type) {
      row.type->setCurrentIndex(row.type->findData(type));
    };
    auto invalid = [](QWidget *field) { return field->property("invalid").toBool(); };
    /* Create stays disabled and the footer names the problem, without a message box. */
    auto blocked = [](NewFileDialog *dialog, const QString &problem) {
      dialog->createButton->click();
      return dialog->isVisible() && !dialog->createButton->isEnabled() &&
             dialog->status->property("problem").toBool() && dialog->status->text().contains(problem);
    };
    {
      SDDSEditor editor;
      editor.show();
      QAction *action = editor.findChild<QAction *>("newFileAction");
      require(action && action->shortcut() == QKeySequence(QKeySequence::New) &&
                  editor.mainToolBar->actions().contains(action), "New has a menu, toolbar and native shortcut");
      configure([&](NewFileDialog *dialog) {
        const auto &columns = dialog->sections[NewFileDialog::ColumnKind].rows;
        require(columns.size() == 1 && columns[0].name->text() == "Column1" &&
                    dialog->focusWidget() == columns[0].name && columns[0].name->selectedText() == "Column1",
                "New starts with one column whose name is selected for typing");
        require(dialog->sections[NewFileDialog::ParameterKind].body->isHidden() &&
                    dialog->sections[NewFileDialog::ArrayKind].body->isHidden() &&
                    dialog->createButton->isEnabled() &&
                    dialog->status->text() == "Creates one page with 1 column × 1 row.",
                "empty sections collapse to their headers and the footer summarizes the file");
        columns[0].name->setText("Position");
        columns[0].units->setText("m");
        dialog->descriptionEdit->setText("Test file");

        NewFileDialog::Row title = add(dialog, NewFileDialog::ParameterKind);
        require(dialog->focusWidget() == title.name && !dialog->sections[0].body->isHidden() &&
                    title.type->currentData().toInt() == SDDS_STRING,
                "adding a parameter shows its section and focuses a string parameter's name");
        title.name->setText("Title");
        title.detail->setText("Run 7");
        NewFileDialog::Row count = add(dialog, NewFileDialog::ParameterKind);
        require(count.name->text() == "Parameter1", "new names are unique within their kind");
        count.name->setText("Count");
        setType(count, SDDS_LONG64);
        require(count.detail->placeholderText() == "0", "the value placeholder shows the type's default");
        count.detail->setText("abc");
        require(invalid(count.detail) && blocked(dialog, "not a valid long64 value"),
                "an invalid parameter value blocks Create");
        count.detail->setText(" 42 ");
        require(!invalid(count.detail) && dialog->createButton->isEnabled(), "a valid value enables Create");

        NewFileDialog::Row flag = add(dialog, NewFileDialog::ColumnKind);
        setType(flag, SDDS_CHARACTER);
        flag.name->setText("Position");
        require(invalid(flag.name) && blocked(dialog, "More than one column is named"),
                "duplicate names in one kind block Create");
        flag.name->setText("invalid name");
        require(blocked(dialog, "not a valid column name"), "invalid names block Create");
        flag.name->setText(QString("bad%1name").arg(QChar(0)));
        require(blocked(dialog, "not a valid column name"), "NUL names block Create");
        flag.name->setText(QString(600, QChar('a')));
        require(blocked(dialog, "longer than"), "very long names block Create");
        flag.name->clear();
        require(blocked(dialog, "Enter a name for column 2"), "empty names block Create");
        flag.name->setText("Flag");
        require(!invalid(flag.name) && dialog->createButton->isEnabled(), "fixing the name enables Create");

        NewFileDialog::Row samples = add(dialog, NewFileDialog::ArrayKind);
        samples.name->setText("Samples");
        samples.detail->setText("3x");
        require(invalid(samples.detail) && blocked(dialog, "Enter the shape"), "malformed shapes block Create");
        samples.detail->setText("2000 x 2000");
        require(blocked(dialog, "at most"), "oversized arrays block Create");
        samples.detail->setText("2 × 3");
        NewFileDialog::Row spare = add(dialog, NewFileDialog::ArrayKind);
        spare.name->setText("Spare");
        spare.remove->click();
        require(dialog->sections[NewFileDialog::ArrayKind].rows.size() == 1 &&
                    dialog->focusWidget() == samples.name,
                "removing a definition moves the cursor to its neighbor");
        dialog->rowsBox->setValue(2);
        require(dialog->status->text() ==
                    "Creates one page with 2 parameters, 2 columns × 2 rows, 1 array.",
                "the footer summarizes every kind");
        QCoreApplication::processEvents();
        dialog->grab().save(root + "/new-file-dialog.png");

        // Start small; growth stops at most of the screen, and the offscreen screen is small.
        dialog->resize(dialog->width(), 300);
        QCoreApplication::processEvents();
        const int before = dialog->height();
        for (int i = 0; i < 12; ++i)
          add(dialog, NewFileDialog::ColumnKind);
        QCoreApplication::processEvents();
        require(dialog->height() > before, "the dialog grows as definitions are added");
        while (dialog->sections[NewFileDialog::ColumnKind].rows.size() > 2) {
          dialog->sections[NewFileDialog::ColumnKind].rows.last().remove->click();
          QCoreApplication::processEvents();
        }
        create(dialog);
      });
      action->trigger();
      require(editor.datasetLoaded && editor.dirty && editor.currentFilename.isEmpty() &&
                  editor.pages.size() == 1 && editor.currentPage == 0 && !editor.undoStack->canUndo(),
              "New starts one unsaved, unnamed page without old undo history");
      const SDDS_LAYOUT &layout = editor.dataset.layout;
      require(layout.n_parameters == 2 && layout.n_columns == 2 && layout.n_arrays == 1 &&
                  QByteArray(layout.parameter_definition[1].name) == "Count" &&
                  layout.parameter_definition[1].type == SDDS_LONG64 &&
                  QByteArray(layout.column_definition[0].units) == "m" &&
                  layout.column_definition[1].type == SDDS_CHARACTER &&
                  layout.array_definition[0].dimensions == 2 &&
                  QByteArray(layout.description) == "Test file",
              "New preserves the description and the chosen kinds, names, types, units and shapes");
      require(editor.pages[0].parameters == QVector<QString>({"Run 7", "42"}) &&
                  editor.pages[0].columns == QVector<QVector<QString>>({{"0", "0"}, {" ", " "}}) &&
                  editor.pages[0].arrays[0].dims == QVector<int>({2, 3}) &&
                  editor.pages[0].arrays[0].values == QVector<QString>(6, "0"),
              "New initializes values, rows and array shapes");
      for (bool ascii : {true, false}) {
        (ascii ? editor.asciiBtn : editor.binaryBtn)->click();
        const QString path = root + (ascii ? "/new-ascii.sdds" : "/new-binary.sdds");
        require(editor.writeFile(path), "save a new mixed document");
        SDDSEditor loaded;
        require(loaded.loadFile(path) && loaded.asciiSave == ascii &&
                    loaded.pages[0].parameters == editor.pages[0].parameters &&
                    loaded.pages[0].columns == editor.pages[0].columns &&
                    loaded.pages[0].arrays[0].dims == editor.pages[0].arrays[0].dims &&
                    loaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values &&
                    QByteArray(loaded.dataset.layout.description) == "Test file",
                "new document round trips through ASCII and binary");
      }
    }
    {
      SDDSEditor editor(true);
      configure([&](NewFileDialog *dialog) {
        add(dialog, NewFileDialog::ParameterKind).detail->setText("x");
        add(dialog, NewFileDialog::ArrayKind);
        QCoreApplication::processEvents();
        dialog->grab().save(root + "/new-file-dialog-dark.png");
        dialog->reject();
      });
      editor.newFile();
      require(!editor.datasetLoaded && !editor.dirty, "canceling New with no document leaves the editor empty");
    }
    {
      SDDSEditor editor;
      setup(editor);
      const QString original = root + "/before-new.sdds";
      require(editor.writeFile(original), "save original document for New checks");
      editor.currentFilename = original;
      const QByteArray saved = readFile(original);
      configure([](NewFileDialog *dialog) { dialog->reject(); });
      editor.newFile();
      require(!editor.dirty && editor.currentFilename == original && editor.pages[0].columns[0][0] == "3",
              "canceling setup preserves a loaded document and saved state");
      configure([&](NewFileDialog *dialog) {
        add(dialog, NewFileDialog::ColumnKind).name->setText("Column1");
        require(blocked(dialog, "More than one column"), "invalid setup cannot be created");
        QCoreApplication::processEvents();
        dialog->grab().save(root + "/new-file-dialog-problem.png");
        dialog->reject();
      });
      editor.newFile();
      require(editor.currentFilename == original && !editor.dirty && readFile(original) == saved,
              "invalid setup leaves the current document and file intact");

      editor.show();
      editor.columnView->edit(editor.columnModel->index(0, 0));
      QCoreApplication::processEvents();
      auto *cell = editor.columnView->viewport()->findChild<QLineEdit *>();
      require(cell && cell->isVisible(), "open a pending cell before New");
      cell->setText("77");
      editor.openArrayViewer(0);
      QPointer<QDialog> viewer = editor.arrayViewers.last();
      editor.rowFilterExpression = "X>1";
      editor.rowFilterActive = true;
      editor.refreshColumnRowFilter(false);
      editor.outlineFilter->setText("X");
      editor.columnSearchEdit->setText("77");
      auto replace = [&](QMessageBox::StandardButton answer, bool expectReplacement) {
        bool prompted = false;
        QTimer responder;
        QObject::connect(&responder, &QTimer::timeout, [&]() {
          for (QWidget *widget : QApplication::topLevelWidgets())
            if (QMessageBox *box = qobject_cast<QMessageBox *>(widget))
              if (box->isVisible()) {
                if (box->standardButtons() & QMessageBox::Save) {
                  prompted = true;
                  box->done(answer);
                } else {
                  box->accept();
                }
              }
        });
        configure(create);
        messageBoxAccepter->stop();
        responder.start(10);
        editor.newFile();
        responder.stop();
        messageBoxAccepter->start();
        require(prompted && editor.currentFilename.isEmpty() == expectReplacement,
                "New honors the unsaved-change answer and save result");
      };
      replace(QMessageBox::Cancel, false);
      require(editor.dirty && editor.pages[0].columns[0][0] == "77" && viewer &&
                  readFile(original) == saved, "Cancel preserves pending edits, viewers and the old file");
      editor.currentFilename = root + "/missing-directory/failed.sdds";
      replace(QMessageBox::Save, false);
      require(editor.dirty && editor.pages[0].columns[0][0] == "77" && viewer,
              "failed Save preserves the current document");
      editor.currentFilename = original;
      replace(QMessageBox::Save, true);
      SDDSEditor loaded;
      require(loaded.loadFile(original) && loaded.pages[0].columns[0][0] == "77",
              "Save persists pending changes before New replaces the document");
      require(!viewer && editor.arrayViewers.isEmpty() && !editor.undoStack->canUndo() &&
                  !editor.rowFilterActive && !editor.filterAction->isChecked() &&
                  editor.outlineFilter->text().isEmpty() && editor.columnSearchEdit->text().isEmpty(),
              "New closes old viewers and resets undo, row filters and searches");
      const QByteArray afterSave = readFile(original);
      replace(QMessageBox::Discard, true);
      require(readFile(original) == afterSave, "Discard creates a new document without writing the old file");
    }
    {
      SDDSEditor editor;
      configure([&](NewFileDialog *dialog) {
        dialog->sections[NewFileDialog::ColumnKind].rows[0].remove->click();
        require(dialog->sections[NewFileDialog::ColumnKind].body->isHidden() && !dialog->rowsBox->isEnabled() &&
                    dialog->status->text() == "Creates an empty file with one page.",
                "removing every definition offers an empty file");
        create(dialog);
      });
      editor.newFile();
      require(editor.datasetLoaded && editor.dirty && editor.pages.size() == 1 &&
                  editor.dataset.layout.n_parameters == 0 && editor.dataset.layout.n_columns == 0 &&
                  editor.dataset.layout.n_arrays == 0, "New can create an empty file");
      require(editor.writeFile(root + "/new-empty.sdds"), "save empty new document");
      SDDSEditor loaded;
      require(loaded.loadFile(root + "/new-empty.sdds") && loaded.pages.size() == 1,
              "empty new document round trips");
    }
    fprintf(stdout, "PASS New setup, validation, defaults, cancellation, save prompts and round trips\n");
  }

  /** An open editor must completely hide the cell's old display text. */
  static void cellEditorPainting(const QString &root) {
    const int flashTime = QApplication::cursorFlashTime();
    QApplication::setCursorFlashTime(0);
    int failures = 0;
    for (bool dark : {false, true}) {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_STRING;
      editor.dataset.layout.array_definition[0].type = SDDS_STRING;
      require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr,
                                   nullptr, SDDS_STRING, nullptr) >= 0, "define string painting parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save string painting layout");
      const QString text = "MMMMMMMMMMMMMMMMMMMM";
      editor.pages[0].parameters = {text};
      editor.pages[0].columns[0][0] = text;
      editor.pages[0].arrays[0].values[0] = text;
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      editor.applyTheme(dark);
      QCoreApplication::processEvents();
      auto check = [&](const QString &panel, QTableView *view, const QModelIndex &index, QString &stored) {
        clickCell(view, index);
        QLineEdit *line = nullptr;
        for (QLineEdit *candidate : view->viewport()->findChildren<QLineEdit *>())
          if (!candidate->isHidden())
            line = candidate;
        if (!line) {
          view->edit(index); // Slice viewers use the native double-click editing policy.
          QCoreApplication::processEvents();
          for (QLineEdit *candidate : view->viewport()->findChildren<QLineEdit *>())
            if (!candidate->isHidden())
              line = candidate;
        }
        require(line, "painting regression opens a cell editor");
        line->setText("X");
        line->deselect();
        const QRect rect = view->visualRect(index);
        const QImage withText = view->viewport()->grab(rect).toImage();
        const QString original = stored;
        // Change only the display backing value; the editor must remain open
        // with the same text, focus, geometry and selection for both renders.
        stored.clear();
        const QImage withoutText = view->viewport()->grab(rect).toImage();
        stored = original;
        const bool same = withText == withoutText;
        const QString name = QString("cell-editor-%1-%2").arg(panel, dark ? "dark" : "light");
        withText.save(root + "/" + name + ".png");
        if (!same)
          withoutText.save(root + "/" + name + "-blank-model.png");
        fprintf(stdout, "%s %s hides old cell text while editing\n", same ? "PASS" : "FAIL", qPrintable(name));
        failures += !same;
        QTest::keyClick(line, Qt::Key_Escape);
        QCoreApplication::processEvents();
        require(stored == original, "painting regression cancels the pending edit");
      };
      check("columns", editor.columnView, editor.columnModel->index(0, 0), editor.pages[0].columns[0][0]);
      check("parameters", editor.paramView, editor.parameterValueCell(0), editor.pages[0].parameters[0]);
      check("arrays", editor.arrayView, editor.arrayModel->index(0, 0), editor.pages[0].arrays[0].values[0]);
      editor.openArrayViewer(0);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->activateWindow();
      QCoreApplication::processEvents();
      check("array-viewer", viewer->table(), viewer->sliceModel()->index(0, 0), editor.pages[0].arrays[0].values[0]);
      require(!editor.dirty && !editor.undoStack->canUndo(), "rendering and canceling leave the data unchanged");
    }
    QApplication::setCursorFlashTime(flashTime);
    require(failures == 0, "cell editor painting regressions");
  }

  /** Exercise large definitions, long search text and exact filter boundaries. */
  static void largeDocumentInteractions() {
    int failures = 0;
    auto check = [&](bool condition, const char *name) {
      fprintf(stdout, "%s %s\n", condition ? "PASS" : "FAIL", name);
      failures += !condition;
    };
    {
      SDDSEditor editor;
      setup(editor);
      SDDS_DeferSavingLayout(&editor.dataset, 1);
      for (int i = 0; i < 5001; ++i) {
        const QByteArray name = QString("P%1").arg(i).toLatin1();
        require(SDDS_DefineParameter(&editor.dataset, name.constData(), nullptr,
                                    i == 5000 ? "m" : nullptr,
                                    i == 5000 ? "last parameter description" : nullptr,
                                    nullptr, SDDS_LONG, nullptr) >= 0, "define large parameter list");
      }
      SDDS_DeferSavingLayout(&editor.dataset, 0);
      require(SDDS_SaveLayout(&editor.dataset), "save large parameter layout");
      editor.pages[0].parameters.fill("1", 5001);
      editor.populateModels();
      const QModelIndex units = editor.paramGrid->cellFor(5000, ParameterGridModel::UnitsField);
      const QModelIndex description = editor.paramGrid->cellFor(5000, ParameterGridModel::DescriptionField);
      check(units.isValid() && units.data().toString() == "m" &&
                description.isValid() && description.data().toString() == "last parameter description",
            "metadata after the sizing scan remains visible in the parameter grid");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_STRING;
      require(SDDS_SaveLayout(&editor.dataset), "save long search layout");
      const QString prefix(33000, QLatin1Char('a'));
      editor.pages[0].columns[0] = {prefix + "wrong", prefix + "target", "other"};
      editor.populateModels();
      editor.columnView->clearSelection();
      editor.columnSearchEdit->setText(prefix + "target");
      editor.findInColumnPanel();
      check(editor.columnView->currentIndex().row() == 1 &&
                editor.columnSearchEdit->text() == prefix + "target",
            "panel search uses the complete long pattern instead of its truncated prefix");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_ULONG64;
      require(SDDS_SaveLayout(&editor.dataset), "save exact filter layout");
      editor.pages[0].columns[0] = {"18446744073709551615", "18446744073709551614", "0"};
      editor.populateModels();
      editor.rowFilterActive = true;
      editor.rowFilterExpression = "X > 18446744073709551614.5";
      editor.refreshColumnRowFilter(false);
      check(!editor.columnView->isRowHidden(0) && editor.columnView->isRowHidden(1) &&
                editor.columnView->isRowHidden(2),
            "fractional filter boundaries do not round into a neighboring 64-bit integer");
      editor.rowFilterExpression = "X == 1.8446744073709551615e19";
      editor.refreshColumnRowFilter(false);
      check(!editor.columnView->isRowHidden(0) && editor.columnView->isRowHidden(1),
            "scientific filter literals distinguish adjacent unsigned 64-bit integers");
    }
    for (const auto &test : QVector<QPair<QString, bool>>{
             {"-9223372036854775808 < -9223372036854775807.5", true},
             {"9007199254740993 != 9.007199254740992e15", true},
             {"1.20 == 12e-1", true}, {".001 <= 1e-3", true},
             {"-0.000 == +0e30", true}, {"-2.5 > -2.05", false},
             {"0 < .01", true}, {"-1e-30 < 0", true},
             {"100.01 > 1e2", true}, {"0.1 == 0.10000000000000001", false},
             {"\"nan\" == \"nan\"", false}, {"\"inf\" > 1e30", true}}) {
      bool pass = false;
      QString error;
      RowFilterParser parser(test.first, [](const QString &, bool, RowFilterValue *) { return false; });
      require(parser.parse(&pass, &error) && pass == test.second,
              "signed, fractional, exponent and nonfinite filter comparisons");
    }
    require(failures == 0, "large document interaction regressions");
  }

  /** User-entered formulas must not exhaust the process stack. */
  static void expressionNesting() {
    const QString nested = QString(1000000, QLatin1Char('(')) + "1" +
                           QString(1000000, QLatin1Char(')'));
    ExpressionContext context = {};
    long double number = 0;
    require(!evaluateExpressionText(nested, context, &number),
            "excessively nested numerical expressions are rejected safely");
    ExactIntegerContext integerContext = {};
    ExactInteger integer = exactInteger(false, 0);
    require(!ExactIntegerExpressionParser(nested, integerContext).parse(&integer),
            "excessively nested exact integer expressions are rejected safely");
    bool pass = false;
    QString error;
    RowFilterParser filter(nested, [](const QString &, bool, RowFilterValue *) { return false; });
    require(!filter.parse(&pass, &error) && !error.isEmpty(),
            "excessively nested row filters report an error safely");
    require(evaluateExpressionText("-2^2 + abs(-3)", context, &number) && number == -1,
            "ordinary expression precedence and nested functions remain valid");
    require(!evaluateExpressionText(QString(1000, QLatin1Char('-')) + "1", context, &number),
            "unary signs respect the nesting limit");
    QString powers;
    for (int i = 0; i < 1000; ++i)
      powers += "1^";
    require(!evaluateExpressionText(powers + "1", context, &number),
            "right-associative powers respect the nesting limit");
    require(!ExactIntegerExpressionParser(QString(1000, QLatin1Char('-')) + "1", integerContext).parse(&integer),
            "exact integer unary signs respect the nesting limit");
    RowFilterParser negations(QString(1000, QLatin1Char('!')) + "true",
                              [](const QString &, bool, RowFilterValue *) { return false; });
    require(!negations.parse(&pass, &error), "filter negations respect the nesting limit");
    fprintf(stdout, "PASS bounded expression and filter nesting\n");
  }

  /** Integer fill must not accept fractions rounded away by native long double. */
  static void integerSeriesPrecision() {
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.column_definition[0].type = SDDS_ULONG64;
    require(SDDS_SaveLayout(&editor.dataset), "save unsigned series layout");
    editor.columnView->selectColumn(0);
    const int bits = std::numeric_limits<long double>::digits;
    const QString boundary = bits <= 64
        ? QString::number(quint64(1) << (bits - 1)) : QString();
    if (!boundary.isEmpty()) {
      acceptDialog("Fill Series", [boundary](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>();
        fields[0]->setText(boundary + ".25");
        fields[1]->setText("0");
      });
      editor.fillSeries(editor.columnView);
      require(editor.pages[0].columns[0] == QVector<QString>({"3", "1", "2"}) &&
                  editor.undoStack->count() == 0 && !editor.dirty,
              "fractional series input cannot round into a valid large integer");
    }
    acceptDialog("Fill Series", [](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>();
      fields[0]->setText("18446744073709551613");
      fields[1]->setText("1");
    });
    editor.fillSeries(editor.columnView);
    require(editor.pages[0].columns[0] == QVector<QString>({"18446744073709551613",
                "18446744073709551614", "18446744073709551615"}),
            "exact integer series still reaches the unsigned maximum");
    editor.undoStack->undo();
    acceptDialog("Fill Series", [](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>();
      fields[0]->setText("1.0");
      fields[1]->setText("2.0");
    });
    editor.fillSeries(editor.columnView);
    require(editor.pages[0].columns[0] == QVector<QString>({"1", "3", "5"}),
            "ordinary decimal fill inputs retain their behavior");
    fprintf(stdout, "PASS integer fill series precision and exact upper bound\n");
  }

  /** The xz line reader must preserve blank lines, final bytes and EOF semantics. */
  static void xzInputLines(const QString &root) {
    const QString path = root + "/line-reader.xz";
    putCompressedFile(path, "\n \nfirst\nlast");
    auto *file = static_cast<struct lzmafile *>(lzma_open(path.toLocal8Bit().constData(), "rb"));
    require(file, "open xz line reader fixture");
    char buffer[32];
    for (const QByteArray &expected : {QByteArray("\n"), QByteArray(" \n"), QByteArray("first\n"), QByteArray("last")}) {
      require(lzma_gets(buffer, sizeof(buffer), file) && QByteArray(buffer) == expected,
              "xz lines preserve blank lines and a final line without a newline");
    }
    require(!lzma_gets(buffer, sizeof(buffer), file) && !lzma_gets(buffer, sizeof(buffer), file),
            "xz line reader returns null consistently at EOF");
    require(lzma_close(file) == 0, "close xz line reader fixture");
    file = static_cast<struct lzmafile *>(lzma_open(path.toLocal8Bit().constData(), "rb"));
    require(file, "reopen xz fixture for bounded reads");
    QByteArray contents;
    while (lzma_gets(buffer, 3, file))
      contents += buffer;
    require(contents == "\n \nfirst\nlast", "bounded xz line reads preserve every byte");
    require(lzma_close(file) == 0, "close bounded xz line reader fixture");

    for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
      const QString input = root + "/blank-page-separator" + suffix;
      putCompressedFile(input, "SDDS1\n&column name=X, type=long, &end\n"
                               "&data mode=ascii, no_row_counts=1, &end\n1\n2\n\n3\n4");
      SDDSEditor editor;
      require(editor.loadFile(input), "load ASCII pages separated by a blank line");
      require(editor.pages.size() == 2 && editor.pages[0].columns[0] == QVector<QString>({"1", "2"}) &&
                  editor.pages[1].columns[0] == QVector<QString>({"3", "4"}),
              "compressed input preserves blank page separators and final rows");
    }
    fprintf(stdout, "PASS xz line boundaries, final rows, page separators and EOF\n");
  }

  /** Failed SDDS initialization must release its stream as well as preserve the current document. */
  static void failedInputCleanup(const QString &root) {
    const QString probePath = root + "/descriptor-probe.txt";
    putFile(probePath, "descriptor probe");
    auto nextDescriptor = [&]() {
      FILE *file = std::fopen(probePath.toLocal8Bit().constData(), "rb");
      require(file, "open stream descriptor probe");
#ifdef _WIN32
      const int descriptor = _fileno(file);
#else
      const int descriptor = fileno(file);
#endif
      std::fclose(file);
      return descriptor;
    };
    SDDSEditor editor;
    setup(editor);
    const QString included = root + "/invalid-include.sdds";
    putFile(included, "&column name=X, type=invalid, &end\n");
    const QVector<QByteArray> headers = {
        "SDDS1\n&column name=X, type=long, &end\n",
        "SDDS1\n&column name=X, type=long, &end\n&data mode=invalid, &end\n",
        "SDDS1\n!# big-endian\n!# little-endian\n&data mode=ascii, &end\n",
        "SDDS1\n&include filename=\"" + included.toLocal8Bit() + "\", &end\n"};
    for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
      for (int fixture = 0; fixture < headers.size(); ++fixture) {
        const QString path = root + QString("/invalid-header-%1").arg(fixture) + suffix;
        putCompressedFile(path, headers[fixture]);
        const int before = nextDescriptor();
        for (int attempt = 0; attempt < 3; ++attempt)
          require(!editor.loadFile(path), "reject malformed input header");
        require(editor.pages[0].columns[0] == QVector<QString>({"3", "1", "2"}) && !editor.dirty,
                "failed input preserves the current document and saved state");
        const int after = nextDescriptor();
        fprintf(stdout, "%s failed input releases stream descriptors (%d -> %d): %s\n",
                before == after ? "PASS" : "FAIL", before, after, qPrintable(path));
        require(before == after, "failed input must not leak file descriptors");
      }
    }
#ifndef _WIN32
    // Exercise the same popen ownership used for legacy decompressor streams.
    // The shell reports its PID so the check cannot reap an unrelated child.
    for (const char *command : {"printf '%s\\nnot SDDS\\n' \"$$\"",
                                "printf '%s\\nSDDS1\\n&data mode=invalid, &end\\n' \"$$\""}) {
      fprintf(stdout, "pipe cleanup fixture: %s\n", command);
      FILE *stream = popen(command, "r");
      require(stream, "open malformed layout pipe fixture");
      char pidLine[32];
      long childPid = 0;
      require(fgets(pidLine, sizeof(pidLine), stream) && sscanf(pidLine, "%ld", &childPid) == 1 && childPid > 0,
              "read malformed layout pipe child PID");
      SDDS_DATASET partial = {};
      partial.layout.fp = stream;
      partial.layout.popenUsed = 1;
      require(!SDDS_ReadLayout(&partial, stream), "reject malformed layout from a process pipe");
      require(!partial.layout.fp, "failed pipe layout clears the stream handle");
      int status;
      pid_t waited;
      do {
        errno = 0;
        waited = waitpid(static_cast<pid_t>(childPid), &status, 0);
      } while (waited == -1 && errno == EINTR);
      const int waitError = errno;
      require(terminateIncompleteDataset(&partial), "terminate failed process-pipe input");
      SDDS_ClearErrors();
      require(waited == -1 && waitError == ECHILD, "failed pipe layout must reap its child process");
    }
    fprintf(stdout, "PASS failed process-pipe input reaps its child processes\n");
#endif
  }

  /** Inexact fallback must not round an odd long64 value into a valid integer result. */
  static void integerFallbackPrecision() {
    SDDSEditor editor;
    setup(editor);
    editor.pages[0].columns[0] = {"9007199254740993"};
    editor.populateModels();
    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
      dialog->findChild<QLineEdit *>()->setText("x / 2");
    });
    editor.applyNumericalExpression(editor.columnView);
    require(editor.pages[0].columns[0][0] == "9007199254740993" && editor.undoStack->count() == 0 && !editor.dirty,
            "a fractional long64 formula cannot round into a valid integer and change the cell");
    if (std::numeric_limits<long double>::digits <= 64) {
      const QString boundary = QString::number(quint64(1) << (std::numeric_limits<long double>::digits - 1));
      acceptDialog("Apply Numerical Expression", [boundary](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText(boundary + ".5 - " + boundary);
      });
      editor.applyNumericalExpression(editor.columnView);
      require(editor.pages[0].columns[0][0] == "9007199254740993" && editor.undoStack->count() == 0 && !editor.dirty,
              "a large fractional literal cannot round to an integer before cancellation");
      acceptDialog("Apply Numerical Expression", [boundary](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText("(" + boundary + " + 0.5)^1 - " + boundary);
      });
      editor.applyNumericalExpression(editor.columnView);
      require(editor.pages[0].columns[0][0] == "9007199254740993" && editor.undoStack->count() == 0 && !editor.dirty,
              "a large intermediate cannot round to an integer before cancellation");
    }
    if (std::numeric_limits<long double>::digits < 64) {
      for (const QString &expression : {QString("9007199254740993 - 9007199254740992 + 0.0"),
                                        QString("9007199254740993.0 - 9007199254740992.0"),
                                        QString("9007199254740994 / 1.5")}) {
        acceptDialog("Apply Numerical Expression", [expression](QDialog *dialog) {
          dialog->findChild<QLineEdit *>()->setText(expression);
        });
        editor.applyNumericalExpression(editor.columnView);
        require(editor.pages[0].columns[0][0] == "9007199254740993" && editor.undoStack->count() == 0 && !editor.dirty,
                "floating fallback cannot silently round large integer literals or fractional results");
      }
    }
    acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
      dialog->findChild<QLineEdit *>()->setText("floor(x) + 2");
    });
    editor.applyNumericalExpression(editor.columnView);
    require(editor.pages[0].columns[0][0] == "9007199254740995", "large integral floor results use exact arithmetic");
    editor.undoStack->undo();
    acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
      dialog->findChild<QLineEdit *>()->setText("sqrt(16)");
    });
    editor.applyNumericalExpression(editor.columnView);
    require(editor.pages[0].columns[0][0] == "4", "unused large cell values do not prevent a safe floating fallback");
    editor.undoStack->undo();
    acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
      dialog->findChild<QLineEdit *>()->setText("ceil(x)");
    });
    editor.applyNumericalExpression(editor.columnView);
    require(editor.pages[0].columns[0][0] == "9007199254740993" && editor.undoStack->canRedo(),
            "large integral ceil is an exact no-op that preserves Redo");
    fprintf(stdout, "PASS integer fallback preserves unrepresentable inputs\n");
  }

  /** Attribute dialogs must preserve definitions beyond QLineEdit's default limit. */
  static void longDefinitionText(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    const QString text = QString(40000, QLatin1Char('a')) + " tail";
    const QString edited = text + " edited";
    QByteArray bytes = text.toLocal8Bit();
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineParameter(&editor.dataset, "Fixed", bytes.constData(), bytes.constData(),
                                 bytes.constData(), nullptr, SDDS_STRING, bytes.data()) >= 0,
            "define long fixed string and parameter metadata");
    require(replaceSharedLayoutString(&editor.dataset.layout.column_definition[0].description,
                                      &editor.dataset.original_layout.column_definition[0].description, text),
            "set long column description");
    require(replaceSharedLayoutString(&editor.dataset.layout.array_definition[0].description,
                                      &editor.dataset.original_layout.array_definition[0].description, text),
            "set long array description");
    require(replaceSharedLayoutString(&editor.dataset.layout.array_definition[0].group_name,
                                      &editor.dataset.original_layout.array_definition[0].group_name, text),
            "set long array group");
    require(SDDS_SaveLayout(&editor.dataset), "save long definition fixture layout");
    editor.pages[0].parameters = {text};
    editor.populateModels();
    editor.paramView->setCurrentIndex(editor.parameterValueCell(0));

    acceptDialog("Parameter Attributes", [&](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      check(fields[1]->text() == text && fields[2]->text() == text && fields[3]->text() == text &&
                fields[5]->text() == text, "parameter attributes display complete long text and fixed values");
    });
    editor.editParameterAttributes();
    check(editor.undoStack->count() == 0 && !editor.dirty && editor.pages[0].parameters[0] == text,
          "accepting unchanged long parameter attributes preserves data and history");
    acceptDialog("Column Attributes", [&](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      check(fields[3]->text() == text, "column attributes display the complete long description");
      fields[2]->setText("m");
      fields[3]->setText(edited);
    });
    editor.editColumnAttributesAt(0);
    check(QString::fromLocal8Bit(editor.dataset.layout.column_definition[0].description) == edited,
          "editing a long column description keeps every character");
    acceptDialog("Array Attributes", [&](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      check(fields[3]->text() == text && fields[5]->text() == text,
            "array attributes display complete long descriptions and group names");
      fields[2]->setText("s");
      fields[5]->setText(edited);
    });
    editor.editArrayAttributesAt(0);
    check(QString::fromLocal8Bit(editor.dataset.layout.array_definition[0].description) == text &&
              QString::fromLocal8Bit(editor.dataset.layout.array_definition[0].group_name) == edited,
          "editing a long array group name keeps every character");
    editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
    acceptDialog("Parameter Attributes", [&](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      fields[2]->setText("kg");
      fields[5]->setText(edited);
    });
    editor.editParameterAttributes();
    check(editor.pages[0].parameters[0] == edited &&
              QString::fromLocal8Bit(editor.dataset.layout.parameter_definition[0].description) == text,
          "editing a long fixed string keeps every character and unchanged metadata");
    editor.undoStack->undo();
    editor.undoStack->redo();
    check(editor.pages[0].parameters[0] == edited,
          "long fixed strings survive structural undo and redo");
    for (bool ascii : {true, false}) {
      editor.asciiBtn->setChecked(ascii);
      editor.binaryBtn->setChecked(!ascii);
      const QString path = root + (ascii ? "/long-definitions-ascii.sdds" : "/long-definitions-binary.sdds");
      putFile(path, "original file");
      editor.dirty = true;
      check(!editor.writeFile(path) && readFile(path) == "original file" && editor.dirty,
            "an unreadable oversized layout cannot replace the destination or mark the document saved");
    }
    require(failures == 0, "long definition text regressions");
  }

  /** Saving floating-point cells as ASCII must preserve the exact stored values. */
  static void asciiPrecision(const QString &root) {
    const QByteArray originalLongDoubleMode = qgetenv("SDDS_LONGDOUBLE_64BITS");
    if (sizeof(long double) == sizeof(double))
      qputenv("SDDS_LONGDOUBLE_64BITS", "1"); // Native SDDS encoding on MSVC and Apple Silicon.
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.column_definition[0].type = SDDS_DOUBLE;
    editor.dataset.layout.array_definition[0].type = SDDS_LONGDOUBLE;
    require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr,
                                 nullptr, SDDS_DOUBLE, nullptr) >= 0, "define precision parameter");
    require(SDDS_SaveLayout(&editor.dataset), "save floating-point precision fixture layout");
    const QString doubleText = shortestDoubleText(std::nextafter(1.0, 2.0));
    const QString longDoubleText = longDoubleToText(std::nextafter(1.0L, 2.0L));
    editor.pages[0].parameters = {doubleText};
    editor.pages[0].columns[0] = {doubleText, shortestDoubleText(std::nextafter(0.1, 0.0)), "-0"};
    editor.pages[0].arrays[0].values = {longDoubleText, longDoubleToText(-std::nextafter(1.0L, 2.0L)),
                                      longDoubleToText(std::nextafter(0.1L, 0.0L)), "-0"};
    editor.populateModels();
    for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
      for (bool ascii : {true, false}) {
        editor.asciiBtn->setChecked(ascii);
        editor.binaryBtn->setChecked(!ascii);
        const QString path = root + (ascii ? "/exact-ascii" : "/exact-binary") + suffix;
        require(editor.writeFile(path), "save exact floating-point fixture");
        SDDSEditor loaded;
        require(loaded.loadFile(path), "reload exact floating-point fixture");
        check(loaded.pages[0].parameters == editor.pages[0].parameters &&
                  loaded.pages[0].columns == editor.pages[0].columns &&
                  loaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values,
              ascii ? "ASCII saves preserve every floating-point digit and signed zero"
                    : "binary saves preserve every floating-point digit and signed zero");
      }
    }
    if (originalLongDoubleMode.isNull())
      qunsetenv("SDDS_LONGDOUBLE_64BITS");
    else
      qputenv("SDDS_LONGDOUBLE_64BITS", originalLongDoubleMode);
    require(failures == 0, "ASCII floating-point precision regressions");
  }

  /** Long replacement text and formula templates must reach string cells intact. */
  static void longTextTools(const QString &root) {
    const QString text = QString(40000, QLatin1Char('t')) + " tail";
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.column_definition[0].type = SDDS_STRING;
    require(SDDS_SaveLayout(&editor.dataset), "save long text tool fixture layout");
    editor.pages[0].columns[0] = {"prefix", "prefix", "prefix"};
    editor.populateModels();
    editor.show();
    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    editor.lastTextFormula = text;
    acceptDialog("Apply Text Formula", [&](QDialog *dialog) {
      QLineEdit *field = dialog->findChild<QLineEdit *>();
      require(field && field->text() == text, "formula dialog keeps a long saved template");
      field->setText(text + " formula");
    });
    editor.applyTextFormula(editor.columnView);
    require(editor.pages[0].columns[0][0] == text + " formula", "formula stores the complete long template");
    editor.searchColumn(0);
    QDialog *search = editor.searchColumnDialog.data();
    require(search, "open long replacement dialog");
    const auto fields = search->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
    fields[0]->setText("prefix");
    fields[1]->setText(text);
    for (QPushButton *button : search->findChildren<QPushButton *>())
      if (button->text() == "Replace All")
        button->click();
    require(editor.pages[0].columns[0][1] == text && editor.pages[0].columns[0][2] == text,
            "search replacement stores the complete long text");
    search->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const QString path = root + "/long-text-tools.sdds";
    require(editor.writeFile(path), "save long formula and replacement values");
    SDDSEditor loaded;
    require(loaded.loadFile(path), "reload long formula and replacement values");
    require(loaded.pages[0].columns == editor.pages[0].columns,
            "long formula and replacement values round-trip without truncation");
    fprintf(stdout, "PASS long formula templates, replacements and string round trips\n");
  }

  /** Array shape edits keep data, row filters reject stray signs, and rows need a column. */
  static void shapeFilterAndRowFixes() {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    {
      SDDSEditor editor;
      setup(editor);
      const int large = 1500000;
      editor.pages[0].arrays[0].dims = {large, 1};
      editor.pages[0].arrays[0].values = QVector<QString>(large);
      editor.pages[0].arrays[0].values[large - 1] = "7";
      editor.populateModels();
      editor.dirty = false;
      const int history = editor.undoStack->count();
      acceptDialog("Resize Array", [&](QDialog *dialog) {
        check(dialog->findChildren<QSpinBox *>()[0]->value() == large,
              "the resize dialog shows a dimension above one million");
      });
      editor.resizeArray(0);
      check(editor.pages[0].arrays[0].dims == QVector<int>({large, 1}) &&
                editor.pages[0].arrays[0].values.size() == large &&
                editor.pages[0].arrays[0].values[large - 1] == "7" &&
                editor.undoStack->count() == history && !editor.dirty,
            "accepting an unchanged resize keeps every element of a large array");
    }
    {
      SDDSEditor editor;
      setup(editor);
      auto setDimensions = [&](int count) {
        acceptDialog("Array Attributes", [count](QDialog *dialog) {
          dialog->findChildren<QSpinBox *>()[1]->setValue(count);
        });
        editor.editArrayAttributesAt(0);
      };
      setDimensions(1);
      check(editor.pages[0].arrays[0].dims == QVector<int>({2}) &&
                editor.pages[0].arrays[0].values == QVector<QString>({"10", "30"}),
            "removing a dimension keeps the elements whose dropped index is 0");
      setDimensions(3);
      check(editor.pages[0].arrays[0].dims == QVector<int>({2, 1, 1}) &&
                editor.pages[0].arrays[0].values == QVector<QString>({"10", "30"}),
            "adding dimensions keeps every element at its indices");
      editor.undoStack->undo();
      editor.undoStack->undo();
      check(editor.pages[0].arrays[0].dims == QVector<int>({2, 2}) &&
                editor.pages[0].arrays[0].values == QVector<QString>({"10", "20", "30", "40"}),
            "dimension count edits undo to the original shape and values");
    }
    {
      auto parses = [](const QString &expression) {
        RowFilterParser parser(expression, [](const QString &, bool, RowFilterValue *value) {
          value->text = "5";
          return true;
        });
        bool pass = false;
        QString error;
        return parser.parse(&pass, &error);
      };
      check(!parses("X ->= 1") && !parses("X > 0 .&& X < 9") && !parses("X +== 5"),
            "row filters reject a stray sign or dot before an operator");
      check(parses("X >= -1") && parses("X > .5 && X < +9"),
            "row filters still read signed and fractional numbers");
    }
    {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize document without columns");
      // Answer the row count prompt if one appears, so a regression fails instead of blocking.
      QTimer::singleShot(0, []() {
        for (QWidget *widget : QApplication::topLevelWidgets())
          if (QInputDialog *dialog = qobject_cast<QInputDialog *>(widget))
            dialog->accept();
      });
      editor.insertColumnRows();
      check(editor.undoStack->count() == 0 && !editor.dirty,
            "inserting rows without columns adds no Undo step and leaves the document unmodified");
    }
    require(failures == 0, "array shape, row filter and row insertion regressions");
  }

  /** Fixed definitions must preserve literal data, and dialogs must preserve valid metadata. */
  static void fixedTextAndDefinitions(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    for (const QString &kind : {QString("Parameter"), QString("Column"), QString("Array")}) {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize inserted name fixture");
      acceptDialog("New " + kind, [](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText(QString("Prefix") + QChar(0) + "Suffix");
      });
      if (kind == "Parameter")
        editor.insertParameter();
      else if (kind == "Column")
        editor.insertColumn();
      else
        editor.insertArray();
      check(editor.dataset.layout.n_parameters == 0 && editor.dataset.layout.n_columns == 0 &&
                editor.dataset.layout.n_arrays == 0 && editor.undoStack->count() == 0 && !editor.dirty,
            "an inserted name containing NUL is rejected without truncation or mutation");
    }
    for (const QString &kind : {QString("Column"), QString("Array")}) {
      SDDSEditor editor;
      setup(editor);
      if (kind == "Column")
        editor.dataset.layout.column_definition[0].field_length =
            editor.dataset.original_layout.column_definition[0].field_length = 2000000;
      else
        editor.dataset.layout.array_definition[0].field_length =
            editor.dataset.original_layout.array_definition[0].field_length = 2000000;
      applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9");
      editor.undoStack->undo();
      editor.dirty = false;
      acceptDialog(kind + " Attributes", [&](QDialog *dialog) {
        check(dialog->findChild<QSpinBox *>()->value() == 2000000,
              "attribute dialog displays the full valid field length");
      });
      if (kind == "Column")
        editor.editColumnAttributesAt(0);
      else
        editor.editArrayAttributesAt(0);
      const int length = kind == "Column" ? editor.dataset.layout.column_definition[0].field_length
                                           : editor.dataset.layout.array_definition[0].field_length;
      check(length == 2000000 && editor.undoStack->canRedo() && !editor.dirty,
            "accepting unchanged attributes preserves field length, Redo and saved state");
    }
    {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize fixed character dialog fixture");
      acceptDialog("New Parameter", [](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        fields[0]->setText("Character");
        fields[5]->setText(QString(QChar(255)));
        for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
          if (button->text() == "character")
            button->setChecked(true);
      });
      editor.insertParameter();
      require(editor.dataset.layout.n_parameters == 1, "insert non-ASCII fixed character through dialog");
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog("Parameter Attributes", [&](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        check(fields[5]->text() == QString(QChar(255)), "fixed character attributes show its Latin-1 byte");
        fields[5]->setText(QString(QChar(0)));
      });
      editor.editParameterAttributes();
      check(editor.pages[0].parameters[0] == QString(QChar(0)), "fixed character attributes accept a zero byte");
      editor.undoStack->undo();
      check(editor.pages[0].parameters[0] == QString(QChar(255)), "fixed character attribute edit undoes correctly");
      editor.undoStack->redo();
      const QString path = root + "/fixed-character-dialog.sdds";
      SDDSEditor loaded;
      check(editor.writeFile(path) && loaded.loadFile(path) && loaded.pages[0].parameters[0].isEmpty(),
            "a zero byte entered through fixed attributes survives save and reload");
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog("Parameter Attributes", [&](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        check(fields[5]->text() == QString(QChar(0)), "zero fixed character remains represented in attributes");
        fields[2]->setText("unit");
      });
      editor.editParameterAttributes();
      check(editor.dataset.layout.parameter_definition[0].fixed_value != nullptr,
            "editing other attributes preserves a fixed zero character");
    }
    {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize empty fixed string fixture");
      char empty[] = "";
      require(SDDS_DefineParameter(&editor.dataset, "Empty", nullptr, nullptr, nullptr, nullptr,
                                   SDDS_STRING, empty) >= 0, "define empty fixed string");
      require(SDDS_SaveLayout(&editor.dataset), "save empty fixed string layout");
      editor.pages[0].parameters = {QString()};
      editor.populateModels();
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog("Parameter Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("unit");
      });
      editor.editParameterAttributes();
      check(editor.dataset.layout.parameter_definition[0].fixed_value != nullptr &&
                editor.dataset.layout.parameter_definition[0].fixed_value[0] == '\0',
            "editing other attributes preserves an empty fixed string");
    }
    for (bool ascii : {true, false}) {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize fixed string fixture");
      QString literal = "\"quoted\" C:\\temp\\new ! &end\n\t";
      if (localEncodingPreserves(QString(QChar(0x00E9))))
        literal += QChar(0x00E9);
      acceptDialog("New Parameter", [literal](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        fields[0]->setText("Literal");
        fields[5]->setText(literal);
      });
      editor.insertParameter();
      require(editor.dataset.layout.n_parameters == 1, "insert fixed literal string");
      const int history = editor.undoStack->count();
      editor.dirty = false;
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog("Parameter Attributes", [&](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        check(fields[5]->text() == literal, "fixed string attributes show literal text");
      });
      editor.editParameterAttributes();
      check(editor.undoStack->count() == history && !editor.dirty,
            "accepting unchanged parameter attributes preserves undo and saved state");
      editor.asciiBtn->setChecked(ascii);
      editor.binaryBtn->setChecked(!ascii);
      for (const QString &suffix : {QString("sdds"), QString("sdds.gz"), QString("sdds.xz")}) {
        const QString path = root + QString("/fixed-literal-%1.").arg(ascii ? "ascii" : "binary") + suffix;
        const bool saved = editor.writeFile(path);
        check(saved, "save fixed literal string");
        if (saved) {
          SDDSEditor loaded;
          const bool opened = loaded.loadFile(path);
          check(opened && loaded.pages[0].parameters[0] == literal, "fixed literal string survives save and reload");
          if (opened) {
            const QString second = root + QString("/fixed-literal-again-%1.").arg(ascii ? "ascii" : "binary") + suffix;
            const bool resaved = loaded.writeFile(second);
            SDDSEditor again;
            check(resaved && again.loadFile(second) && again.pages[0].parameters[0] == literal,
                  "loading and resaving a fixed escaped string preserves its literal value");
          }
        }
      }
    }
    for (bool ascii : {true, false}) {
      SDDSEditor editor;
      require(editor.ensureDataset(), "initialize fixed character fixture");
      char initial[] = "A";
      for (int byte = 0; byte < 256; ++byte) {
        const QByteArray name = QString("Byte%1").arg(byte).toLatin1();
        require(SDDS_DefineParameter(&editor.dataset, name.constData(), nullptr, nullptr, nullptr,
                                     nullptr, SDDS_CHARACTER, initial) >= 0, "define fixed character");
        editor.pages[0].parameters.append(QString(QChar(byte)));
      }
      require(SDDS_SaveLayout(&editor.dataset), "save fixed character layout");
      editor.populateModels();
      editor.asciiBtn->setChecked(ascii);
      editor.binaryBtn->setChecked(!ascii);
      for (const QString &suffix : {QString("sdds"), QString("sdds.gz"), QString("sdds.xz")}) {
        const QString path = root + QString("/fixed-bytes-%1.").arg(ascii ? "ascii" : "binary") + suffix;
        const bool saved = editor.writeFile(path);
        check(saved, "save every fixed character byte");
        if (saved) {
          SDDSEditor loaded;
          const bool opened = loaded.loadFile(path);
          bool same = opened && loaded.pages[0].parameters.size() == 256;
          if (same) {
            for (int byte = 0; byte < 256; ++byte) {
              // As in other character fields, the editor displays a zero byte as empty.
              const QString expected = byte == 0 ? QString() : QString(QChar(byte));
              same = same && loaded.pages[0].parameters[byte] == expected;
            }
          }
          check(same, "all 256 fixed character bytes survive plain/gzip/xz round trips");
        }
      }
    }
    require(failures == 0, "fixed text and definition regressions");
  }

  /** Exercise long text, padded array selections and paste through a live delegate. */
  static void longTextAndArrayActions(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    const QString longText = QString(40000, QLatin1Char('x')) + "tail";
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_STRING;
      editor.dataset.original_layout.column_definition[0].type = SDDS_STRING;
      editor.dataset.layout.array_definition[0].type = SDDS_STRING;
      editor.dataset.original_layout.array_definition[0].type = SDDS_STRING;
      require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr,
                                   nullptr, SDDS_STRING, nullptr) >= 0, "define long string parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save long string layout");
      editor.pages[0].parameters = {longText};
      editor.pages[0].columns[0][0] = longText;
      editor.pages[0].arrays[0].values[0] = longText;
      editor.populateModels();
      editor.show();
      for (QTableView *view : {editor.paramView, editor.columnView, editor.arrayView}) {
        const QModelIndex index = view == editor.paramView ? editor.parameterValueCell(0) : view->model()->index(0, 0);
        view->openPersistentEditor(index);
        QLineEdit *cell = qobject_cast<QLineEdit *>(view->indexWidget(index));
        require(cell, "open long string cell editor");
        check(cell->text() == longText, "delegate opens the entire string beyond 32767 characters");
        editor.flushPendingEdits();
        check(index.data(Qt::EditRole).toString() == longText && editor.undoStack->count() == 0,
              "opening and committing an unchanged long string preserves data and undo");
      }
      editor.openArrayViewer(0);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      const QModelIndex index = viewer->sliceModel()->index(0, 0);
      viewer->table()->openPersistentEditor(index);
      QLineEdit *cell = qobject_cast<QLineEdit *>(viewer->table()->indexWidget(index));
      require(cell, "open long string viewer editor");
      check(cell->text() == longText, "array viewer opens the entire long string");
      editor.flushPendingEdits();
      check(editor.pages[0].arrays[0].values[0] == longText, "viewer commit preserves the long string");
      require(editor.writeFile(root + "/long-text-actions.sdds"), "save long string action fixture");
      SDDSEditor loaded;
      require(loaded.loadFile(root + "/long-text-actions.sdds"), "reload long string action fixture");
      check(loaded.pages[0].parameters[0] == longText && loaded.pages[0].columns[0][0] == longText &&
                loaded.pages[0].arrays[0].values[0] == longText, "long strings survive editing and file round trip");
    }
    for (const QString &kind : {QString("Parameter"), QString("Column"), QString("Array")}) {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr,
                                   nullptr, SDDS_STRING, nullptr) >= 0, "define attribute parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save attribute fixture layout");
      editor.pages[0].parameters = {"value"};
      char **description = kind == "Parameter" ? &editor.dataset.layout.parameter_definition[0].description
          : kind == "Column" ? &editor.dataset.layout.column_definition[0].description
                             : &editor.dataset.layout.array_definition[0].description;
      char **savedDescription = kind == "Parameter" ? &editor.dataset.original_layout.parameter_definition[0].description
          : kind == "Column" ? &editor.dataset.original_layout.column_definition[0].description
                             : &editor.dataset.original_layout.array_definition[0].description;
      require(replaceSharedLayoutString(description, savedDescription, longText), "install long description");
      editor.populateModels();
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog(kind + " Attributes", [&](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        check(fields[3]->text() == longText, "attribute dialog opens the entire long description");
      });
      if (kind == "Parameter")
        editor.editParameterAttributes();
      else if (kind == "Column")
        editor.editColumnAttributesAt(0);
      else
        editor.editArrayAttributesAt(0);
      check(QString::fromLocal8Bit(*description) == longText, "accepting attributes preserves the long description");
    }
    for (const QString &action : {QString("Fill"), QString("Numerical"), QString("Text"), QString("Delete")}) {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineArray(&editor.dataset, "Short", nullptr, nullptr, nullptr,
                               nullptr, SDDS_DOUBLE, 0, 1, nullptr) >= 0, "define shorter array");
      require(SDDS_SaveLayout(&editor.dataset), "save shorter array layout");
      ArrayStore shortArray;
      shortArray.dims = {2};
      shortArray.values = {"50", "60"};
      editor.pages[0].arrays.append(shortArray);
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      editor.arrayView->setFocus();
      if (action == "Delete") {
        applyCellEditWithUndo(editor.undoStack, editor.arrayModel, editor.arrayModel->index(0, 0), "11");
        editor.undoStack->undo();
        editor.dirty = false;
        editor.arrayView->setCurrentIndex(editor.arrayModel->index(3, 1));
        editor.deleteCells();
        check(editor.undoStack->canRedo() && editor.undoStack->count() == 1 && !editor.dirty,
              "delete on array padding preserves Redo and saved state");
        continue;
      }
      editor.arrayView->selectAll();
      if (action == "Fill") {
        acceptDialog("Fill Series", [](QDialog *dialog) {
          const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
          fields[0]->setText("0");
          fields[1]->setText("1");
        });
        editor.fillSeries(editor.arrayView);
      } else if (action == "Numerical") {
        acceptDialog("Apply Numerical Expression", [](QDialog *dialog) { dialog->findChild<QLineEdit *>()->setText("i"); });
        editor.applyNumericalExpression(editor.arrayView);
      } else {
        acceptDialog("Apply Text Formula", [](QDialog *dialog) { dialog->findChild<QLineEdit *>()->setText("${i}"); });
        editor.applyTextFormula(editor.arrayView);
      }
      check(editor.pages[0].arrays[0].values == QVector<QString>({"0", "2", "4", "5"}) &&
                editor.pages[0].arrays[1].values == QVector<QString>({"1", "3"}),
            "formula sequence numbers count editable cells rather than padding");
      editor.undoStack->undo();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"10", "20", "30", "40"}) &&
                editor.pages[0].arrays[1].values == shortArray.values, "padded-array formula undoes as one step");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.openArrayViewer(0);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      const QModelIndex index = viewer->sliceModel()->index(0, 0);
      viewer->table()->setCurrentIndex(index);
      viewer->table()->openPersistentEditor(index);
      QLineEdit *cell = qobject_cast<QLineEdit *>(viewer->table()->indexWidget(index));
      require(cell, "open viewer editor for rectangular paste");
      cell->setText("123");
      QApplication::clipboard()->setText("1\t2\n3\t4");
      const QKeySequence pasteSequence(QKeySequence::Paste);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      const int pasteKey = pasteSequence[0].toCombined();
#else
      const int pasteKey = pasteSequence[0];
#endif
      QKeyEvent paste(QEvent::KeyPress, pasteKey & ~int(Qt::KeyboardModifierMask),
                      Qt::KeyboardModifiers(pasteKey & int(Qt::KeyboardModifierMask)));
      QApplication::sendEvent(cell, &paste);
      // Release modifiers too: Qt table selection consults their global state.
      QKeyEvent release(QEvent::KeyRelease, pasteKey & ~int(Qt::KeyboardModifierMask), Qt::NoModifier);
      QApplication::sendEvent(viewer->table(), &release);
      viewer->finishEditing();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"1", "2", "3", "4"}),
            "keyboard paste in an active viewer editor fills the rectangle");
      editor.undoStack->undo();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"123", "20", "30", "40"}),
            "viewer paste preserves the pending edit as a separate undo step");
      editor.undoStack->undo();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"10", "20", "30", "40"}),
            "viewer pending edit can also be undone");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.openArrayViewer(0);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      require(viewer->sliceModel()->setData(viewer->sliceModel()->index(0, 0), "11"), "seed shared undo history");
      const QModelIndex index = editor.columnModel->index(0, 0);
      editor.columnView->openPersistentEditor(index);
      QLineEdit *cell = qobject_cast<QLineEdit *>(editor.columnView->indexWidget(index));
      require(cell, "open main table pending editor for viewer Undo");
      cell->setText("123");
      viewer->findChild<QAction *>("arrayViewerUndo")->trigger();
      editor.flushPendingEdits();
      check(editor.pages[0].columns[0][0] == "3" && editor.pages[0].arrays[0].values[0] == "11",
            "viewer Undo commits all windows and undoes the latest pending edit");
      viewer->findChild<QAction *>("arrayViewerRedo")->trigger();
      check(editor.pages[0].columns[0][0] == "123" && editor.pages[0].arrays[0].values[0] == "11",
            "viewer Redo restores the main table edit");
      editor.openArrayViewer(0);
      auto *other = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      const QModelIndex pending = viewer->sliceModel()->index(0, 1);
      viewer->table()->openPersistentEditor(pending);
      cell = qobject_cast<QLineEdit *>(viewer->table()->indexWidget(pending));
      require(cell, "open pending editor in a second array window");
      cell->setText("222");
      other->findChild<QAction *>("arrayViewerUndo")->trigger();
      editor.flushPendingEdits();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"11", "20", "30", "40"}),
            "viewer Undo also commits pending edits in another viewer");
      other->findChild<QAction *>("arrayViewerRedo")->trigger();
      check(editor.pages[0].arrays[0].values == QVector<QString>({"11", "222", "30", "40"}),
            "viewer Redo restores the other viewer's edit");
    }
    require(failures == 0, "long text and array action regressions");
  }

  /** SDDS names use the same local encoding as values, including on Windows. */
  static void definitionNameEncoding() {
    SDDSEditor editor;
    require(editor.ensureDataset(), "initialize name encoding fixture");
    QString name = QStringLiteral("caf") + QChar(0x00E9);
    if (!localEncodingPreserves(name))
      name = "Name";
    const QByteArray encoded = name.toLocal8Bit();
    // Permit names from legacy layouts independently of the C character locale.
    const uint32_t nameFlags = SDDS_SetNameValidityFlags(SDDS_ALLOW_ANY_NAME);
    require(SDDS_DefineParameter(&editor.dataset, encoded.constData(), nullptr, nullptr,
                                 nullptr, nullptr, SDDS_STRING, nullptr) >= 0, "define local-encoding parameter");
    require(SDDS_DefineColumn(&editor.dataset, encoded.constData(), nullptr, nullptr,
                              nullptr, nullptr, SDDS_STRING, 0) >= 0, "define local-encoding column");
    require(SDDS_DefineArray(&editor.dataset, encoded.constData(), nullptr, nullptr,
                             nullptr, nullptr, SDDS_STRING, 0, 1, nullptr) >= 0, "define local-encoding array");
    require(SDDS_SaveLayout(&editor.dataset), "save name encoding layout");
    SDDS_SetNameValidityFlags(nameFlags);
    editor.pages[0].parameters = {"value"};
    editor.pages[0].columns = {{"value"}};
    ArrayStore array;
    array.dims = {1};
    array.values = {"value"};
    editor.pages[0].arrays = {array};
    editor.populateModels();
    require(editor.paramModel->headerData(0, Qt::Vertical).toString() == name, "parameter name uses local encoding");
    require(editor.columnModel->headerData(0, Qt::Horizontal).toString() == name, "column name uses local encoding");
    require(editor.arrayModel->headerData(0, Qt::Horizontal).toString() == name, "array name uses local encoding");
    fprintf(stdout, "PASS definition names use the SDDS text encoding\n");
  }

  /** Table actions must consume pending delegate text before computing their edits. */
  static void pendingTableActions() {
    int failures = 0;
    for (const QString &action : {QString("Paste"), QString("Delete"), QString("Numerical"), QString("Text"), QString("Fill")}) {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      const QModelIndex index = editor.columnModel->index(0, 0);
      editor.columnView->setCurrentIndex(index);
      editor.columnView->openPersistentEditor(index);
      QCoreApplication::processEvents();
      QLineEdit *cell = qobject_cast<QLineEdit *>(editor.columnView->indexWidget(index));
      require(cell && !cell->isHidden(), "pending editor for table action");
      cell->setText("123");
      QString expected;
      if (action == "Paste") {
        QApplication::clipboard()->setText("456");
        editor.paste();
        expected = "456";
      } else if (action == "Delete") {
        editor.deleteCells();
      } else if (action == "Numerical") {
        acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
          dialog->findChild<QLineEdit *>()->setText("x+1");
        });
        editor.applyNumericalExpression(editor.columnView);
        expected = "124";
      } else if (action == "Text") {
        acceptDialog("Apply Text Formula", [](QDialog *dialog) {
          dialog->findChild<QLineEdit *>()->setText("${x}0");
        });
        editor.applyTextFormula(editor.columnView);
        expected = "1230";
      } else {
        acceptDialog("Fill Series", [](QDialog *dialog) {
          const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
          fields[0]->setText("456");
          fields[1]->setText("1");
        });
        editor.fillSeries(editor.columnView);
        expected = "456";
      }
      editor.flushPendingEdits();
      const bool applied = index.data(Qt::EditRole).toString() == expected;
      editor.undoStack->undo();
      const bool undone = index.data(Qt::EditRole).toString() == "123";
      editor.undoStack->undo();
      const bool original = index.data(Qt::EditRole).toString() == "3";
      const bool ok = applied && undone && original;
      fprintf(stdout, "%s pending %s commits text and preserves both undo steps\n", ok ? "PASS" : "FAIL", qPrintable(action));
      failures += !ok;
    }
    require(failures == 0, "pending table action regressions");
  }

  /** A loaded multiline layout must remain writable after deleting columns. */
  static void multilineSave(const QString &root) {
    const QString input = root + "/multiline-input.sdds";
    putFile(input, "SDDS1\n&column name=X, type=long, &end\n"
                   "&column name=Y, type=long, &end\n&column name=Z, type=long, &end\n"
                   "&data mode=ascii, lines_per_row=3, &end\n2\n1\n2\n3\n4\n5\n6\n");
    SDDSEditor editor;
    require(editor.loadFile(input), "load multiline ASCII fixture");
    editor.deleteColumnIndexes({1, 2});
    for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
      const QString output = root + "/multiline-output" + suffix;
      require(editor.writeFile(output), "save multiline input after deleting columns");
      SDDSEditor loaded;
      require(loaded.loadFile(output), "reload edited multiline file");
      require(loaded.pages[0].columns == QVector<QVector<QString>>({{"1", "4"}}), "multiline save retains rows");
    }
    fprintf(stdout, "PASS edited multiline ASCII save and compressed round trips\n");
  }

  /** Reproduce pending-copy, stable numeric ordering and stale filter defects. */
  static void additionalBugFixes() {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      const QModelIndex index = editor.columnModel->index(0, 0);
      editor.columnView->setCurrentIndex(index);
      editor.columnView->openPersistentEditor(index);
      QCoreApplication::processEvents();
      QLineEdit *cell = qobject_cast<QLineEdit *>(editor.columnView->indexWidget(index));
      require(cell && !cell->isHidden(), "open persistent editor for pending copy");
      cell->setText("123");
      editor.copy();
      check(QApplication::clipboard()->text() == "123", "copy includes the pending cell edit");
    }
    for (int type : {SDDS_LONG64, SDDS_ULONG64, SDDS_DOUBLE, SDDS_LONGDOUBLE}) {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = type;
      require(SDDS_DefineColumn(&editor.dataset, "Order", nullptr, nullptr, nullptr,
                                nullptr, SDDS_STRING, 0) >= 0, "define sort row labels");
      require(SDDS_SaveLayout(&editor.dataset), "save stable sort layout");
      const QVector<QString> values = SDDS_INTEGER_TYPE(type)
          ? QVector<QString>({"1", "01", "+1", "", "0"})
          : QVector<QString>({"1", "1.0", "1e0", "", "0"});
      const QVector<QString> labels = {"a", "b", "c", "d", "e"};
      editor.pages[0].columns = {values, labels};
      editor.populateModels();
      editor.sortColumn(0, Qt::AscendingOrder);
      check(editor.pages[0].columns[1] == QVector<QString>({"d", "e", "a", "b", "c"}),
            "ascending numeric sort preserves equal values in original order");
      editor.undoStack->undo();
      editor.sortColumn(0, Qt::DescendingOrder);
      check(editor.pages[0].columns[1] == labels,
            "descending numeric sort preserves equal values in original order");
      editor.undoStack->undo();
      editor.pages[0].columns[0] = {"2", "15x", "10", "1x", "1"};
      editor.sortColumn(0, Qt::AscendingOrder);
      check(editor.pages[0].columns[0] == QVector<QString>({"1", "2", "10", "1x", "15x"}),
            "invalid numeric cells follow valid numbers with a consistent ordering");
      editor.undoStack->undo();
      editor.sortColumn(0, Qt::DescendingOrder);
      check(editor.pages[0].columns[0] == QVector<QString>({"10", "2", "1", "15x", "1x"}),
            "descending numeric sort also places invalid cells after valid numbers");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.pages[0].columns[0][0].clear();
      editor.populateModels();
      editor.rowFilterExpression = "X==0";
      editor.rowFilterActive = true;
      editor.refreshColumnRowFilter(false);
      require(!editor.columnView->isRowHidden(0), "empty numeric value filters as zero");
      acceptDialog("Column Type", [](QDialog *dialog) {
        dialog->findChild<QComboBox *>()->setCurrentText("string");
      });
      editor.changeColumnType(0);
      check(editor.columnView->isRowHidden(0) && editor.visibleColumnRows == 0,
            "changing column type immediately reapplies the row filter");
      editor.undoStack->undo();
      require(!editor.columnView->isRowHidden(0), "undo type change restores numeric filtering");
      acceptDialog("Column Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[0]->setText("Renamed");
      });
      editor.editColumnAttributesAt(0);
      check(!editor.rowFilterActive && editor.visibleColumnRows == 3,
            "renaming a filtered column immediately disables the invalid filter");
    }
    const long double exact = std::nextafter(1.0L, 2.0L);
    long double parsed = 0;
    check(parseLongDoubleStrict(longDoubleToText(exact), &parsed) && parsed == exact,
          "computed long double text retains enough digits to round trip");
    require(failures == 0, "additional editor bug regressions");
  }

  /** Release-audit blockers: pages without rows and formats a new type cannot print still save. */
  static void releaseAuditSaves(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    const QString emptyPage = root + "/empty-string-page.sdds";
    putFile(emptyPage, "SDDS1\n&column name=S, type=string &end\n&column name=V, type=double &end\n"
                       "&data mode=ascii &end\n2\nab 1\ncd 2\n0\n1\nef 3\n");
    for (bool ascii : {true, false}) {
      SDDSEditor editor;
      require(editor.loadFile(emptyPage), "load a page without rows");
      editor.asciiBtn->setChecked(ascii);
      editor.binaryBtn->setChecked(!ascii);
      const QString saved = root + (ascii ? "/empty-string-page-ascii.sdds" : "/empty-string-page-binary.sdds");
      const bool ok = editor.writeFile(saved);
      check(ok, ascii ? "ASCII save keeps a string column on a page without rows"
                      : "binary save keeps a string column on a page without rows");
      SDDSEditor reloaded;
      check(ok && reloaded.loadFile(saved) && reloaded.pages.size() == 3 &&
                reloaded.pages[1].columns.size() == 2 && reloaded.pages[1].columns[0].isEmpty() &&
                reloaded.pages[2].columns[0] == QVector<QString>({"ef"}),
            "a page without rows survives the round trip");
    }

    const QString formats = root + "/format-type.sdds";
    putFile(formats, "SDDS1\n&parameter name=P, type=float, format_string=%.3e &end\n"
                     "&column name=F, type=float, format_string=%.3e &end\n"
                     "&data mode=ascii &end\n1.5\n2\n1.25\n2.5\n");
    SDDSEditor editor;
    require(editor.loadFile(formats), "load float definitions with %.3e formats");
    acceptDialog("Column Type", [](QDialog *dialog) {
      dialog->findChild<QComboBox *>()->setCurrentText("string");
    });
    editor.changeColumnType(0);
    check(editor.dataset.layout.column_definition[0].type == SDDS_FLOAT && !editor.undoStack->canUndo(),
          "Change Type refuses a column type its format cannot print");
    acceptDialog("Parameter Type", [](QDialog *dialog) {
      dialog->findChild<QComboBox *>()->setCurrentText("string");
    });
    editor.changeParameterType(0);
    check(editor.dataset.layout.parameter_definition[0].type == SDDS_FLOAT && !editor.undoStack->canUndo(),
          "Change Type refuses a parameter type its format cannot print");
    auto chooseString = [](QDialog *dialog, bool clearFormat) {
      if (clearFormat)
        for (QLineEdit *field : dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly))
          if (field->text() == "%.3e")
            field->clear();
      for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
        if (button->text() == "string")
          button->setChecked(true);
    };
    acceptDialog("Column Attributes", [&](QDialog *dialog) { chooseString(dialog, false); });
    editor.editColumnAttributesAt(0);
    check(editor.dataset.layout.column_definition[0].type == SDDS_FLOAT && !editor.undoStack->canUndo(),
          "Attributes refuses a type the format cannot print");
    acceptDialog("Column Attributes", [&](QDialog *dialog) { chooseString(dialog, true); });
    editor.editColumnAttributesAt(0);
    check(editor.dataset.layout.column_definition[0].type == SDDS_STRING &&
              !editor.dataset.layout.column_definition[0].format_string && editor.undoStack->count() == 1,
          "Attributes changes the type and clears the format in one undoable edit");
    check(editor.writeFile(root + "/format-type-saved.sdds"), "the retyped document still saves");
    editor.undoStack->undo();
    check(editor.dataset.layout.column_definition[0].type == SDDS_FLOAT &&
              QString::fromLocal8Bit(editor.dataset.layout.column_definition[0].format_string) == "%.3e",
          "undo restores the type and the format");
    require(failures == 0, "release audit editor regressions");
  }

  /** Release audit F-034: saves keep unedited fixed values, and Undo can return to the saved state. */
  static void releaseAuditSaveState(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    const QString fixed = root + "/fixed-as-written.sdds";
    putFile(fixed, "SDDS1\n&parameter name=S, type=string, fixed_value=\"hello world\" &end\n"
                   "&parameter name=D, type=double, fixed_value=1.250 &end\n"
                   "&parameter name=L, type=long, fixed_value=+7 &end\n"
                   "&parameter name=Q, type=string, fixed_value=\"say \\\"hi\\\" now\" &end\n"
                   "&parameter name=P, type=double &end\n"
                   "&column name=x, type=double &end\n&data mode=ascii &end\n2.5\n2\n1\n2\n");
    for (bool ascii : {true, false}) {
      SDDSEditor editor;
      require(editor.loadFile(fixed), "load fixed values written by hand");
      editor.asciiBtn->setChecked(ascii);
      editor.binaryBtn->setChecked(!ascii);
      const QString saved = root + (ascii ? "/fixed-as-written-ascii.sdds" : "/fixed-as-written-binary.sdds");
      const bool ok = editor.writeFile(saved);
      const QByteArray contents = ok ? readFile(saved) : QByteArray();
      check(ok && contents.contains("fixed_value=\"hello world\"") && contents.contains("fixed_value=1.250") &&
                contents.contains("fixed_value=+7") && !contents.contains("hello\\040world"),
            ascii ? "an ASCII save without edits keeps fixed values as written"
                  : "a binary save without edits keeps fixed values as written");
      SDDSEditor reloaded;
      check(ok && reloaded.loadFile(saved) && reloaded.pages[0].parameters[0] == "hello world" &&
                reloaded.pages[0].parameters[3] == "say \"hi\" now",
            "fixed values with spaces and double quotes keep their meaning when saved without edits");
      check(QByteArray(editor.dataset.layout.parameter_definition[0].fixed_value) == "hello world" &&
                QByteArray(editor.dataset.layout.parameter_definition[1].fixed_value) == "1.250",
            "saving leaves the stored fixed text alone");
    }
    {
      SDDSEditor editor;
      require(editor.loadFile(fixed), "load fixed values to edit");
      check(applyCellEditWithUndo(editor.undoStack, editor.paramModel, editor.paramModel->index(0, 0), "hello there") &&
                applyCellEditWithUndo(editor.undoStack, editor.paramModel, editor.paramModel->index(1, 0), "2.5"),
            "edit fixed string and double values");
      const QString edited = root + "/fixed-edited.sdds";
      SDDSEditor loaded;
      check(editor.writeFile(edited) && loaded.loadFile(edited) &&
                loaded.pages[0].parameters[0] == "hello there" && loaded.pages[0].parameters[1] == "2.5" &&
                loaded.pages[0].parameters[2] == "7",
            "edited fixed values are still saved");
      editor.undoStack->undo();
      editor.undoStack->undo();
      const QString reverted = root + "/fixed-reverted.sdds";
      SDDSEditor reloaded;
      check(editor.writeFile(reverted) && reloaded.loadFile(reverted) &&
                reloaded.pages[0].parameters[0] == "hello world" && reloaded.pages[0].parameters[1] == "1.25",
            "undone fixed value edits are saved");
    }

    const QString plain = root + "/clean-state.sdds";
    putFile(plain, "SDDS1\n&column name=x, type=double &end\n&data mode=ascii &end\n3\n3\n1\n2\n");
    auto shownModified = [](SDDSEditor &editor) {
      return editor.windowTitle().endsWith(" *") && editor.modifiedLabel->property("modified").toBool();
    };
    {
      SDDSEditor editor;
      require(editor.loadFile(plain), "load the clean-state fixture");
      check(!editor.dirty && !shownModified(editor), "a loaded document is unmodified");
      const QModelIndex cell = editor.columnModel->index(0, 0);
      require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, cell, "9"), "edit a cell");
      check(editor.dirty && shownModified(editor), "an edit marks the document modified");
      editor.undoStack->undo();
      check(!editor.dirty && !shownModified(editor), "undoing back to the loaded state clears Modified");
      editor.undoStack->redo();
      check(editor.dirty, "redo marks the document modified again");
      require(editor.writeFile(root + "/clean-state-saved.sdds"), "save the edit");
      check(!editor.dirty && !shownModified(editor), "saving clears Modified");
      editor.undoStack->undo();
      check(editor.dirty && shownModified(editor), "undoing past the saved state marks the document modified");
      editor.undoStack->redo();
      check(!editor.dirty && !shownModified(editor), "redoing back to the saved state clears Modified");
      editor.sortColumn(0, Qt::AscendingOrder);
      check(editor.dirty && editor.undoStack->canUndo(), "a structural edit marks the document modified");
      editor.undoStack->undo();
      check(!editor.dirty, "undoing a structural edit back to the saved state clears Modified");
      editor.undoStack->undo();
      require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, cell, "5"), "edit after undoing past the save");
      editor.undoStack->undo();
      editor.undoStack->undo();
      check(editor.dirty, "the saved state cannot be reached once its redo history is replaced");
      require(editor.writeFile(root + "/clean-state-saved.sdds"), "save again");

      editor.binaryBtn->click();
      check(editor.dirty && !editor.asciiSave, "choosing another save format marks the document modified");
      require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, cell, "8"), "edit after the format change");
      editor.undoStack->undo();
      check(editor.dirty, "undo does not clear Modified while a save-format change is unsaved");
      require(editor.writeFile(root + "/clean-state-binary.sdds"), "save in the new format");
      check(!editor.dirty, "saving clears the save-format change");
    }
    {
      const QString pages = root + "/clean-state-pages.sdds";
      putFile(pages, "SDDS1\n&column name=x, type=double &end\n&data mode=ascii &end\n1\n1\n1\n2\n");
      SDDSEditor editor;
      require(editor.loadFile(pages), "load the two-page fixture");
      require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9"),
              "edit the first page");
      editor.pageCombo->setCurrentIndex(1);
      check(editor.currentPage == 1 && editor.dirty && !editor.undoStack->canUndo(),
            "switching pages keeps the edit but not its undo history");
      require(applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "7"),
              "edit the second page");
      editor.undoStack->undo();
      check(editor.dirty && editor.pages[0].columns[0][0] == "9",
            "an edit that can no longer be undone keeps the document modified");
    }
    require(failures == 0, "release audit save-state regressions");
  }

  /** Reproduce data-loss cases across formulas, clipboard, export and pending undo. */
  static void dataPreservation(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    check(applyTemplateVariables("${x}|${a}|${row}|${unknown}", "${a}", "${row}", 0, 2, 3, 4, 5) ==
              "${a}|${row}|2|${unknown}", "formula substitutes tokens only in the original template");
    const QString nulText = QStringLiteral("before") + QChar(0) + "after";
    check(!validateTextForType(nulText, SDDS_STRING, false), "strings reject embedded NUL instead of silently truncating");
    long double number = 0;
    check(!parseLongDoubleStrict(QStringLiteral("1") + QChar(0) + "garbage", &number),
          "strict numeric parsing rejects text after an embedded NUL");
    check(validateTextForType(QString(QChar(0)), SDDS_CHARACTER, false), "character byte zero remains valid");
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      QCoreApplication::processEvents();
      editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
      QApplication::clipboard()->setText("5\n\n");
      editor.paste();
      check(editor.pages[0].columns[0] == QVector<QString>({"5", "", "2"}),
            "text paste keeps the final empty row before the terminating newline");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.array_definition[0].type = SDDS_STRING;
      editor.dataset.layout.array_definition[0].dimensions = 1;
      require(SDDS_SaveLayout(&editor.dataset), "save text array test layout");
      const QVector<QString> text = {"a\tb", "c\nd"};
      editor.pages[0].arrays[0].dims = {2};
      editor.pages[0].arrays[0].values = text;
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      editor.arrayView->setFocus();
      QCoreApplication::processEvents();
      editor.arrayView->selectAll();
      editor.copy();
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      editor.pages[0].arrays[0].values = {"old1", "old2"};
      viewer->table()->setCurrentIndex(viewer->sliceModel()->index(0, 0));
      check(viewer->pasteText(QApplication::clipboard()->text()) && editor.pages[0].arrays[0].values == text,
            "main table to array viewer paste preserves embedded tabs and newlines");
      editor.pages[0].arrays[0].values = text;
      viewer->copySelection(true);
      editor.pages[0].arrays[0].values = {"old1", "old2"};
      editor.activateWindow();
      editor.arrayView->setFocus();
      QCoreApplication::processEvents();
      editor.arrayView->setCurrentIndex(editor.arrayModel->index(0, 0));
      editor.paste();
      check(editor.pages[0].arrays[0].values == text,
            "array viewer to main table paste preserves embedded tabs and newlines");
    }
    {
      SDDSEditor editor;
      setup(editor);
      const QString path = root + "/preserved.csv";
      putFile(path, "original CSV bytes");
      editor.dirty = true;
      editor.pages[0].columns[0][0] = "invalid integer";
      check(!editor.writeCSV(path) && readFile(path) == "original CSV bytes",
            "invalid CSV export fails and preserves the destination");
      check(editor.dirty, "failed CSV export preserves unsaved state");
      editor.pages[0].columns[0][0] = "3";
      require(SDDS_DefineArray(&editor.dataset, "B", nullptr, nullptr, nullptr, nullptr,
                               SDDS_DOUBLE, 0, 1, nullptr) >= 0, "define shorter CSV array");
      require(SDDS_SaveLayout(&editor.dataset), "save shorter array layout");
      ArrayStore shorter;
      shorter.dims = {1};
      shorter.values = {QString()};
      editor.pages[0].arrays.append(shorter);
      editor.populateModels();
      require(editor.writeCSV(path), "export arrays of unequal length");
      check(readFile(path).contains("Arrays\nA,B\n10,0\n20,\n30,\n40,\n"),
            "CSV leaves missing array elements blank while empty numeric elements export as zero");
      check(editor.dirty, "successful CSV export does not mark the SDDS document saved");
#ifndef _WIN32
      const QByteArray exported = readFile(path);
      const QString link = root + "/export-link.csv";
      require(QFile::link(path, link), "create CSV destination link");
      editor.pages[0].columns[0][0] = "8";
      require(editor.writeCSV(link), "export through a CSV symlink");
      check(QFileInfo(link).isSymLink() && readFile(path) != exported && readFile(link) == readFile(path),
            "CSV replacement preserves the destination symlink and updates its target");
#endif
    }
    {
      SDDSEditor editor;
      setup(editor);
      applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9");
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->table()->edit(viewer->sliceModel()->index(0, 0));
      QCoreApplication::processEvents();
      QLineEdit *cell = viewer->table()->viewport()->findChild<QLineEdit *>();
      require(cell && !cell->isHidden(), "open viewer edit before main Undo");
      cell->setText("123");
      QAction *undo = nullptr;
      for (QAction *action : editor.findChildren<QAction *>())
        if (action->text() == "Undo" && action->parent() != viewer)
          undo = action;
      require(undo && undo->isEnabled(), "main Undo action is available");
      undo->trigger();
      check(editor.pages[0].columns[0][0] == "9" && editor.pages[0].arrays[0].values[0] == "10",
            "main Undo commits and undoes the newest pending viewer edit");
      QAction *redo = nullptr;
      for (QAction *action : editor.findChildren<QAction *>())
        if (action->text() == "Redo" && action->parent() != viewer)
          redo = action;
      require(redo && redo->isEnabled(), "main Redo action is available");
      redo->trigger();
      check(editor.pages[0].columns[0][0] == "9" && editor.pages[0].arrays[0].values[0] == "123",
            "main Redo restores the committed viewer edit");
    }
    require(failures == 0, "data preservation regressions");
  }

  /** Regressions for pending edits, filtered operations and lossless byte/number storage. */
  static void editingSafety(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    auto acceptOptional = [](const QString &title, std::function<void(QDialog *)> configure) {
      QTimer::singleShot(0, [title, configure]() {
        for (QWidget *widget : QApplication::topLevelWidgets())
          if (QDialog *dialog = qobject_cast<QDialog *>(widget))
            if (!qobject_cast<QMessageBox *>(dialog) && dialog->isVisible() && dialog->windowTitle() == title) {
              configure(dialog);
              dialog->accept();
              return;
            }
      });
    };
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      QCoreApplication::processEvents();
      editor.columnView->edit(editor.columnModel->index(0, 0));
      QCoreApplication::processEvents();
      QLineEdit *cell = editor.columnView->viewport()->findChild<QLineEdit *>();
      require(cell, "open pending cell editor");
      require(!cell->isHidden(), "pending cell editor is shown");
      cell->setText("123");
      require(!editor.dirty && editor.pages[0].columns[0][0] == "3", "cell edit is still pending");
      bool prompted = false;
      QTimer answer;
      QObject::connect(&answer, &QTimer::timeout, [&]() {
        for (QWidget *widget : QApplication::topLevelWidgets())
          if (QMessageBox *box = qobject_cast<QMessageBox *>(widget))
            if (box->isVisible()) {
              prompted = true;
              box->done(QMessageBox::Cancel);
            }
      });
      // An overdue global accepter would otherwise answer the prompt first and choose "accept".
      messageBoxAccepter->stop();
      answer.start(0);
      const bool canClose = editor.maybeSave();
      answer.stop();
      messageBoxAccepter->start();
      QCoreApplication::processEvents();
      check(prompted && !canClose && editor.pages[0].columns[0][0] == "123",
            "closing checks and commits the pending cell before asking to save");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->table()->edit(viewer->sliceModel()->index(0, 0));
      QCoreApplication::processEvents();
      QLineEdit *cell = viewer->table()->viewport()->findChild<QLineEdit *>();
      require(cell && !cell->isHidden(), "open pending array viewer editor");
      cell->setText("456");
      const QString path = root + "/pending-array-edit.sdds";
      require(editor.writeFile(path), "save with a pending array viewer edit");
      SDDSEditor loaded;
      require(loaded.loadFile(path), "reload pending viewer edit");
      check(loaded.pages[0].arrays[0].values[0] == "456", "Save commits array viewer editors");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.pages[0].columns[0] = {"1", "1", "1"};
      editor.populateModels();
      editor.rowFilterActive = true;
      editor.rowFilterExpression = "row == 1";
      editor.refreshColumnRowFilter(false);
      editor.searchColumn(0);
      QDialog *dialog = editor.searchColumnDialog;
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      fields[0]->setText("1");
      fields[1]->setText("2");
      for (QPushButton *button : dialog->findChildren<QPushButton *>())
        if (button->text() == "Replace All")
          button->click();
      check(editor.pages[0].columns[0] == QVector<QString>({"1", "2", "1"}),
            "Replace All preserves hidden rows");
      editor.undoStack->undo();
      check(editor.pages[0].columns[0] == QVector<QString>({"1", "1", "1"}),
            "filtered Replace All is undone as one operation");
      editor.undoStack->redo();
      check(editor.pages[0].columns[0] == QVector<QString>({"1", "2", "1"}),
            "filtered Replace All redo preserves hidden rows");
      fields[0]->setText("2");
      fields[1]->setText("3");
      for (QPushButton *button : dialog->findChildren<QPushButton *>())
        if (button->text() == "Search")
          button->click();
      editor.pages[0].columns[0] = {"1", "2", "2"};
      editor.rowFilterExpression = "row == 2";
      editor.refreshColumnRowFilter(false);
      for (QPushButton *button : dialog->findChildren<QPushButton *>())
        if (button->text() == "Replace")
          button->click();
      check(editor.pages[0].columns[0] == QVector<QString>({"1", "2", "3"}),
            "changing filters invalidates search matches before Replace");
      editor.rowFilterExpression = "row == 1";
      editor.refreshColumnRowFilter(false);
      dialog->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      editor.pages[0].columns[0] = {"1", "2", "1"};
      editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
      acceptOptional("Fill Series", [](QDialog *dlg) {
        const auto edits = dlg->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        edits[0]->setText("9");
        edits[1]->setText("1");
      });
      editor.fillSeries(editor.columnView);
      check(editor.pages[0].columns[0][0] == "1", "Fill Series ignores a hidden current cell");
      editor.pages[0].columns[0][0] = "1";
      acceptOptional("Apply Numerical Expression", [](QDialog *dlg) {
        dlg->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[0]->setText("x + 10");
      });
      editor.applyNumericalExpression(editor.columnView);
      check(editor.pages[0].columns[0][0] == "1", "numerical expressions ignore a hidden current cell");
      editor.pages[0].columns[0][0] = "1";
      acceptOptional("Apply Text Formula", [](QDialog *dlg) {
        dlg->findChild<QLineEdit *>()->setText("8");
      });
      editor.applyTextFormula(editor.columnView);
      check(editor.pages[0].columns[0][0] == "1", "text formulas ignore a hidden current cell");
    }
    check(!validateTextForType(QString(QChar(0x03A9)), SDDS_CHARACTER, false),
          "character fields reject characters that cannot fit in one SDDS byte");
    check(validateTextForType(QString(QChar(0x00E9)), SDDS_CHARACTER, false),
          "character fields accept all Latin-1 bytes");
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_CHARACTER;
      require(SDDS_SaveLayout(&editor.dataset), "save character layout");
      editor.pages[0].columns[0] = {QString(QChar(0x03A9)), "a", "b"};
      const QString path = root + "/preserved-character.sdds";
      putFile(path, "original character bytes");
      check(!editor.writeFile(path) && readFile(path) == "original character bytes",
            "unrepresentable characters cannot silently overwrite saved data");
      require(SDDS_DefineParameter(&editor.dataset, "Text", nullptr, nullptr, nullptr, nullptr,
                                   SDDS_STRING, nullptr) >= 0, "define Unicode text parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save text layout");
      editor.pages[0].columns[0].clear();
      for (int byte = 0; byte < 256; ++byte)
        editor.pages[0].columns[0].append(byte ? QString(QChar(byte)) : QString());
      bool loadedBytesSave = true;
      for (int byte = 1; byte < 256; ++byte)
        loadedBytesSave = loadedBytesSave &&
                          localEncodingPreserves(QString::fromLocal8Bit(QByteArray(1, char(byte))));
      check(loadedBytesSave, "text decoded from any file byte can be saved again");
      QString text = QString::fromUtf8("café Ω");
      if (!localEncodingPreserves(text)) {
        // A legacy code page such as Windows-1252 has no Ω; refuse rather than write '?'.
        editor.pages[0].parameters = {text};
        editor.populateModels();
        const QString textPath = root + "/preserved-text.sdds";
        putFile(textPath, "original text bytes");
        check(!validateTextForType(text, SDDS_STRING, false) &&
                  !editor.writeFile(textPath) && readFile(textPath) == "original text bytes",
              "text outside the system encoding cannot silently overwrite saved data");
        text = QString::fromUtf8("café");
        if (!localEncodingPreserves(text))
          text = "cafe";
      }
      editor.pages[0].parameters = {text};
      editor.populateModels();
      for (bool ascii : {false, true}) {
        editor.asciiBtn->setChecked(ascii);
        editor.binaryBtn->setChecked(!ascii);
        for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
          const QString output = root + QString("/character-bytes-%1").arg(ascii) + suffix;
          require(editor.writeFile(output), "save character bytes and Unicode strings");
          SDDSEditor loaded;
          require(loaded.loadFile(output), "reload character bytes and Unicode strings");
          check(loaded.pages[0].columns[0] == editor.pages[0].columns[0] &&
                loaded.pages[0].parameters == editor.pages[0].parameters,
                "all 256 character bytes and Unicode strings round-trip");
        }
      }
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.array_definition[0].dimensions = 33;
      require(SDDS_SaveLayout(&editor.dataset), "save high-rank array layout");
      editor.pages[0].arrays[0].dims = QVector<int>(33, 1);
      editor.pages[0].arrays[0].values = {"10"};
      editor.populateModels();
      const QString path = root + "/preserved-export.h5";
      putFile(path, "original export bytes");
      check(!editor.writeHDF(path) && readFile(path) == "original export bytes",
            "failed HDF export preserves the destination");
    }
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, ".", nullptr, nullptr, nullptr, nullptr,
                                SDDS_LONG, 0) >= 0, "define dot-named column");
      require(SDDS_DefineColumn(&editor.dataset, ".%2E", nullptr, nullptr, nullptr, nullptr,
                                SDDS_LONG, 0) >= 0, "define distinct encoded column");
      require(SDDS_SaveLayout(&editor.dataset), "save dot-named layout");
      editor.pages[0].columns.append({"4", "5", "6"});
      editor.pages[0].columns.append({"7", "8", "9"});
      editor.populateModels();
      const QString path = root + "/dot-names.h5";
      const bool saved = editor.writeHDF(path);
      check(saved, "HDF export supports the valid SDDS name dot");
      if (saved) {
        hid_t file = H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
        require(file >= 0, "read dot-name HDF export");
        hid_t data = H5Dopen1(file, "page1/columns/%2E");
        require(data >= 0, "dot name has an encoded HDF dataset");
        int32_t values[3] = {};
        require(H5Dread(data, H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT, values) >= 0 &&
                values[0] == 4 && values[2] == 6, "dot dataset contains its column values");
        H5Dclose(data);
        H5Fclose(file);
      }
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_DOUBLE;
      editor.dataset.layout.array_definition[0].type = SDDS_FLOAT;
      require(SDDS_SaveLayout(&editor.dataset), "save signed-zero types");
      editor.pages[0].columns[0] = {"-0", "0", "-0"};
      editor.pages[0].arrays[0].values = {"-0", "0", "-0", "0"};
      editor.populateModels();
      check(canonicalizeForDisplay("-0", SDDS_DOUBLE) == "-0" &&
            canonicalizeForDisplay("-0", SDDS_FLOAT) == "-0", "cell formatting preserves signed zero");
      for (bool ascii : {false, true}) {
        editor.asciiBtn->setChecked(ascii);
        editor.binaryBtn->setChecked(!ascii);
        const QString path = root + QString("/signed-zero-%1.sdds").arg(ascii);
        require(editor.writeFile(path), "save signed-zero fixture");
        SDDSEditor loaded;
        require(loaded.loadFile(path), "reload signed-zero fixture");
        check(loaded.pages[0].columns[0] == editor.pages[0].columns[0] &&
              loaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values,
              "file loading preserves negative zero in columns and arrays");
      }
    }
    require(failures == 0, "editing safety regressions");
  }

  /** Initialize a small dataset used by the integration tests. */
  static void setup(SDDSEditor &editor) {
    require(editor.ensureDataset(), "initialize editor");
    require(SDDS_DefineColumn(&editor.dataset, "X", nullptr, nullptr, nullptr,
                              nullptr, SDDS_LONG64, 0) >= 0, "define column");
    require(SDDS_DefineArray(&editor.dataset, "A", nullptr, nullptr, nullptr,
                             nullptr, SDDS_DOUBLE, 0, 2, nullptr) >= 0, "define array");
    require(SDDS_SaveLayout(&editor.dataset), "save test layout");
    editor.pages[0].columns = {{"3", "1", "2"}};
    ArrayStore array;
    array.dims = {2, 2};
    array.values = {"10", "20", "30", "40"};
    editor.pages[0].arrays = {array};
    editor.populateModels();
  }

  /** Verify actual widget geometry, since splitter sizes can hide unused gaps. */
  static void panelsFillSplitter(const SDDSEditor &viewer) {
    const int panels = viewer.paramBox->height() + viewer.colBox->height() + viewer.arrayBox->height();
    const int handles = viewer.dataSplitter->handle(1)->height() + viewer.dataSplitter->handle(2)->height();
    require(panels + handles == viewer.dataSplitter->contentsRect().height(),
            "panels fill all available splitter height without gaps");
  }

  /** Drag a real splitter handle through the same Qt mouse events as the UI. */
  static void dragPanelHandle(SDDSEditor &viewer, int index, int distance) {
    QSplitterHandle *handle = viewer.dataSplitter->handle(index);
    const QPoint start = handle->rect().center();
    const QPoint globalStart = handle->mapToGlobal(start);
    const QPoint globalEnd = globalStart + QPoint(0, distance);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), QPointF(globalStart),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(handle, &press);
    QMouseEvent move(QEvent::MouseMove, QPointF(start + QPoint(0, distance)), QPointF(globalEnd),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(handle, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(handle->mapFromGlobal(globalEnd)), QPointF(globalEnd),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(handle, &release);
    QCoreApplication::processEvents();
  }

  /** Automatic compact sizing must allow later manual expansion in both directions. */
  static void manualPanelSizing(SDDSEditor &viewer) {
    const int parameters = viewer.paramBox->height();
    dragPanelHandle(viewer, 1, 80);
    require(viewer.paramBox->height() == parameters + 80, "drag expands parameters beyond their content height");
    panelsFillSplitter(viewer);
    viewer.resize(viewer.width(), viewer.height() + 60);
    QCoreApplication::processEvents();
    require(viewer.paramBox->height() == parameters + 80, "window resize preserves expanded parameter size");
    panelsFillSplitter(viewer);
    dragPanelHandle(viewer, 1, -80);
    require(viewer.paramBox->height() == parameters, "drag restores compact parameter height");

    const int arrays = viewer.arrayBox->height();
    dragPanelHandle(viewer, 2, -80);
    require(viewer.arrayBox->height() == arrays + 80, "drag expands arrays even without array definitions");
    panelsFillSplitter(viewer);
    const int expandedParameters = viewer.paramBox->height();
    const int expandedArrays = viewer.arrayBox->height();
    viewer.resize(viewer.width(), viewer.height() + 60);
    QCoreApplication::processEvents();
    require(viewer.paramBox->height() == expandedParameters, "window resize preserves manual parameter size");
    if (viewer.arrayModel->rowCount() == 0)
      require(viewer.arrayBox->height() == expandedArrays, "window resize preserves manual empty array size");
    panelsFillSplitter(viewer);
    const int beforeShrink = viewer.arrayBox->height();
    dragPanelHandle(viewer, 2, 80);
    require(viewer.arrayBox->height() == beforeShrink - 80, "array panel can shrink after expansion");
    panelsFillSplitter(viewer);
  }

  /** Optionally check a supplied dataset without saving or modifying it. */
  static void filePanelSizing(const QString &path, const QString &root) {
    const QByteArray original = readFile(path);
    for (bool loadBeforeShow : {false, true}) {
      SDDSEditor viewer;
      if (!loadBeforeShow) {
        viewer.show();
        QCoreApplication::processEvents();
      }
      require(viewer.loadFile(path), "load supplied layout test file");
      viewer.show();
      QCoreApplication::processEvents();
      for (int growth : {0, 120}) {
        viewer.resize(viewer.width(), viewer.height() + growth);
        QCoreApplication::processEvents();
        fprintf(stdout, "supplied file %s (load before show=%d): splitter=%d, parameters=%d, columns=%d, arrays=%d\n",
                qPrintable(path), loadBeforeShow, viewer.dataSplitter->height(), viewer.paramBox->height(),
                viewer.colBox->height(), viewer.arrayBox->height());
        panelsFillSplitter(viewer);
        if (viewer.paramModel->rowCount() == 1 &&
            (viewer.columnModel->rowCount() > 0 || viewer.arrayModel->rowCount() > 0)) {
          const int rowHeight = viewer.paramView->rowHeight(0);
          require(viewer.paramView->viewport()->height() >= rowHeight &&
                  viewer.paramView->viewport()->height() <= rowHeight + 2,
                  "supplied file parameter row fits without unused rows");
        }
      }
      viewer.grab().save(root + QString("/supplied-file-%1.png").arg(loadBeforeShow));
      manualPanelSizing(viewer);
    }
    require(readFile(path) == original, "supplied file remains unchanged");
    fprintf(stdout, "PASS supplied file panel sizing\n");
  }

  /** Opening files gives unused parameter space to populated data panels. */
  static void panelSizing(const QString &root) {
    SDDSEditor viewer;
    viewer.show();
    QCoreApplication::processEvents();
    for (int scenario : {3, 1, 2, 0, 7, 5, 6, 4}) {
      const int mask = scenario & 3;
      SDDSEditor source;
      setup(source);
      require(SDDS_DefineParameter(&source.dataset, "Parameter", nullptr, nullptr,
                                   nullptr, nullptr, SDDS_STRING, nullptr) >= 0,
              "define panel sizing parameter");
      require(SDDS_SaveLayout(&source.dataset), "save panel sizing layout");
      source.pages[0].parameters = {"value"};
      if (!(mask & 1))
        source.pages[0].columns[0].clear();
      if (!(mask & 2)) {
        source.pages[0].arrays[0].dims = {0, 2};
        source.pages[0].arrays[0].values.clear();
      }
      if (!(scenario & 4)) {
        if (!(mask & 1)) {
          removeColumnFromLayout(&source.dataset.layout, 0);
          source.pages[0].columns.clear();
        }
        if (!(mask & 2)) {
          removeArrayFromLayout(&source.dataset.layout, 0);
          source.pages[0].arrays.clear();
        }
        require(SDDS_SaveLayout(&source.dataset), "save absent panel layout");
      }
      source.populateModels();
      const QString path = root + QString("/panels%1.sdds").arg(scenario);
      require(source.writeFile(path), "save panel sizing fixture");
      require(viewer.loadFile(path), "load panel sizing fixture");
      QCoreApplication::processEvents();
      viewer.grab().save(root + QString("/panels%1.png").arg(scenario));
      fprintf(stdout, "panels %d: splitter=%d, parameters=%d at %d, columns=%d at %d, arrays=%d at %d\n",
              scenario, viewer.dataSplitter->height(), viewer.paramBox->height(), viewer.paramBox->y(),
              viewer.colBox->height(), viewer.colBox->y(), viewer.arrayBox->height(), viewer.arrayBox->y());
      const int rowHeight = viewer.paramView->rowHeight(0);
      if (mask) {
        panelsFillSplitter(viewer);
        require(viewer.paramView->viewport()->height() >= rowHeight,
                "parameter row remains fully visible");
        require(viewer.paramView->viewport()->height() <= rowHeight + 2,
                "parameter panel has no unused rows");
        const int beforeParameters = viewer.paramBox->height();
        const int beforeColumns = viewer.colBox->height();
        const int beforeArrays = viewer.arrayBox->height();
        viewer.resize(viewer.width(), viewer.height() + 120);
        QCoreApplication::processEvents();
        panelsFillSplitter(viewer);
        require(viewer.paramBox->height() == beforeParameters,
                "window growth does not add blank parameter space");
        if (mask & 1)
          require(viewer.colBox->height() > beforeColumns, "populated columns receive extra space");
        else
          require(viewer.colBox->height() == beforeColumns, "empty columns do not receive extra space");
        if (mask & 2)
          require(viewer.arrayBox->height() > beforeArrays, "populated arrays receive extra space");
        else
          require(viewer.arrayBox->height() == beforeArrays, "empty arrays do not receive extra space");
        if (mask & 1)
          manualPanelSizing(viewer);
      } else {
        require(viewer.paramView->viewport()->height() > 3 * rowHeight,
                "parameter panel can expand when other panels have no data");
      }
    }
    fprintf(stdout, "PASS automatic panel sizing and manual splitter dragging\n");
  }

  /** Exercise slice mapping, editing, clipboard, pages and structural undo. */
  static void arrayViewer(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.array_definition[0].dimensions = 3;
    require(SDDS_SaveLayout(&editor.dataset), "save 3D array layout");
    editor.pages[0].arrays[0].dims = {2, 3, 4};
    editor.pages[0].arrays[0].values.clear();
    for (int i = 0; i < 24; ++i)
      editor.pages[0].arrays[0].values.append(QString::number(i));
    editor.populateModels();
    editor.openArrayViewer(0);
    require(!editor.arrayViewers.isEmpty(), "open array viewer");
    ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
    ArraySliceModel *grid = viewer->sliceModel();
    require(!viewer->isModal(), "array viewer remains nonmodal");
    require(grid->rowCount() == 3 && grid->columnCount() == 4, "3D array defaults to last two axes");
    require(grid->index(2, 3).data().toString() == "11", "last SDDS dimension varies fastest");
    require(grid->headerData(0, Qt::Vertical).toString() == "0", "array headers use zero-based indices");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(1);
    require(grid->index(2, 3).data().toString() == "23", "slice navigator maps to next plane");
    require(grid->coordinates(grid->index(2, 3)) == QVector<int>({1, 2, 3}), "complete coordinate readout");
    require(grid->setData(grid->index(2, 3), "123.5"), "edit a slice cell");
    require(editor.pages[0].arrays[0].values[23] == "123.5" && editor.dirty, "slice edits update original data and dirty state");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(0);
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values[23] == "23", "undo targets original element after slice change");
    editor.undoStack->redo();
    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(2);
    require(grid->rowCount() == 4 && grid->columnCount() == 3, "selecting the column axis swaps grid axes");
    require(grid->index(3, 2).data().toString() == "11", "transposed grid preserves element mapping");
    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(0);
    require(grid->rowCount() == 2 && grid->columnCount() == 3, "arbitrary row axis selection");
    viewer->findChild<QSpinBox *>("arraySliceIndex2")->setValue(3);
    require(grid->index(1, 2).data().toString() == "123.5", "slice coordinates survive arbitrary axis selection");
    applyCellEditWithUndo(editor.undoStack, editor.arrayModel, editor.arrayModel->index(23, 0), "99");
    require(grid->index(1, 2).data().toString() == "99", "main editor edits immediately appear in viewer");

    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(1);
    viewer->findChild<QComboBox *>("arrayColumnDimension")->setCurrentIndex(2);
    viewer->table()->setCurrentIndex(grid->index(0, 1));
    viewer->table()->edit(grid->index(0, 1));
    QCoreApplication::processEvents();
    QLineEdit *cellEditor = viewer->table()->findChild<QLineEdit *>();
    require(cellEditor != nullptr, "slice grid opens an actual cell editor");
    cellEditor->setFocus();
    cellEditor->setText("77.25");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(1);
    require(editor.pages[0].arrays[0].values[1] == "77.25" && editor.pages[0].arrays[0].values[13] == "13",
            "slice navigation commits active edit to the original plane");
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values[1] == "1", "undo restores the active editor's original element");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(0);
    viewer->table()->setCurrentIndex(grid->index(0, 0));
    const QVector<QString> before = editor.pages[0].arrays[0].values;
    require(viewer->pasteText("101\t102\n103\t104"), "paste rectangular slice selection");
    require(editor.pages[0].arrays[0].values[0] == "101" && editor.pages[0].arrays[0].values[5] == "104", "paste respects slice row stride");
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values == before, "paste is one undo operation");
    require(!viewer->pasteText("100\tinvalid"), "reject invalid numeric paste");
    require(editor.pages[0].arrays[0].values == before, "invalid paste is atomic");
    viewer->table()->setCurrentIndex(grid->index(2, 3));
    require(!viewer->pasteText("1\t2"), "reject paste outside slice");
    viewer->copySelection(true);
    require(QApplication::clipboard()->text() == "0\t1\t2\t3\n4\t5\t6\t7\n8\t9\t10\t11", "copy current slice in displayed order");
    viewer->refresh();
    viewer->table()->setCurrentIndex(grid->index(2, 3));
    QCoreApplication::processEvents();
    viewer->grab().save(root + "/array-viewer-3d.png");
    const QString file = root + "/viewer-3d.sdds";
    require(editor.writeFile(file), "save viewer-edited array");
    SDDSEditor reloaded;
    require(reloaded.loadFile(file), "reload viewer-edited array");
    require(reloaded.pages[0].arrays[0].values[23] == "99", "viewer edits survive SDDS save and reload");

    acceptDialog("Resize Array", [](QDialog *dialog) {
      for (QSpinBox *box : dialog->findChildren<QSpinBox *>())
        box->setValue(1);
    });
    editor.resizeArray(0);
    require(grid->rowCount() == 1 && grid->columnCount() == 1, "viewer refreshes after array resize");
    editor.undoStack->undo();
    require(grid->rowCount() == 3 && grid->columnCount() == 4, "structural undo restores grid shape");
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values[23] == "123.5", "cell undo still works after structural restoration");

    // Switching pages uses the same undo-history policy as the main editor.
    PageStore next = editor.pages[0];
    next.arrays[0].dims = {1, 2, 2};
    next.arrays[0].values = {"40", "41", "42", "43"};
    editor.pages.append(next);
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(1);
    editor.pageChanged(1);
    require(grid->rowCount() == 2 && grid->columnCount() == 2, "viewer follows page shape changes");
    require(viewer->findChild<QSpinBox *>("arraySliceIndex0")->value() == 0, "smaller page clamps slice index");
    require(grid->index(1, 1).data().toString() == "43", "viewer reads selected page");
    require(!editor.undoStack->canUndo(), "page switch clears stale coordinate undo history");
    editor.pages[1].arrays[0].dims = {0, 2, 2};
    editor.pages[1].arrays[0].values.clear();
    editor.populateModels();
    require(grid->rowCount() == 0 && grid->columnCount() == 0, "empty slice exposes no editable cells");
    editor.pageChanged(0);
    viewer->table()->setCurrentIndex(grid->index(0, 0));
    viewer->table()->edit(grid->index(0, 0));
    QCoreApplication::processEvents();
    cellEditor = nullptr;
    for (QLineEdit *line : viewer->table()->findChildren<QLineEdit *>())
      if (!line->isHidden())
        cellEditor = line;
    require(cellEditor != nullptr, "open cell editor before closing viewer");
    cellEditor->setFocus();
    cellEditor->setText("500");
    QPointer<QDialog> closed = viewer;
    viewer->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    require(closed.isNull(), "closing viewer releases its window");
    require(editor.pages[0].arrays[0].values[0] == "500", "closing viewer commits the active cell");
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values[0] == "0", "undo remains valid after viewer closes");

    // One-dimensional text arrays preserve embedded delimiters via clipboard.
    editor.dataset.layout.array_definition[0].dimensions = 1;
    editor.dataset.layout.array_definition[0].type = SDDS_STRING;
    require(SDDS_SaveLayout(&editor.dataset), "save 1D string layout");
    editor.pages[0].arrays[0].dims = {2};
    editor.pages[0].arrays[0].values = {"a\tb", "c\nd"};
    editor.populateModels();
    editor.openArrayViewer(0);
    viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
    grid = viewer->sliceModel();
    require(grid->rowCount() == 2 && grid->columnCount() == 1, "1D arrays use a single column");
    viewer->copySelection(true);
    const QString clipboard = QApplication::clipboard()->text();
    viewer->table()->setCurrentIndex(grid->index(0, 0));
    require(grid->setData(grid->index(0, 0), "changed"), "edit string slice");
    require(viewer->pasteText(clipboard), "paste lossless copied string array");
    require(editor.pages[0].arrays[0].values == QVector<QString>({"a\tb", "c\nd"}), "clipboard preserves tabs and newlines inside cells");

    // Arbitrary dimension counts use one control per undisplayed dimension.
    editor.dataset.layout.array_definition[0].dimensions = 4;
    require(SDDS_SaveLayout(&editor.dataset), "save 4D layout");
    editor.pages[0].arrays[0].dims = {2, 2, 2, 3};
    editor.pages[0].arrays[0].values.clear();
    for (int i = 0; i < 24; ++i)
      editor.pages[0].arrays[0].values.append(QString::number(i));
    editor.populateModels();
    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(2);
    viewer->findChild<QComboBox *>("arrayColumnDimension")->setCurrentIndex(3);
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(1);
    viewer->findChild<QSpinBox *>("arraySliceIndex1")->setValue(1);
    require(grid->index(1, 2).data().toString() == "23", "4D slicing maps both fixed dimensions correctly");
    editor.deleteArrayIndexes({0});
    require(grid->rowCount() == 0, "deleting an array disables its viewer");
    editor.undoStack->undo();
    require(grid->rowCount() > 0, "undoing deletion reconnects the named array");
    QPointer<QDialog> replaced = viewer;
    require(editor.loadFile(file), "replace document while viewer is open");
    require(replaced.isNull(), "loading another file closes stale viewers");
    fprintf(stdout, "PASS multidimensional array viewer mapping, edits, clipboard, pages, and lifecycle\n");
  }

  /** Verify heatmap scaling, special values, live edits, and display-only state. */
  static void arrayHeatmap(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.array_definition[0].dimensions = 3;
    require(SDDS_SaveLayout(&editor.dataset), "save heatmap array layout");
    auto &values = editor.pages[0].arrays[0].values;
    editor.pages[0].arrays[0].dims = {2, 3, 4};
    values.clear();
    for (int i = 0; i < 24; ++i)
      values.append(QString::number(i));
    editor.populateModels();
    editor.openArrayViewer(0);
    ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
    ArraySliceModel *grid = viewer->sliceModel();
    QCheckBox *heatmap = viewer->findChild<QCheckBox *>("arrayHeatmap");
    QComboBox *scale = viewer->findChild<QComboBox *>("arrayHeatmapScale");
    QLineEdit *minimum = viewer->findChild<QLineEdit *>("arrayHeatmapMinimum");
    QLineEdit *maximum = viewer->findChild<QLineEdit *>("arrayHeatmapMaximum");
    QPushButton *apply = viewer->findChild<QPushButton *>("arrayHeatmapApply");
    QLabel *status = viewer->findChild<QLabel *>("arrayHeatmapStatus");
    auto color = [grid](int r, int c) { return qvariant_cast<QBrush>(grid->index(r, c).data(Qt::BackgroundRole)).color(); };
    require(!heatmap->isChecked() && !grid->index(0, 0).data(Qt::BackgroundRole).isValid(), "normal table is the default");
    editor.dirty = false;
    const auto original = values;
    const int history = editor.undoStack->count();
    heatmap->setChecked(true);
    require(minimum->text().toInt() == 0 && maximum->text().toInt() == 11, "automatic range scans the current slice only");
    const QColor low = color(0, 0), high = color(2, 3);
    require(low != high && color(1, 1) != low && color(1, 1) != high, "heatmap has low, middle and high colors");
    require(qvariant_cast<QBrush>(grid->index(0, 0).data(Qt::ForegroundRole)).color() == QColor(Qt::white) &&
            qvariant_cast<QBrush>(grid->index(2, 3).data(Qt::ForegroundRole)).color() == QColor(Qt::black), "heatmap text contrasts with dark and light cells");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(1);
    require(minimum->text().toInt() == 12 && maximum->text().toInt() == 23, "automatic range follows slice navigation");
    require(color(0, 0) == low && color(2, 3) == high, "automatic slices use the full color scale");
    scale->setCurrentIndex(1);
    require(minimum->text().toInt() == 12 && maximum->text().toInt() == 23, "fixed range starts with current slice limits");
    viewer->findChild<QSpinBox *>("arraySliceIndex0")->setValue(0);
    require(minimum->text().toInt() == 12 && maximum->text().toInt() == 23 && color(2, 3) == low, "fixed range persists and clips values below its minimum");
    minimum->setText("0");
    maximum->setText("23");
    apply->click();
    require(color(0, 0) == low && color(2, 3) != high, "manual limits control the color mapping");
    const QColor beforeInvalid = color(2, 3);
    minimum->setText("20");
    maximum->setText("10");
    apply->click();
    require(color(2, 3) == beforeInvalid && status->text().contains("previous range"), "reversed limits preserve the active range");
    minimum->setText("nan");
    maximum->setText("23");
    apply->click();
    require(color(2, 3) == beforeInvalid, "nonfinite limits are rejected");
    minimum->setText("0");
    apply->click();
    require(values == original && !editor.dirty && editor.undoStack->count() == history, "heatmap controls do not change document or undo history");
    require(grid->index(2, 3).data(Qt::ToolTipRole).toString().contains("= 11"), "heatmap tooltip retains the exact value");
    viewer->copySelection(true);
    require(QApplication::clipboard()->text().endsWith("8\t9\t10\t11"), "heatmap copy preserves numeric text");
    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(2);
    require(color(3, 2) == beforeInvalid, "heatmap follows transposed axes");
    viewer->findChild<QComboBox *>("arrayRowDimension")->setCurrentIndex(1);
    scale->setCurrentIndex(0);
    require(grid->setData(grid->index(2, 3), "100"), "heatmap cells remain editable");
    QCoreApplication::processEvents();
    require(maximum->text().toInt() == 100 && color(2, 3) == high, "automatic range updates after edits");
    editor.undoStack->undo();
    QCoreApplication::processEvents();
    require(maximum->text().toInt() == 11, "undo updates heatmap scale");
    // Applying an edit can detach Qt vectors; access storage afresh after undo.
    editor.pages[0].arrays[0].values[0] = "";
    editor.pages[0].arrays[0].values[1] = "NaN";
    editor.pages[0].arrays[0].values[2] = "Inf";
    editor.pages[0].arrays[0].values[3] = "-Inf";
    editor.populateModels();
    require(minimum->text().toInt() == 4 && maximum->text().toInt() == 11, "missing and nonfinite values are excluded from the scale");
    const QColor missing = color(0, 0);
    require(missing == QColor(160, 160, 160) && color(0, 1) == missing && color(0, 2) == missing && color(0, 3) == missing, "all missing/nonfinite values share a distinct gray color");
    editor.pages[0].arrays[0].values.fill("7");
    editor.populateModels();
    require(minimum->text().toInt() == 7 && maximum->text().toInt() == 7 && color(0, 0) == color(2, 3) && color(0, 0) != missing, "constant slices use a valid uniform color");
    editor.pages[0].arrays[0].values.fill("NaN");
    editor.populateModels();
    require(minimum->text().isEmpty() && maximum->text().isEmpty() && color(1, 1) == missing && status->text().contains("no finite"), "all-nonfinite slices have no fabricated numeric range");
    // Preserve numeric precision in the parser and prevent overflow in normalization.
    editor.pages[0].arrays[0].values.fill("0");
    const long double extreme = std::numeric_limits<long double>::max() / 1.1L;
    char boundText[128];
    std::snprintf(boundText, sizeof(boundText), "%.*Lg", std::numeric_limits<long double>::max_digits10, extreme);
    const QString bound = QString::fromLatin1(boundText);
    editor.pages[0].arrays[0].values[0] = "-" + bound;
    editor.pages[0].arrays[0].values[11] = bound;
    editor.populateModels();
    require(color(0, 0) == low && color(2, 3) == high && color(1, 1) != missing, "extreme signed values normalize without overflow");
    const QString extremeMinimum = minimum->text(), extremeMaximum = maximum->text();
    scale->setCurrentIndex(1);
    minimum->setText(extremeMinimum);
    maximum->setText(extremeMaximum);
    apply->click();
    require(!status->text().contains("previous range") && color(0, 0) == low && color(2, 3) == high, "displayed extreme limits round-trip through fixed range controls");
    scale->setCurrentIndex(0);
    if (std::numeric_limits<long double>::digits >= 64) {
      editor.pages[0].arrays[0].values.fill("18446744073709551614");
      editor.pages[0].arrays[0].values[11] = "18446744073709551615";
      editor.populateModels();
      require(color(0, 0) == low && color(2, 3) == high, "adjacent uint64 values retain distinct colors");
      require(minimum->text() == "18446744073709551614" && maximum->text() == "18446744073709551615", "range controls retain full uint64 precision");
    }
    // A shape change to an empty page must clear automatic bounds safely.
    editor.pages[0].arrays[0].dims = {0, 3, 4};
    editor.pages[0].arrays[0].values.clear();
    editor.populateModels();
    require(grid->rowCount() == 0 && minimum->text().isEmpty(), "empty arrays have no heatmap range");
    editor.pages[0].arrays[0].dims = {2, 3, 4};
    for (int i = 0; i < 24; ++i)
      editor.pages[0].arrays[0].values.append(QString::number(i));
    editor.populateModels();
    // Page changes preserve user-specified color limits.
    scale->setCurrentIndex(1);
    minimum->setText("0");
    maximum->setText("23");
    apply->click();
    PageStore next = editor.pages[0];
    next.arrays[0].values.fill("100");
    editor.pages.append(next);
    editor.pageChanged(1);
    require(minimum->text().toInt() == 0 && maximum->text().toInt() == 23 && color(0, 0) == high, "fixed limits survive page changes and clip high values");
    editor.pageChanged(0);
    editor.dataset.layout.array_definition[0].type = SDDS_STRING;
    require(SDDS_SaveLayout(&editor.dataset), "save string type for heatmap gating");
    editor.populateModels();
    require(!heatmap->isEnabled() && !grid->index(0, 0).data(Qt::BackgroundRole).isValid(), "numeric-looking string arrays do not receive a heatmap");
    editor.dataset.layout.array_definition[0].type = SDDS_DOUBLE;
    require(SDDS_SaveLayout(&editor.dataset), "restore numeric heatmap type");
    editor.populateModels();
    require(heatmap->isEnabled() && grid->index(0, 0).data(Qt::BackgroundRole).isValid(), "restoring numeric type restores heatmap availability");
    heatmap->setChecked(false);
    require(!grid->index(0, 0).data(Qt::BackgroundRole).isValid() && !grid->index(0, 0).data(Qt::ForegroundRole).isValid(), "turning heatmap off restores ordinary table colors");
    heatmap->setChecked(true);
    viewer->table()->clearSelection();
    QCoreApplication::processEvents();
    viewer->grab().save(root + "/array-heatmap.png");
    require(editor.writeFile(root + "/heatmap-3d.sdds"), "save a usable heatmap sample");
    fprintf(stdout, "PASS array heatmap scaling, colors, edits, precision, pages, and numeric type gating\n");
  }

  /** Heatmap limits use the cells' text for the array type, without long double digit noise. */
  static void arrayHeatmapRangeText() {
    struct Case {
      int32_t type;
      QVector<QString> values;
      QString minimum, maximum;
    };
    QVector<Case> cases = {
        {SDDS_DOUBLE, {"-6.9999", "0.5", "7.0394", "1.25"}, "-6.9999", "7.0394"},
        {SDDS_FLOAT, {"-2.5", "0.1", "3.3", "1"}, "-2.5", "3.3"}};
    // Long double cells keep every digit; where it is no wider than double, it formats as double.
    if (std::numeric_limits<long double>::digits > std::numeric_limits<double>::digits) {
      const QString low = longDoubleToText(strtold("-6.9999", nullptr));
      const QString high = longDoubleToText(strtold("7.0394", nullptr));
      cases.append({SDDS_LONGDOUBLE, {low, "0.5", high, "1.25"}, low, high});
    }
    for (const Case &test : cases) {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.array_definition[0].type = test.type;
      require(SDDS_SaveLayout(&editor.dataset), "save heatmap range text layout");
      editor.pages[0].arrays[0].values = test.values;
      editor.populateModels();
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      ArraySliceModel *grid = viewer->sliceModel();
      QLineEdit *minimum = viewer->findChild<QLineEdit *>("arrayHeatmapMinimum");
      QLineEdit *maximum = viewer->findChild<QLineEdit *>("arrayHeatmapMaximum");
      QLabel *legendMinimum = viewer->findChild<QLabel *>("arrayHeatmapLegendMinimum");
      QLabel *legendMaximum = viewer->findChild<QLabel *>("arrayHeatmapLegendMaximum");
      QLabel *status = viewer->findChild<QLabel *>("arrayHeatmapStatus");
      require(minimum && maximum && legendMinimum && legendMaximum && status, "heatmap range text controls");
      auto color = [grid](int r, int c) { return qvariant_cast<QBrush>(grid->index(r, c).data(Qt::BackgroundRole)).color(); };
      viewer->findChild<QCheckBox *>("arrayHeatmap")->setChecked(true);
      require(minimum->text() == test.minimum && maximum->text() == test.maximum,
              "automatic heatmap range shows the cells' shortest exact text");
      require(legendMinimum->toolTip() == test.minimum && legendMaximum->toolTip() == test.maximum,
              "heatmap legend tooltips show the cells' shortest exact text");
      long double lowest = 0, highest = 0, parsedMinimum = 0, parsedMaximum = 0;
      require(grid->finiteRange(&lowest, &highest) && parseLongDoubleStrict(minimum->text(), &parsedMinimum) &&
                  parseLongDoubleStrict(maximum->text(), &parsedMaximum) &&
                  parsedMinimum == lowest && parsedMaximum == highest,
              "heatmap range text parses back to the exact automatic limits");
      const QColor low = color(0, 0), high = color(1, 0);
      viewer->findChild<QComboBox *>("arrayHeatmapScale")->setCurrentIndex(1);
      require(minimum->text() == test.minimum && maximum->text() == test.maximum,
              "fixed range starts with the cells' shortest exact text");
      viewer->findChild<QPushButton *>("arrayHeatmapApply")->click();
      require(!status->text().contains("previous range") && color(0, 0) == low && color(1, 0) == high &&
                  legendMinimum->toolTip() == test.minimum && legendMaximum->toolTip() == test.maximum,
              "unchanged heatmap range text applies as the same fixed limits");
    }
    fprintf(stdout, "PASS array heatmap range text matches double, float, and long double cells\n");
  }

  /** A format-copy failure must leave the destination intact. */
  static void safeSave(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QString path = root + "/preserved.sdds";
    putFile(path, "original bytes");
    require(replaceSharedLayoutString(&editor.dataset.layout.column_definition[0].format_string,
                                      &editor.dataset.original_layout.column_definition[0].format_string,
                                      "%s"), "install incompatible format");
    editor.dirty = true;
    require(!editor.writeFile(path), "invalid layout save fails");
    require(readFile(path) == "original bytes", "failed save preserves original bytes");
    require(editor.dirty, "failed save preserves dirty state");
    require(replaceSharedLayoutString(&editor.dataset.layout.column_definition[0].format_string,
                                      &editor.dataset.original_layout.column_definition[0].format_string,
                                      QString()), "clear incompatible format");
    for (const QString &suffix : {QString(".sdds"), QString(".sdds.gz"), QString(".sdds.xz")}) {
      for (bool ascii : {true, false}) {
        editor.asciiBtn->setChecked(ascii);
        editor.binaryBtn->setChecked(!ascii);
        const QString output = root + (ascii ? "/ascii" : "/binary") + suffix;
        require(editor.writeFile(output), "save plain or compressed output");
        SDDSEditor reloaded;
        require(reloaded.loadFile(output), "reload saved output");
        require(reloaded.pages[0].columns == editor.pages[0].columns, "column round trip");
        require(reloaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values, "array round trip");
      }
    }
    putFile(root + "/version.001", "version one");
    putFile(root + "/version.002", "version two");
    if (makeSymbolicLink(root + "/version.001", root + "/current")) {
      require(editor.writeFile(root + "/current"), "save next unused version");
      require(readFile(root + "/version.001") == "version one", "preserve linked version");
      require(readFile(root + "/version.002") == "version two", "preserve intervening version");
      require(QFileInfo(root + "/current").symLinkTarget() == root + "/version.003", "link advances past collision");
      SDDSEditor reloaded;
      require(reloaded.loadFile(root + "/current"), "reload through the updated version link");
    } else {
#ifdef _WIN32
      fprintf(stdout, "SKIP versioned symlink save: this account cannot create symbolic links\n");
#else
      require(false, "create version link");
#endif
    }
    fprintf(stdout, "PASS transactional saves, compression, version collisions\n");
  }

#ifndef _WIN32
  /**
   * A link's ".." means the parent of the folder the link is really in, which a
   * symbolic link to that folder hides.  Each file of the same spelled path below
   * is what removing ".." from the text would wrongly name.
   */
  static void saveThroughSymlinkedFolder(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QString base = root + "/symlinked-folder";
    const QByteArray unrelated = "unrelated bytes";
    require(QDir().mkpath(base + "/real/sub/deep"), "create symlinked folder fixture");
    require(makeSymbolicLink(base + "/real/sub/deep", base + "/folder"), "link a folder");

    putFile(base + "/target.sdds", unrelated);
    putFile(base + "/real/sub/target.sdds", "intended bytes");
    require(makeSymbolicLink("../target.sdds", base + "/real/sub/deep/linked.sdds"), "create relative link");
    const QFileInfo throughFolder(base + "/folder/linked.sdds");
    fprintf(stdout, "  link text %s; Qt symLinkTarget %s; system resolves %s\n",
            linkTextOnDisk(throughFolder.filePath()).constData(), qPrintable(throughFolder.symLinkTarget()),
            qPrintable(throughFolder.canonicalFilePath()));
    require(editor.writeFile(base + "/folder/linked.sdds"), "save through relative link");
    checkSave(readFile(base + "/target.sdds") == unrelated,
              "save through a relative link in a symlinked folder leaves the same spelled path alone");
    checkSave(readFile(base + "/real/sub/target.sdds").startsWith("SDDS"),
              "save through a relative link in a symlinked folder replaces the file it really names");
    checkSave(QFileInfo(base + "/real/sub/deep/linked.sdds").isSymLink(), "that save keeps the link");

    putFile(base + "/chained.sdds", unrelated);
    putFile(base + "/real/sub/chained.sdds", "intended bytes");
    require(makeSymbolicLink("../chained.sdds", base + "/real/sub/deep/second.sdds"), "create second link");
    require(makeSymbolicLink("second.sdds", base + "/real/sub/deep/first.sdds"), "create first link");
    require(editor.writeFile(base + "/folder/first.sdds"), "save through chained links");
    checkSave(readFile(base + "/chained.sdds") == unrelated &&
                  readFile(base + "/real/sub/chained.sdds").startsWith("SDDS"),
              "every link of a chain is resolved the way the system resolves it");

    putFile(base + "/plain.sdds", unrelated);
    putFile(base + "/real/sub/plain.sdds", "intended bytes");
    require(editor.writeFile(base + "/folder/../plain.sdds"), "save through a path containing ..");
    checkSave(readFile(base + "/plain.sdds") == unrelated &&
                  readFile(base + "/real/sub/plain.sdds").startsWith("SDDS"),
              "a typed .. after a symlinked folder saves where the system would open that path");

    putFile(base + "/target.csv", unrelated);
    putFile(base + "/real/sub/target.csv", "intended bytes");
    require(makeSymbolicLink("../target.csv", base + "/real/sub/deep/linked.csv"), "create CSV link");
    require(editor.writeCSV(base + "/folder/linked.csv"), "export CSV through relative link");
    checkSave(readFile(base + "/target.csv") == unrelated && readFile(base + "/real/sub/target.csv") != "intended bytes",
              "CSV export through a relative link in a symlinked folder replaces the file it really names");

    putFile(base + "/target.h5", unrelated);
    putFile(base + "/real/sub/target.h5", "intended bytes");
    require(makeSymbolicLink("../target.h5", base + "/real/sub/deep/linked.h5"), "create HDF link");
    require(editor.writeHDF(base + "/folder/linked.h5"), "export HDF through relative link");
    checkSave(readFile(base + "/target.h5") == unrelated && readFile(base + "/real/sub/target.h5") != "intended bytes",
              "HDF export through a relative link in a symlinked folder replaces the file it really names");

    putFile(base + "/real/sub/run.001", "version one");
    require(makeSymbolicLink("../run.001", base + "/real/sub/deep/current"), "create versioned link");
    require(editor.writeFile(base + "/folder/current"), "save a version through a symlinked folder");
    checkSave(QFileInfo::exists(base + "/real/sub/run.002") && !QFileInfo::exists(base + "/run.002"),
              "a new version goes beside the version the link really names");
    checkSave(readFile(base + "/real/sub/run.001") == "version one", "and leaves that version alone");
    checkSave(readFile(base + "/folder/current").startsWith("SDDS"), "and the link reaches the new version");

    require(makeSymbolicLink("loop-b", base + "/loop-a") && makeSymbolicLink("loop-a", base + "/loop-b"), "create a loop of links");
    checkSave(!editor.writeFile(base + "/loop-a") && !editor.writeCSV(base + "/loop-a") && !editor.writeHDF(base + "/loop-a"),
              "a loop of links is refused");
    checkSave(QFileInfo(base + "/loop-a").isSymLink() && QFileInfo(base + "/loop-b").isSymLink(), "and left in place");

    require(makeSymbolicLink("../made.sdds", base + "/real/sub/deep/dangling.sdds"), "create dangling link");
    require(editor.writeFile(base + "/folder/dangling.sdds"), "save through a dangling link");
    checkSave(readFile(base + "/real/sub/made.sdds").startsWith("SDDS") && !QFileInfo::exists(base + "/made.sdds"),
              "a save through a dangling link creates the file it really names");

    checkSave(!editor.writeFile(base + "/no-such-folder/x.sdds"), "a save into a missing folder fails");

    // folder/../out is real/sub/out to the system, which does not exist; without the "..", the text names out.
    require(QDir().mkpath(base + "/out"), "create the folder the path names with .. removed");
    putFile(base + "/out/x.sdds", unrelated);
    putFile(base + "/out/x.csv", unrelated);
    putFile(base + "/out/x.h5", unrelated);
    checkSave(!editor.writeFile(base + "/folder/../out/x.sdds") && !editor.writeCSV(base + "/folder/../out/x.csv") &&
                  !editor.writeHDF(base + "/folder/../out/x.h5"),
              "a save into a folder the system cannot find fails, as opening that path would");
    require(makeSymbolicLink("folder/../out/x.sdds", base + "/through-dotdot.sdds"), "create a link into that folder");
    checkSave(!editor.writeFile(base + "/through-dotdot.sdds"), "a save through a link into that folder fails");
    checkSave(readFile(base + "/out/x.sdds") == unrelated && readFile(base + "/out/x.csv") == unrelated &&
                  readFile(base + "/out/x.h5") == unrelated && !QFileInfo::exists(base + "/real/sub/out"),
              "and those saves leave the files named with .. removed alone");
    const QString previousFolder = QDir::currentPath();
    QDir::setCurrent(base + "/real/sub");
    require(editor.writeFile("relative.sdds"), "save to a relative path");
    QDir::setCurrent(previousFolder);
    checkSave(readFile(base + "/real/sub/relative.sdds").startsWith("SDDS"), "a relative path saves in the current folder");
  }

  /** A new version is no more open than the version it follows. */
  static void versionAccess(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QString base = root + "/version-access";
    require(QDir().mkpath(base), "create version access fixture");
    for (mode_t mode : {mode_t(0600), mode_t(0640), mode_t(0664), mode_t(0444)}) {
      const QString stem = base + "/mode" + QString::number(mode, 8);
      putFile(stem + ".001", "version one");
      require(::chmod(QFile::encodeName(stem + ".001").constData(), mode) == 0, "set version mode");
      require(makeSymbolicLink(stem + ".001", stem), "create version access link");
      require(editor.writeFile(stem), "save a version with a given mode");
      fprintf(stdout, "  version with mode %o gave mode %o\n", static_cast<unsigned>(mode),
              static_cast<unsigned>(fileStatus(stem + ".002").st_mode & 0777));
      checkSave((fileStatus(stem + ".002").st_mode & 0777) == mode, "a new version keeps the mode of the previous one");
      checkSave(readFile(stem + ".002").startsWith("SDDS"), "and holds the document");
    }

    // A loose umask must not open a new version, and a strict one must not close it.
    const mode_t savedMask = ::umask(0);
    putFile(base + "/masked.001", "version one");
    require(::chmod(QFile::encodeName(base + "/masked.001").constData(), 0640) == 0, "set masked version mode");
    require(makeSymbolicLink(base + "/masked.001", base + "/masked"), "create masked version link");
    const bool savedOpen = editor.writeFile(base + "/masked");
    ::umask(0077);
    const bool savedStrict = editor.writeFile(base + "/masked");
    ::umask(savedMask);
    checkSave(savedOpen && (fileStatus(base + "/masked.002").st_mode & 0777) == 0640 &&
                  savedStrict && (fileStatus(base + "/masked.003").st_mode & 0777) == 0640,
              "a new version keeps the previous mode under any umask");

    // With no previous version to follow, the umask decides as for any new file.
    require(makeSymbolicLink(base + "/gone.001", base + "/gone"), "create link to a missing version");
    require(editor.writeFile(base + "/gone"), "save a version after a missing one");
    const mode_t defaultMode = 0666 & ~savedMask;
    checkSave((fileStatus(base + "/gone.002").st_mode & 0777) == defaultMode,
              "a version after a missing one gets the default mode");

    // A version made between the scan and the save must survive: exclusive creation fails.
    QFile existing(base + "/taken.001");
    require(existing.open(QIODevice::WriteOnly) && existing.write("taken") == 5, "write existing version");
    existing.close();
    QFile again(base + "/taken.001");
    checkSave(!createVersionFile(again, base + "/taken.000") && readFile(base + "/taken.001") == "taken",
              "creating a version that appeared after the scan fails and leaves it alone");
  }

  /** Replacing a file keeps its group, for saves, exports and new versions. */
  static void saveKeepsGroup(const QString &root) {
    gid_t group;
    if (!otherOwnGroup(&group)) {
      fprintf(stdout, "SKIP group preservation: this account belongs to only one group\n");
      return;
    }
    SDDSEditor editor;
    setup(editor);
    const QString base = root + "/group-access";
    require(QDir().mkpath(base), "create group fixture");
    auto replaced = [&](const QString &name) {
      const QString path = base + "/" + name;
      putFile(path, "old bytes");
      require(::chown(QFile::encodeName(path).constData(), static_cast<uid_t>(-1), group) == 0, "give fixture a group");
      require(::chmod(QFile::encodeName(path).constData(), 0660) == 0, "give fixture a mode");
      return path;
    };
    auto kept = [&](const QString &path) {
      const struct stat status = fileStatus(path);
      fprintf(stdout, "  %s: group %u (fixture group %u, own group %u), mode %o\n", qPrintable(QFileInfo(path).fileName()),
              static_cast<unsigned>(status.st_gid), static_cast<unsigned>(group), static_cast<unsigned>(::getegid()),
              static_cast<unsigned>(status.st_mode & 0777));
      return status.st_gid == group && (status.st_mode & 0777) == 0660;
    };
    const QString saved = replaced("saved.sdds");
    require(editor.writeFile(saved), "save over a file of another group");
    checkSave(kept(saved) && readFile(saved).startsWith("SDDS"), "a save keeps the file's group and mode");
    const QString csv = replaced("exported.csv");
    require(editor.writeCSV(csv), "export CSV over a file of another group");
    checkSave(kept(csv) && readFile(csv) != "old bytes", "a CSV export keeps the file's group and mode");
    const QString hdf = replaced("exported.h5");
    require(editor.writeHDF(hdf), "export HDF over a file of another group");
    checkSave(kept(hdf) && readFile(hdf) != "old bytes", "an HDF export keeps the file's group and mode");
    const QString previous = replaced("run.001");
    require(makeSymbolicLink(previous, base + "/run"), "create version link in another group");
    require(editor.writeFile(base + "/run"), "save a version in another group");
    checkSave(kept(base + "/run.002"), "a new version keeps the previous version's group and mode");

    // A group this account does not belong to cannot be kept, as when a file's
    // group is one its owner has left; the new group must gain nothing from that.
    gid_t foreign = 1;
    gid_t groups[256];
    const int count = ::getgroups(256, groups);
    while (foreign == ::getegid() || std::find(groups, groups + std::max(count, 0), foreign) != groups + std::max(count, 0))
      ++foreign;
    if (::geteuid() == 0) {
      fprintf(stdout, "SKIP a group that cannot be kept: root can use any group\n");
    } else {
      const QString replacement = base + "/replacement";
      putFile(replacement, "");
      const int descriptor = ::open(QFile::encodeName(replacement).constData(), O_RDWR);
      require(descriptor >= 0, "open replacement fixture");
      struct stat previousStatus = fileStatus(replacement);
      const gid_t ownGroup = previousStatus.st_gid;
      previousStatus.st_gid = foreign;
      previousStatus.st_mode = S_IFREG | 0664;
      const bool groupKept = copyFileAccess(descriptor, previousStatus);
      ::close(descriptor);
      const struct stat status = fileStatus(replacement);
      checkSave(!groupKept && status.st_gid == ownGroup && (status.st_mode & 0777) == 0644,
                "a group that cannot be kept is reported and its replacement gets only what others had");
    }
  }

  /** A relative versioned link keeps its spelling, so it survives moving its folder. */
  static void relativeVersionLinks(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QString base = root + "/relative-links";
    require(QDir().mkpath(base + "/tree/data/links"), "create relative link fixture");
    putFile(base + "/tree/data/near.001", "version one");
    require(makeSymbolicLink("near.001", base + "/tree/data/near"), "create adjacent link");
    require(editor.writeFile(base + "/tree/data/near"), "save through an adjacent link");
    fprintf(stdout, "  adjacent link now holds %s\n", linkTextOnDisk(base + "/tree/data/near").constData());
    checkSave(linkTextOnDisk(base + "/tree/data/near") == "near.002", "an adjacent versioned link stays relative");

    putFile(base + "/tree/data/far-01", "version one");
    require(makeSymbolicLink("../far-01", base + "/tree/data/links/far"), "create parent link");
    require(editor.writeFile(base + "/tree/data/links/far"), "save through a parent link");
    fprintf(stdout, "  parent link now holds %s\n", linkTextOnDisk(base + "/tree/data/links/far").constData());
    checkSave(linkTextOnDisk(base + "/tree/data/links/far") == "../far-02", "a versioned link through .. keeps its spelling");

    require(QFile::rename(base + "/tree", base + "/moved"), "move the linked folder");
    checkSave(QFileInfo::exists(base + "/moved/data/near") && readFile(base + "/moved/data/links/far").startsWith("SDDS"),
              "relative versioned links still work after their folder moves");

    putFile(base + "/moved/data/whole.001", "version one");
    require(makeSymbolicLink(base + "/moved/data/whole.001", base + "/moved/data/whole"), "create absolute link");
    require(editor.writeFile(base + "/moved/data/whole"), "save through an absolute link");
    checkSave(linkTextOnDisk(base + "/moved/data/whole") == QFile::encodeName(base + "/moved/data/whole.002"),
              "an absolute versioned link stays absolute");
  }

  /**
   * A save that cannot keep the replaced file's group says so in its Saved message,
   * which would otherwise replace a separate warning at once.  An account cannot own
   * a file in a group it is not in, so the access step runs against /etc/passwd.
   */
  static void accessWarningShown(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QString foreign = QStringLiteral("/etc/passwd");
    bool usable = QFileInfo::exists(foreign);
    if (usable) {
      const struct stat foreignStatus = fileStatus(foreign);
      gid_t groups[256];
      const int count = ::getgroups(256, groups);
      usable = foreignStatus.st_gid != ::getegid() && (foreignStatus.st_mode & 0111) == 0;
      for (int i = 0; i < count; ++i)
        usable = usable && groups[i] != foreignStatus.st_gid;
    }
    if (!usable) {
      fprintf(stdout, "SKIP the access warning check needs /etc/passwd in a group this account is not in\n");
      return;
    }
    const QString scratch = root + "/access-warning-scratch.sdds";
    putFile(scratch, "scratch");
    {
      QFile file(scratch);
      require(file.open(QIODevice::ReadWrite), "open the access warning scratch file");
      editor.keepFileAccess(file.handle(), foreign);
    }
    checkSave(editor.accessNotKept == foreign, "an access step that cannot keep the group records the file");
    const QString saved = root + "/access-warning.sdds";
    editor.reportSaved(saved);
    checkSave(editor.statusMessageLabel->text() ==
                  QString("Saved %1, but could not keep the group and permissions of %2").arg(saved, foreign),
              "the Saved message says that the group and permissions could not be kept");
    checkSave(editor.accessNotKept.isEmpty(), "and that note is reported once");

    editor.accessNotKept = foreign; // As if left by an earlier save that failed.
    require(editor.writeFile(root + "/access-kept.sdds"), "save a new file after the note");
    checkSave(editor.statusMessageLabel->text().startsWith("Saved ") &&
                  !editor.statusMessageLabel->text().contains("could not keep"),
              "a later save that keeps access reports only that it saved");
  }
#endif

  /** The insertion dialog's fixed value must survive commits and reloads. */
  static void fixedParameter(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    acceptDialog("New Parameter", [](QDialog *dialog) {
      const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
      require(fields.size() == 6, "parameter dialog fields");
      fields[0]->setText("Fixed");
      fields[5]->setText("42");
      for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
        if (button->text() == "long")
          button->setChecked(true);
    });
    editor.insertParameter();
    require(editor.pages[0].parameters[0] == "42", "fixed value initializes cell");
    editor.insertPage();
    editor.commitModels();
    for (const PageStore &page : editor.pages)
      require(page.parameters[0] == "42", "fixed value survives page insertion");
    require(editor.writeFile(root + "/fixed.sdds"), "save fixed parameter");
    SDDSEditor reloaded;
    require(reloaded.loadFile(root + "/fixed.sdds"), "reload fixed parameter");
    require(reloaded.pages[0].parameters[0] == "42", "fixed value round trip");
    fprintf(stdout, "PASS fixed parameter insertion\n");
  }

  /** Exercise cell edits across structural undo and redo, plus resize and sort. */
  static void undo() {
    SDDSEditor editor;
    setup(editor);
    applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9");
    acceptDialog("Insert Rows", [](QDialog *) {});
    editor.insertColumnRows();
    require(editor.pages[0].columns[0].size() == 4, "insert row");
    editor.undoStack->undo();
    editor.undoStack->undo();
    require(editor.pages[0].columns[0][0] == "3", "cell undo after structural undo");
    editor.undoStack->redo();
    editor.undoStack->redo();
    require(editor.pages[0].columns[0][0] == "9" && editor.pages[0].columns[0].size() == 4, "redo both operations");
    editor.undoStack->undo();
    const auto original = editor.pages[0].columns;
    editor.sortColumn(0, Qt::AscendingOrder);
    require(editor.pages[0].columns[0] == QVector<QString>({"1", "2", "9"}), "sort rows");
    editor.undoStack->undo();
    require(editor.pages[0].columns == original, "undo sort");
    editor.undoStack->redo();
    require(editor.pages[0].columns[0][0] == "1", "redo sort");
    acceptDialog("Resize Array", [](QDialog *dialog) {
      for (QSpinBox *box : dialog->findChildren<QSpinBox *>())
        box->setValue(1);
    });
    editor.resizeArray(0);
    require(editor.pages[0].arrays[0].values.size() == 1, "shrink array");
    editor.undoStack->undo();
    require(editor.pages[0].arrays[0].values == QVector<QString>({"10", "20", "30", "40"}), "undo restores truncated elements");
    editor.undoStack->redo();
    require(editor.pages[0].arrays[0].dims == QVector<int>({1, 1}), "redo resize");
    fprintf(stdout, "PASS cell and structural undo/redo, sort, resize\n");
  }

  /** Empty arrays remain empty through SDDS and HDF output. */
  static void emptyArrays(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    require(dimProduct({0, -1}) == -1, "negative dimensions remain invalid");
    require(dimProduct({INT_MAX, INT_MAX, 0}) == 0, "zero dimension prevents spurious overflow");
    int n = 0;
    for (const QVector<int> &dims : {QVector<int>({0, 2}), QVector<int>({2, 0})}) {
      editor.pages[0].arrays[0].dims = dims;
      editor.pages[0].arrays[0].values.clear();
      for (bool ascii : {true, false}) {
        editor.asciiBtn->setChecked(ascii);
        editor.binaryBtn->setChecked(!ascii);
        const QString path = root + QString("/empty%1.sdds").arg(++n);
        require(editor.writeFile(path), "save empty array");
        SDDSEditor reloaded;
        require(reloaded.loadFile(path), "reload empty array");
        require(reloaded.pages[0].arrays[0].dims == dims && reloaded.pages[0].arrays[0].values.isEmpty(), "empty array round trip");
      }
      const QString hdf = root + QString("/empty%1.h5").arg(n);
      require(editor.writeHDF(hdf), "export empty array to HDF");
      hid_t file = H5Fopen(QFile::encodeName(hdf).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
      hid_t data = H5Dopen1(file, "/page1/arrays/A");
      hid_t space = H5Dget_space(data);
      require(H5Sget_simple_extent_npoints(space) == 0, "HDF array has zero elements");
      H5Sclose(space);
      H5Dclose(data);
      H5Fclose(file);
    }
    fprintf(stdout, "PASS empty arrays in SDDS and HDF\n");
  }

  /** Check both numeric range and exact integer comparisons in real filters. */
  static void filters() {
    SDDSEditor editor;
    setup(editor);
    editor.pages[0].columns[0] = {"9007199254740992", "9007199254740993", "18446744073709551615"};
    editor.populateModels();
    editor.rowFilterActive = true;
    editor.rowFilterExpression = "X == 9007199254740993";
    int visible = 0;
    require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1, "large integer equality is exact");
    require(editor.columnView->isRowHidden(0) && !editor.columnView->isRowHidden(1), "correct large integer selected");
    editor.rowFilterExpression = "X == 18446744073709551615";
    require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1, "unsigned maximum equality");
    long double value;
    if (std::numeric_limits<long double>::max_exponent10 > 400)
      require(parseNumericValueForFilter("1e400", &value) && value > 1e300L, "retain long double range");
    if (std::numeric_limits<long double>::digits > 53)
      require(parseNumericValueForFilter("1.000000000000000001", &value) && value > 1.0L, "retain long double precision");
    fprintf(stdout, "PASS exact integer and long double filters\n");
  }

  /** Panel search covers its original column scope while cycling visible matches. */
  static void panelSearch() {
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineColumn(&editor.dataset, "Y", nullptr, nullptr, nullptr,
                              nullptr, SDDS_STRING, 0) >= 0, "define second search column");
    require(SDDS_DefineColumn(&editor.dataset, "Z", nullptr, nullptr, nullptr,
                              nullptr, SDDS_STRING, 0) >= 0, "define third search column");
    require(SDDS_SaveLayout(&editor.dataset), "save panel search layout");
    editor.pages[0].columns = {{"3", "1", "2"}, {"Needle", "other", "needle"},
                               {"needle", "other", "needle"}};
    editor.populateModels();
    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    editor.columnView->clearSelection();
    editor.columnSearchEdit->setText("needle");
    auto find = [&](int row, int column, const char *label) {
      editor.findInColumnPanel();
      require(editor.columnView->currentIndex() == editor.columnModel->index(row, column), label);
    };
    find(0, 1, "no selection searches beyond current first column, ignoring case");
    find(0, 2, "search result selection does not narrow all-column scope");
    find(2, 1, "search advances across rows and columns");
    find(2, 2, "search reaches last column");
    find(0, 1, "all-column search wraps");
    editor.columnView->selectColumn(2);
    find(0, 2, "user selection changes search scope");
    find(2, 2, "selected column search stays in that column");
    find(0, 2, "selected column search wraps");
    editor.columnView->selectColumn(1);
    editor.columnView->selectionModel()->select(editor.columnModel->index(0, 2), QItemSelectionModel::Select);
    find(0, 1, "multiple selected columns search from first match");
    find(0, 2, "multiple selected columns retain scope after first result");
    editor.rowFilterExpression = "X<3";
    editor.rowFilterActive = true;
    editor.applyColumnRowFilter();
    find(2, 1, "search skips filtered rows");
    editor.columnView->clearSelection();
    editor.clearColumnRowFilter();
    editor.columnSearchEdit->setText("3");
    find(0, 0, "clearing selection and changing query searches all columns again");
    editor.pages.append(editor.pages[0]);
    editor.pages[1].columns[1][0] = "page two";
    editor.pageChanged(1);
    editor.columnSearchEdit->setText("page two");
    find(0, 1, "page change resets panel search scope and position");
    fprintf(stdout, "PASS panel search scope, navigation, filtering, and page changes\n");
  }

  /** Changing the query, data, or page cannot reuse old search positions. */
  static void search() {
    SDDSEditor editor;
    setup(editor);
    editor.dataset.layout.column_definition[0].type = SDDS_STRING;
    editor.dataset.original_layout.column_definition[0].type = SDDS_STRING;
    editor.pages[0].columns[0] = {"abc", "zz", "tail"};
    editor.populateModels();
    editor.searchColumn(0);
    QDialog *dialog = editor.searchColumnDialog;
    require(dialog, "column search dialog opens");
    const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
    require(fields.size() == 2, "search fields");
    auto click = [dialog](const QString &label) {
      for (QPushButton *button : dialog->findChildren<QPushButton *>())
        if (button->text() == label) {
          button->click();
          return;
        }
      require(false, "search button exists");
    };
    fields[0]->setText("abc");
    click("Search");
    fields[1]->setText("abc");
    applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(1, 0), "redo target");
    editor.undoStack->undo();
    const int undoCount = editor.undoStack->count();
    click("Replace All");
    require(editor.undoStack->count() == undoCount && editor.undoStack->canRedo(),
            "identical Replace All does not create an undo macro or discard redo");
    editor.columnView->selectAll();
    click("Replace Selected");
    require(editor.undoStack->count() == undoCount && editor.undoStack->canRedo(),
            "identical Replace Selected does not create an undo macro or discard redo");
    click("Search");
    QLineEdit *pending = qobject_cast<QLineEdit *>(editor.columnView->indexWidget(editor.columnModel->index(0, 0)));
    require(pending, "search opens persistent cell editor");
    pending->setText("edited abc");
    click("Search");
    require(editor.pages[0].columns[0][0] == "edited abc", "search preserves pending persistent cell edit");
    editor.columnModel->setData(editor.columnModel->index(2, 0), "abc");
    click("Next");
    require(editor.columnView->currentIndex().row() == 0, "Next rebuilds invalidated search matches");
    click("Next");
    require(editor.columnView->currentIndex().row() == 2, "Next advances to another search result");
    click("Previous");
    require(editor.columnView->currentIndex().row() == 0, "Previous returns to the earlier search result");
    editor.columnModel->setData(editor.columnModel->index(2, 0), "tail");
    editor.columnModel->setData(editor.columnModel->index(0, 0), "abc");
    fields[0]->setText("zz");
    fields[1]->setText("new");
    click("Replace");
    require(editor.pages[0].columns[0][0] == "abc" && editor.pages[0].columns[0][1] == "new", "query change replaces correct text");
    fields[0]->setText("abc");
    click("Search");
    editor.columnModel->setData(editor.columnModel->index(0, 0), "gone");
    editor.columnModel->setData(editor.columnModel->index(2, 0), "abc");
    click("Replace");
    require(editor.pages[0].columns[0][0] == "gone" && editor.pages[0].columns[0][2] == "new", "data change invalidates matches");
    editor.pages.append(editor.pages[0]);
    editor.pageChanged(1);
    require(!dialog->isVisible(), "page change closes search dialog");
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    editor.dataset.layout.array_definition[0].type = SDDS_STRING;
    editor.dataset.original_layout.array_definition[0].type = SDDS_STRING;
    editor.pages[1].arrays[0].values = {"abc", "zz", "tail", "end"};
    QTimer::singleShot(0, [&]() {
      for (QWidget *widget : QApplication::topLevelWidgets()) {
        QDialog *arrayDialog = qobject_cast<QDialog *>(widget);
        if (!arrayDialog || arrayDialog->windowTitle() != "Search Array")
          continue;
        const auto edits = arrayDialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        auto press = [arrayDialog](const QString &label) {
          for (QPushButton *button : arrayDialog->findChildren<QPushButton *>())
            if (button->text() == label)
              button->click();
        };
        edits[0]->setText("abc");
        press("Search");
        edits[1]->setText("abc");
        const int undoCount = editor.undoStack->count();
        press("Replace All");
        require(editor.undoStack->count() == undoCount, "identical array Replace All does not create an undo macro");
        QLineEdit *pending = qobject_cast<QLineEdit *>(editor.arrayView->indexWidget(editor.arrayModel->index(0, 0)));
        require(pending, "array search opens persistent cell editor");
        pending->setText("edited abc");
        press("Search");
        require(editor.pages[1].arrays[0].values[0] == "edited abc", "array search preserves pending persistent cell edit");
        editor.arrayModel->setData(editor.arrayModel->index(2, 0), "abc");
        press("Next");
        press("Next");
        require(editor.arrayView->currentIndex().row() == 2, "array Next advances after rebuilding matches");
        press("Previous");
        require(editor.arrayView->currentIndex().row() == 0, "array Previous returns to the earlier result");
        editor.arrayModel->setData(editor.arrayModel->index(2, 0), "tail");
        editor.arrayModel->setData(editor.arrayModel->index(0, 0), "abc");
        edits[0]->setText("zz");
        edits[1]->setText("new");
        press("Replace");
        edits[0]->setText("abc");
        press("Search");
        pending = qobject_cast<QLineEdit *>(editor.arrayView->indexWidget(editor.arrayModel->index(0, 0)));
        require(pending, "array close test opens persistent editor");
        pending->setText("closed abc");
        arrayDialog->accept();
        return;
      }
      require(false, "array search dialog exists");
    });
    editor.searchArray(0);
    require(editor.pages[1].arrays[0].values[0] == "closed abc" && editor.pages[1].arrays[0].values[1] == "new",
            "array query change replaces correct text and closing commits pending edit");
    fprintf(stdout, "PASS search invalidation, pending edits, and no-op replacements\n");
  }

  /** Capture the actual QProcess input using the checked-in plot probe. */
  static void plot(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    editor.currentFilename = root + "/disk.sdds";
    require(editor.writeFile(editor.currentFilename), "save plotting baseline");
    editor.pages[0].columns[0][0] = "999";
    require(replaceSharedLayoutString(&editor.dataset.layout.column_definition[0].name,
                                      &editor.dataset.original_layout.column_definition[0].name,
                                      "Renamed", false), "rename plotted column");
    require(resyncSortedIndexName(editor.dataset.layout.column_index, 1, 0,
                                  editor.dataset.layout.column_definition[0].name), "update plotted name index");
    require(resyncSortedIndexName(editor.dataset.original_layout.column_index, 1, 0,
                                  editor.dataset.original_layout.column_definition[0].name), "update saved name index");
    editor.markDirty();
    const QString capture = root + "/plot-capture.sdds";
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(QCoreApplication::applicationDirPath() + "/test-bin") + QDir::listSeparator().toLatin1() + oldPath);
    qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
    auto plotAndWait = [](SDDSEditor &plotting) {
      plotting.plotColumn(0);
      QElapsedTimer timer;
      timer.start();
      while (!plotting.findChildren<QProcess *>().isEmpty() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      }
    };
    plotAndWait(editor);
    require(QFileInfo::exists(capture), "plot helper captures snapshot");
    require(editor.dirty, "plot preserves dirty state");
    SDDSEditor snapshot, disk;
    require(snapshot.loadFile(capture) && disk.loadFile(editor.currentFilename), "read plot snapshot and disk file");
    require(snapshot.pages[0].columns[0][0] == "999", "plot sees unsaved edit");
    char renamed[] = "Renamed";
    require(SDDS_GetColumnIndex(&snapshot.dataset, renamed) == 0, "plot sees unsaved rename");
    require(disk.pages[0].columns[0][0] == "3", "plot does not save document");
    const auto arguments = readFile(capture + ".args").split('\n');
    require(arguments.contains("-col=Renamed"), "plot arguments use current column name");
    QString snapshotFile;
    for (const QByteArray &argument : arguments)
      if (argument.endsWith("plot.sdds"))
        snapshotFile = QString::fromUtf8(argument);
    require(!snapshotFile.isEmpty(), "plot names its snapshot");
    checkSave(!QFileInfo::exists(QFileInfo(snapshotFile).path()), "a finished plot removes its snapshot directory");

    {
      SDDSEditor invalid;
      setup(invalid);
      require(replaceSharedLayoutString(&invalid.dataset.layout.column_definition[0].format_string,
                                        &invalid.dataset.original_layout.column_definition[0].format_string,
                                        "%s"), "install a format that cannot be written");
      invalid.plotColumn(0);
      checkSave(invalid.findChildren<QProcess *>().isEmpty(), "a document that cannot be written starts no plot helper");
    }
    qputenv("PATH", oldPath);
    qunsetenv("SDDSEDITOR_PLOT_CAPTURE");
    fprintf(stdout, "PASS plotting unsaved snapshot and its lifetime\n");
  }

  /** A live viewer owns the snapshot; either helper's failures are visible. */
  static void plotLifecycle(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    const QByteArray oldPath = qgetenv("PATH");
    auto useProbeDirectory = [](const QString &directory) {
      QString path = directory;
#ifdef Q_OS_WIN
      // The probe needs the Qt runtime even when installed plot tools are hidden.
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      path += QDir::listSeparator() + QLibraryInfo::path(QLibraryInfo::BinariesPath);
#else
      path += QDir::listSeparator() + QLibraryInfo::location(QLibraryInfo::BinariesPath);
#endif
#endif
      qputenv("PATH", QFile::encodeName(path));
    };
    useProbeDirectory(QCoreApplication::applicationDirPath() + "/test-bin");
    const QString capture = root + "/plot-lifetime.sdds";
    qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
    qputenv("SDDSEDITOR_PLOT_VIEWER_HOLD", "1");
    auto wait = [&](const std::function<bool()> &ready) {
      QElapsedTimer timer;
      timer.start();
      while (!ready() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      }
      require(ready(), "plot helper completes within timeout");
    };
    editor.plotColumn(0);
    wait([&]() { return QFileInfo(capture + ".viewer").size() > 0; });
    auto snapshotPath = [](const QJsonArray &command) {
      for (const auto &arg : command)
        if (arg.toString().endsWith("plot.sdds"))
          return arg.toString();
      return QString();
    };
    const auto command = QJsonDocument::fromJson(readFile(capture + ".viewer")).array();
    const QString snapshot = snapshotPath(command);
    require(!snapshot.isEmpty() && QFileInfo::exists(snapshot), "snapshot survives renderer exit while viewer remains open");
    require(command.contains(QJsonValue("-device=qt")), "editor explicitly selects the interactive Qt device");
    putFile(capture + ".release", "release");
    wait([&]() { return editor.findChildren<QProcess *>().isEmpty(); });
    require(!QFileInfo::exists(snapshot), "viewer exit cleans the snapshot");

    const QString closingCapture = root + "/plot-editor-closes.sdds";
    qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(closingCapture));
    QString closingSnapshot;
    {
      SDDSEditor closing;
      setup(closing);
      closing.plotColumn(0);
      wait([&]() { return QFileInfo(closingCapture + ".viewer").size() > 0; });
      closingSnapshot = snapshotPath(QJsonDocument::fromJson(readFile(closingCapture + ".viewer")).array());
      require(!closingSnapshot.isEmpty() && QFileInfo::exists(closingSnapshot), "snapshot exists with the viewer still running");
    }
    require(!QFileInfo::exists(QFileInfo(closingSnapshot).path()), "closing the editor stops the viewer and removes its snapshot");
    qunsetenv("SDDSEDITOR_PLOT_VIEWER_HOLD");
    for (const QByteArray &failure : {QByteArray("SDDSEDITOR_PLOT_RENDER_FAIL"), QByteArray("SDDSEDITOR_PLOT_VIEWER_FAIL")}) {
      const QString failedCapture = root + "/" + QString::fromLatin1(failure) + ".sdds";
      qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(failedCapture));
      qputenv(failure.constData(), "1");
      editor.plotColumn(0);
      wait([&]() { return editor.findChildren<QProcess *>().isEmpty(); });
      require(editor.consoleEdit->toPlainText().contains(failure.contains("RENDER") ? "renderer regression failure" : "viewer regression failure"),
              "plot helper nonzero exit includes its diagnostic in Messages");
      qunsetenv(failure.constData());
    }

    auto checkDefaultDevice = [&](const QString &capture) {
      qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
      QString fallbackSnapshot;
      {
        SDDSEditor fallback;
        setup(fallback);
        fallback.plotColumn(0);
        wait([&]() { return fallback.findChildren<QProcess *>().isEmpty(); });
        for (const QByteArray &arg : readFile(capture + ".args").split('\n')) {
          require(!arg.startsWith("-device=") && !arg.startsWith("-output="), "sddsplot chooses its default device");
          if (arg.endsWith("plot.sdds"))
            fallbackSnapshot = QString::fromUtf8(arg);
        }
        require(!fallbackSnapshot.isEmpty() && QFileInfo::exists(fallbackSnapshot), "default viewer keeps its snapshot after sddsplot exits");
      }
      require(!QFileInfo::exists(QFileInfo(fallbackSnapshot).path()), "closing the editor cleans up the default viewer snapshot");
    };

    const QString legacyCapture = root + "/plot-legacy-viewer.sdds";
    qputenv("SDDSEDITOR_PLOT_LEGACY_VIEWER", "1");
    checkDefaultDevice(legacyCapture);
    require(QFileInfo::exists(legacyCapture + ".qt.args"), "an older viewer falls back after the command-file launch");
    qunsetenv("SDDSEDITOR_PLOT_LEGACY_VIEWER");

    for (const char *variable : {"SDDS_DEVICE", "MPL_DEVICE"}) {
      qputenv(variable, "motif");
      const QString configuredCapture = root + "/plot-" + QString::fromLatin1(variable) + ".sdds";
      checkDefaultDevice(configuredCapture);
      require(!QFileInfo::exists(configuredCapture + ".viewer"), "an explicit device setting bypasses the direct Qt viewer launch");
      qunsetenv(variable);
    }

    // Model a standard Windows install with sddsplot and its default viewer.
    const QString rendererOnly = root + "/plot-renderer-only";
    require(QDir().mkpath(rendererOnly), "create renderer-only helper directory");
    QString rendererName = "sddsplot";
#ifdef Q_OS_WIN
    rendererName += ".exe";
#endif
    require(QFile::copy(QCoreApplication::applicationDirPath() + "/test-bin/" + rendererName,
                        rendererOnly + "/" + rendererName), "install renderer probe without mpl_qt");
    useProbeDirectory(rendererOnly);
    checkDefaultDevice(root + "/plot-default-device.sdds");

    qputenv("PATH", "");
    editor.plotColumn(0);
    require(editor.consoleEdit->toPlainText().contains("Plot requires sddsplot beside the editor or on PATH"), "missing sddsplot produces a useful message");
    require(editor.findChildren<QProcess *>().isEmpty(), "missing sddsplot starts no process");
    qputenv("PATH", oldPath);
    qunsetenv("SDDSEDITOR_PLOT_CAPTURE");
    fprintf(stdout, "PASS plot viewer lifetime, legacy viewer fallback, configured devices and helper diagnostics\n");
  }

  /** Plot toolbar follows the active table; arrays retain their shapes and pending edits. */
  static void plotArrays(const QString &root) {
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(QCoreApplication::applicationDirPath() + "/test-bin") +
                       QDir::listSeparator().toLatin1() + oldPath);
    for (const QVector<int> &shape : QVector<QVector<int>>{{4}, {2, 2}, {1, 2, 2}}) {
      SDDSEditor editor;
      setup(editor);
      auto &definition = editor.dataset.layout.array_definition[0];
      require(replaceSharedLayoutString(&definition.name, &editor.dataset.original_layout.array_definition[0].name,
                                        "A[0]", false), "rename plotted array");
      require(resyncSortedIndexName(editor.dataset.layout.array_index, 1, 0, definition.name), "update array name index");
      definition.type = SDDS_LONGDOUBLE;
      definition.dimensions = shape.size();
      require(SDDS_DefineColumn(&editor.dataset, "Time", nullptr, nullptr, nullptr,
                                nullptr, SDDS_DOUBLE, 0) >= 0, "define array plot time column");
      require(SDDS_SaveLayout(&editor.dataset), "save array plot layout");
      editor.pages[0].columns.append({"100", "200", "300"});
      editor.pages[0].arrays[0].dims = shape;
      editor.pages.append(editor.pages[0]);
      editor.pages[1].arrays[0].values = {"50", "60", "70", "80"};
      editor.populateModels();
      editor.binaryBtn->setChecked(true);
      editor.show();
      editor.activateWindow();
      QCoreApplication::processEvents();
      clickCell(editor.columnView, editor.columnModel->index(0, 0));
      clickCell(editor.arrayView, editor.arrayModel->index(0, 0));
      QLineEdit *cell = editor.arrayView->viewport()->findChild<QLineEdit *>();
      require(cell && !cell->isHidden(), "array plot has a pending cell edit");
      cell->setText("123.5");
      auto capturePlot = [&](const QString &route, const QByteArray &option, const std::function<void()> &launch) {
        const QString capture = root + QString("/array-plot-%1-%2.sdds").arg(shape.size()).arg(route);
        qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
        launch();
        QElapsedTimer timer;
        timer.start();
        while (!editor.findChildren<QProcess *>().isEmpty() && timer.elapsed() < 10000) {
          QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
          QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        require(QFileInfo::exists(capture), "array plotting launches the snapshot probe");
        const auto arguments = readFile(capture + ".args").split('\n');
        require(arguments.contains(option), "Plot targets the active array or column with its literal name");
        if (option.startsWith("-arraynames="))
          require(!arguments.contains("-tick=xtime"), "array Plot ignores an unrelated Time column");
        SDDSEditor snapshot;
        require(snapshot.loadFile(capture), "read array plot snapshot");
        require(snapshot.pages.size() == 2 && snapshot.pages[0].arrays[0].dims == shape &&
                    snapshot.pages[0].arrays[0].values[0] == "123.5" &&
                    snapshot.pages[1].arrays[0].values == editor.pages[1].arrays[0].values,
                "array Plot preserves multidimensional shapes, all pages and pending edits");
        require(editor.dirty && editor.currentFilename.isEmpty() && editor.binaryBtn->isChecked(),
                "array Plot preserves unsaved state and binary save choice");
        require(QFileInfo(capture + ".viewer").size() > 0, "array plot reaches the viewer");
      };
      QWidget *plotButton = editor.mainToolBar->widgetForAction(editor.plotAction);
      require(plotButton, "Plot has a toolbar button");
      capturePlot("toolbar", "-arraynames=A\\[0\\]", [&]() { QTest::mouseClick(plotButton, Qt::LeftButton); });
      // Reading the captured file uses another editor; restore the source window
      // before sending synthetic input, as a native click would activate it.
      editor.activateWindow();
      QCoreApplication::processEvents();
      clickCell(editor.columnView, editor.columnModel->index(0, 0));
      require(editor.lastCellView == editor.columnView, "column focus updates the plot target despite an unchanged cursor");
      capturePlot("column", "-col=Time,X", [&]() { QTest::mouseClick(plotButton, Qt::LeftButton); });
      // Both tables retain a current cell; changing focus must still change Plot's target.
      editor.activateWindow();
      QCoreApplication::processEvents();
      clickCell(editor.arrayView, editor.arrayModel->index(0, 0));
      capturePlot("return", "-arraynames=A\\[0\\]", [&]() { QTest::mouseClick(plotButton, Qt::LeftButton); });
      capturePlot("menu", "-arraynames=A\\[0\\]", [&]() {
        chooseMenuItem("Plot");
        editor.showArrayMenu(editor.arrayView, 0, editor.arrayView->mapToGlobal(QPoint(5, 5)));
      });
      editor.dirty = false;
    }
    qputenv("PATH", oldPath);
    qunsetenv("SDDSEDITOR_PLOT_CAPTURE");
    fprintf(stdout, "PASS array Plot toolbar, context menu, shapes, pending edits and focus switching\n");
  }

  /** Clearing columns is visible, preserves data, and restores all-column search. */
  static void clearColumnSelectionInteractions() {
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineColumn(&editor.dataset, "Y", nullptr, nullptr, nullptr,
                              nullptr, SDDS_LONG64, 0) >= 0, "define deselection test column");
    require(SDDS_SaveLayout(&editor.dataset), "save deselection test layout");
    editor.pages[0].columns.append({"100", "200", "300"});
    editor.populateModels();
    editor.show();
    editor.activateWindow();
    QCoreApplication::processEvents();
    QTableView *view = editor.columnView;
    QToolButton *clear = editor.findChild<QToolButton *>("clearColumnSelection");
    require(clear && clear->isVisible(), "Columns panel has a visible Clear selection button");
    QHeaderView *header = view->horizontalHeader();
    QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier,
                      QPoint(header->sectionViewportPosition(0) + header->sectionSize(0) / 2, header->height() / 2));
    require(view->selectionModel()->selectedIndexes().size() == 3, "header click selects a whole column");
    QTest::mouseClick(clear, Qt::LeftButton);
    require(!view->selectionModel()->hasSelection() && !view->currentIndex().isValid() &&
                editor.columnSearchColumns.isEmpty() && editor.lastColumnSelectionColumns.isEmpty(),
            "Clear selection removes column highlights, current cell and search scope");
    require(!editor.dirty && !editor.undoStack->canUndo(), "clearing column selection leaves data and undo unchanged");
    editor.columnSearchEdit->setText("200");
    editor.findInColumnPanel();
    require(view->currentIndex() == editor.columnModel->index(1, 1), "search after clearing reaches other columns");
    clickCell(view, editor.columnModel->index(0, 0));
    QLineEdit *cell = view->viewport()->findChild<QLineEdit *>();
    require(cell && !cell->isHidden(), "deselection test opens a cell editor");
    cell->setText("555");
    QTest::mouseClick(clear, Qt::LeftButton);
    require(editor.pages[0].columns[0][0] == "555" && !view->selectionModel()->hasSelection(),
            "Clear selection commits pending cell edits");
    require(editor.undoStack->count() == 1, "Clear selection adds only the pending edit to Undo");
    editor.undoStack->undo();
    clickCell(view, editor.columnModel->index(0, 0));
    cell = nullptr;
    for (QLineEdit *candidate : view->viewport()->findChildren<QLineEdit *>())
      if (!candidate->isHidden())
        cell = candidate;
    require(cell && !cell->isHidden(), "Escape test opens a cell editor");
    cell->setText("777");
    QTest::keyClick(cell, Qt::Key_Escape);
    QCoreApplication::processEvents();
    require(editor.pages[0].columns[0][0] == "3" && view->selectionModel()->hasSelection(),
            "first Escape cancels editing and keeps the cell selected");
    QTest::keyClick(view, Qt::Key_Escape);
    require(!view->selectionModel()->hasSelection() && !view->currentIndex().isValid() &&
                editor.columnSearchColumns.isEmpty(), "Escape in the table clears column selection and search scope");
    editor.dirty = false;
    fprintf(stdout, "PASS column deselection button, Escape, pending edits and all-column search\n");
  }

  /** Plot and ASCII saves must work with longdouble fields without a binary-read override. */
  static void plotLongDouble(const QString &root) {
    const bool modeWasSet = qEnvironmentVariableIsSet("SDDS_LONGDOUBLE_64BITS");
    const QByteArray originalMode = qgetenv("SDDS_LONGDOUBLE_64BITS");
    qunsetenv("SDDS_LONGDOUBLE_64BITS");
    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(QCoreApplication::applicationDirPath() + "/test-bin") +
                       QDir::listSeparator().toLatin1() + oldPath);
    int failures = 0;
    auto check = [&](bool condition, const char *name) {
      fprintf(stdout, "%s %s\n", condition ? "PASS" : "FAIL", name);
      failures += !condition;
    };
    for (bool longDoubleColumn : {false, true}) {
      for (bool binarySave : {false, true}) {
        SDDSEditor editor;
        setup(editor);
        editor.dataset.layout.array_definition[0].type = SDDS_LONGDOUBLE;
        if (longDoubleColumn)
          editor.dataset.layout.column_definition[0].type = SDDS_LONGDOUBLE;
        require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr,
                                     nullptr, SDDS_LONGDOUBLE, nullptr) >= 0, "define longdouble plot parameter");
        require(SDDS_SaveLayout(&editor.dataset), "save longdouble plot layout");
        const QString precise = longDoubleToText(std::nextafter(1.0L, 2.0L));
        editor.pages[0].parameters = {precise};
        editor.pages[0].arrays[0].values = {precise, "20", "30", "40"};
        if (longDoubleColumn)
          editor.pages[0].columns[0][0] = precise;
        editor.populateModels();
        editor.asciiBtn->setChecked(!binarySave);
        editor.binaryBtn->setChecked(binarySave);
        editor.markDirty();
        const QString capture = root + QString("/plot-longdouble-%1-%2.sdds").arg(longDoubleColumn).arg(binarySave);
        qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
        editor.plotColumn(0);
        QElapsedTimer timer;
        timer.start();
        while (!editor.findChildren<QProcess *>().isEmpty() && timer.elapsed() < 10000) {
          QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
          QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
        check(QFileInfo::exists(capture), "Plot writes a snapshot with longdouble parameters, arrays and columns");
        check(!qEnvironmentVariableIsSet("SDDS_LONGDOUBLE_64BITS"), "Plot preserves the default 80-bit binary-read mode");
        check(editor.dirty && editor.binaryBtn->isChecked() == binarySave,
              "Plot preserves unsaved state and the document's selected save format");
        if (QFileInfo::exists(capture)) {
          SDDSEditor loaded;
          require(loaded.loadFile(capture), "read longdouble plot snapshot without an environment override");
          check(loaded.dataset.layout.data_mode.mode == SDDS_ASCII &&
                    loaded.pages[0].parameters == editor.pages[0].parameters &&
                    loaded.pages[0].columns == editor.pages[0].columns &&
                    loaded.pages[0].arrays[0].values == editor.pages[0].arrays[0].values,
                "ASCII plot snapshot preserves every longdouble value");
          check(loaded.dataset.layout.parameter_definition[0].type == SDDS_LONGDOUBLE &&
                    loaded.dataset.layout.array_definition[0].type == SDDS_LONGDOUBLE &&
                    loaded.dataset.layout.column_definition[0].type == editor.dataset.layout.column_definition[0].type,
                "Plot preserves longdouble definitions");
        }
        editor.asciiBtn->setChecked(true);
        editor.binaryBtn->setChecked(false);
        const QString save = root + QString("/save-longdouble-%1-%2.sdds").arg(longDoubleColumn).arg(binarySave);
        check(editor.writeFile(save), "ASCII Save accepts native longdouble values without a binary-read override");
        check(!qEnvironmentVariableIsSet("SDDS_LONGDOUBLE_64BITS"), "ASCII Save restores the default binary-read mode");
        editor.dirty = false;
      }
    }
    qputenv("PATH", oldPath);
    qunsetenv("SDDSEDITOR_PLOT_CAPTURE");
    if (modeWasSet)
      qputenv("SDDS_LONGDOUBLE_64BITS", originalMode);
    require(failures == 0, "longdouble Plot and ASCII Save regressions");
  }

  /** Regressions found in the code review: parsing, undo, export, resize, sort, filters. */
  static void reviewFixes(const QString &root) {
    ExpressionContext ctx = {};
    long double value = 0;
    require(evaluateExpressionText("-2^2", ctx, &value) && value == -4.0L, "power binds tighter than unary minus");
    require(evaluateExpressionText("2^-1", ctx, &value) && value == 0.5L, "negative exponent");
    require(evaluateExpressionText("2^3^2", ctx, &value) && value == 512.0L, "power is right associative");
    require(evaluateExpressionText("-3*2", ctx, &value) && value == -6.0L, "leading minus still works");

    const double tenth = 0.1;
    const float tenthF = 0.1f;
    require(sddsValueToString(&tenth, 0, SDDS_DOUBLE) == "0.1", "doubles load as shortest exact text");
    require(sddsValueToString(&tenthF, 0, SDDS_FLOAT) == "0.1", "floats load as shortest exact text");
    require(QString("0.1").toDouble() == tenth && canonicalizeForDisplay("0.10000000000000001", SDDS_DOUBLE) == "0.1",
            "display canonicalization is shortest and exact");

    // The save format is not part of structural undo.
    {
      SDDSEditor editor;
      setup(editor);
      editor.binaryBtn->setChecked(true);
      acceptDialog("Insert Rows", [](QDialog *) {});
      editor.insertColumnRows();
      editor.undoStack->undo();
      require(editor.binaryBtn->isChecked() && !editor.asciiBtn->isChecked(), "undo keeps the binary save choice");
    }

    // HDF object names may not contain '/'.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineParameter(&editor.dataset, "dnux/dp", nullptr, nullptr, nullptr,
                                   nullptr, SDDS_DOUBLE, nullptr) >= 0, "define slash parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save slash layout");
      editor.pages[0].parameters = {"2.5"};
      editor.populateModels();
      const QString path = root + "/slash.h5";
      require(editor.writeHDF(path), "export names containing '/' to HDF");
      hid_t file = H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
      require(file >= 0, "reopen HDF export");
      require(H5Lexists(file, "/page1/parameters/dnux%2Fdp", H5P_DEFAULT) > 0, "slash is percent-encoded");
      H5Fclose(file);
    }

    // Resizing keeps elements at their coordinates.
    {
      SDDSEditor editor;
      setup(editor);
      acceptDialog("Resize Array", [](QDialog *dialog) {
        const auto boxes = dialog->findChildren<QSpinBox *>();
        require(boxes.size() == 2, "two dimension boxes");
        boxes[0]->setValue(2);
        boxes[1]->setValue(3);
      });
      editor.resizeArray(0);
      require(editor.pages[0].arrays[0].values == QVector<QString>({"10", "20", "", "30", "40", ""}),
              "growing the last dimension keeps rows aligned");
    }

    // NaN sorts last in both directions.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "D", nullptr, nullptr, nullptr, nullptr, SDDS_DOUBLE, 0) >= 0,
              "define double column");
      require(SDDS_SaveLayout(&editor.dataset), "save double column");
      editor.pages[0].columns = {{"1", "2", "3", "4"}, {"3", "nan", "1", "2"}};
      editor.populateModels();
      editor.sortColumn(1, Qt::AscendingOrder);
      require(editor.pages[0].columns[1] == QVector<QString>({"1", "2", "3", "nan"}), "ascending sort puts NaN last");
      editor.sortColumn(1, Qt::DescendingOrder);
      require(editor.pages[0].columns[1] == QVector<QString>({"3", "2", "1", "nan"}), "descending sort puts NaN last");
    }

    // Edits never reach rows hidden by the row filter.
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      QCoreApplication::processEvents();
      editor.rowFilterExpression = "X!=1";
      editor.rowFilterActive = true;
      editor.refreshColumnRowFilter(false);
      require(editor.columnView->isRowHidden(1), "filter hides the middle row");
      editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
      QApplication::clipboard()->setText("7\n8");
      editor.paste();
      require(editor.pages[0].columns[0] == QVector<QString>({"7", "1", "8"}), "paste skips hidden rows");
      editor.columnView->selectionModel()->select(
          QItemSelection(editor.columnModel->index(0, 0), editor.columnModel->index(2, 0)),
          QItemSelectionModel::ClearAndSelect);
      editor.deleteColumnRows();
      require(editor.pages[0].columns[0] == QVector<QString>({"1"}), "deleting rows keeps hidden rows");
    }

    // A fixed value must match the parameter type.
    {
      SDDSEditor editor;
      setup(editor);
      acceptDialog("New Parameter", [](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        fields[0]->setText("Bad");
        fields[5]->setText("abc");
        for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
          if (button->text() == "long")
            button->setChecked(true);
      });
      editor.insertParameter();
      require(editor.dataset.layout.n_parameters == 0, "invalid fixed value is rejected");
    }

    // Columns without rows can still have their attributes edited.
    {
      SDDSEditor editor;
      setup(editor);
      editor.pages[0].columns[0].clear();
      editor.populateModels();
      require(editor.columnModel->rowCount() == 0, "column has no rows");
      acceptDialog("Column Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("mm");
      });
      editor.editColumnAttributesAt(0);
      require(QString(editor.dataset.layout.column_definition[0].units) == "mm", "zero-row column attributes");
    }
    fprintf(stdout, "PASS review fixes: expressions, number text, undo format, HDF names, resize, sort, filters\n");
  }

  /** Pasting a non-contiguous copy leaves cells that were not selected unchanged. */
  static void sparseClipboard() {
    SDDSEditor editor;
    setup(editor);
    editor.show();
    editor.activateWindow();
    editor.columnView->setFocus();
    QCoreApplication::processEvents();
    require(QApplication::focusWidget() == editor.columnView, "column table has focus for clipboard test");
    QItemSelectionModel *selection = editor.columnView->selectionModel();
    selection->clearSelection();
    selection->select(editor.columnModel->index(0, 0), QItemSelectionModel::Select);
    selection->select(editor.columnModel->index(2, 0), QItemSelectionModel::Select);
    editor.copy();
    require(QApplication::clipboard()->text() == "3\n\n2", "sparse copy keeps a text gap for other programs");
    editor.pages[0].columns[0] = {"7", "8", "9"};
    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    editor.paste();
    require(editor.pages[0].columns[0] == QVector<QString>({"3", "8", "2"}),
            "sparse paste leaves unselected cells unchanged");
    editor.undoStack->undo();
    require(editor.pages[0].columns[0] == QVector<QString>({"7", "8", "9"}), "sparse paste is one undo step");
    QApplication::clipboard()->setText("5\n\n6");
    editor.paste();
    require(editor.pages[0].columns[0] == QVector<QString>({"5", "", "6"}),
            "external text still pastes empty fields");

    editor.openArrayViewer(0);
    ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
    ArraySliceModel *grid = viewer->sliceModel();
    QItemSelectionModel *gridSelection = viewer->table()->selectionModel();
    gridSelection->clearSelection();
    gridSelection->select(grid->index(0, 0), QItemSelectionModel::Select);
    gridSelection->select(grid->index(1, 1), QItemSelectionModel::Select);
    viewer->copySelection(false);
    const QString copied = QApplication::clipboard()->text();
    require(copied == "10\t\n\t40", "array viewer sparse copy text");
    editor.pages[0].arrays[0].values = {"1", "2", "3", "4"};
    viewer->table()->setCurrentIndex(grid->index(0, 0));
    require(viewer->pasteText(copied), "array viewer sparse paste");
    require(editor.pages[0].arrays[0].values == QVector<QString>({"10", "2", "3", "40"}),
            "array viewer sparse paste leaves unselected cells unchanged");
    fprintf(stdout, "PASS sparse copy and paste\n");
  }

  /** Send ordinary table mouse events, including the platform's additive-selection modifier. */
  static void clickCell(QTableView *view, const QModelIndex &index,
                        Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                        Qt::MouseButton button = Qt::LeftButton) {
    view->setFocus();
    view->scrollTo(index);
    QCoreApplication::processEvents();
    QWidget *viewport = view->viewport();
    const QPoint pos = view->visualRect(index).center();
    require(viewport->rect().contains(pos), "mouse test cell is visible");
    // QTest updates Qt's global modifier state as native input does. Plain
    // sendEvent misses that state when Qt 6 updates its range-selection anchor.
    QTest::mouseClick(viewport, button, modifiers, pos);
    QCoreApplication::processEvents();
  }

  /** Send the native Copy/Paste key sequence to the actual focused widget. */
  static void clipboardShortcut(QKeySequence::StandardKey command) {
    const QKeySequence sequence(command);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const int combined = sequence[0].toCombined();
#else
    const int combined = sequence[0];
#endif
    QWidget *target = QApplication::focusWidget();
    require(target, "clipboard shortcut has a focused widget");
    const int key = combined & ~int(Qt::KeyboardModifierMask);
    QKeyEvent press(QEvent::KeyPress, key, Qt::KeyboardModifiers(combined & int(Qt::KeyboardModifierMask)));
    QApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(QApplication::focusWidget(), &release);
    QCoreApplication::processEvents();
  }

  /** Send the second press in a double-click to the table's actual field. */
  static void doubleClickCell(QTableView *view, const QModelIndex &index) {
    clickCell(view, index);
    QWidget *viewport = view->viewport();
    const QPoint pos = view->visualRect(index).center();
    QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(pos), QPointF(viewport->mapToGlobal(pos)),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &doubleClick);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pos), QPointF(viewport->mapToGlobal(pos)),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &release);
    QCoreApplication::processEvents();
  }

  /** Exercise sparse clipboard operations through mouse selection and keyboard shortcuts. */
  static void everydayMouseInteractions() {
    int failures = 0;
    auto check = [&](bool condition, const char *name) {
      fprintf(stdout, "%s %s\n", condition ? "PASS" : "FAIL", name);
      failures += !condition;
    };
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "Y", nullptr, nullptr, nullptr,
                                nullptr, SDDS_LONG64, 0) >= 0, "define mouse test column");
      require(SDDS_SaveLayout(&editor.dataset), "save mouse test columns");
      editor.pages[0].columns.append({"4", "5", "6"});
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      QCoreApplication::processEvents();
      QTableView *view = editor.columnView;
      clickCell(view, editor.columnModel->index(0, 0));
      check(view->viewport()->findChild<QLineEdit *>() != nullptr, "single click opens a column editor");
      clickCell(view, editor.columnModel->index(2, 1), Qt::ControlModifier);
      check(view->selectionModel()->selectedIndexes().size() == 2,
            "additive mouse clicks select disconnected column cells");
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "3\t\n\t\n\t6",
            "keyboard copy preserves disconnected column coordinates");
      editor.pages[0].columns = {{"7", "8", "9"}, {"10", "11", "12"}};
      clickCell(view, editor.columnModel->index(0, 0));
      clipboardShortcut(QKeySequence::Paste);
      check(editor.pages[0].columns == QVector<QVector<QString>>({{"3", "8", "9"}, {"10", "11", "6"}}),
            "keyboard sparse paste from an active editor preserves column gaps");
      editor.undoStack->undo();
      check(editor.pages[0].columns == QVector<QVector<QString>>({{"7", "8", "9"}, {"10", "11", "12"}}),
            "mouse-selected sparse paste is one undo step");
      clickCell(view, editor.columnModel->index(0, 0));
      clickCell(view, editor.columnModel->index(2, 1), Qt::ShiftModifier);
      check(view->selectionModel()->selectedIndexes().size() == 6,
            "shift click selects the column rectangle");
      clickCell(view, editor.columnModel->index(0, 0), Qt::NoModifier, Qt::RightButton);
      check(view->selectionModel()->selectedIndexes().size() == 6,
            "right click on a selected column cell preserves selection");

      // Drag without releasing on the first cell must select, rather than start editing.
      static_cast<SingleClickEditTableView *>(view)->finishEditing();
      QWidget *viewport = view->viewport();
      const QPoint start = view->visualRect(editor.columnModel->index(0, 0)).center();
      const QPoint end = view->visualRect(editor.columnModel->index(2, 1)).center();
      QMouseEvent press(QEvent::MouseButtonPress, QPointF(start), QPointF(viewport->mapToGlobal(start)),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(viewport, &press);
      QMouseEvent move(QEvent::MouseMove, QPointF(end), QPointF(viewport->mapToGlobal(end)),
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(viewport, &move);
      QMouseEvent release(QEvent::MouseButtonRelease, QPointF(end), QPointF(viewport->mapToGlobal(end)),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(viewport, &release);
      QCoreApplication::processEvents();
      check(view->selectionModel()->selectedIndexes().size() == 6,
            "mouse drag selects a column rectangle");
      bool editing = false;
      for (QLineEdit *cell : viewport->findChildren<QLineEdit *>())
        editing |= !cell->isHidden();
      check(!editing, "drag selection does not open a cell editor");

      view->setRowHidden(1, true);
      clickCell(view, editor.columnModel->index(0, 0));
      clickCell(view, editor.columnModel->index(2, 0), Qt::ControlModifier);
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "7\n9", "mouse copy skips filtered column rows");
      editor.pages[0].columns[0] = {"40", "50", "60"};
      clickCell(view, editor.columnModel->index(0, 0));
      clipboardShortcut(QKeySequence::Paste);
      check(editor.pages[0].columns[0] == QVector<QString>({"7", "50", "9"}),
            "keyboard paste skips filtered column rows");
      editor.undoStack->undo();
      view->setRowHidden(1, false);

      clickCell(editor.arrayView, editor.arrayModel->index(0, 0));
      clickCell(editor.arrayView, editor.arrayModel->index(3, 0), Qt::ControlModifier);
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "10\n\n\n40", "main array panel copies disconnected cells");
      editor.pages[0].arrays[0].values = {"1", "2", "3", "4"};
      clickCell(editor.arrayView, editor.arrayModel->index(0, 0));
      clipboardShortcut(QKeySequence::Paste);
      check(editor.pages[0].arrays[0].values == QVector<QString>({"10", "2", "3", "40"}),
            "main array panel sparse keyboard paste preserves gaps");
      editor.undoStack->undo();
      editor.pages[0].arrays[0].values = {"10", "20", "30", "40"};
      editor.openArrayViewer(0);
      auto *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->activateWindow();
      QCoreApplication::processEvents();
      clickCell(viewer->table(), viewer->sliceModel()->index(0, 0));
      clickCell(viewer->table(), viewer->sliceModel()->index(1, 1), Qt::ControlModifier);
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "10\t\n\t40",
            "mouse-selected array cells copy with gaps");
      editor.pages[0].arrays[0].values = {"1", "2", "3", "4"};
      clickCell(viewer->table(), viewer->sliceModel()->index(0, 0));
      clipboardShortcut(QKeySequence::Paste);
      check(editor.pages[0].arrays[0].values == QVector<QString>({"10", "2", "3", "40"}),
            "keyboard paste of mouse-selected array cells preserves gaps");
      editor.dirty = false;
    }
    {
      SDDSEditor editor;
      setup(editor);
      for (int i = 0; i < 12; ++i)
        require(SDDS_DefineParameter(&editor.dataset, qPrintable(QString("P%1").arg(i)), nullptr,
                                     "m", "Description", nullptr, SDDS_LONG, nullptr) >= 0,
                "define mouse test parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save mouse test parameters");
      for (int i = 0; i < 12; ++i)
        editor.pages[0].parameters.append(QString::number(i));
      editor.populateModels();
      editor.resize(1600, 900);
      editor.show();
      editor.activateWindow();
      QCoreApplication::processEvents();
      require(editor.paramGrid->groupCount() > 1, "mouse test parameters wrap into groups");
      QTableView *view = editor.paramView;
      auto sparseSelect = [&]() {
        clickCell(view, editor.parameterValueCell(1));
        clickCell(view, editor.parameterValueCell(10), Qt::ControlModifier);
      };
      sparseSelect();
      check(editor.selectedParameterRows() == QSet<int>({1, 10}),
            "additive mouse clicks select disconnected parameters across groups");
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "1\n\n\n\n\n\n\n\n\n10",
            "sparse parameter copy follows file order across groups");
      editor.pages[0].parameters.fill("100");
      clickCell(view, editor.parameterValueCell(0));
      clipboardShortcut(QKeySequence::Paste);
      QVector<QString> expected(12, "100");
      expected[0] = "1";
      expected[9] = "10";
      check(editor.pages[0].parameters == expected,
            "keyboard sparse parameter paste preserves gaps across groups");
      editor.undoStack->undo();
      check(editor.pages[0].parameters == QVector<QString>(12, "100"),
            "sparse parameter paste undoes as one step");
      sparseSelect();
      clickCell(view, editor.parameterValueCell(1), Qt::NoModifier, Qt::RightButton);
      check(editor.selectedParameterRows() == QSet<int>({1, 10}),
            "right click on a selected parameter value preserves selection");
      clickCell(view, editor.paramGrid->cellFor(1, ParameterGridModel::NameField), Qt::NoModifier, Qt::RightButton);
      check(editor.selectedParameterRows() == QSet<int>({1, 10}),
            "right click on a selected parameter name preserves selection");
      sparseSelect();
      clickCell(view, editor.paramGrid->cellFor(4, ParameterGridModel::NameField), Qt::ControlModifier);
      check(editor.selectedParameterRows() == QSet<int>({1, 4, 10}),
            "additive click on a parameter name extends selection");
      clickCell(view, editor.paramGrid->cellFor(4, ParameterGridModel::NameField));
      check(editor.selectedParameterRows() == QSet<int>({4}),
            "ordinary parameter name click selects its value");
      clipboardShortcut(QKeySequence::Copy);
      check(QApplication::clipboard()->text() == "100", "copy after a parameter name click copies its value");
      for (int field : {ParameterGridModel::TypeField, ParameterGridModel::UnitsField,
                        ParameterGridModel::DescriptionField}) {
        sparseSelect();
        clickCell(view, editor.paramGrid->cellFor(4, field), Qt::ControlModifier);
        check(editor.selectedParameterRows() == QSet<int>({1, 4, 10}),
              "additive metadata click extends the parameter value selection");
      }
      clickCell(view, editor.paramGrid->cellFor(0, ParameterGridModel::NameField));
      clickCell(view, editor.paramGrid->cellFor(2, ParameterGridModel::NameField), Qt::ShiftModifier);
      if (editor.selectedParameterRows() != QSet<int>({0, 1, 2})) {
        QStringList selected;
        for (int row : editor.selectedParameterRows())
          selected << QString::number(row);
        fprintf(stdout, "Shift-click parameter selection: %s\n", qPrintable(selected.join(",")));
      }
      check(editor.selectedParameterRows() == QSet<int>({0, 1, 2}),
            "shift click on parameter names selects their values");
      bool attributesOpened = false;
      acceptDialogWhenShown("Parameter Attributes", [&](QDialog *dialog) {
        attributesOpened = true;
        require(dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly).first()->text() == "P4",
                "double click opens the clicked parameter's attributes");
      });
      doubleClickCell(view, editor.paramGrid->cellFor(4, ParameterGridModel::NameField));
      check(attributesOpened, "parameter name double click opens attributes");
      bool typeOpened = false;
      acceptDialogWhenShown("Parameter Type", [&](QDialog *) { typeOpened = true; });
      doubleClickCell(view, editor.paramGrid->cellFor(4, ParameterGridModel::TypeField));
      check(typeOpened, "parameter type double click opens the type dialog");
      sparseSelect();
      QModelIndex name = editor.paramGrid->cellFor(1, ParameterGridModel::NameField);
      clickCell(view, name, Qt::NoModifier, Qt::RightButton);
      chooseMenuItem("Move Up");
      editor.parameterCellMenuRequested(view->visualRect(name).center());
      check(QString(editor.dataset.layout.parameter_definition[0].name) == "P1" &&
                QString(editor.dataset.layout.parameter_definition[9].name) == "P10",
            "right click on a name moves both disconnected selected parameters");
      editor.undoStack->undo();
      sparseSelect();
      name = editor.paramGrid->cellFor(1, ParameterGridModel::NameField);
      clickCell(view, name, Qt::NoModifier, Qt::RightButton);
      chooseMenuItem("Delete");
      editor.parameterCellMenuRequested(view->visualRect(name).center());
      check(editor.dataset.layout.n_parameters == 10 &&
                SDDS_GetParameterIndex(&editor.dataset, const_cast<char *>("P1")) < 0 &&
                SDDS_GetParameterIndex(&editor.dataset, const_cast<char *>("P10")) < 0,
            "right click on a name deletes both disconnected selected parameters");
      editor.undoStack->undo();
      check(editor.dataset.layout.n_parameters == 12, "parameter context-menu delete is undoable");
      editor.dirty = false;
    }
    require(failures == 0, "everyday mouse and clipboard regressions");
  }

  /** Parameters wrap into side-by-side groups while editing tools keep parameter order. */
  static void parameterGrid(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    for (int i = 0; i < 12; ++i)
      require(SDDS_DefineParameter(&editor.dataset, qPrintable(QString("P%1").arg(i)), nullptr, nullptr, nullptr,
                                   nullptr, i % 3 == 2 ? SDDS_STRING : SDDS_LONG, nullptr) >= 0,
              "define grid parameter");
    require(SDDS_SaveLayout(&editor.dataset), "save grid layout");
    editor.pages[0].parameters.clear();
    for (int i = 0; i < 12; ++i)
      editor.pages[0].parameters.append(i % 3 == 2 ? QString("s%1").arg(i) : QString::number(i));
    editor.populateModels();
    editor.resize(1400, 800);
    editor.show();
    editor.activateWindow();
    QCoreApplication::processEvents();

    ParameterGridModel *grid = editor.paramGrid;
    require(grid->groupCount() > 1, "a wide panel wraps parameters into groups");
    const int per = grid->rowsPerGroup();
    require(per * grid->groupCount() >= 12 && per * (grid->groupCount() - 1) < 12,
            "groups hold every parameter once");
    for (int i = 0; i < 12; ++i) {
      const QModelIndex cell = editor.parameterValueCell(i);
      require(grid->parameterRow(cell) == i && cell.data().toString() == editor.pages[0].parameters[i],
              "grid cells map to their parameters");
      require(grid->mapFromSource(editor.paramModel->index(i, ParameterPageModel::ValueColumn)) == cell,
              "parameter values map back to their grid cells");
    }
    require(!(grid->flags(grid->cellFor(0, ParameterGridModel::NameField)) & Qt::ItemIsSelectable),
            "parameter names are not selectable cells");
    require(editor.paramView->rowHeight(0) * per + editor.paramView->horizontalHeader()->height() <=
                editor.paramView->height(),
            "the compact parameter panel shows every grid row");
    editor.grab().save(root + "/parameter-grid.png");

    // Copy and paste follow parameter order across the boundary between groups.
    editor.paramView->setFocus();
    QCoreApplication::processEvents();
    require(QApplication::focusWidget() == editor.paramView, "parameter grid has focus");
    QItemSelectionModel *selection = editor.paramView->selectionModel();
    selection->clearSelection();
    selection->select(editor.parameterValueCell(per - 1), QItemSelectionModel::Select);
    selection->select(editor.parameterValueCell(per), QItemSelectionModel::Select);
    editor.copy();
    require(QApplication::clipboard()->text() ==
                editor.pages[0].parameters[per - 1] + "\n" + editor.pages[0].parameters[per],
            "copying across groups lists parameters in order");
    const QVector<QString> original = editor.pages[0].parameters;
    QApplication::clipboard()->setText("100\n101");
    editor.paramView->setCurrentIndex(editor.parameterValueCell(per - 1));
    editor.paste();
    require(editor.pages[0].parameters[per - 1] == "100" && editor.pages[0].parameters[per] == "101",
            "paste fills successive parameters across groups");

    // Undo targets the same parameters after the grid reflows.
    const int groupsBefore = grid->groupCount();
    // Toolbar minimum widths and font metrics vary by platform. Constrain
    // the panel itself so the test always crosses a group boundary.
    const int maxWidth = editor.paramView->maximumWidth();
    editor.paramView->setMaximumWidth(260);
    editor.resize(760, 800);
    QCoreApplication::processEvents();
    require(grid->groupCount() < groupsBefore, "a narrower panel uses fewer groups");
    editor.undoStack->undo();
    require(editor.pages[0].parameters == original, "undo after reflow restores the pasted parameters");
    require(applyCellEditWithUndo(editor.undoStack, grid, editor.parameterValueCell(4), "44"),
            "edit through the grid");
    editor.paramView->setMaximumWidth(maxWidth);
    editor.resize(1400, 800);
    QCoreApplication::processEvents();
    require(grid->groupCount() == groupsBefore, "a widened panel restores its groups");
    editor.undoStack->undo();
    require(editor.pages[0].parameters[4] == "4", "grid edits undo by parameter after reflow");

    // Selection survives a reflow.
    selection->clearSelection();
    selection->select(editor.parameterValueCell(7), QItemSelectionModel::Select);
    editor.paramView->setMaximumWidth(260);
    editor.resize(760, 800);
    QCoreApplication::processEvents();
    require(grid->groupCount() < groupsBefore, "the selection test reflows the grid");
    require(editor.selectedParameterRows() == QSet<int>({7}), "reflow keeps the selected parameter");
    editor.paramView->setMaximumWidth(maxWidth);
    QCoreApplication::processEvents();

    // Move Up/Down replaces dragging row headers.
    editor.paramView->selectionModel()->clearSelection();
    editor.paramView->setCurrentIndex(editor.parameterValueCell(1));
    editor.moveParameters(1, -1);
    require(QString(editor.dataset.layout.parameter_definition[0].name) == "P1" &&
                editor.pages[0].parameters[0] == "1",
            "move up reorders definitions and values");
    require(grid->parameterRow(editor.paramView->currentIndex()) == 0, "the moved parameter stays current");
    editor.moveParameters(0, 1);
    require(QString(editor.dataset.layout.parameter_definition[1].name) == "P1", "move down");
    editor.undoStack->undo();
    editor.undoStack->undo();
    require(QString(editor.dataset.layout.parameter_definition[0].name) == "P0" &&
                editor.pages[0].parameters == original,
            "undo restores the parameter order");

    // The outline lists definitions and filters them by name.
    QCoreApplication::processEvents();
    QTreeWidgetItem *parameters = editor.outlineTree->topLevelItem(0);
    require(parameters->childCount() == 12, "outline lists every parameter");
    editor.outlineFilter->setText("P1");
    int shown = 0;
    for (int i = 0; i < parameters->childCount(); ++i)
      shown += parameters->child(i)->isHidden() ? 0 : 1;
    require(shown == 3, "outline filter keeps matching names");
    editor.outlineFilter->clear();
    editor.navigateToOutlineItem(parameters->child(9));
    require(grid->parameterRow(editor.paramView->currentIndex()) == 9, "outline selects the parameter");
    require(editor.cellStatusLabel->text().contains("P9"), "status bar names the current parameter");
    editor.dirty = false;
    fprintf(stdout, "PASS parameter grid wrapping, clipboard, undo, reordering and outline\n");
  }

  /**
   * An editor destroyed while visible (Restart quits without closing it in Qt 5)
   * must hide its window before its documents are gone: hiding runs the tables'
   * models and the message dock's handler, which read them.
   */
  static void visibleTeardown() {
    struct HideWatcher : QObject {
      int hides = 0;
      int afterEditor = 0;
      bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::Hide) {
          ++hides;
          // Inside ~QWidget the window is no longer an SDDSEditor.
          QWidget *widget = qobject_cast<QWidget *>(watched);
          if (!widget || !qobject_cast<SDDSEditor *>(widget->window()))
            ++afterEditor;
        }
        return false;
      }
    } watcher;
    SDDSEditor *editor = new SDDSEditor;
    setup(*editor);
    editor->show();
    editor->consoleDock->setVisible(true);
    QCoreApplication::processEvents();
    for (QObject *object : {static_cast<QObject *>(editor), static_cast<QObject *>(editor->paramView),
                            static_cast<QObject *>(editor->columnView), static_cast<QObject *>(editor->arrayView),
                            static_cast<QObject *>(editor->consoleDock)})
      object->installEventFilter(&watcher);
    delete editor;
    require(watcher.hides > 0, "a visible editor is hidden when it is destroyed");
    require(watcher.afterEditor == 0, "a visible editor is hidden before its documents are destroyed");
    fprintf(stdout, "PASS a visible editor hides before its documents are destroyed (%d hide events)\n", watcher.hides);
  }

  /**
   * The search dialog pointer follows the open dialog: a replaced dialog must not
   * clear it when it is destroyed, and a closed one must leave it null.  Under the
   * sanitizer build this also checks that destruction casts nothing.
   */
  static void searchDialogPointer() {
    SDDSEditor editor;
    setup(editor);
    editor.show();
    editor.searchColumn(0);
    QPointer<QDialog> first = editor.searchColumnDialog.data();
    editor.searchColumn(0); // Closes the first dialog and opens another.
    QDialog *second = editor.searchColumnDialog.data();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    require(first.isNull() && second && editor.searchColumnDialog.data() == second,
            "the open search dialog stays current when a replaced one is destroyed");
    second->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    require(editor.searchColumnDialog.isNull(), "a closed search dialog leaves no pointer behind");
    fprintf(stdout, "PASS the search dialog pointer follows the open dialog\n");
  }

  /** SDDS_GetTypeName returns a copy the caller frees; type names shown while painting and updating must not leak. */
  static void typeNamesFreed() {
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr, nullptr, SDDS_DOUBLE, nullptr) >= 0,
            "define type-name parameter");
    require(SDDS_SaveLayout(&editor.dataset), "save type-name layout");
    editor.pages[0].parameters = {"1"};
    editor.populateModels();
    editor.resize(1200, 800);
    editor.show();
    QCoreApplication::processEvents();
    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    editor.lastCellView = editor.columnView;
    auto showTypeNames = [&editor]() {
      (void)editor.paramModel->data(editor.paramModel->index(0, ParameterPageModel::TypeColumn), Qt::DisplayRole);
      (void)editor.columnModel->headerData(0, Qt::Horizontal, HeaderSubtitleRole);
      (void)editor.columnModel->headerData(0, Qt::Horizontal, Qt::ToolTipRole);
      (void)editor.arrayModel->headerData(0, Qt::Horizontal, HeaderSubtitleRole);
      editor.updateStatusBar();
      editor.layoutParameterGrid();
      editor.rebuildOutline();
      (void)editor.paramView->viewport()->grab();
      (void)editor.columnView->horizontalHeader()->grab();
    };
    for (int i = 0; i < 20; ++i)
      showTypeNames(); // Let Qt fill its caches first.
    const size_t before = mallinfo2().uordblks;
    for (int i = 0; i < 500; ++i)
      showTypeNames();
    const long long growth = static_cast<long long>(mallinfo2().uordblks) - static_cast<long long>(before);
    fprintf(stdout, "  heap growth over 500 rounds of type names: %lld bytes\n", growth);
    require(growth < 16384, "type names shown while painting and updating are freed");
    fprintf(stdout, "PASS type names shown while painting and updating are freed\n");
#else
    fprintf(stdout, "SKIP type-name heap check needs glibc 2.33 or later\n");
#endif
  }

  /** Toolbar, panel headers, filter chip, status bar and themes reflect editor state. */
  static void interfaceChrome(const QString &root) {
    SDDSEditor editor;
    setup(editor);
    require(SDDS_DefineParameter(&editor.dataset, "Energy", nullptr, "MeV", "Beam energy",
                                 nullptr, SDDS_DOUBLE, nullptr) >= 0, "define described parameter");
    require(SDDS_SaveLayout(&editor.dataset), "save described parameter layout");
    editor.pages[0].parameters = {"7000"};
    editor.populateModels();
    editor.show();
    QCoreApplication::processEvents();
    require(!editor.dirty, "building the interface leaves the document unmodified");

    ParameterPageModel *params = editor.paramModel;
    require(params->columnCount() == 4, "parameter table shows type, units and description");
    require(params->index(0, ParameterPageModel::TypeColumn).data().toString() == "double", "parameter type column");
    require(params->index(0, ParameterPageModel::UnitsColumn).data().toString() == "MeV", "parameter units column");
    require(params->index(0, ParameterPageModel::DescriptionColumn).data().toString() == "Beam energy",
            "parameter description column");
    ParameterGridModel *grid = editor.paramGrid;
    require(grid->fieldCount() == 5 && grid->fieldAt(2) == ParameterGridModel::UnitsField &&
                grid->fieldAt(4) == ParameterGridModel::DescriptionField,
            "used units and description fields are shown");
    require(grid->index(0, 0).data().toString() == "Energy", "parameter grid shows the name");
    const QModelIndex typeCell = params->index(0, ParameterPageModel::TypeColumn);
    require(!(params->flags(typeCell) & (Qt::ItemIsEditable | Qt::ItemIsSelectable)), "metadata cells are read-only");
    const int undoCount = editor.undoStack->count();
    require(!applyCellEditWithUndo(editor.undoStack, params, typeCell, "long"), "metadata edits are rejected");
    require(editor.undoStack->count() == undoCount, "rejected metadata edit adds no undo entry");
    editor.paramView->setCurrentIndex(grid->cellFor(0, ParameterGridModel::TypeField));
    require(grid->fieldAt(editor.paramView->currentIndex().column()) == ParameterGridModel::ValueField,
            "clicking metadata keeps the value cell current");
    editor.paramView->setCurrentIndex(grid->cellFor(0, ParameterGridModel::NameField));
    require(grid->fieldAt(editor.paramView->currentIndex().column()) == ParameterGridModel::ValueField,
            "clicking a name keeps the value cell current");
    require(editor.columnModel->headerData(0, Qt::Horizontal, HeaderTypeRole).toInt() == SDDS_LONG64,
            "column header carries the type for its badge");
    require(editor.arrayModel->headerData(0, Qt::Horizontal, HeaderShapeRole).toString() ==
                QString("2") + QChar(0x00D7) + "2",
            "array header carries the shape chip");
    require(editor.outlineTree->topLevelItem(1)->childCount() == 1 &&
                editor.outlineTree->topLevelItem(1)->child(0)->text(0) == "X",
            "outline lists the columns");
    editor.navigateToOutlineItem(editor.outlineTree->topLevelItem(0)->child(0));
    require(editor.paramGrid->parameterRow(editor.paramView->currentIndex()) == 0,
            "outline entries select their parameter");
    require(editor.outlineVersionValue->text().startsWith("SDDS"), "outline shows the SDDS version");

    require(editor.columnModel->headerData(0, Qt::Horizontal, HeaderSubtitleRole).toString() == "long64",
            "column header subtitle shows type");
    require(editor.columnModel->headerData(0, Qt::Horizontal, Qt::TextAlignmentRole).toInt() ==
                int(Qt::AlignRight | Qt::AlignVCenter), "numeric columns align right");
    require(editor.arrayModel->headerData(0, Qt::Horizontal, HeaderSubtitleRole).toString().contains(
                QString("2%12").arg(QChar(0x00D7))), "array header subtitle shows dimensions");
    require(!editor.pagePrevBtn->isEnabled() && !editor.pageNextBtn->isEnabled(), "single page disables page arrows");
    require(editor.colBox->isChecked() && editor.arrayBox->isChecked(), "populated panels are expanded");

    editor.rowFilterExpression = "X>1";
    editor.rowFilterActive = true;
    editor.refreshColumnRowFilter(false);
    require(editor.filterChip->isVisibleTo(editor.colBox), "active filter shows the filter chip");
    require(editor.filterAction->isChecked(), "active filter checks the toolbar action");
    require(editor.visibleColumnRows == 2, "filter chip counts visible rows");
    require(editor.rowsStatusLabel->text() == "2 of 3 rows", "status bar shows filtered row count");
    editor.clearColumnRowFilter();
    require(!editor.filterChip->isVisibleTo(editor.colBox) && !editor.filterAction->isChecked(),
            "clearing the filter hides the chip");

    editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
    editor.columnSearchEdit->setText("2");
    editor.findInColumnPanel();
    require(editor.columnView->currentIndex().row() == 2, "column search selects the next match");
    require(editor.cellStatusLabel->text().startsWith("Row 3"), "status bar follows the current cell");

    editor.unreadMessages = 0;
    editor.message("checked");
    BadgeToolButton *messages = static_cast<BadgeToolButton *>(editor.messagesButton);
    require(messages->badge() == 1 && messages->accessibleName().contains("1 unread"),
            "hidden log counts unread messages");
    editor.messagesButton->setChecked(true);
    QCoreApplication::processEvents();
    require(editor.consoleDock->isVisible() && messages->badge() == 0,
            "opening the log clears the unread count");

    editor.grab().save(root + "/interface-light.png");
    editor.applyTheme(true);
    QCoreApplication::processEvents();
    require(editor.darkPalette && QApplication::palette().color(QPalette::Window).lightness() < 128,
            "dark theme installs a dark palette");
    editor.grab().save(root + "/interface-dark.png");
    editor.applyTheme(false);
    require(!editor.dirty, "theme changes leave the document unmodified");
    fprintf(stdout, "PASS toolbar, panel headers, filter chip, status bar, and themes\n");
  }

  /** Help opens one non-modal window whose topic list, find bar and theme follow the editor. */
  static void helpWindow(const QString &root) {
    SDDSEditor editor;
    editor.show();
    QCoreApplication::processEvents();
    editor.showHelp();
    QCoreApplication::processEvents();
    EditorHelpDialog *help = editor.helpDialog;
    require(help && help->isVisible() && help->windowModality() == Qt::NonModal,
            "help opens as a non-modal window");
    editor.showHelp();
    require(editor.helpDialog == help, "a second Help request reuses the open window");

    QListWidget *topics = help->findChild<QListWidget *>("helpTopics");
    QTextBrowser *browser = help->findChild<QTextBrowser *>("helpBrowser");
    QLineEdit *find = help->findChild<QLineEdit *>("helpFind");
    QLabel *matches = help->findChild<QLabel *>("helpMatches");
    require(topics && browser && find && matches, "help window has topics, text and a find bar");
    require(topics->count() == editorHelpTopics().size() && topics->currentRow() == 0, "help lists every topic");

    const QString text = browser->toPlainText();
    require(text.contains("%2F and %25") && !text.contains("%1") && !text.contains("%3"),
            "help text has its shortcuts substituted and literal percent signs intact");
    require(text.contains(QKeySequence("Ctrl+Shift+E").toString(QKeySequence::NativeText)) &&
                text.contains("Apply Numerical Expression"),
            "help text shows the formula shortcuts");
    require(text.contains("Enum values") && text.contains("Enum mapping") && text.contains("ON (10)") &&
                text.contains("\\,") && text.contains("sddscast"),
            "help describes enum values, the mapping syntax and conversion");
    const QString html = browser->toHtml();
    for (const EditorHelpTopic &topic : editorHelpTopics())
      require(html.contains(QString("name=\"%1\"").arg(topic.anchor)), "every help topic has an anchor");

    // Choosing a topic scrolls to it; scrolling selects the topic being read.
    QScrollBar *bar = browser->verticalScrollBar();
    int findRow = -1, formulaRow = -1;
    for (int row = 0; row < topics->count(); ++row) {
      const QString anchor = topics->item(row)->data(Qt::UserRole).toString();
      if (anchor == "find")
        findRow = row;
      else if (anchor == "formula")
        formulaRow = row;
    }
    require(findRow > 0 && formulaRow > findRow, "help has search and formula topics");
    topics->setCurrentRow(findRow);
    const int findTop = bar->value();
    require(findTop > 0 && findTop < bar->maximum(), "choosing a topic scrolls to it");
    bar->setValue(0);
    require(topics->currentRow() == 0, "scrolling to the top selects the first topic");
    bar->setValue(findTop);
    require(topics->currentRow() == findRow, "scrolling to a heading selects its topic");
    browser->setSource(QUrl("#formula"));
    QCoreApplication::processEvents();
    require(browser->toPlainText() == text && topics->currentRow() == formulaRow,
            "links between topics scroll within the help text");

    find->setText("ANCHOR");
    const int found = browser->extraSelections().size();
    require(found > 1 && matches->text().endsWith(QString(" of %1").arg(found)),
            "find highlights every match and counts them");
    const QString before = matches->text();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(find, &enter);
    require(help->isVisible() && matches->text() != before,
            "Enter in the find field moves to the next match without closing help");
    for (const QTextEdit::ExtraSelection &selection : browser->extraSelections())
      require(selection.cursor.selectedText().compare("anchor", Qt::CaseInsensitive) == 0,
              "find highlights only matching text");
    help->findNext(-1);
    require(matches->text() == before, "find steps back to the previous match");
    help->grab().save(root + "/help-light.png");

    // A theme change restyles the open window and keeps the reading position and matches.
    const int scroll = bar->value();
    editor.applyTheme(true);
    QCoreApplication::processEvents();
    require(help->styleSheet().contains(editorTheme(true).win.name()) &&
                browser->document()->defaultStyleSheet().contains(editorTheme(true).accentText.name()),
            "help follows the dark theme");
    require(bar->value() == scroll && browser->extraSelections().size() == found &&
                matches->text() == before,
            "theme change keeps the help position and matches");
    help->grab().save(root + "/help-dark.png");
    editor.applyTheme(false);

    find->setText("no such help text");
    require(browser->extraSelections().isEmpty() && matches->text() == "No matches",
            "find reports text that is not in the help");

    editor.close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    require(!editor.helpDialog, "closing the editor closes its help window");
    fprintf(stdout, "PASS help window topics, find, links and themes\n");
  }

  /** The About dialog keeps its message and runs an interactive animation only while shown. */
  static void aboutDialog(const QString &root) {
    SDDSEditor editor;
    editor.show();
    QCoreApplication::processEvents();
    bool checked = false;
    QPointer<QTimer> bannerTimer;
    acceptDialog("About SDDS Editor", [&](QDialog *dialog) {
      QLabel *message = dialog->findChild<QLabel *>("aboutMessage");
      require(message && message->text().contains("Robert Soliday") && message->text().contains("caffeine") &&
                  message->text().contains("infinite loop"),
              "about dialog keeps the author message");
      AboutBanner *banner = static_cast<AboutBanner *>(dialog->findChild<QWidget *>("aboutBanner"));
      require(banner && banner->isAnimating(), "about animation runs while the dialog is shown");
      bannerTimer = banner->findChild<QTimer *>();

      const qreal full = banner->coffeeLevel();
      const int fortune = banner->fortuneIndex();
      banner->advance(5.0);
      require(banner->coffeeLevel() < full, "the coffee drains over time");
      require(banner->fortuneIndex() != fortune, "the one-liners rotate");

      const qreal drained = banner->coffeeLevel();
      const QPointF mug = banner->mugRect().center();
      QMouseEvent click(QEvent::MouseButtonPress, mug, QPointF(banner->mapToGlobal(mug.toPoint())),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(banner, &click);
      require(banner->particleCount() > 0, "clicking the mug sprays digits");
      banner->advance(0.35);
      require(banner->coffeeLevel() > drained, "clicking the mug refills it");
      banner->grab().save(root + "/about-banner.png");
      dialog->grab().save(root + "/about-light.png");
      banner->advance(3.0);
      require(banner->particleCount() == 0 && banner->coffeeLevel() > 0.95,
              "digits fade away and the refilled mug is nearly full");

      const QPointF corner(20, 20);
      QMouseEvent toss(QEvent::MouseButtonPress, corner, QPointF(banner->mapToGlobal(corner.toPoint())),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      QCoreApplication::sendEvent(banner, &toss);
      require(banner->particleCount() > 0, "clicking elsewhere tosses digits");

      banner->advance(100.0);
      require(banner->coffeeLevel() < 0.12, "an untouched mug runs dry");
      banner->grab().save(root + "/about-banner-empty.png");
      checked = true;
    });
    editor.showAbout();
    require(checked, "about dialog was shown");
    require(!bannerTimer, "closing the about dialog stops and frees its animation");

    editor.applyTheme(true);
    acceptDialog("About SDDS Editor", [&](QDialog *dialog) {
      static_cast<AboutBanner *>(dialog->findChild<QWidget *>("aboutBanner"))->advance(1.0);
      dialog->grab().save(root + "/about-dark.png");
    });
    editor.showAbout();
    editor.applyTheme(false);
    fprintf(stdout, "PASS about dialog message, animation, refills and lifecycle\n");
  }

  /** Accept a dialog once it is shown, including one opened after a context menu closes. */
  static void acceptDialogWhenShown(const QString &title, std::function<void(QDialog *)> configure) {
    QTimer *timer = new QTimer;
    auto attempts = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, [timer, attempts, title, configure]() {
      for (QWidget *widget : QApplication::topLevelWidgets()) {
        QDialog *dialog = qobject_cast<QDialog *>(widget);
        if (dialog && dialog->isVisible() && dialog->windowTitle() == title) {
          timer->stop();
          timer->deleteLater();
          configure(dialog);
          dialog->accept();
          return;
        }
      }
      require(++*attempts < 500, "expected editor dialog is shown");
    });
    timer->start(10);
  }

  /** Pick a context-menu entry through the menu's own keyboard activation. */
  static void chooseMenuItem(const QString &text) {
    QTimer::singleShot(0, [text]() {
      QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      require(menu, "context menu is open");
      for (QAction *action : menu->actions()) {
        if (action->text() == text) {
          menu->setActiveAction(action);
          QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
          QApplication::sendEvent(menu, &press);
          return;
        }
      }
      require(false, "context menu item exists");
    });
  }

  /** Regressions for header menus, numeric text, filters and attribute encoding. */
  static void menuAndTextFixes() {
    // A model reset clears the selection silently; header menus must not reuse it.
    {
      SDDSEditor editor;
      setup(editor);
      for (const char *name : {"Y", "Z"})
        require(SDDS_DefineColumn(&editor.dataset, name, nullptr, nullptr, nullptr, nullptr,
                                  SDDS_LONG64, 0) >= 0, "define extra column");
      require(SDDS_SaveLayout(&editor.dataset), "save extra columns");
      editor.pages[0].columns = {{"1"}, {"2"}, {"3"}};
      editor.populateModels();
      editor.show();
      QCoreApplication::processEvents();
      QItemSelectionModel *selection = editor.columnView->selectionModel();
      selection->select(editor.columnModel->index(0, 1), QItemSelectionModel::Select);
      selection->select(editor.columnModel->index(0, 2), QItemSelectionModel::Select);
      editor.populateModels();
      require(selection->selectedIndexes().isEmpty(), "model reset clears the selection");
      chooseMenuItem("Delete");
      editor.showColumnMenu(editor.columnView, 1, editor.columnView->mapToGlobal(QPoint(5, 5)));
      require(editor.dataset.layout.n_columns == 2 &&
              QString(editor.dataset.layout.column_definition[1].name) == "Z",
              "header delete after a reset removes only the clicked column");
    }

    // Formula tools started from a header menu act on that table, not the focused one.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, nullptr, nullptr, nullptr,
                                   SDDS_DOUBLE, nullptr) >= 0, "define focus parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save focus parameter");
      editor.pages[0].parameters = {"1"};
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      editor.paramView->setFocus();
      QCoreApplication::processEvents();
      require(QApplication::focusWidget() == editor.paramView, "parameter table has focus");
      editor.columnView->selectionModel()->select(
          QItemSelection(editor.columnModel->index(0, 0), editor.columnModel->index(2, 0)),
          QItemSelectionModel::ClearAndSelect);
      chooseMenuItem("Fill Series...");
      acceptDialogWhenShown("Fill Series", [](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        fields[0]->setText("5");
        fields[1]->setText("1");
      });
      editor.showColumnMenu(editor.columnView, 0, editor.columnView->mapToGlobal(QPoint(5, 5)));
      require(editor.pages[0].columns[0] == QVector<QString>({"5", "6", "7"}) &&
              editor.pages[0].parameters[0] == "1",
              "header menu fill series fills the column selection");
    }

    // Computed values keep the precision of the target type.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "D", nullptr, nullptr, nullptr, nullptr,
                                SDDS_DOUBLE, 0) >= 0, "define double column");
      require(SDDS_SaveLayout(&editor.dataset), "save double column");
      editor.pages[0].columns = {{"1", "2", "3"}, {"0.30000000000000004", "0.1", "1.2345678901234567e+300"}};
      editor.populateModels();
      editor.show();
      editor.activateWindow();
      editor.columnView->setFocus();
      QCoreApplication::processEvents();
      editor.columnView->selectionModel()->select(
          QItemSelection(editor.columnModel->index(0, 1), editor.columnModel->index(2, 1)),
          QItemSelectionModel::ClearAndSelect);
      acceptDialogWhenShown("Apply Numerical Expression", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[0]->setText("x");
      });
      editor.applyNumericalExpressionSelection();
      require(editor.pages[0].columns[1] == QVector<QString>({"0.30000000000000004", "0.1", "1.2345678901234567e+300"}),
              "identity expression leaves doubles unchanged");
      editor.columnView->selectionModel()->select(
          QItemSelection(editor.columnModel->index(0, 0), editor.columnModel->index(2, 0)),
          QItemSelectionModel::ClearAndSelect);
      acceptDialogWhenShown("Fill Series", [](QDialog *dialog) {
        const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
        fields[0]->setText("100000000000000000");
        fields[1]->setText("64");
      });
      editor.fillSeries(editor.columnView);
      require(editor.pages[0].columns[0] ==
                  QVector<QString>({"100000000000000000", "100000000000000064", "100000000000000128"}),
              "large integer series is written as integers");
      require(numericResultText(0.1f, SDDS_FLOAT) == "0.1", "float results use shortest text");
      long double tooLargeForFloat = 0;
      require(parseLongDoubleStrict("1e40", &tooLargeForFloat), "parse float overflow value");
      require(!validateTextForType(numericResultText(tooLargeForFloat, SDDS_FLOAT), SDDS_FLOAT, false),
              "float overflow is rejected rather than turned into infinity");
    }

    // Empty text is not the number zero in string comparisons.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "S", nullptr, nullptr, nullptr, nullptr,
                                SDDS_STRING, 0) >= 0, "define string column");
      require(SDDS_SaveLayout(&editor.dataset), "save string column");
      editor.pages[0].columns = {{"", "1", "2"}, {"0", "", "a"}};
      editor.populateModels();
      editor.rowFilterActive = true;
      int visible = 0;
      editor.rowFilterExpression = "S == \"\"";
      require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1 &&
              !editor.columnView->isRowHidden(1), "empty string matches only empty cells");
      editor.rowFilterExpression = "S == \"0\"";
      require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1 &&
              !editor.columnView->isRowHidden(0), "zero string matches only zero");
      editor.rowFilterExpression = "X == 0";
      require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1 &&
              !editor.columnView->isRowHidden(0), "empty numeric cells compare as their saved zero");
      editor.rowFilterExpression = "X < 1";
      require(editor.applyColumnRowFilter(nullptr, &visible) && visible == 1, "empty numeric cells order as zero");
    }

    // Accepting an attribute dialog unchanged keeps non-ASCII text byte for byte.
    {
      SDDSEditor editor;
      setup(editor);
      const QString micro = QString(QChar(0x00B5)) + "m";
      require(replaceSharedLayoutString(&editor.dataset.layout.column_definition[0].units,
                                        &editor.dataset.original_layout.column_definition[0].units,
                                        micro), "set non-ASCII units");
      const QByteArray before(editor.dataset.layout.column_definition[0].units);
      acceptDialog("Column Attributes", [](QDialog *) {});
      editor.editColumnAttributesAt(0);
      require(QByteArray(editor.dataset.layout.column_definition[0].units) == before,
              "attribute dialog preserves non-ASCII units");
    }
    fprintf(stdout, "PASS header menus, computed number text, empty filter values, attribute encoding\n");
  }

  /** Regressions for parameter metadata display, export names and tiny long doubles. */
  static void displayAndRangeFixes() {
    // Units and descriptions are text even when the parameter value is numeric.
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineParameter(&editor.dataset, "P", nullptr, "1E3", "0.50", nullptr,
                                   SDDS_DOUBLE, nullptr) >= 0, "define described parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save described parameter");
      editor.pages[0].parameters = {"0.10"};
      editor.populateModels();
      SDDSItemDelegate *delegate = static_cast<SDDSItemDelegate *>(editor.paramView->itemDelegate());
      auto shown = [&](int column) {
        QStyleOptionViewItem option;
        delegate->initStyleOption(&option, editor.paramModel->index(0, column));
        return option.text;
      };
      require(shown(ParameterPageModel::ValueColumn) == "0.1", "parameter value uses numeric display");
      require(shown(ParameterPageModel::UnitsColumn) == "1E3", "parameter units are shown verbatim");
      require(shown(ParameterPageModel::DescriptionColumn) == "0.50", "parameter description is shown verbatim");
    }

    // Export dialogs never propose the open SDDS file as the destination.
    require(exportDefaultPath("C:/data/run.sdds", ".h5") == "C:/data/run.h5", "HDF export proposes an .h5 name");
    require(exportDefaultPath("C:/data/run.sdds", ".csv") == "C:/data/run.csv", "CSV export proposes a .csv name");
    require(exportDefaultPath(QString(), ".h5").isEmpty(), "untitled export has no proposed name");

    // Subnormal long doubles load, validate, save and evaluate like other finite values.
    {
      const long double tiny = std::numeric_limits<long double>::denorm_min();
      const QString text = sddsValueToString(&tiny, 0, SDDS_LONGDOUBLE);
      long double parsed = 0;
      require(parseLongDoubleStrict(text, &parsed) && parsed == tiny, "subnormal long double parses");
      require(validateTextForType(text, SDDS_LONGDOUBLE, false), "subnormal long double is valid");
      ExpressionContext ctx = {};
      long double result = 0;
      require(evaluateExpressionText(text, ctx, &result) && result == tiny, "subnormal literal evaluates");
      require(!parseLongDoubleStrict("1e999999", &parsed), "long double overflow is rejected");
      require(!parseLongDoubleStrict("1e-999999", &parsed), "long double underflow to zero is rejected");
    }
    // Attribute text the system encoding cannot hold is refused instead of saved as '?'.
    const QString omega(QChar(0x03A9));
    if (!localEncodingPreserves(omega)) {
      SDDSEditor editor;
      setup(editor);
      acceptDialog("Column Attributes", [omega](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText(omega);
      });
      editor.editColumnAttributesAt(0);
      require(!editor.dataset.layout.column_definition[0].units && !editor.undoStack->canUndo(),
              "unencodable column units are refused");
    }
    fprintf(stdout, "PASS parameter metadata display, export names, subnormal long doubles, attribute encoding\n");
  }

  /** Regressions for CSV newlines, fixed values on inserted pages, field lengths and no-op undo steps. */
  static void definitionAndPageFixes(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "Text", nullptr, nullptr, nullptr, nullptr,
                                SDDS_STRING, 0) >= 0, "define CSV text column");
      require(SDDS_SaveLayout(&editor.dataset), "save CSV text layout");
      editor.pages[0].columns.append({"a\nb", "c", "d"});
      editor.populateModels();
      const QString path = root + "/newline.csv";
      require(editor.writeCSV(path), "export text containing a newline");
      const QByteArray csv = readFile(path);
      check(csv.contains("3,\"a\nb\"\n") && !csv.contains('\r'),
            "CSV keeps newlines inside text values and uses LF on every platform");
    }
    {
      SDDSEditor editor;
      setup(editor);
      char fixedValue[] = "5";
      require(SDDS_DefineParameter(&editor.dataset, "F", nullptr, nullptr, nullptr, nullptr,
                                   SDDS_DOUBLE, fixedValue) >= 0, "define fixed parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save fixed parameter layout");
      editor.pages[0].parameters = {"5"};
      editor.populateModels();
      editor.insertPage();
      require(editor.pages.size() == 2 && editor.currentPage == 1, "inserted page is shown");
      check(editor.pages[1].parameters[0] == "5", "inserted page shows the fixed parameter value");
      const QString path = root + "/inserted-page-fixed.sdds";
      require(editor.writeFile(path), "save document with an inserted page");
      check(QString(editor.dataset.layout.parameter_definition[0].fixed_value) == "5" &&
                editor.pages[0].parameters[0] == "5",
            "showing an inserted page does not overwrite the fixed value");
      SDDSEditor loaded;
      require(loaded.loadFile(path), "reload inserted-page document");
      check(loaded.pages.size() == 2 && loaded.pages[1].parameters[0] == "5" &&
                QString(loaded.dataset.layout.parameter_definition[0].fixed_value) == "5",
            "inserted page saves the fixed parameter value");
    }
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "S", nullptr, nullptr, nullptr, nullptr,
                                SDDS_STRING, -10) >= 0, "define trimmed string column");
      require(SDDS_DefineArray(&editor.dataset, "T", nullptr, nullptr, nullptr, nullptr,
                               SDDS_STRING, -6, 1, nullptr) >= 0, "define trimmed string array");
      require(SDDS_SaveLayout(&editor.dataset), "save trimmed string layout");
      editor.pages[0].columns.append({"a", "b", "c"});
      ArrayStore text;
      text.dims = {1};
      text.values = {"t"};
      editor.pages[0].arrays.append(text);
      editor.populateModels();
      acceptDialog("Column Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("m");
      });
      editor.editColumnAttributesAt(1);
      check(editor.dataset.layout.column_definition[1].field_length == -10 &&
                QString(editor.dataset.layout.column_definition[1].units) == "m",
            "column attribute editor keeps a negative string field length");
      acceptDialog("Array Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("s");
      });
      editor.editArrayAttributesAt(1);
      check(editor.dataset.layout.array_definition[1].field_length == -6 &&
                QString(editor.dataset.layout.array_definition[1].units) == "s",
            "array attribute editor keeps a negative string field length");
      const int undoSteps = editor.undoStack->count();
      acceptDialog("Column Attributes", [](QDialog *dialog) {
        for (QRadioButton *button : dialog->findChildren<QRadioButton *>())
          if (button->text() == "double")
            button->setChecked(true);
      });
      editor.editColumnAttributesAt(1);
      check(editor.dataset.layout.column_definition[1].type == SDDS_STRING &&
                editor.undoStack->count() == undoSteps,
            "a negative field length is refused for numeric columns");
      editor.pages[0].columns[1] = {"1", "2", "3"};
      acceptDialog("Column Type", [](QDialog *dialog) {
        static_cast<QInputDialog *>(dialog)->setTextValue("double");
      });
      editor.changeColumnType(1);
      check(editor.dataset.layout.column_definition[1].type == SDDS_DOUBLE &&
                editor.dataset.layout.column_definition[1].field_length == 10 &&
                editor.undoStack->undoText() == "Change Column Type",
            "changing a trimmed string column to numeric keeps a valid field width and undo");
      acceptDialog("Array Type", [](QDialog *dialog) {
        static_cast<QInputDialog *>(dialog)->setTextValue("long");
      });
      editor.pages[0].arrays[1].values = {"7"};
      editor.changeArrayType(1);
      check(editor.dataset.layout.array_definition[1].field_length == 6 &&
                editor.undoStack->undoText() == "Change Array Type",
            "changing a trimmed string array to numeric keeps a valid field width and undo");
      const QString path = root + "/field-length.sdds";
      check(editor.writeFile(path), "document stays savable after the type changes");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9");
      editor.undoStack->undo();
      require(editor.undoStack->canRedo(), "redo is available before no-op edits");
      editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
      acceptDialog("Apply Text Formula", [](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText("${x}");
      });
      editor.applyTextFormula(editor.columnView);
      check(editor.undoStack->canRedo() && editor.undoStack->index() == 0,
            "a formula that changes nothing adds no undo step and keeps redo");
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->table()->setCurrentIndex(viewer->sliceModel()->index(0, 0));
      require(viewer->pasteText("10"), "paste the unchanged viewer value");
      check(editor.undoStack->canRedo() && editor.undoStack->index() == 0,
            "an array viewer paste that changes nothing adds no undo step and keeps redo");
    }
    require(failures == 0, "definition and page regressions");
  }

  /** Computed underflow, no-op history, viewer dismissal and subnormal heatmaps. */
  static void portabilityAndEditingFixes() {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    bool floatOk = false;
    const float floatTiny = std::numeric_limits<float>::denorm_min();
    const float formattedTiny = numericResultText(floatTiny, SDDS_FLOAT).toFloat(&floatOk);
    check(floatOk && formattedTiny == floatTiny && numericResultText(-0.0L, SDDS_FLOAT) == "-0" &&
              !validateTextForType(numericResultText(static_cast<long double>(std::numeric_limits<float>::max()) * 2,
                                                   SDDS_FLOAT), SDDS_FLOAT, false),
          "computed float formatting preserves subnormals and signed zero and rejects overflow");
    const long double belowFloat = static_cast<long double>(std::numeric_limits<float>::denorm_min()) / 4;
    check(!validateTextForType(numericResultText(belowFloat, SDDS_FLOAT), SDDS_FLOAT, false),
          "computed float underflow is rejected instead of silently becoming zero");
    if (std::numeric_limits<long double>::min_exponent < std::numeric_limits<double>::min_exponent) {
      const long double belowDouble = static_cast<long double>(std::numeric_limits<double>::denorm_min()) / 4;
      check(!validateTextForType(numericResultText(belowDouble, SDDS_DOUBLE), SDDS_DOUBLE, false),
            "computed double underflow is rejected instead of silently becoming zero");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_FLOAT;
      require(SDDS_SaveLayout(&editor.dataset), "save float formula fixture layout");
      editor.populateModels();
      editor.columnView->setCurrentIndex(editor.columnModel->index(0, 0));
      const auto before = editor.pages[0].columns;
      const int history = editor.undoStack->count();
      acceptDialog("Apply Numerical Expression", [](QDialog *dialog) {
        dialog->findChild<QLineEdit *>()->setText("1e-50");
      });
      editor.applyNumericalExpression(editor.columnView);
      check(editor.pages[0].columns == before && editor.undoStack->count() == history,
            "a formula below the float range leaves cells and undo history unchanged");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.pages[0].columns[0] = {"1", "2", "3"};
      editor.populateModels();
      applyCellEditWithUndo(editor.undoStack, editor.columnModel, editor.columnModel->index(0, 0), "9");
      editor.undoStack->undo();
      editor.dirty = false;
      editor.sortColumn(0, Qt::AscendingOrder);
      check(editor.undoStack->canRedo() && editor.undoStack->index() == 0 && !editor.dirty,
            "sorting already sorted rows preserves redo and the saved state");
    }
    {
      SDDSEditor editor;
      setup(editor);
      applyCellEditWithUndo(editor.undoStack, editor.arrayModel, editor.arrayModel->index(0, 0), "99");
      editor.undoStack->undo();
      editor.dirty = false;
      acceptDialog("Resize Array", [](QDialog *) {});
      editor.resizeArray(0);
      check(editor.undoStack->canRedo() && editor.undoStack->index() == 0 && !editor.dirty,
            "accepting unchanged array dimensions preserves redo and the saved state");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      const QModelIndex index = viewer->sliceModel()->index(0, 0);
      viewer->table()->openPersistentEditor(index);
      QCoreApplication::processEvents();
      QLineEdit *cell = qobject_cast<QLineEdit *>(viewer->table()->indexWidget(index));
      require(cell && !cell->isHidden(), "pending array editor for dismissal");
      cell->setText("77");
      viewer->reject(); // QDialog's Escape path bypasses closeEvent.
      check(editor.pages[0].arrays[0].values[0] == "77" && editor.undoStack->canUndo(),
            "dismissing the array viewer commits its pending edit");
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.array_definition[0].type = SDDS_LONGDOUBLE;
      require(SDDS_SaveLayout(&editor.dataset), "save subnormal heatmap layout");
      const long double tiny = std::numeric_limits<long double>::denorm_min();
      editor.pages[0].arrays[0].values = {longDoubleToText(tiny), longDoubleToText(2 * tiny), "nan", "inf"};
      editor.populateModels();
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      long double minimum = 0, maximum = 0;
      check(viewer->sliceModel()->finiteRange(&minimum, &maximum) && minimum == tiny && maximum == 2 * tiny,
            "heatmap bounds include finite subnormal values");
      viewer->findChild<QCheckBox *>("arrayHeatmap")->setChecked(true);
      viewer->findChild<QComboBox *>("arrayHeatmapScale")->setCurrentIndex(1);
      viewer->findChild<QPushButton *>("arrayHeatmapApply")->click();
      check(parseLongDoubleStrict(viewer->findChild<QLineEdit *>("arrayHeatmapMinimum")->text(), &minimum) &&
                parseLongDoubleStrict(viewer->findChild<QLineEdit *>("arrayHeatmapMaximum")->text(), &maximum) &&
                minimum == tiny && maximum == 2 * tiny &&
                !viewer->findChild<QLabel *>("arrayHeatmapStatus")->text().contains("previous range"),
            "subnormal heatmap limits round-trip through fixed range controls");
    }
    require(failures == 0, "portability and editing regressions");
  }

  /** Bracketed and case-sensitive filter names, literal plot names, exact integers, NaN results. */
  static void namesAndExactNumbers(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      if (!ok)
        ++failures;
    };
    {
      SDDSEditor editor;
      setup(editor);
      for (const char *name : {"Q[0]", "x", "i"})
        require(SDDS_DefineColumn(&editor.dataset, name, nullptr, nullptr, nullptr, nullptr,
                                  SDDS_DOUBLE, 0) >= 0, "define filter name column");
      require(SDDS_SaveLayout(&editor.dataset), "save filter name layout");
      editor.pages[0].columns = {{"3", "1", "2"}, {"5", "0", "7"}, {"0", "10", "0"}, {"7", "7", "0"}};
      editor.populateModels();
      int visible = 0;
      auto filter = [&](const QString &expression) {
        editor.rowFilterExpression = expression;
        editor.rowFilterActive = true;
        return editor.applyColumnRowFilter(nullptr, &visible);
      };
      check(filter("[Q[0]] > 1") && visible == 2 && editor.columnView->isRowHidden(1),
            "a bracketed filter name may itself contain brackets");
      check(filter("x > 5") && visible == 1 && !editor.columnView->isRowHidden(1),
            "a filter name matches its own case before a differently cased column");
      check(filter("X > 2") && visible == 1 && !editor.columnView->isRowHidden(0),
            "an uppercase filter name keeps its own column");
      check(filter("[i] == 7") && visible == 2 && editor.columnView->isRowHidden(2),
            "a bracketed name is the column even when it matches a row variable");
      check(filter("i == 2") && visible == 1 && !editor.columnView->isRowHidden(2),
            "a bare i is still the row index");
      editor.clearColumnRowFilter();
      for (int column : {1, 3}) {
        editor.rowFilterExpression.clear();
        editor.columnView->setCurrentIndex(editor.columnModel->index(0, column));
        acceptDialog("Filter/View Rows", [](QDialog *) {});
        editor.filterColumnRows();
        if (column == 1)
          check(editor.rowFilterActive && editor.rowFilterExpression == "[Q[0]] > 0" &&
                    editor.visibleColumnRows == 2,
                "the suggested filter for a column named with brackets works");
        else
          check(editor.rowFilterActive && editor.rowFilterExpression == "[i] > 0" &&
                    !editor.columnView->isRowHidden(0) && editor.columnView->isRowHidden(2),
                "the suggested filter for a column named i filters that column");
        editor.clearColumnRowFilter();
      }

      const QString capture = root + "/bracket-plot.sdds";
      const QByteArray oldPath = qgetenv("PATH");
      qputenv("PATH", QFile::encodeName(QCoreApplication::applicationDirPath() + "/test-bin") + QDir::listSeparator().toLatin1() + oldPath);
      qputenv("SDDSEDITOR_PLOT_CAPTURE", QFile::encodeName(capture));
      editor.plotColumn(1);
      QElapsedTimer timer;
      timer.start();
      while (!editor.findChildren<QProcess *>().isEmpty() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      }
      qputenv("PATH", oldPath);
      qunsetenv("SDDSEDITOR_PLOT_CAPTURE");
      require(QFileInfo::exists(capture + ".args"), "plot helper records bracketed name arguments");
      check(readFile(capture + ".args").split('\n').contains("-col=Q\\[0\\]"),
            "plot escapes sddsplot wildcard characters in a column name");
    }
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineColumn(&editor.dataset, "U", nullptr, nullptr, nullptr, nullptr,
                                SDDS_ULONG64, 0) >= 0, "define ulong64 column");
      require(SDDS_DefineColumn(&editor.dataset, "D", nullptr, nullptr, nullptr, nullptr,
                                SDDS_DOUBLE, 0) >= 0, "define double column");
      require(SDDS_SaveLayout(&editor.dataset), "save exact integer layout");
      editor.pages[0].columns = {{"0", "0", "0"}, {"0", "0", "0"}, {"4", "-1", "0"}};
      editor.populateModels();
      auto selectColumn = [&](int column) {
        editor.columnView->setCurrentIndex(editor.columnModel->index(0, column));
        editor.columnView->selectionModel()->select(
            QItemSelection(editor.columnModel->index(0, column), editor.columnModel->index(2, column)),
            QItemSelectionModel::ClearAndSelect);
      };
      auto fill = [&](int column, const QString &start, const QString &step) {
        selectColumn(column);
        acceptDialog("Fill Series", [start, step](QDialog *dialog) {
          const auto fields = dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly);
          fields[0]->setText(start);
          fields[1]->setText(step);
        });
        editor.fillSeries(editor.columnView);
      };
      auto apply = [&](int column, const QString &expression) {
        selectColumn(column);
        acceptDialog("Apply Numerical Expression", [expression](QDialog *dialog) {
          dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[0]->setText(expression);
        });
        editor.applyNumericalExpression(editor.columnView);
      };
      fill(0, "9007199254740993", "1");
      check(editor.pages[0].columns[0] ==
                QVector<QString>({"9007199254740993", "9007199254740994", "9007199254740995"}),
            "a long64 fill series beyond 2^53 is exact");
      fill(1, "18446744073709551613", "1");
      check(editor.pages[0].columns[1] ==
                QVector<QString>({"18446744073709551613", "18446744073709551614", "18446744073709551615"}),
            "a ulong64 fill series up to its maximum is exact");
      apply(0, "x + 2*i - 1");
      check(editor.pages[0].columns[0] ==
                QVector<QString>({"9007199254740992", "9007199254740995", "9007199254740998"}),
            "integer expressions keep every digit of long64 values");
      apply(1, "-(a - x) + 0 * row");
      check(editor.pages[0].columns[1] ==
                QVector<QString>({"0", "1", "2"}),
            "integer expressions use the exact anchor value");
      editor.pages[0].columns[0] = {"6", "8", "10"};
      apply(0, "x / 2 + abs(-dr)");
      check(editor.pages[0].columns[0] == QVector<QString>({"3", "5", "7"}),
            "divisible integer expressions and abs are computed exactly");
      apply(2, "sqrt(x)");
      check(editor.pages[0].columns[2] == QVector<QString>({"2", "nan", "0"}),
            "a NaN expression result is stored as nan");
      check(numericResultText(-std::numeric_limits<long double>::quiet_NaN(), SDDS_DOUBLE) == "nan" &&
                numericResultText(-std::numeric_limits<long double>::infinity(), SDDS_FLOAT) == "-inf" &&
                validateTextForType(numericResultText(-std::numeric_limits<long double>::infinity(), SDDS_FLOAT),
                                    SDDS_FLOAT, false) &&
                !validateTextForType(numericResultText(std::numeric_limits<long double>::quiet_NaN(), SDDS_LONG),
                                     SDDS_LONG, false),
            "nonfinite results use text the validators accept for floating types only");
    }
    require(failures == 0, "name and exact number regressions");
  }

  /** Closing with open tool windows, non-ASCII export paths, viewer paste history, raw definition text. */
  static void windowsAndEncodingFixes(const QString &root) {
    int failures = 0;
    auto check = [&](bool ok, const char *label) {
      fprintf(stdout, "%s %s\n", ok ? "PASS" : "FAIL", label);
      failures += !ok;
    };
    {
      SDDSEditor editor;
      setup(editor);
      editor.show();
      editor.searchColumn(0);
      editor.openArrayViewer(0);
      QPointer<QDialog> search = editor.searchColumnDialog.data();
      QPointer<QDialog> viewer = editor.arrayViewers.last();
      QCoreApplication::processEvents();
      require(search && search->isVisible() && !search->parentWidget() && viewer && viewer->isVisible(),
              "open the parentless search dialog and an array viewer");
      editor.dirty = false;
      editor.close();
      QCoreApplication::processEvents();
      check(!editor.isVisible() && (!search || !search->isVisible()) && (!viewer || !viewer->isVisible()),
            "closing the editor closes its search dialog and array viewers");
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    {
      // HDF5 decodes Windows file names as UTF-8; the ANSI name fails here.
      SDDSEditor editor;
      setup(editor);
      const QString directory = root + "/hdf-" + QString::fromUtf8("d\xC3\xA9j\xC3\xA0");
      require(QDir().mkpath(directory), "create non-ASCII HDF export directory");
      const QString path = directory + "/export.h5";
      check(editor.writeHDF(path) && QFileInfo(path).size() > 0,
            "HDF export works in a directory with a non-ASCII name");
    }
    {
      SDDSEditor editor;
      setup(editor);
      editor.dataset.layout.column_definition[0].type = SDDS_STRING;
      require(SDDS_SaveLayout(&editor.dataset), "save CSV encoding layout");
      const QString micro = QString::fromUtf8("\xC2\xB5s");
      editor.pages[0].columns[0] = {micro, "a", "b"};
      editor.populateModels();
      const QString path = root + "/encoding.csv";
      require(editor.writeCSV(path), "export non-ASCII CSV text");
      if (localEncodingPreserves(micro))
        check(readFile(path).contains("\n" + micro.toLocal8Bit() + "\n"),
              "CSV text uses the same local encoding as SDDS text with Qt 5 and Qt 6");
    }
    {
      SDDSEditor editor;
      setup(editor);
      applyCellEditWithUndo(editor.undoStack, editor.arrayModel, editor.arrayModel->index(1, 0), "21");
      editor.undoStack->undo();
      editor.openArrayViewer(0);
      ArrayViewer *viewer = static_cast<ArrayViewer *>(editor.arrayViewers.last().data());
      viewer->table()->setCurrentIndex(viewer->sliceModel()->index(0, 0));
      const int history = editor.undoStack->index();
      require(viewer->pasteText("10.0"), "paste differently formatted equal value into the viewer");
      const bool stored = editor.pages[0].arrays[0].values[0] == "10.0" &&
                          editor.undoStack->index() == history + 1;
      editor.undoStack->undo();
      check(stored && editor.pages[0].arrays[0].values[0] == "10",
            "a viewer paste never leaves an empty undo step: pasted text is stored and undoable");
    }
    {
      SDDSEditor editor;
      setup(editor);
      require(SDDS_DefineParameter(&editor.dataset, "P", "sym", "m", "old", "%g", SDDS_DOUBLE, nullptr) >= 0,
              "define attribute text parameter");
      require(SDDS_SaveLayout(&editor.dataset), "save attribute text layout");
      editor.pages[0].parameters = {"1"};
      editor.populateModels();
      const PARAMETER_DEFINITION &parameter = editor.dataset.layout.parameter_definition[0];
      const char *parameterName = parameter.name;
      const char *parameterUnits = parameter.units;
      editor.paramView->setCurrentIndex(editor.parameterValueCell(0));
      acceptDialog("Parameter Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[3]->setText("new");
      });
      editor.editParameterAttributes();
      check(QByteArray(parameter.description) == "new" && parameter.name == parameterName &&
                parameter.units == parameterUnits,
            "editing a parameter description keeps the other stored attribute bytes");
      const COLUMN_DEFINITION &column = editor.dataset.layout.column_definition[0];
      const char *columnName = column.name;
      acceptDialog("Column Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[2]->setText("mm");
      });
      editor.editColumnAttributesAt(0);
      check(QByteArray(column.units) == "mm" && column.name == columnName,
            "editing column units keeps the stored column name");
      const ARRAY_DEFINITION &array = editor.dataset.layout.array_definition[0];
      const char *arrayName = array.name;
      acceptDialog("Array Attributes", [](QDialog *dialog) {
        dialog->findChildren<QLineEdit *>(QString(), Qt::FindDirectChildrenOnly)[5]->setText("group");
      });
      editor.editArrayAttributesAt(0);
      check(QByteArray(array.group_name) == "group" && array.name == arrayName &&
                SDDS_GetArrayIndex(&editor.dataset, const_cast<char *>("A")) == 0,
            "editing an array group keeps the stored array name and index");
    }
    {
      // Bytes that do not decode (Latin-1 in a UTF-8 locale) are reported when loading.
      const QString path = root + "/undecodable.sdds";
      putFile(path, "SDDS1\n&column name=S, type=string, &end\n&data mode=ascii, &end\n1\n\xFF\xFE\n");
      const QByteArray stored("\xFF\xFE");
      const bool lossy = QString::fromLocal8Bit(stored).toLocal8Bit() != stored;
      SDDSEditor editor;
      require(editor.loadFile(path), "load text with non-UTF-8 bytes");
      check(editor.consoleEdit->toPlainText().contains("not valid in this system's character encoding") == lossy,
            "loading warns exactly when stored text cannot be preserved in this locale");
    }
    require(failures == 0, "window and encoding regressions");
  }
};

/** Run the named regressions and retain fixtures under the build directory. */
int main(int argc, char **argv) {
  setbuf(stdout, nullptr);
  qunsetenv("SDDS_DEVICE");
  qunsetenv("MPL_DEVICE");
  fprintf(stdout, "sddseditor_tests: initializing Qt offscreen\n");
  QApplication app(argc, argv);
  setlocale(LC_NUMERIC, "C"); // Match main.cc: SDDS numbers always use a decimal point.
  QTemporaryDir artifacts(QCoreApplication::applicationDirPath() + "/test-artifacts-XXXXXX");
  require(artifacts.isValid(), "create test artifacts in object directory");
  artifacts.setAutoRemove(false);
  fprintf(stdout, "sddseditor_tests artifacts: %s\n", qPrintable(artifacts.path()));
  QTimer warnings;
  QObject::connect(&warnings, &QTimer::timeout, []() {
    for (QWidget *widget : QApplication::topLevelWidgets())
      if (QMessageBox *box = qobject_cast<QMessageBox *>(widget)) {
        fprintf(stdout, "dialog: %s\n", qPrintable(box->text()));
        box->accept();
      }
  });
  warnings.start(10);
  messageBoxAccepter = &warnings;
  SDDSEditorTests::popupOwnerLifetime();
  SDDSEditorTests::enums(artifacts.path());
  SDDSEditorTests::enumClipboard();
  SDDSEditorTests::enumRejectedEdits();
  SDDSEditorTests::enumSorting(artifacts.path());
  SDDSEditorTests::enumFiltering(artifacts.path());
  SDDSEditorTests::enumPendingEdits(artifacts.path());
  SDDSEditorTests::enumCreatedCells(artifacts.path());
  SDDSEditorTests::enumMappingSyntax();
  SDDSEditorTests::enumEditorText();
  SDDSEditorTests::timeDisplay(artifacts.path());
  SDDSEditorTests::timeDisplayLifetime();
  SDDSEditorTests::newFiles(artifacts.path());
  SDDSEditorTests::cellEditorPainting(artifacts.path());
  SDDSEditorTests::plotArrays(artifacts.path());
  SDDSEditorTests::clearColumnSelectionInteractions();
  SDDSEditorTests::plotLongDouble(artifacts.path());
  SDDSEditorTests::everydayMouseInteractions();
  SDDSEditorTests::largeDocumentInteractions();
  SDDSEditorTests::expressionNesting();
  SDDSEditorTests::integerSeriesPrecision();
  SDDSEditorTests::xzInputLines(artifacts.path());
  SDDSEditorTests::integerFallbackPrecision();
  SDDSEditorTests::failedInputCleanup(artifacts.path());
  SDDSEditorTests::asciiPrecision(artifacts.path());
  SDDSEditorTests::longDefinitionText(artifacts.path());
  SDDSEditorTests::longTextTools(artifacts.path());
  SDDSEditorTests::windowsAndEncodingFixes(artifacts.path());
  SDDSEditorTests::portabilityAndEditingFixes();
  SDDSEditorTests::definitionNameEncoding();
  SDDSEditorTests::pendingTableActions();
  SDDSEditorTests::multilineSave(artifacts.path());
  SDDSEditorTests::additionalBugFixes();
  SDDSEditorTests::releaseAuditSaves(artifacts.path());
  SDDSEditorTests::releaseAuditSaveState(artifacts.path());
  SDDSEditorTests::dataPreservation(artifacts.path());
  SDDSEditorTests::editingSafety(artifacts.path());
  SDDSEditorTests::panelSizing(artifacts.path());
  const QString layoutInput = QFile::decodeName(qgetenv("SDDSEDITOR_LAYOUT_INPUT"));
  if (!layoutInput.isEmpty())
    SDDSEditorTests::filePanelSizing(layoutInput, artifacts.path());
  SDDSEditorTests::arrayViewer(artifacts.path());
  SDDSEditorTests::arrayHeatmap(artifacts.path());
  SDDSEditorTests::arrayHeatmapRangeText();
  SDDSEditorTests::safeSave(artifacts.path());
#ifndef _WIN32
  SDDSEditorTests::saveThroughSymlinkedFolder(artifacts.path());
  SDDSEditorTests::versionAccess(artifacts.path());
  SDDSEditorTests::saveKeepsGroup(artifacts.path());
  SDDSEditorTests::relativeVersionLinks(artifacts.path());
  SDDSEditorTests::accessWarningShown(artifacts.path());
#endif
  SDDSEditorTests::fixedParameter(artifacts.path());
  SDDSEditorTests::undo();
  SDDSEditorTests::emptyArrays(artifacts.path());
  SDDSEditorTests::filters();
  SDDSEditorTests::search();
  SDDSEditorTests::panelSearch();
  SDDSEditorTests::plot(artifacts.path());
  SDDSEditorTests::plotLifecycle(artifacts.path());
  SDDSEditorTests::reviewFixes(artifacts.path());
  SDDSEditorTests::sparseClipboard();
  SDDSEditorTests::parameterGrid(artifacts.path());
  SDDSEditorTests::interfaceChrome(artifacts.path());
  SDDSEditorTests::visibleTeardown();
  SDDSEditorTests::typeNamesFreed();
  SDDSEditorTests::searchDialogPointer();
  SDDSEditorTests::helpWindow(artifacts.path());
  SDDSEditorTests::aboutDialog(artifacts.path());
  SDDSEditorTests::menuAndTextFixes();
  SDDSEditorTests::displayAndRangeFixes();
  SDDSEditorTests::definitionAndPageFixes(artifacts.path());
  SDDSEditorTests::namesAndExactNumbers(artifacts.path());
  SDDSEditorTests::longTextAndArrayActions(artifacts.path());
  SDDSEditorTests::fixedTextAndDefinitions(artifacts.path());
  SDDSEditorTests::shapeFilterAndRowFixes();
  require(saveCheckFailures == 0, "save and plot snapshot regressions");
  fprintf(stdout, "PASS all sddseditor regressions\n");
  return 0;
}
