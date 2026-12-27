#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
. "${AIROS_SDK:-/data1/airos/sdk}/x86_64/env.sh"
export CC_x86_64_unknown_haiku=${CROSS}gcc AR_x86_64_unknown_haiku=${CROSS}ar CFLAGS_x86_64_unknown_haiku=--sysroot=$SYSROOT
cargo build --locked -Zbuild-std=std,panic_abort --target x86_64-unknown-haiku --release
out=$PWD/build
deps=${AIROS_DEPS:-/data1/airos/deps}/x86_64/boot/system
mkdir -p "$out/include"
for dir in curl libavcodec libavformat libavutil libswresample; do
    ln -sfn "$deps/develop/headers/$dir" "$out/include/$dir"
done
headers=$SYSROOT/boot/system/develop/headers
flags=(--sysroot="$SYSROOT" -specs="$UNWIND_SPECS" -std=c++20 -O1 -Wl,-z,noexecstack -Wall -Wextra -Wno-multichar -Wno-unused-parameter -I"$headers/private" -I"$headers/private/shared" -I"$out/include")
pids=()
objects=()
for file in *.cpp; do
    objects+=("$out/${file%.cpp}.o")
    if [[ $file -nt $out/${file%.cpp}.o || Player.h -nt $out/${file%.cpp}.o || Engine.h -nt $out/${file%.cpp}.o ]]; then
        "${CROSS}g++" "${flags[@]}" -c "$file" -o "$out/${file%.cpp}.o" &
        pids+=("$!")
    fi
done
for pid in "${pids[@]}"; do wait "$pid"; done
"${CROSS}g++" "${flags[@]}" "${objects[@]}" target/x86_64-unknown-haiku/release/libseaglass_airos.a -o "$out/Seaglass" \
    "$deps/lib/libcurl.so.4" "$deps/lib/libavformat.so.60" "$deps/lib/libavcodec.so.60" \
    "$deps/lib/libavutil.so.58" "$deps/lib/libswresample.so.4" -Wl,-rpath-link,"$deps/lib" \
    -lshared -lnetwork -lmedia -ltracker -lbsd -lbe -llocalestub
"$TOOLS/rc/rc" -o "$out/Seaglass.rsrc" App.rdef Icon.rdef
"${CROSS}strip" "$out/Seaglass"
"$TOOLS/xres" -o "$out/Seaglass" "$out/Seaglass.rsrc"

stage="$out/stage"
if [[ -d $stage ]]; then "$TOOLS/rm_attrs" -rf "$stage"; fi
touch "$out/staging-start"
sleep 0.05
mkdir -p "$stage/apps" "$stage/data/deskbar/menu/Applications" "$stage/documentation/packages/seaglass" "$stage/data/licenses"
cp "$out/Seaglass" "$stage/apps/"
cp ../LICENSE "$stage/data/licenses/Seaglass"
cp ../docs/airos.md "$stage/documentation/packages/seaglass/README.md"
ln -s ../../../../apps/Seaglass "$stage/data/deskbar/menu/Applications/Seaglass"
"$TOOLS/resattr/resattr" -O -o "$stage/apps/Seaglass" "$out/Seaglass.rsrc"
(cd "$stage" && "$TOOLS/mimeset" --all -f --mimedb data/mime_db --mimedb "$MIMEDB" apps/Seaglass)
version=$(cat ../VERSION)
cat > "$stage/.PackageInfo" <<INFO
name seaglass
version $version-1
architecture x86_64
summary "Music player with desktop and mobile interfaces"
description "Play local audio and stream with a compatible client ID and subscription. Unofficial client, not affiliated with TIDAL."
vendor "Seaglass contributors"
packager "air/OS contributors"
copyrights { "2026 BeBanana1 and Seaglass contributors" }
licenses { "Seaglass" }
urls { "https://github.com/airos-works/Seaglass/tree/airos" }
provides {
    seaglass = $version
    app:seaglass = $version
}
requires {
    haiku >= r1~beta6
    lib:libcurl >= 4
    lib:libavformat >= 60
    lib:libavcodec >= 60
    lib:libavutil >= 58
    lib:libswresample >= 4
}
INFO
# The Linux host tools keep emulated Haiku attributes by inode. Exclude
# obsolete attributes from earlier files using these inode numbers.
while IFS= read -r -d '' entry; do
    dir=$ATTRS/$(stat -c %i "$entry")
    if [[ -L $entry ]]; then dir=$ATTRS/symlink-$(stat -c %i "$entry"); fi
    if [[ -d $dir ]]; then
        find "$dir" -mindepth 1 ! -newer "$out/staging-start" -delete
    fi
done < <(find "$stage" -print0)
"$TOOLS/package/package" create -q -C "$stage" "$out/seaglass-$version-1-x86_64.hpkg"
