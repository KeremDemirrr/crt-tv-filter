FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
  build-essential cmake pkg-config libgtk-3-dev libx11-dev libxcomposite-dev libxdamage-dev libxfixes-dev \
  libxext-dev libxrandr-dev libgl-dev libayatana-appindicator3-dev \
  xvfb libgl1-mesa-dri mesa-utils x11-apps x11-utils xdotool imagemagick xterm glslang-tools dbus-x11 \
  fonts-dejavu-core adwaita-icon-theme-full ca-certificates && rm -rf /var/lib/apt/lists/*
RUN apt-get update && apt-get install -y --no-install-recommends x11-xserver-utils && rm -rf /var/lib/apt/lists/*
