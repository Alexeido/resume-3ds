# devkitARM + libctru + citro2d, plus makerom and bannertool (not included in devkitPro).
FROM devkitpro/devkitarm:latest

ARG MAKEROM_VERSION=0.18.4
ARG MAKEROM_SHA256=dd596854718c195c6e3229286be485b122921715555af8ae5cf8e9a465d9f970

ARG BANNERTOOL_VERSION=1.2.2
ARG BANNERTOOL_SHA256=e4259c08fe8944ebadd5f4b96f9a8603e5427338074cfc46323fbbc3410d51ed

RUN set -eux; \
    apt-get update; \
    apt-get install -y --no-install-recommends unzip ca-certificates curl; \
    rm -rf /var/lib/apt/lists/*; \
    base=https://github.com/3DSGuy/Project_CTR/releases/download; \
    curl -fsSL -o /tmp/m.zip "$base/makerom-v${MAKEROM_VERSION}/makerom-v${MAKEROM_VERSION}-ubuntu_x86_64.zip"; \
    echo "${MAKEROM_SHA256}  /tmp/m.zip" | sha256sum -c -; \
    unzip -j -o /tmp/m.zip makerom -d /opt/devkitpro/tools/bin; \
    curl -fsSL -o /tmp/b.zip "https://github.com/Epicpkmn11/bannertool/releases/download/v${BANNERTOOL_VERSION}/bannertool.zip"; \
    echo "${BANNERTOOL_SHA256}  /tmp/b.zip" | sha256sum -c -; \
    unzip -j -o /tmp/b.zip linux-x86_64/bannertool -d /opt/devkitpro/tools/bin; \
    chmod +x /opt/devkitpro/tools/bin/makerom /opt/devkitpro/tools/bin/bannertool; \
    rm -f /tmp/m.zip /tmp/b.zip

ENV PATH=/opt/devkitpro/tools/bin:/opt/devkitpro/devkitARM/bin:$PATH
WORKDIR /work
