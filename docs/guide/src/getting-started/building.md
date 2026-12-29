# Installing and Building

Echelon builds from source. The build scripts fetch the one external SDK they
need (the Slang shader compiler), generate project files with premake, and
compile everything.

## 1. Install the prerequisites

### Linux

| Tool                  | Install (Debian/Ubuntu) |
| --------------------- | ----------------------- |
| GCC 12+ or Clang 14+  | `sudo apt install build-essential` |
| GNU Make              | included in `build-essential` |
| Python 3              | `sudo apt install python3` |
| X11 headers           | `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev` |
| OpenGL headers        | `sudo apt install libgl-dev` |

On Fedora the equivalents are `gcc-c++ make python3 libX11-devel libXrandr-devel
libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel`.

No other packages are needed: the file dialogs use the desktop's
*xdg-desktop-portal* over D-Bus, and the D-Bus headers ship in `Vendor/dbus`.
At runtime that needs `libdbus-1.so.3` (present on every desktop Linux) and a
running portal (standard on GNOME and KDE).

You also need a GPU driver that supports **OpenGL 4.6**. Mesa (AMD/Intel) and
the NVIDIA proprietary driver both work.

### macOS

| Tool                     | Install |
| ------------------------ | ------- |
| Xcode Command Line Tools | `xcode-select --install` |
| premake5                 | `brew install premake` |
| Python 3                 | preinstalled, or `brew install python` |

### Windows

| Tool                             | Notes |
| -------------------------------- | ----- |
| Visual Studio 2022 or MinGW-w64  | C++20 compiler |
| GNU Make                         | `choco install make` |
| Python 3                         | fetches the Slang SDK |

`premake5` ships in the repository for Linux and Windows (`Vendor/premake5`,
`Vendor/premake5.exe`), so you don't install it separately there.

## 2. Get the source

The third-party libraries are git submodules, so clone recursively:

```bash
git clone <repo-url> Echelon
cd Echelon
git submodule update --init --recursive
```

## 3. Build

```bash
scripts/build.sh            # Linux / macOS: Debug and Release
scripts/build.sh --debug    # Debug only (fastest to iterate with)
scripts/build.sh --release  # Release only
```

```bat
scripts\build.bat --debug   :: Windows
```

The script does these steps for you:

1. Runs `scripts/setup.py`, which downloads the Slang SDK for your OS into
   `Vendor/slang/` the first time (this needs network access). Later runs skip it.
2. Runs premake to generate Makefiles.
3. Runs `make` for each configuration you asked for.

## 4. Find the output

```text
bin/Debug-linux-x86_64/EchelonEditor/
├── EchelonEditor            the editor executable
├── libEchelon.so            the engine
├── libslang-*.so            shader compiler runtime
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
