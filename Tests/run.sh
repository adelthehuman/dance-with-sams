#!/bin/sh
# Compiles the simulation core for macOS and runs the headless checks.
cd "$(dirname "$0")/.." || exit 1
out=$(mktemp -d)/simtest
swiftc -O Sources/Core/*.swift Tests/main.swift -o "$out" && "$out"
