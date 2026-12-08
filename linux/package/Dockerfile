FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config libgtk-3-dev libx11-dev libxcomposite-dev libxdamage-dev libxfixes-dev \
  libxext-dev libxrandr-dev libgl-dev libglib2.0-bin binutils && rm -rf /var/lib/apt/lists/*
