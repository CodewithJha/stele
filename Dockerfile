# SPDX-License-Identifier: Apache-2.0
# Host-only image: builds the Stele host tools and runs the host test suite.
# No QNX SDP is involved. See docs/BUILDING.md section 4a.
#
#   docker build -t stele-host .
#   docker run --rm stele-host                 # make test
#   docker run --rm -p 8088:8088 stele-host demo/run-demo.sh   # see docs/BUILDING.md
FROM debian:12-slim

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
        build-essential clang make python3 mosquitto mosquitto-clients ca-certificates \
 && rm -rf /var/lib/apt/lists/*

# Not root: as root Mosquitto drops to its own user and cannot use the test's temporary directory
RUN useradd --create-home stele && mkdir /stele && chown stele:stele /stele
USER stele
WORKDIR /stele
COPY --chown=stele:stele . .

RUN make -j"$(nproc)" host sim

CMD ["make", "test"]
