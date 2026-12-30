# Installing and Building

Echelon runs on **Linux only** (x86-64), and needs a GPU driver that supports
**OpenGL 4.6**. Mesa (AMD/Intel) and the NVIDIA proprietary driver both work.
Windows and macOS do not work yet.

## Option 1: the AppImage

Download `Echelon-<version>-x86_64.AppImage` from the
[releases page](https://github.com/ArnavChoudhary9/Echelon/releases), then:

```bash
chmod +x Echelon-*-x86_64.AppImage
./Echelon-*-x86_64.AppImage
```

It is one file and nothing is installed. It runs on distributions with glibc
2.34 or newer (Ubuntu 22.04, Debian 12, Fedora 35, RHEL 9 and later). If it
can't mount itself, for example in a container, set
`APPIMAGE_EXTRACT_AND_RUN=1` before starting it (untested). Then go on to [Launching the Editor](launching.md):
wherever this guide runs `./EchelonEditor`, use the AppImage file instead.

To write C++ code or your own renderer you need a source build instead.

## Option 2: build from source

The build scripts fetch the one external SDK they need (the Slang shader
compiler), generate project files with premake, and compile everything.

### 1. Install the prerequisites

You need GCC 13 or newer, GNU Make, Python 3, git, and the X11 and OpenGL headers.

```bash
# Ubuntu 24.04, Debian 13 or newer
sudo apt install build-essential python3 git libdbus-1-3 libgl-dev \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev

# Fedora
sudo dnf install gcc-c++ make python3 git dbus-libs mesa-libGL-devel \
    libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel
```

`premake5` ships in the repository (`Vendor/premake5`). File dialogs use the
desktop's *xdg-desktop-portal* over D-Bus, which GNOME and KDE run by default.

### 2. Get the source

The third-party libraries are git submodules:

```bash
git clone https://github.com/ArnavChoudhary9/Echelon.git
cd Echelon
git submodule update --init --depth 1
```

### 3. Build

```bash
scripts/build.sh            # Debug and Release
scripts/build.sh --debug    # Debug only (fastest to iterate with)
scripts/build.sh --release  # Release only
```

`make` uses one CPU core unless told otherwise: `MAKEFLAGS=-j4 scripts/build.sh`
is much faster (allow about 1 GB of RAM per job).

The script does these steps for you:

1. Runs `scripts/setup.py`, which downloads the Slang SDK into
   `Vendor/slang/` the first time (this needs network access). Later runs skip it.
2. Runs premake to generate Makefiles.
3. Runs `make` for each configuration you asked for.

### 4. Find the output

```text
bin/Debug-linux-x86_64/EchelonEditor/
├── EchelonEditor            the editor executable
├── libEchelon.so            the engine
├── libslang-*.so            shader compiler runtime
├── LICENSE, THIRD_PARTY_NOTICES.md
├── Renderers/
│   ├── Ray/                 the default renderer: one folder per installed renderer
│   │   ├── libRay.so
│   │   ├── Shaders/         its shaders (PBR, bloom, tonemap, ...)
│   │   └── Templates/       its pipeline presets and default material
│   └── Toon/                a small cel-shading renderer, laid out the same way
├── EditorResources/         editor icons and fonts
├── DefaultProject/          a starter project (copied only if missing)
└── imgui.ini                default window layout (copied only if missing)
```

Everything the editor needs sits next to the executable, so you don't need to
set `LD_LIBRARY_PATH` or `PATH`.

Next: [Launching the Editor](launching.md).
