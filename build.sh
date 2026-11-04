#!/bin/bash
# Build script for Krackpot Native

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
CUDA_ARCH="${CUDA_ARCH:-89}"

echo "Building Krackpot Native..."
echo "Source: ${SCRIPT_DIR}"
echo "Build: ${BUILD_DIR}"
echo "CUDA arch: ${CUDA_ARCH}"

mkdir -p "${BUILD_DIR}"
cd "${BUILD_DIR}"

# Configure with CMake
cmake .. -DCMAKE_BUILD_TYPE=Release \
         -DCMAKE_CUDA_ARCHITECTURES="${CUDA_ARCH}"

# Build
cmake --build . --config Release -j"$(nproc)"

echo ""
echo "Build complete!"
echo "Executable: ${BUILD_DIR}/krackpot_native"
echo ""
echo "Run with: ${BUILD_DIR}/krackpot_native"
