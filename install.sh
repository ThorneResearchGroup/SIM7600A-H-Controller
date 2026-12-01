#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
sudo apt-get update
sudo apt-get install -y python3 python3-venv python3-pip python3-dev
if ! id -nG "$USER" | grep -qw dialout; then
  sudo usermod -aG dialout "$USER"
  echo "Added $USER to dialout. Log out and back in (or reboot) before launching."
fi
python3 -m venv .venv
.venv/bin/python -m pip install --upgrade pip
.venv/bin/pip install .
echo
echo "Installed. Start with: .venv/bin/sim7600-messenger"
echo "If dialout membership was just added, log out/in first."
