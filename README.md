# SDDS C/C++ Library and ToolKit

## Overview
The **SDDS (Self Describing Data Sets) Library** is a C/C++ library designed for handling structured scientific data efficiently. It provides a flexible data format and a set of utilities for writing, reading, and processing SDDS files in both ASCII and binary formats.

## Features
- Read and write **ASCII** and **binary** SDDS files.
- Supports **parameters**, **arrays**, and **column** data.
- Native categorical **SDDS6 enums**, with checked code/label dictionaries. See
  [enum format, APIs and migration requirements](SDDSlib/doc/enums.md).
- Includes utilities for **data compression (LZMA, Zstd, GZIP)**.
- Compatible with **MPI for parallel processing**.
- Provides numerical manipulation and mathematical utilities.

## Prerequisites
To compile and use the SDDS library, ensure you have installed the following dependencies on your system:

### RHEL, Fedora, CentOS, Rocky
```bash
sudo yum install epel-release
sudo yum config-manager --set-enabled crb
sudo yum install gcc gcc-c++ make zlib-devel libzstd-devel xz-devel hdf5-devel libaec-devel gsl-devel libpng-devel gd-devel liblerc-devel libdeflate-devel libtiff-devel qt5-qtbase-devel blas-devel lapack-devel mpich mpich-devel fftw-devel
```

### Ubuntu, Debian
```bash
sudo apt install --ignore-missing gcc g++ make zlib1g-dev libzstd-dev liblzma-dev libhdf5-dev libaec-dev libgsl-dev libpng-dev libgd-dev liblerc-dev libdeflate-dev libtiff-dev qtbase5-dev libblas-dev liblapack-dev liblapacke-dev libfftw3-dev mpich libmpich-dev
```

### OpenSUSE
```bash
sudo zypper install gcc gcc-c++ make zlib-devel libzstd-devel xz-devel hdf5-devel libaec-devel gsl-devel libpng-devel gd-devel lerc-devel libdeflate-devel libtiff-devel qt5-qtbase-devel blas-devel lapack-devel mpich mpich-devel fftw3-devel
```

### MacOS with MacPorts
```bash
sudo port install zlib zstd xz hdf5 libaec gsl libpng gd2 lerc libdeflate tiff qt5 mpich fftw-3
```

### Windows with Cygwin and MSVC
- Install Visual Studio 2022 with the **Desktop development with C++** workload.
- Install 64-bit Cygwin in `C:\cygwin64`; the build uses its `sh`, `uname`,
  `cp`, `rm`, and `mkdir` commands.
- Install GNU Make through Cygwin or Strawberry Perl. The launcher checks
  `C:\cygwin64\bin\make.exe` and `C:\Strawberry\c\bin\make.exe`.
- Install [Microsoft MPI](https://learn.microsoft.com/en-us/message-passing-interface/microsoft-mpi)
  (both the runtime and the SDK) if MPI support is needed. MPI is enabled only
  when the SDK's `Include/mpi.h` and `Lib/x64/msmpi.lib` are found, via
  `MSMPI_INC`/`MSMPI_LIB64` or the standard SDK locations.
- Install Qt for MSVC 2022 x64 with Widgets, Network, Print Support and
  **Qt Data Visualization**. The Windows build defaults to
  `C:\Qt\6.12.1\msvc2022_64`. Set `QT_DIR` to use another complete kit.
  Build the editor and plotter with the same kit and use its runtime DLLs
  and plugins when packaging them.
  With MSVC 14.31 and Qt 6.12.1, the build uses Cygwin `sed` to restore
  a workaround for compiler error C1001 in a private copy of
  `qhashfunctions.h` under each build directory. The Qt installation stays
  unchanged.
- `sddsplot` and `sddscontour` use `mpl_qt.exe` by default. Windows also
  builds `mpl_motif.exe` for `-device=motif`. Keep both viewers beside the
  programs. For development, put `%QT_DIR%\bin` on PATH when running the
  Qt tools outside the build launcher.
- Install and build GNU Scientific Library:

```bash
git clone https://github.com/rtsoliday/gsl.git
cd gsl
make -f Makefile.MSVC all
cd ..
```

- Download the HDF5 libraries:

```bash
wget https://github.com/HDFGroup/hdf5/releases/download/hdf5_1.14.6/hdf5-1.14.6-win-vs2022_cl.zip
unzip hdf5-1.14.6-win-vs2022_cl.zip
cd hdf5
unzip HDF5-1.14.6-win64.zip
cd ..
```

The repositories should have this sibling layout:

```text
parent\
  SDDS\
  gsl\
  hdf5\HDF5-1.14.6-win64\
```

After installing the prerequisites, build from an ordinary Command Prompt,
PowerShell terminal, IDE terminal, or Explorer without setting environment
variables manually:

```bat
build-windows.bat
```

The launcher discovers Visual Studio, initializes the x64 MSVC environment,
adds this checkout's runtime libraries, Qt and the POSIX tools to the child
process's `PATH`, and runs the build
from the repository root. It supports these commands:

```bat
build-windows.bat build
build-windows.bat clean
build-windows.bat rebuild
build-windows.bat test
build-windows.bat build 8
```

The default is an incremental parallel build using the machine's logical
processor count. The optional second argument sets the job count. Set
`QT_DIR`, `SDDS_CYGWIN_ROOT` or `SDDS_MAKE_EXE` before invoking the
launcher to override the default tool locations. The selected Qt SDK supplies
both the build tools and runtime libraries. Cygwin remains a build-tool
dependency because the existing make recipes use POSIX shell commands, but it
is no longer necessary to enter a configured Cygwin terminal.

The Windows data-processing tools accept UTF-8 enum labels on the command line.
Long option lists can use SDDS argument files (`@@options.txt`), with one
argument per line, to stay within Windows' command-line length limit.

## Repository Structure
```
📦 SDDS Repository
├── meschach/       # Meschach library used by sddspseudoinverse
├── xlslib/         # xlslib (Excel) library used by sdds2spreadsheet
├── zlib/           # GZip support for Windows
├── lzma/           # LZMA support for Windows
├── mdblib/         # memory management and utility functions
├── mdbmth/         # mathematical computations and numerical analysis functions
├── rpns/code       # RPN (Reverse Polish Notation) libraries
├── namelist/       # namelist pre-processor for C programs
├── SDDSlib/        # SDDS library functions
│   ├── demo/       # demo SDDS programs
├── fftpack/        # fast Fourier transform library used by sddscontour and sddspseudoinverse
├── matlib/         # matrix manipulation functions
├── mdbcommon/      # general utility functions
├── utils/          # misc utility programs
├── 2d_interpolate/ # 2D interpolation libraries
│   ├── nn/         # Natural Neighbours interpolation library
│   ├── csa/        # Cubic Spline Approximation
├── png/            # PNG support for Windows
├── gd/             # GD support for Windows
├── tiff/           # TIFF support for Windows
├── SDDSaps/        # SDDS ToolKit applications
│   ├── sddsplots/  # SDDS plotting tool (see SDDSaps/sddsplots/sddsplot-json-schema.md for JSON output schema)
│       ├── qtDriver/  # plotting GUI used by sddsplot
│       ├── winMotifDriver/  # Windows plotting tool (deprecated)
│       ├── motifDriver/     # Motif (Linux and MacOS) plotting tool (deprecated)
│   ├── sddscontours/   # SDDS contour plotting tool
│   ├── pseudoInverse/  # SDDS matrix applications
├── levmar/         # Levenberg - Marquardt algorithm
├── pgapack/        # Parallel Genetic Algorithm
├── LICENSE         # Licensing information
└── README.md       # This file
```

## Compilation
1. Clone the repository:
   ```sh
   git clone https://github.com/rtsoliday/SDDS.git
   cd SDDS
   ```
2. Build using `make`:
   ```sh
   make -j
   ```

On Linux, the build prefers `/usr/bin/pkg-config` so an active Conda
environment does not select Conda's Qt through its `pkg-config` wrapper.
This also applies inside `rhel8-shell`, where `/usr` refers to the container.
To select another installation, set `PKG_CONFIG` and, if needed,
`PKG_CONFIG_PATH` explicitly, for example `make -j4 PKG_CONFIG=/path/to/pkg-config`.
Run `make clean` before switching between host and container builds or Qt
installations, then rebuild in the selected shell.

`CC`, `CXX`, `CPPFLAGS`, `CXXFLAGS` and `LDLIBS` from the environment (for
example from an activated Conda compiler package) are ignored, so the platform
defaults are always used. Override them on the make command line, for example
`make -j CC=clang`, or add flags with `EXTRA_CFLAGS`/`EXTRA_CXXFLAGS`.

### Building Linux x86-64 RPMs

The default Linux build can embed APS compatibility paths for local deployments.
For distribution, use a clean checkout with the system GSL, OpenSSL, Qt 5 Data
Visualization, LAPACK and BLAS development packages, Tcl and `rpmbuild`.
Clear the site paths at build time so RPM can check the binaries normally.

```sh
make clean
make -j GSL_COMPAT_LIB_DIR= OPENSSL_COMPAT_LIB_DIR= QT5_DATAVISUALIZATION_COMPAT_LIB= MKLROOT=
cd rpm
tclsh build.tcl
```

Run the packaging step in a dedicated build account or with an isolated
`HOME`. It initializes `~/.rpmmacros` and replaces the SDDS staging directories
under `~/rpmbuild`. Check the exit status and confirm that both `SDDSToolKit`
and `SDDSToolKit-devel` were built in `~/rpmbuild/RPMS/x86_64/`.

## Usage

### Writing an SDDS File
Run the C demo in a scratch directory. It writes `example.sdds` in the
current directory and ignores command-line arguments.
```sh
sdds_write_demo
```
It creates a file with various **parameters, arrays, and columns**.

### Reading an SDDS File
Read the example from the same directory with the toolkit binaries on `PATH`.
```sh
sdds_read_demo example.sdds
```
This will print the parameters, arrays, and column values for each page in the SDDS file.

## API Reference
The SDDS API provides functions for defining and manipulating SDDS datasets. Some key functions include:
- `SDDS_InitializeOutput(SDDS_TABLE *table, int mode, int pages, const char *description, const char *contents, const char *filename)` - Initializes an SDDS output file.
- `SDDS_DefineParameter(SDDS_TABLE *table, const char *name, ... )` - Defines a parameter.
- `SDDS_DefineArray(SDDS_TABLE *table, const char *name, ... )` - Defines an array.
- `SDDS_DefineColumn(SDDS_TABLE *table, const char *name, ... )` - Defines a column.
- `SDDS_WritePage(SDDS_TABLE *table)` - Writes a page of data to the SDDS file.
- `SDDS_ReadPage(SDDS_DATASET *dataset)` - Reads a page from an SDDS file.

For more details, refer to the **[SDDS API documentation](https://ops.aps.anl.gov/manuals/SDDSlib/html/files.html)**.

## Thread Safety
The SDDS libraries support concurrent use by multiple threads when each thread
uses its own `SDDS_DATASET` objects and caller-owned data. Internal error stacks
and many former static scratch buffers are thread-local, and process-global
settings are guarded by internal locks.

Shared dataset handles, shared RPN arrays, file streams, and caller-owned
objects are not automatically serialized. Callers must lock around those shared
objects when using them from multiple threads. Process-global settings remain
process-global even though updates are protected against data races.

For details, see [SDDSlib/doc/thread-safety.md](SDDSlib/doc/thread-safety.md).

## Tests

Use `make test-quick` for the C and C++ library tests and a focused set of CLI
checks covering validation, conversion, appending and merging, joins, numerical
processing, and HDF5 round trips. Use `make test` for the full suite, including
the complete CLI regression matrix. Both targets build their prerequisites.

To rerun the Python suite after building, use `pytest -q` from the repository
root. Pytest discovers tests under `tests/` and skips generated files in
`tests/artifacts/`.


## FAQ
For answers to common questions about the SDDS toolkit, see the [FAQ](SDDSaps/doc/FAQ.md).

For plotting text and symbols, see the [sddsplot character charts](SDDSaps/doc/sddsplot-character-charts/README.md),
with a chart and title/label codes for every supported character set.

## ChatGPT Assistant
A custom **[ChatGPT SDDS C/C++ Language Assistant](https://chatgpt.com/g/g-67376bce92308190a01b7056cdd3d74a-sdds-c-c-language-assistant)** is available to help write new SDDS software.

## CODEX Environment Setup
To develop SDDS features using the [chatgpt.com/codex](https://chatgpt.com/codex) environment, initialize the container with the required libraries:

```bash
apt-get update
apt-get install -y zlib1g-dev libzstd-dev liblzma-dev libhdf5-dev libaec-dev libgsl-dev libpng-dev libgd-dev liblerc-dev libdeflate-dev libtiff-dev qtbase5-dev libblas-dev liblapack-dev liblapacke-dev mpich libmpich-dev libqt5datavisualization5-dev
```

## License
This library is distributed under the **Software License Agreement** found in the `LICENSE` file.

## Authors
- M. Borland
- C. Saunders
- R. Soliday
- H. Shang

## Acknowledgments
This project is developed and maintained by **[Accelerator Operations & Physics](https://www.aps.anl.gov/Accelerator-Operations-Physics)** at the **Advanced Photon Source** at **Argonne National Laboratory**.

For more details, visit the official **[SDDS documentation](https://www.aps.anl.gov/Accelerator-Operations-Physics/Documentation)**.
