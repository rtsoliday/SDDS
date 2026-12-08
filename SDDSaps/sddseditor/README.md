# SDDS editor

## Build selection

Build the SDDS libraries from the repository root first with `make -j`.
The editor supports Qt 5 and Qt 6. Its code generator (`moc`), headers and
libraries must all come from the same Qt installation.

On Linux and macOS, select the version explicitly when needed:

```sh
make -C SDDSaps/sddseditor QT_MAJOR=5
make -C SDDSaps/sddseditor QT_MAJOR=6
```

The selected Qt installation must be visible to `pkg-config`, including its
Widgets and PrintSupport packages. Set `PKG_CONFIG_PATH` for installations
outside the default search path, and `MOC` if the matching generator is outside
the standard locations. On both Linux and macOS the build uses Qt 6 when
`pkg-config` finds it and falls back to Qt 5, which must be 5.15 or later.
Qt 6 builds enable C++17. Changing Qt installations rebuilds the editor's
objects and generated header automatically.

On Windows, use the MSVC environment initialized by `build-windows.bat`.
The default kit is `C:/Qt/6.12.0/msvc2022_64`. To build the editor with a
different Qt 5 or Qt 6 MSVC kit, pass its root directory:

```sh
make -C SDDSaps/sddseditor QT_DIR=C:/Qt/5.15.2/msvc2019_64
```

Use a Qt kit compatible with the compiler, and put its `bin` directory on
`PATH` when running the editor or tests so that Windows finds the matching
Qt DLLs. The make recipes also use Cygwin's `cmp` to detect configuration
changes.

## Regression tests

After building the repository, run:

```sh
make -C SDDSaps/sddseditor tests
```

The regression target also requires the matching Qt Test module (`Qt5Test` or
`Qt6Test` in `pkg-config` on Linux/macOS, or the kit's Test library on Windows).

The target builds `SDDSEditorTests.cc` and `PlotSnapshotProbe.cc` with the normal
repository toolchain and runs Qt with `QT_QPA_PLATFORM=offscreen`. Tests exercise
creating files with File → New (inline validation, initial values, array
shapes, unsaved-change prompts and ASCII/binary round trips), transactional
saves (including gzip and xz), version collisions, fixed parameter
insertion, cell and structural undo/redo, sorting, resizing, empty arrays in SDDS
and HDF, numeric row filters, search invalidation, plotting unsaved edits, and
parameter panel sizing when opening files, resizing the window, and manually
dragging splitter handles (including empty array panels).
Column search checks cover all columns with no selection, one or several
selected columns, repeated Enter, case-insensitive matches, filtering and page
changes. Search/replace checks also cover pending edits in highlighted results,
refreshing matches with Next/Previous, and identical replacements preserving
undo/redo history.
Further checks cover copying pending edits, stable sorting of numerically equal
values, consistent placement of invalid numeric cells, refreshing row filters
after column type/name changes, and exact long-double result formatting.
Enum checks cover `label (code)` display, state choices, rejected edits leaving
Undo unchanged, clipboard labels, label sorting and filtering, pending edits,
cells the editor creates, mapping changes and the documented mapping syntax, and
ASCII and binary save/reopen.

Additional regressions cover pending main-table and array-viewer edits, filtered
search/replace and formula operations, all 256 character bytes and Unicode strings
in plain/gzip/xz saves, signed zero, failed HDF exports and HDF names of `.`.
They also cover literal token text in formulas, embedded NUL rejection, trailing
empty clipboard rows, lossless transfers between the main tables and array
viewers, CSV validation and unequal array lengths, and main-window Undo/Redo
with a pending viewer edit. Further checks cover newlines inside CSV text,
fixed parameters on inserted pages, negative (trimmed) string field lengths in
attribute editors and type changes, and edits that change nothing adding no
Undo step. Name checks cover row filters on bracketed (`[Q[0]]`), case-sensitive
and `i`/`row` column names, and plotting columns whose names contain brackets.
Formula checks cover exact long64/ulong64 fill series and expressions beyond
2^53, and NaN results. Computed float/double values that underflow to zero are
rejected without changing data; representable subnormal values remain valid.
Checks also cover unchanged sorts and array resizes preserving Redo and the
saved state, pending viewer edits on Escape/reject, and subnormal heatmap bounds.
Long-string checks open and commit values beyond 32,767 characters in each table
and the array viewer, then save and reload them. Rendering checks verify that
open cell editors cover the original text in all tables and the array viewer,
in both light and dark themes. Array action checks cover formula
sequence numbers across unequal array lengths, rectangular keyboard paste from
an active cell editor, and viewer Undo/Redo with pending edits in the main window.
Fixed-parameter checks cover literal backslashes, quotes, whitespace and all 256
character bytes in ASCII/binary and plain/gzip/xz saves, including loading and
resaving escaped definitions. Definition checks reject inserted names containing
NUL, preserve field lengths beyond one million, and keep Undo/Redo and the saved
state when attribute dialogs are accepted without changes.
Editing other parameter attributes also preserves empty fixed strings and fixed
zero-byte characters. Window and encoding checks cover closing the editor while
its search dialog and array viewers are open, HDF export into a directory with a
non-ASCII name, CSV text encoding, array viewer pastes of differently formatted
equal values, attribute edits leaving unchanged definition text untouched, and
the load warning for text the system encoding cannot represent. Shape checks
cover accepting the Resize dialog for a dimension above one million and changing
an array's number of dimensions. Row filter checks reject a stray sign or dot
before an operator, and inserting rows into a document without columns changes
nothing.

Long-text checks also cover editing definitions, fixed values, search replacements
and formula templates beyond 32,767 characters. Staged saves verify that SDDS can
read the generated header before replacing a destination; oversized definitions
are rejected while preserving the file and unsaved edits. Floating-point checks
require exact ASCII and binary round trips in plain/gzip/xz files, using each
platform's native long-double precision (the tests select the library's 64-bit
long-double mode on MSVC and Apple Silicon).

Parameter grid checks wrap twelve parameters into groups and verify the mapping
between grid cells and parameters, read-only name cells, a compact panel that
shows every grid row, copy and paste across the boundary between groups, Undo
of grid edits and pastes after the grid reflows, selection kept through a
reflow, Move Up/Down with Undo, and outline filtering and navigation. Interface
checks also cover header type badges and array shape chips, the outline's
column list and SDDS version, and the Messages badge count.

Mouse and keyboard checks select disconnected cells in columns, both array
views, and wrapped parameter groups, then copy and paste with the platform's
native shortcuts. They verify gap preservation, filtered-row handling, Undo,
single-click editing, Shift-click and drag selection, and right-click selection
preservation. Parameter names and metadata select their corresponding values;
tests also exercise additive name/metadata clicks, double-click definition
dialogs, and context-menu Move Up and Delete on disconnected parameters.

Input failure checks repeatedly open truncated headers, invalid modes, conflicting
byte-order declarations and broken includes in plain/gzip/xz files. They verify
that streams are released and the current document is preserved. The xz checks
also cover blank page separators, final lines without a newline, bounded line
reads and end of file. Integer-expression checks reject floating-point fallback
that would round a large operand, literal, intermediate or fractional result into a valid
integer, and retain exact `floor`/`ceil` operations and ordinary small formulas.
Fill Series also rejects integer calculations that would silently round away a
fraction, while retaining exact series up to the unsigned 64-bit maximum.
Formula and row-filter parsers bound recursive nesting to 256 levels so excessive
parentheses, unary operators or chained powers produce an error instead of
exhausting the process stack. Regressions cover million-level nested input and
ordinary expressions with functions and operator precedence.

Large-document checks cover parameter metadata beyond the first 5,000 definitions
and column-panel search patterns longer than 32,767 characters. Row-filter checks
compare fractional and scientific decimal thresholds exactly against adjacent
64-bit integers, including signed values, zero and nonfinite comparisons.

Executables are built under the platform object directory (`O.Linux-x86_64` on
Linux). The plotting probes are named `test-bin/sddsplot` and `test-bin/mpl_qt`;
only the test process prepends that directory to its PATH. They copy the plot
input and record arguments, verifying both launches without opening a window.
They do not replace installed programs. Lifetime checks keep the viewer open
after the renderer exits and verify that closing the viewer or editor removes
the snapshot.
Separate checks exercise renderer/viewer failures and missing helpers.

Plot checks clear `SDDS_LONGDOUBLE_64BITS` and include longdouble parameters,
arrays and columns with both ASCII and Binary selected for saving. They verify
portable ASCII plot snapshots, exact values and definitions, the unchanged
save-format choice and binary-read environment, and successful ASCII saves.
Array Plot checks cover the toolbar and context menu, switching between tables
that retain their current cells, pending edits, literal array names, multiple
pages, and one-, two- and three-dimensional arrays. Deselection checks cover the
Columns panel's Clear selection button, Escape, pending edits and search scope.

The test prints each result and its fixture directory. Fixtures are retained in
`O.*/test-artifacts-*` for inspection, and the normal `make clean` target removes
them with the object directory. Versioned symlink checks run on Unix platforms,
and on Windows when the account can create symbolic links (Developer Mode or an
elevated prompt); otherwise they are reported as skipped.
Checks of saving and exporting through symbolic links, relative versioned links,
and kept groups and modes run on Unix only. They cover links in symlinked folders,
chains and loops of links, dangling links, a typed `..`, a `..` that leads to a
folder the system cannot find, new versions under different umasks, and the Saved
message when a group cannot be kept. Group checks need an account in a second
group, and the Saved message check needs `/etc/passwd` in a group the account is
not in; otherwise they are reported as skipped. Teardown checks cover hiding a
visible editor before destroying its documents and clearing its pointer when a
search dialog closes. The type-name allocation check uses glibc's heap counters
and requires glibc 2.33 or later.

The editor stages SDDS saves, CSV exports and HDF exports beside the destination before
replacing it. Failed saves and exports preserve the existing file. A replacement
keeps the group and mode of the file it replaces. If the group cannot be kept, as
when the file's group is one its owner has left, the Saved message says so and the
new group gets only what others had. On Unix, destinations are resolved the way the
system resolves them, so `..` in a link or a typed path means the parent of the
real folder, even when that folder was reached through a symbolic link. A loop of
links is refused, and so is a destination whose folder the system cannot find,
rather than guessing a folder by removing `..` from the text. Versioned symlink
saves select an unused version and create it exclusively before replacing the
link. The new version keeps the previous version's group and mode, and the link
keeps its spelling, so a relative link stays relative. On Windows the replacement is a native symbolic link (not a `.lnk`
shortcut), which needs the same permission and holds an absolute path; the Unix
resolution and access rules above have not been applied or tested there.
Plot uses an ASCII snapshot of the current unsaved data, independently of the
selected save format. This supports longdouble fields on platforms with 64-bit
native long doubles. The editor looks for `sddsplot` and `mpl_qt` beside the
editor, then on PATH. When it finds `mpl_qt`, the editor generates a Qt plot
stream, starts the viewer directly, and keeps the snapshot until the viewer or
editor closes. Zoom and replot pass arguments through JSON and QProcess,
preserving names and paths without shell interpretation. If `mpl_qt` is
unavailable or an older viewer rejects the command-file option, `sddsplot` uses
its default device, typically the Motif viewer on Windows. When `SDDS_DEVICE`
or `MPL_DEVICE` is set, `sddsplot` handles device selection directly. In those
cases the editor keeps the snapshot until it closes. Helper failures appear in
Messages.
Select a cell in a column or numeric array and click **Plot**. The toolbar follows
the last active table; arrays also have **Plot** in their right-click menu.
Arrays plot values against the zero-based flat element index, with the last
dimension varying fastest in multidimensional arrays. Each page is plotted
separately; array plotting does not use an unrelated Time column.

When column rows or array elements are present, the parameter panel initially
fits the height of its rows and header. Extra vertical space goes to the populated
column and array panels. All panels remain manually resizable, including panels
without definitions. Parameter-only data can use the available height.

To include a read-only panel layout check with an existing SDDS file, run:

```sh
SDDSEDITOR_LAYOUT_INPUT=/path/to/file.sdds make -C SDDSaps/sddseditor tests
```

This checks that the panels fill the splitter when loading before or after the
window is shown and when resizing it. Screenshots are retained with the test
artifacts; the supplied file is never saved or modified.

## Interface

The toolbar holds New, Open, Save, Undo/Redo, a page stepper (previous arrow, page
list with the page count, next arrow), Filter rows, Plot (current column or numeric array), Array
viewer, and the ASCII/Binary save format. Parameters, columns and arrays are
shown in separate panels. Click a panel title to collapse or expand it, or use
the **View** menu. Each panel header shows its count and common actions (Insert
and Attributes; Attributes edits the definition of the current cell's
parameter, column or array).

Choose **File → New...**, the **New** toolbar button, or **Ctrl+N** (**Cmd+N** on
macOS) to create a file, including while another file is open. The setup dialog
has a card each for parameters, columns and arrays, laid out like the main
window's panels. Add or remove definitions and set their names, SDDS types and
units. Parameters take an initial value, the Columns card sets the row count,
and arrays take a shape such as `5`, `3x4` or `2, 3, 4`. An optional description
is stored in the file header. Invalid or duplicate names, values that do not fit
their type, and malformed shapes are outlined as you type, the first problem is
described beside the buttons, and **Create** is enabled once everything can be
saved. New files have one page. Blank values start at zero for numbers, empty
for strings and a space for characters. Remove every definition to start with an
empty file. Symbols, descriptions, formats and other attributes can be edited
afterward with the Attributes actions. Cancel keeps the current document. Before
replacing a modified document, the editor offers Save, Discard and Cancel. The
new document has no filename and Save asks for a destination.

The Columns panel also has **Clear selection**, which commits pending edits,
removes the selection and returns the panel search to all columns. **Esc** clears
selection in a table. While editing a cell, the first Esc cancels that edit;
press Esc again to clear selection.

The outline sidebar on the left shows the file name, its description (or
contents), the page, row and SDDS version counts, and every parameter, column
and array with a colored type marker. Its filter box hides names that do not
contain the typed text, and clicking an entry shows that definition in its
panel. The entry for the current cell is highlighted. **View → Outline**
(Ctrl+Shift+O) hides or shows the sidebar.

Types appear as colored badges: blue for integer and enum types, green for
floating-point types and amber for string and character. Column and array
headers show the name above the type badge, a shape chip for arrays (`4×2`)
and the units. The header band spans the whole table, and the selected
column's header is tinted with an accent underline. Tables draw light row
rules and fainter column rules. In the Arrays panel, cells past the end of an
array shorter than the longest one are hatched, so they cannot be confused with
empty strings.

Floating-point values are shown with the fewest digits that convert back to
exactly the same number (0.1, not 0.10000000000000001). Rows hidden by the row
filter are never changed: copy, paste, delete, search/replace, fill and formula
operations act only on visible rows, and a paste fills successive visible rows. Resizing an
array keeps each element at its indices, and so does changing its number of
dimensions in the attribute editor: added dimensions have length 1, and removing
dimensions keeps the elements whose removed indices are 0. Delete clears the
selected cells; on macOS the Delete (backspace) key does too. Export HDF writes `/` and `%` in SDDS
names as `%2F` and `%25`, because HDF5 uses `/` as a path separator. A name of
`.` is written as `%2E`, because HDF5 reserves it for the current group. Column and
array headers have an **Attributes...** menu item, so definitions without rows
can still be edited.

Character fields hold a single byte, displayed as Latin-1. Characters outside
that range must use a string field. String data and CSV exports use the system's
local 8-bit encoding with both Qt 5 and Qt 6. If a file contains text that this
encoding cannot represent (for example Latin-1 bytes on a UTF-8 system), loading
it shows a warning: those characters appear as replacement characters and a save
stores them that way. Attribute dialogs rewrite only the fields you change. Floating-point formatting preserves negative
zero as `-0`. String fields and definition text reject embedded NUL characters,
which the SDDS text format cannot preserve.

ASCII saves retain enough digits to recover the exact floating-point value.
Long text can be edited without truncation, but SDDS header limits still apply
to definitions and fixed values. A save that would produce an unreadable header
leaves the destination intact and reports how to shorten the definition or use
a non-fixed string parameter.

Copying a non-contiguous selection copies the rectangle around it. Other
programs receive empty fields for the unselected cells. Pasting inside the
editor or an array viewer leaves the matching target cells unchanged.
Copy commits pending cell edits before reading the selection. Numeric sorts
preserve the original order of equal values, with NaN and invalid numeric text
after valid numbers in either direction. Column definition changes immediately
refresh an active row filter; renaming a referenced column disables that filter
and shows all rows.

Row filters match column names case-sensitively first, then ignoring case.
Decimal and scientific values are compared without rounding the threshold to
the platform's floating-point precision, so filters distinguish adjacent 64-bit
integers even when the threshold includes a decimal point or exponent.
Write a name in brackets when it is not a plain identifier, including names
that contain brackets (`[Q[0]] > 0`); a bracketed name always refers to a
column, even one named `row`, `i`, `true` or `false`. Fill Series and numerical
expressions using integer literals, +, -, *, exact division, abs, floor and ceil
compute integer cells with exact 64-bit arithmetic. Other expressions use the
platform's floating-point arithmetic; integer destinations reject fallback when
a large operand or literal would lose precision, or when an intermediate or result is too large
to distinguish integers from fractions. This keeps long64 and ulong64 values
from silently rounding on MSVC and Apple Silicon. Expressions that produce NaN
or infinity store `nan`, `inf` or `-inf` in floating-point cells.

The parameter panel lists Name, Type, Units, Value and Description for each
parameter. When the panel is wide enough, parameters wrap into up to six groups
side by side (at least three parameters per group), filling each group top to
bottom before the next. The grid reflows when the panel width changes, keeping
the selection; a panel at its automatic height refits to the new row count.
Only the value can be edited; double-click the type to change it, or the name,
units or description to open the attribute editor. Units and Description are
hidden when no parameter defines them. Copy, paste, Delete, Fill Series and the
formula tools treat parameters as one list in their file order, so a paste
continues from the end of one group into the next. Undo targets the same
parameter after a reflow. Right-click a parameter for Attributes, Change Type,
Move Up, Move Down and Delete; Move Up/Down move every selected parameter and
replace the former drag-to-reorder row headers. Numeric data is right-aligned.

When a row filter is active, a chip next to the Columns title shows the
expression and visible row count. Click it to edit the filter or × to clear
it. The Columns search box finds text in selected columns, or all columns if
none are selected. Press Enter to move through matches in row order and wrap
back to the beginning. Selecting a search result keeps the original search
scope; selecting cells or columns yourself changes it. Searches ignore case
and skip filtered rows.

The status bar shows the save state (a green dot when saved), file, page,
current cell with its type, row counts and the last undoable action. Messages
that used to appear in the top console are shown briefly in the status bar and
kept in the message log. Open the log with **Messages** (Ctrl+Shift+L); a badge
on the button counts unread messages.

**Info → Help** (F1) opens a nonmodal help window that can stay open beside the
editor. A topic list on the left follows the text as it scrolls. The find bar
(Ctrl+F) highlights every match. Press Enter or the platform's Find Next key
(F3, or Cmd+G on macOS) for the next match, and Shift with either key for the
previous one. Shortcuts in the help text are shown as the current platform
displays them. **Info → About** shows a small animation that runs only while the
dialog is open; click the coffee mug to refill it.

The editor uses its own light or dark palette, chosen from the desktop palette
at startup (Qt 6.5+ also follows later desktop changes). Icons are drawn in
code, so the editor needs only the Qt Widgets module. The table font is the
first installed of Source Code Pro, JetBrains Mono, Cascadia Mono, Consolas,
Menlo, DejaVu Sans Mono or Liberation Mono, falling back to the system
fixed-width font.

## Column time display

Right-click the header or a cell of a numeric column whose name contains
`Time` (case-insensitive) and whose units are blank or seconds (`s`, `sec`,
`secs`, `second`, `seconds`), and choose **Time display**. Columns in other
units, such as `TimeOfDay` in hours, do not offer it. **Epoch (raw)** is the
default; **Date/time — Local** and **Date/time — UTC** interpret the stored
number as Unix epoch seconds since January 1, 1970 UTC. A duration in seconds,
such as an elapsed time, would display as a date near 1970. Dates use
`yyyy-MM-dd HH:mm:ss.zzz`, rounded to milliseconds, with the time zone shown
beside the date. Local time follows the computer's time zone and daylight-saving
rules; the zone abbreviation tells apart the repeated hour when clocks fall back.
The column header identifies the active date display, and cell tooltips show the
exact epoch value, or why a value is shown raw; empty cells have no tooltip.
Empty, invalid, nonfinite and out-of-range values remain raw; supported
displayed years are 0001 through 9999.

This is a display setting for each column, retained across pages, column
reordering and renaming until a different document is opened or created.
Deleting a column, or changing its type or units so it no longer qualifies,
forgets the setting, so a later column with the same name starts raw; Undo
restores the setting along with the column. Parameters, arrays and nonnumeric columns
keep their usual display. Cell editing, Copy, sorting, filtering, formulas and
all file output continue using the original numeric values and precision.
Switching time display does not mark the document modified or add an Undo step,
and the setting is never written into the SDDS file.

The editor regression target covers time-menu eligibility by name, type and
units, UTC/local rendering, the daylight-saving fall-back hour, fractional and
negative epochs, raw fallback and its tooltips, copying/editing, independent
columns, pages/reordering/undo, renaming, deleting and retyping, and ASCII/binary
round trips. The date display
screenshot is retained in the test artifact directory.

## Multidimensional array viewer

Right-click an array header or cell and choose **Open Array Viewer...**, or use
**Edit → Array → Open Array Viewer...**. Each viewer is a separate, nonmodal
window. It displays the selected array on the main editor's current page.

Choose row and column dimensions above the grid. Choosing an axis already in use
swaps the axes; the stored array is never transposed. Other dimensions have spin
boxes and sliders for selecting slices. All indices start at zero, and the full
coordinate and value appear beneath the grid and in cell tooltips. One-dimensional
arrays use a single column. Empty arrays display their shape and an empty message.

Edits use the existing SDDS type validation and update the main table immediately.
Undo/Redo share the editor's history and keep targeting the same array element
after slice changes or closing the viewer. The existing policy of clearing cell
history on a page switch still applies. Slice indices are visibly clamped when a
new page has smaller dimensions. Deleted or renamed arrays become unavailable;
loading a different document closes its viewers.

Copy/Paste supports rectangular selections, and **Copy slice** copies the current
plane. A paste must fit entirely inside the plane and contain valid values; invalid
pastes make no changes. Each paste is one undo operation. Internal array-viewer
copies preserve tabs and newlines in text cells. **Ctrl+S** saves the SDDS document;
closing a viewer does not discard its edits. Slice CSV export is not included.

Enable **Heatmap** to color numeric array cells while keeping their values visible
and editable. **Current slice** scales colors from the smallest to the largest
finite value in the displayed plane and updates after edits, undo, axis changes,
and page changes. **Fixed range** starts with the current slice's limits; edit
**Min** and **Max** and press **Apply** (or Enter) to set bounds that remain fixed
across slices and pages. Values outside those bounds use the end colors. Limits
accept scientific notation and must be finite, with Min no greater than Max.
Min, Max and the legend tooltips show limits the way the array's cells show
values (-6.9999 in a double array), using more digits only when that text would
not convert back to exactly the same limit.

The purple-to-yellow legend shows the active bounds. Missing, invalid, NaN and
infinite values appear gray and are excluded from automatic bounds. A constant
slice uses the middle color; an empty or all-nonfinite slice has no automatic
range. String and character arrays keep the ordinary grid even if their contents
look numeric. Heatmap settings affect only the display, not saved data, copied
values, or undo history. Batch edits share one deferred automatic range scan.

The regular `tests` target covers 1D through 4D arrays, axis changes, empty slices,
clipboard handling, shared and structural undo, page changes, file round trips,
and closing/replacing viewer documents. Heatmap tests cover automatic and fixed
scales, exact cell text, Min/Max text matching double, float and long double
cells, edits/undo, empty and nonfinite data, extreme numbers, page changes, and
numeric type gating. Viewer and heatmap screenshots are retained
in the test artifact directory.

## Enum values

SDDS6 files can declare parameters, columns and arrays of type `enum`. Each one
has its own mapping of signed 32-bit codes to labels, such as
`0:OFF,10:ON,-1:FAULT`. The file stores codes; the editor shows and edits
labels. `SDDSlib/doc/enums.md` describes the format and the toolkit commands.

Cells show the label and its code, such as `ON (10)`, and editing a cell offers
the declared states in mapping order. Typed, pasted, replaced and formula values
must match a declared label exactly, including case; a value that does not is
rejected without changing the data or the Undo history. Copy copies labels.
Delete leaves enum cells unchanged. Rows, pages and array elements the editor
adds start at the state of code 0; when the mapping has no code 0 they stay blank
and Save names the first cell that still needs a state. Sorting compares labels
in UTF-8 byte order, not codes. Row filters compare labels as text and never use
codes, so `State == "ON"` matches and the labels `01` and `1` stay distinct.
Plot shows an enum column's labels as categories; enum arrays cannot be plotted.

To change a mapping, edit **Enum mapping** in the element's **Attributes**: a
comma-separated list of `code:label` pairs with unique codes and unique labels,
where `\,`, `\:`, `\\` and `\"` write a comma, colon, backslash or double quote
in a label, and `\n`, `\r` and `\t` write a newline, carriage return or tab. Values
keep their labels, so `7:OFF,8:ON,9:FAULT` renumbers the states above without
changing the data. A mapping that drops a label still used on any page is
refused, and the message names the first value that uses it. A fixed value must
be one of the labels. The editor does not create enum elements or change their
type: File → New and the Insert dialogs offer no enum type, and type changes are
refused for enums. Use `sddsmakedataset -enumValues` to create them and
`sddscast` to convert them to and from other types.

A file with any enum is saved as SDDS6, which SDDS readers older than version 6
cannot read. CSV and HDF export refuse enum elements; convert them with
`sddscast` first.
