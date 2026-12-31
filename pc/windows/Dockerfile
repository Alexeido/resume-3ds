# What builds Resume.exe from Linux. pc/build.sh windows makes it by itself.
FROM rust:1-bullseye
RUN rustup target add x86_64-pc-windows-gnu && apt-get update && apt-get install -y --no-install-recommends gcc-mingw-w64-x86-64 && rm -rf /var/lib/apt/lists/*
