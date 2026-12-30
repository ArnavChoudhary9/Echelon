#!/usr/bin/env bash
# Build dist/Echelon-<version>-x86_64.AppImage. Needs podman; everything else runs in a container
# with an old glibc, so the result starts on distributions older than this one.
#
# Packages the current commit and the submodule commits it names, never files from the working tree.
# The container downloads the Slang SDK itself; setup.py checks its hash.

set -euo pipefail

ID=io.github.ArnavChoudhary9.Echelon
# glibc 2.34 and GCC 11's libstdc++: exactly what the prebuilt Slang libraries need, so an older
# image gains nothing. The toolset compiler links newer libstdc++ parts statically.
IMAGE=docker.io/library/almalinux@sha256:02df05719ef287ebd0df0a1eedb9172a00bd70703aed7b25660e426b8e0d6047
GLIBC_FLOOR=2.34
# The static runtime: users need neither libfuse2 nor libfuse3.
RUNTIME_URL=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

# ---- Inside the container: compile, assemble, pack ----
if [[ "${1:-}" == --in-container ]]; then
    dnf -y -q install gcc-toolset-14-gcc-c++ make python3 dbus-libs libX11-devel libXrandr-devel \
        libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel libuuid squashfs-tools

    cd /work/src
    # The toolset's enable script reads unset variables.
    set +u; source /opt/rh/gcc-toolset-14/enable; set -u
    python3 scripts/setup.py
    Vendor/premake5 gmake
    make -j"$(( $(nproc) < 4 ? $(nproc) : 4 ))" config=release EchelonEditor

    APP=/work/AppDir
    mkdir -p "$APP"/usr/{bin,share/applications,share/metainfo,share/icons/hicolor/256x256/apps}
    cp -a bin/Release-linux-x86_64/EchelonEditor/. "$APP/usr/bin/"
    cp scripts/linux/$ID.desktop "$APP/usr/share/applications/"
    cp scripts/linux/$ID.metainfo.xml "$APP/usr/share/metainfo/"
    cp EchelonEditor/Resources/AppIcon.png "$APP/usr/share/icons/hicolor/256x256/apps/$ID.png"
    ln -s usr/bin/EchelonEditor "$APP/AppRun"
    ln -s usr/share/applications/$ID.desktop "$APP/$ID.desktop"
    ln -s usr/share/icons/hicolor/256x256/apps/$ID.png "$APP/$ID.png"
    cp EchelonEditor/Resources/AppIcon.png "$APP/.DirIcon"

    # Fail here rather than on a user's older distribution.
    while IFS= read -r -d '' file; do
        needs=$(objdump -T "$file" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)
        if [[ "$(printf '%s\n' "$needs" "GLIBC_$GLIBC_FLOOR" | sort -V | tail -1)" != "GLIBC_$GLIBC_FLOOR" ]]; then
            echo "Error: $file needs $needs, above $GLIBC_FLOOR"; exit 1
        fi
        # These come from the system: every desktop has them. libGL and the X11 libraries are not
        # listed because GLFW loads them itself. Anything else would have to be bundled.
        extra=$(objdump -p "$file" | awk '/NEEDED/{print $2}' | grep -vE \
            '^(ld-linux-x86-64|lib(c|m|dl|stdc\+\+|gcc_s|dbus-1|Echelon|slang-compiler))\.so' || true)
        if [[ -n "$extra" ]]; then echo "Error: $file needs libraries that are not bundled: $extra"; exit 1; fi
    done < <(find "$APP" -type f \( -name '*.so*' -o -name EchelonEditor \) -print0)

    curl -fsSL --retry 3 -o /work/runtime "$RUNTIME_URL"
    echo "$RUNTIME_SHA256  /work/runtime" | sha256sum -c -
    mksquashfs "$APP" /work/app.squashfs -root-owned -no-xattrs -noappend -no-progress -comp zstd
    # A type-2 AppImage is the runtime followed by the file system.
    cat /work/runtime /work/app.squashfs > /work/out.AppImage
    chmod +x /work/out.AppImage
    exit 0
fi

# ---- On the host: collect a clean tree, start the container ----
cd "$(dirname "${BASH_SOURCE[0]}")/.."

VERSION=$(git show HEAD:Echelon/Core/Version.hpp 2>/dev/null | sed -nE 's/.*kVersion *= *"([^"]+)".*/\1/p' || true)
if [[ -z "$VERSION" ]]; then
    echo "Error: no kVersion = \"...\" in the committed Echelon/Core/Version.hpp, so the package has no version."
    exit 1
fi
command -v podman &>/dev/null || { echo "Error: podman not found."; exit 1; }

if [[ -n "$(git status --porcelain)" ]]; then
    echo "Warning: only commit $(git rev-parse --short HEAD) is packaged. These changes are NOT in it:"
    git status --short
fi

WORK=$PWD/dist/work   # not /tmp, which is often RAM
rm -rf "$WORK"
mkdir -p "$WORK/src"
trap 'rm -rf "$WORK"' EXIT
git archive HEAD | tar -x -C "$WORK/src"
while read -r _ _ commit path; do
    if [[ ! -e $path/.git ]]; then
        echo "Error: $path is not checked out: run 'git submodule update --init --depth 1' first."; exit 1
    fi
    git -C "$path" archive "$commit" | tar -x -C "$WORK/src/$path"
done < <(git ls-tree -r HEAD | sed -n 's/^160000 commit \([0-9a-f]*\)\t/160000 commit \1 /p')

# The limits keep a desktop usable; CI empties them, as its rootless podman may not support any.
podman run --rm ${PODMAN_LIMITS---memory=4g --pids-limit=512 --timeout=1500} --security-opt label=disable \
    -v "$WORK:/work" "$IMAGE" bash /work/src/scripts/package.sh --in-container

OUT=dist/Echelon-$VERSION-x86_64.AppImage
mv "$WORK/out.AppImage" "$OUT"
echo "Built $OUT ($(du -h "$OUT" | cut -f1))"
