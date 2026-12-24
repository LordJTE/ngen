FROM docker.io/library/ubuntu:22.04
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake make git ca-certificates python3 libsdl2-dev libgl-dev
