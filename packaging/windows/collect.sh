#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 OkularInk
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Assembles a portable Windows folder of OkularInk on Linux. Nothing is deleted.
#
#   collect.sh <install-tree> <ucrt64-sysroot> <output-folder>
#
#   install-tree    CMAKE_INSTALL_PREFIX (with DESTDIR, if used) of the cross build
#   ucrt64-sysroot  the unpacked MSYS2 "ucrt64" folder (contains bin/ and share/)
#   output-folder   must not exist yet, or be empty
#
# Environment: OBJDUMP (default x86_64-w64-mingw32-objdump), EXTRA_DLL_DIRS (colon separated,
# e.g. the compiler runtime folder; it has to be a UCRT toolchain like MSYS2 ucrt64).
#
# Result: bin/ (exe, DLLs, qt.conf, plugins/, data/, translations/), etc/fonts/, share/, licenses/

set -euo pipefail
shopt -s nullglob

die() { echo "collect.sh: ERROR: $*" >&2; exit 1; }
warn() { echo "collect.sh: warning: $*" >&2; }

[ $# -eq 3 ] || die "usage: collect.sh <install-tree> <ucrt64-sysroot> <output-folder>"
[ -d "$1" ] || die "install tree $1 not found"
[ -d "$2/bin" ] || die "$2 is not a ucrt64 sysroot (no bin/)"
INSTALL=$(cd "$1" && pwd)
SYSROOT=$(cd "$2" && pwd)
OUT=$3
SRC=$(cd "$(dirname "$0")/../.." && pwd)
OBJDUMP=${OBJDUMP:-x86_64-w64-mingw32-objdump}
command -v "$OBJDUMP" >/dev/null || die "$OBJDUMP not found"
if [ -e "$OUT" ] && [ -n "$(ls -A "$OUT")" ]; then
    die "output folder $OUT is not empty"
fi

BIN=$OUT/bin
DATA=$BIN/data
mkdir -p "$BIN/plugins" "$DATA" "$BIN/translations" "$OUT/licenses"

# copy_dir <source> <destination>: merges the contents, follows symlinks
copy_dir() {
    mkdir -p "$2"
    cp -RL "$1/." "$2/"
}

# ---- program ----
EXE=$(find "$INSTALL" -type f -name okularink.exe -print -quit)
[ -n "$EXE" ] || die "okularink.exe not found in $INSTALL"
cp "$EXE" "$BIN/"

PART=$(find "$INSTALL" -type f -path '*/kf6/parts/okularpart.dll' -print -quit)
[ -n "$PART" ] || die "kf6/parts/okularpart.dll not found in $INSTALL"
OWN_PLUGINS=${PART%/kf6/parts/okularpart.dll}

# ---- Qt and KDE plugins ----
SYS_PLUGINS=
for d in "$SYSROOT/share/qt6/plugins" "$SYSROOT/lib/qt6/plugins"; do
    if [ -f "$d/platforms/qwindows.dll" ]; then SYS_PLUGINS=$d; break; fi
done
[ -n "$SYS_PLUGINS" ] || die "Qt plugin folder with platforms/qwindows.dll not found in $SYSROOT"

# copy_plugins <category> <required|optional>
copy_plugins() {
    local files=("$SYS_PLUGINS/$1"/*.dll)
    if [ ${#files[@]} -eq 0 ]; then
        [ "$2" = optional ] || die "no plugins in $SYS_PLUGINS/$1"
        warn "no plugins in $SYS_PLUGINS/$1"
        return 0
    fi
    mkdir -p "$BIN/plugins/$1"
    cp "${files[@]}" "$BIN/plugins/$1/"
}
for c in platforms styles imageformats iconengines tls kf6/kio; do copy_plugins "$c" required; done
# printing is built into Qt6PrintSupport.dll since Qt 6, older builds have a plugin
for c in printsupport generic multimedia texttospeech; do copy_plugins "$c" optional; done
# spell checking with the checker of Windows; the other plugins need libraries and dictionaries we do not ship
mkdir -p "$BIN/plugins/kf6/sonnet"
cp "$SYS_PLUGINS/kf6/sonnet/sonnet_ispellchecker.dll" "$BIN/plugins/kf6/sonnet/"

# "Search for ... with" in the right-click menu: without these two there is no such entry
mkdir -p "$BIN/plugins/kf6/urifilters"
cp "$SYS_PLUGINS/kf6/urifilters/kuriikwsfilter.dll" "$SYS_PLUGINS/kf6/urifilters/kurisearchfilter.dll" "$BIN/plugins/kf6/urifilters/"

# recolours the icons, without it they are black in dark mode; KIconTheme::initTheme() looks for it next to the exe
mkdir -p "$BIN/kiconthemes6/iconengines"
cp "$SYS_PLUGINS/kiconthemes6/iconengines/KIconEnginePlugin.dll" "$BIN/kiconthemes6/iconengines/"

mkdir -p "$BIN/plugins/kf6/parts" "$BIN/plugins/okular_generators"
cp "$PART" "$BIN/plugins/kf6/parts/"
GENERATORS=("$OWN_PLUGINS"/okular_generators/*.dll)
[ ${#GENERATORS[@]} -gt 0 ] || die "no okular generators in $OWN_PLUGINS/okular_generators"
cp "${GENERATORS[@]}" "$BIN/plugins/okular_generators/"
[ -f "$BIN/plugins/okular_generators/okularGenerator_poppler.dll" ] || die "the PDF generator (okularGenerator_poppler.dll) is missing"

# ---- DLLs, resolved recursively ----
DLL_DIRS=()
for d in "$INSTALL/bin" "$INSTALL/lib" "$(dirname "$EXE")" "$SYSROOT/bin"; do
    [ -d "$d" ] && DLL_DIRS+=("$d")
done
if [ -n "${EXTRA_DLL_DIRS:-}" ]; then
    IFS=: read -r -a extra <<<"$EXTRA_DLL_DIRS"
    DLL_DIRS+=("${extra[@]}")
fi

declare -A AVAILABLE # lower case name -> path, the first folder wins
for d in "${DLL_DIRS[@]}"; do
    for f in "$d"/*.dll "$d"/*.DLL; do
        n=${f##*/}
        n=${n,,}
        [ -n "${AVAILABLE[$n]:-}" ] || AVAILABLE[$n]=$f
    done
done

# DLLs that are part of Windows 10/11
SYSTEM_DLLS=" advapi32 authz avicap32 avrt bcrypt bcryptprimitives cfgmgr32 comctl32 comdlg32 credui crypt32 cryptui
 d2d1 d3d11 d3d12 d3d9 d3dcompiler_47 dbghelp dcomp dinput8 dnsapi dwmapi dwrite dxgi dxva2 evr fwpuclnt gdi32 gdiplus
 glu32 hid imagehlp imm32 iphlpapi kernel32 ksuser mf mfplat mfreadwrite mmdevapi mpr msacm32 mscms msimg32 msvcrt
 mswsock ncrypt netapi32 normaliz ntdll odbc32 ole32 oleacc oleaut32 opengl32 pdh powrprof propsys psapi rpcrt4
 secur32 setupapi shcore shell32 shfolder shlwapi ucrtbase uiautomationcore user32 userenv usp10 uxtheme version
 virtdisk wevtapi windowscodecs winhttp wininet winmm winspool winusb wintrust wldap32 ws2_32 wsock32 wtsapi32 "
SYSTEM_DLLS=${SYSTEM_DLLS//$'\n'/ }

is_system() {
    local n=${1%.dll}
    n=${n%.drv}
    [[ $n == api-ms-win-* || $n == ext-ms-* || $SYSTEM_DLLS == *" $n "* ]]
}

mapfile -t QUEUE < <(find "$BIN" -type f \( -iname '*.exe' -o -iname '*.dll' \))
declare -A SEEN
MISSING=()
i=0
while [ $i -lt ${#QUEUE[@]} ]; do
    file=${QUEUE[$i]}
    i=$((i + 1))
    imports=$("$OBJDUMP" -p "$file") || die "$OBJDUMP failed on $file"
    while read -r dll; do
        [ -n "$dll" ] || continue
        n=${dll,,}
        [ -z "${SEEN[$n]:-}" ] || continue
        SEEN[$n]=1
        if [ -n "${AVAILABLE[$n]:-}" ]; then
            cp "${AVAILABLE[$n]}" "$BIN/"
            QUEUE+=("$BIN/${AVAILABLE[$n]##*/}")
        elif ! is_system "$n"; then
            MISSING+=("$dll (needed by ${file#"$OUT"/})")
        fi
    done < <(sed -n 's/^[[:space:]]*DLL Name: //p' <<<"$imports" | tr -d '\r')
done
if [ ${#MISSING[@]} -gt 0 ]; then
    printf 'collect.sh: missing DLL: %s\n' "${MISSING[@]}" >&2
    die "${#MISSING[@]} DLL(s) missing, the output folder is incomplete"
fi

python3 "$SRC/packaging/windows/check-dlls.py" "$BIN" || die "the program would not start"

# ---- shared data, first from the sysroot, then ours on top ----
for root in "$SYSROOT/share" "$SYSROOT/bin/data" "$INSTALL/share" "$INSTALL/bin/data"; do
    [ -d "$root" ] || continue
    for d in mime icons color-schemes kstyle kxmlgui5 knotifications6 kf6 config config.kcfg okular qlogging-categories6; do
        if [ -d "$root/$d" ]; then copy_dir "$root/$d" "$DATA/$d"; fi
    done
    for lang in de es en_GB; do
        if [ -d "$root/locale/$lang/LC_MESSAGES" ]; then
            copy_dir "$root/locale/$lang/LC_MESSAGES" "$DATA/locale/$lang/LC_MESSAGES"
        fi
    done
done

[ -d "$DATA/mime" ] || die "no MIME database (share/mime, package shared-mime-info)"
[ -f "$DATA/icons/hicolor/index.theme" ] || die "icons/hicolor/index.theme missing (package hicolor-icon-theme)"
[ -f "$DATA/icons/hicolor/scalable/actions/okularink-eraser.svg" ] || die "OkularInk icons missing in the install tree"
if [ ! -f "$DATA/icons/breeze/index.theme" ] && [ ! -f "$BIN/KF6BreezeIcons.dll" ] && [ ! -f "$BIN/libKF6BreezeIcons.dll" ]; then
    die "Breeze icons missing (package breeze-icons)"
fi
for lang in de es; do
    [ -f "$DATA/locale/$lang/LC_MESSAGES/okular.mo" ] || warn "no okular.mo for $lang"
done

# Qt's own translations
for lang in de es en; do
    for f in "$SYSROOT/share/qt6/translations/qtbase_$lang.qm" "$SYSROOT/share/qt6/translations/qt_$lang.qm"; do
        if [ -f "$f" ]; then cp "$f" "$BIN/translations/"; fi
    done
done

# fontconfig and poppler look for these next to bin/
[ -f "$SYSROOT/etc/fonts/fonts.conf" ] || die "etc/fonts/fonts.conf missing (package fontconfig)"
copy_dir "$SYSROOT/etc/fonts" "$OUT/etc/fonts"
if [ -d "$SYSROOT/share/fontconfig" ]; then copy_dir "$SYSROOT/share/fontconfig" "$OUT/share/fontconfig"; fi
if [ -d "$SYSROOT/share/poppler" ]; then
    copy_dir "$SYSROOT/share/poppler" "$OUT/share/poppler"
else
    warn "no share/poppler (package poppler-data): some Asian PDFs will miss text"
fi

printf '[Paths]\nPrefix = .\nPlugins = plugins\nTranslations = translations\n' >"$BIN/qt.conf"

# ---- licences ----
[ -d "$SRC/LICENSES" ] || die "$SRC/LICENSES not found, run collect.sh from the source tree"
copy_dir "$SRC/LICENSES" "$OUT/licenses/okularink"
[ -d "$SYSROOT/share/licenses" ] || die "no share/licenses in the sysroot"
copy_dir "$SYSROOT/share/licenses" "$OUT/licenses/third-party"
cat >"$OUT/licenses/NOTICE.txt" <<'NOTICE'
OkularInk is an unofficial fork based on Okular 26.12.0 (https://okular.kde.org). It is not made or supported by KDE.
OkularInk is licensed under the GNU General Public License; the licence texts are in the folder "okularink".
The licences of the bundled libraries are in the folder "third-party". The libraries are unmodified MSYS2 packages (https://packages.msys2.org).
When you pass this folder on, you also have to offer the corresponding source code.
NOTICE

cp "$SRC/packaging/windows/register.ps1" "$OUT/"

echo "collect.sh: done, $OUT"
