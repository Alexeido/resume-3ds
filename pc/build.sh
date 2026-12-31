#!/bin/sh
# Builds Resume for PC in Docker. Usage: pc/build.sh [linux|windows]. Without anything, both.
# Output: build/resume-VERSION-linux-x86_64.tar.gz and build/resume-VERSION-windows-x86_64.zip
# The image is old on purpose: what is built with an old glibc runs on almost any distribution.
set -e
cd "$(dirname "$0")/.."
cargo=${RESUME_CARGO:-$PWD/build/pc-cargo} target=${RESUME_TARGET:-$PWD/build/pc-target}
version=$(sed -n 's/^version = "\(.*\)"/\1/p' pc/Cargo.toml | head -1)
mkdir -p build "$cargo" "$target"
run() { docker run --rm $net -u "$(id -u):$(id -g)" -e HOME=/tmp -e CARGO_HOME=/cargo -e CARGO_TARGET_DIR=/target -v "$PWD:/work" -v "$cargo:/cargo" -v "$target:/target" -w /work/pc $image "$@"; }

for system in ${1:-linux windows}; do
    case $system in
        linux) image=rust:1-bullseye triple=x86_64-unknown-linux-gnu exe=resume as=resume ;;
        windows) image=resume-pc-windows triple=x86_64-pc-windows-gnu exe=resume.exe as=Resume.exe
            docker build -q -t $image - < pc/windows/Dockerfile >/dev/null ;;
        *) echo "linux or windows" >&2; exit 1 ;;
    esac
    net=; run cargo fetch --locked
    net="--network none"
    run cargo build --profile dist --locked --target $triple
    run python3 -B tools/licences.py /cargo /target/licences.txt $triple
    out=$(mktemp -d) name=resume-$version-$system-x86_64
    mkdir "$out/$name"
    cp "$target/$triple/dist/$exe" "$out/$name/$as"
    cp LICENSE "$out/$name/LICENSE.txt"
    cat THIRD-PARTY-LICENSES.txt "$target/licences.txt" > "$out/$name/THIRD-PARTY-LICENSES.txt"
    if [ $system = linux ]; then
        file=build/$name.tar.gz
        tar -C "$out" --owner=0 --group=0 -czf "$file" "$name"
    else
        file=build/$name.zip
        sed -i 's/$/\r/' "$out/$name"/*.txt
        rm -f "$file"
        python3 -c 'import shutil, sys; shutil.make_archive(sys.argv[1][:-4], "zip", sys.argv[2])' "$file" "$out"
    fi
    rm -r "$out"
    ls -l "$file"
done
