/**
 * @file SDDSEditor.h
 * @brief Qt GUI for editing SDDS files.
 *
 * This class provides a simple Qt based editor for parameters,
 * columns and arrays of an SDDS file. It supports multiple pages
 * and allows the user to modify attributes such as the data type.
 */

#ifndef SDDSEDITOR_H
#define SDDSEDITOR_H

#include <QMainWindow>
#include <QTableView>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QRadioButton>
#include <QStandardItemModel>
#include <QVector>
#include <QSet>
#include <QString>
#include <QPoint>
#include <QUndoStack>
#include <QPointer>
#include <QCloseEvent>
#include <memory>

class QTemporaryDir;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

class QSplitter;
class QDialog;
class QProgressDialog;
class QToolButton;
class QToolBar;
class QDockWidget;
class QLabel;
class QLineEdit;
class QAction;
class QFrame;
class DataPanel;
class EditorHelpDialog;
class TwoLineHeaderView;
class ParameterPageModel;
class ParameterGridModel;
class ColumnPageModel;
class ArrayPageModel;
class StructuralChangeCommand;
class SDDSEditor;
struct StructuralSnapshot;

bool captureStructuralSnapshot(SDDSEditor *editor, StructuralSnapshot *snapshot);
bool restoreStructuralSnapshot(SDDSEditor *editor, const StructuralSnapshot &snapshot);
void pushStructuralUndoCommand(SDDSEditor *editor,
                               StructuralSnapshot &&before,
                               const QString &label);

struct ArrayStore {
  QVector<QString> values;
  QVector<int> dims;
};

struct PageStore {
  QVector<QString> parameters;
  QVector<QVector<QString>> columns;
  QVector<ArrayStore> arrays;
};

#ifdef _WIN32
#include <inttypes.h>
#endif

extern "C" {
#include "SDDS.h"
}

class SDDSEditor : public QMainWindow {
  Q_OBJECT

public:
  explicit SDDSEditor(bool darkPalette = false, QWidget *parent = nullptr);
  ~SDDSEditor();
  bool loadFile(const QString &path);

signals:
  void columnRowVisibilityChanged();

private slots:
  void newFile();
  void openFile();
  void saveFile();
  void saveFileAs();
  void saveFileAsHDF();
  void exportCSV();
  void pageChanged(int value);
  void copy();
  void paste();
  void deleteCells();
  void editParameterAttributes();
  void editColumnAttributes();
  void editArrayAttributes();
  void insertParameter();
  void insertColumn();
  void insertArray();
  void deleteParameter();
  void deleteColumn();
  void deleteArray();
  void insertColumnRows();
  void deleteColumnRows();
  void filterColumnRows();
  void clearColumnRowFilter();
  void fillSeriesSelection();
  void applyNumericalExpressionSelection();
  void applyTextFormulaSelection();
  void clonePage();
  void insertPage();
  void deletePage();
  void parameterCellMenuRequested(const QPoint &pos);
  void columnHeaderMenuRequested(const QPoint &pos);
  void columnCellMenuRequested(const QPoint &pos);
  void columnRowMenuRequested(const QPoint &pos);
  void arrayHeaderMenuRequested(const QPoint &pos);
  void arrayCellMenuRequested(const QPoint &pos);
  void plotColumn(int column);
  void plotArray(int column);
  void restartApp();
  void showHelp();
  void columnMoved(int logical, int oldVisual, int newVisual);
  void arrayMoved(int logical, int oldVisual, int newVisual);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void changeEvent(QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private:
  friend class StructuralChangeCommand;
  friend class SDDSEditorTests;
  friend struct StructuralSnapshot;
  friend bool captureStructuralSnapshot(SDDSEditor *editor, StructuralSnapshot *snapshot);
  friend bool restoreStructuralSnapshot(SDDSEditor *editor, const StructuralSnapshot &snapshot);
  friend void pushStructuralUndoCommand(SDDSEditor *editor,
                                        StructuralSnapshot &&before,
                                        const QString &label);

  /** Icon slot refreshed whenever the theme changes. */
  struct IconBinding {
    QPointer<QObject> target;
    int kind;
    int tone;
  };

  void applyTheme(bool dark);
  void showAbout();
  void buildToolBar(QAction *newAct, QAction *openAct, QAction *saveAct, QAction *undoAct,
                    QAction *redoAct, QAction *filterAct, QAction *arrayViewerAct);
  void buildStatusBar();
  void bindIcon(QObject *target, int kind, int tone = 0);
  void updateStatusBar();
  void updateFilterIndicator();
  void layoutParameterGrid();
  QModelIndex parameterSourceIndex(const QModelIndex &index) const;
  QModelIndex parameterValueCell(int row) const;
  QSet<int> selectedParameterRows() const;
  QVector<int> parameterRowsOrFallback(int fallbackRow) const;
  QAbstractItemModel *editModel(QTableView *view) const;
  QModelIndexList editIndexes(QTableView *view, const QModelIndexList &indexes) const;
  void moveParameters(int row, int delta);
  bool reorderParameters(const QVector<int> &order);
  void buildOutline();
  void rebuildOutline();
  void updateOutlineIcons();
  void updateOutlineSummary();
  void filterOutline(const QString &text);
  void syncOutlineSelection();
  void navigateToOutlineItem(QTreeWidgetItem *item);
  void findInColumnPanel();
  void updateColumnSearchScope();
  void flushPendingEdits();
  void loadPage(int page);
  void populateModels();
  void commitModels();
  void clearDataset();
  /** Ensures a dataset is initialized, creating an empty one if needed. */
  bool ensureDataset();
  bool writeFile(const QString &path);
  void keepFileAccess(int descriptor, const QString &previous);
  /** Post the message for a finished save or export, including access its replacement could not keep. */
  void reportSaved(const QString &path);
  /** Serialize current data without changing the document saved state. */
  bool writeDatasetFile(const QString &path, bool forceAscii = false);
  void plotData(int index, bool array);
  void clearColumnSelection();
  bool writeHDF(const QString &path);
  bool writeCSV(const QString &path);
  void editColumnAttributesAt(int column);
  void editArrayAttributesAt(int column);
  void changeParameterType(int row);
  void changeColumnType(int column);
  void changeArrayType(int column);
  void deleteParameterSelection(int fallbackRow);
  void deleteColumnSelection(int fallbackColumn);
  void deleteArraySelection(int fallbackColumn);
  void deleteParameterRows(const QVector<int> &rows);
  void deleteColumnIndexes(const QVector<int> &columns);
  void deleteArrayIndexes(const QVector<int> &arrays);
  void showParameterMenu(QTableView *view, int row, const QPoint &globalPos);
  void showColumnMenu(QTableView *view, int column, const QPoint &globalPos);
  void showArrayMenu(QTableView *view, int column, const QPoint &globalPos);
  void openArrayViewer(int column);
  void resizeArray(int column);
  void sortColumn(int column, Qt::SortOrder order);
  void searchColumn(int column);
  void searchArray(int column);
  void updatePanelSizing(int32_t pcount, int32_t ccount, int32_t acount);
  /** Formula tools on the selection in @p view; the slots pass the focused table. */
  void fillSeries(QTableView *view);
  void applyNumericalExpression(QTableView *view);
  void applyTextFormula(QTableView *view);
  bool applyColumnRowFilter(QString *errorText = nullptr, int *visibleRows = nullptr);
  void refreshColumnRowFilter(bool showMessageOnError);
  void message(const QString &text);
  void markDirty();
  /** Mark a change that Undo cannot revert, so the document stays modified until saved. */
  void markUnrecordedChange();
  /** Record that the document matches its file, after a load or a save. */
  void markClean();
  /** Follow the undo stack's clean state, so undoing back to the saved state clears Modified. */
  void undoCleanChanged(bool clean);
  bool replaceEnumMapping(int kind, int index, const QString &mapping,
                          const QString *newFixedLabel = nullptr);
  bool maybeSave();
  void updateWindowTitle();
  void closeEvent(QCloseEvent *event) override;
  QTableView *focusedTable() const;

  SDDS_DATASET dataset;
  bool datasetLoaded;
  bool dirty;
  /** Changes since the last load or save that are not on the undo stack. */
  bool unrecordedChanges{false};
  bool asciiSave;

  QPlainTextEdit *consoleEdit;
  QDockWidget *consoleDock;
  QComboBox *pageCombo;
  QToolButton *asciiBtn;
  QToolButton *binaryBtn;

  QToolBar *mainToolBar;
  QToolButton *pagePrevBtn;
  QToolButton *pageNextBtn;
  QLabel *pageCountLabel;
  QAction *filterAction;
  QAction *plotAction;

  QTableView *paramView;
  QTableView *columnView;
  QTableView *arrayView;
  TwoLineHeaderView *columnHeader;
  TwoLineHeaderView *arrayHeader;
  DataPanel *paramBox;
  DataPanel *colBox;
  DataPanel *arrayBox;
  QSplitter *dataSplitter;
  QSplitter *bodySplitter{nullptr};
  ParameterGridModel *paramGrid{nullptr};
  QTimer *parameterLayoutTimer{nullptr};
  bool layingOutParameters{false};
  int lastParameterLayoutWidth{-1};
  bool parameterPanelFitted{false};
  int lastParameterFitHeight{-1};

  /* Outline sidebar: file summary and a filterable list of definitions. */
  QFrame *outlinePanel{nullptr};
  QLabel *outlineFileIcon{nullptr};
  QLabel *outlineFileName{nullptr};
  QLabel *outlineDescription{nullptr};
  QLabel *outlinePagesValue{nullptr};
  QLabel *outlineRowsValue{nullptr};
  QLabel *outlineVersionValue{nullptr};
  QLineEdit *outlineFilter{nullptr};
  QTreeWidget *outlineTree{nullptr};
  QTimer *outlineTimer{nullptr};
  QFrame *filterChip;
  QToolButton *filterChipText;
  QLineEdit *columnSearchEdit;
  QVector<int> columnSearchColumns;
  QPersistentModelIndex columnSearchMatch;
  bool selectingColumnSearchMatch{false};

  QLabel *modifiedLabel;
  QLabel *pathLabel;
  QLabel *pageStatusLabel;
  QLabel *cellStatusLabel;
  QLabel *rowsStatusLabel;
  QLabel *statusMessageLabel;
  QLabel *undoStatusLabel;
  QToolButton *messagesButton;
  QTimer *statusMessageTimer;
  int unreadMessages;
  QPointer<QTableView> lastCellView;
  int visibleColumnRows;
  bool applyingTheme;
  QVector<IconBinding> iconBindings;
  ParameterPageModel *paramModel;
  ColumnPageModel *columnModel;
  ArrayPageModel *arrayModel;

  QVector<PageStore> pages;
  int currentPage;
  QString currentFilename;
  /** The file whose group and permissions the current save or export could not keep. */
  QString accessNotKept;
  int lastRowAddCount;
  QString lastSearchPattern;
  QString lastReplaceText;
  QString lastFillSeriesStart;
  QString lastFillSeriesStep;
  QString lastNumericalExpression;
  QString lastTextFormula;
  QString lastRowFilterExpression;
  QString rowFilterExpression;
  bool rowFilterActive;
  QUndoStack *undoStack;
  bool updatingModels;
  bool applyingStructuralUndo;
  bool darkPalette;
  QPointer<QDialog> searchColumnDialog;
  QPointer<EditorHelpDialog> helpDialog;
  QVector<QPointer<QDialog>> arrayViewers;

  /* Used only during initial load to provide progress through UI model building. */
  QPointer<QProgressDialog> loadProgressDialog;
  int loadProgressMin;
  int loadProgressMax;

  /* Debounce expensive repaints while the user is interactively resizing the window. */
  QTimer *resizeDebounceTimer;
  bool resizeUpdatesSuspended;
  QVector<int> lastParameterSelectionRows;
  QVector<int> lastColumnSelectionColumns;
  QVector<int> lastArraySelectionColumns;
  QVector<int> pendingColumnHeaderColumns;
  QVector<int> pendingArrayHeaderColumns;
  /** Snapshots used by viewers launched by sddsplot's default device. */
  QVector<std::shared_ptr<QTemporaryDir>> detachedPlotSnapshots;
};

#endif // SDDSEDITOR_H
