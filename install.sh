#!/bin/sh
set -eu
cd "$(dirname "$0")"
sudo apt-get update
sudo apt-get install -y build-essential cmake pkg-config gcc libgtk-4-dev libsqlite3-dev libcmocka-dev libasound2-dev libpulse-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-base gstreamer1.0-plugins-good network-manager libosmocore-dev libgps-dev gpsd libcurl4-openssl-dev mmsd-tng libmm-glib-dev modemmanager
if ! id -nG "$USER" | grep -qw dialout; then
  sudo usermod -aG dialout "$USER"
  echo "Added $USER to dialout. Log out and back in before using the modem."
fi
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
echo "Installed sim7600-messenger and sim7600-messengerd to /usr/local. This script does not start or enable the modem service."
