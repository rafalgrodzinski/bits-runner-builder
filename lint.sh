#!/bin/bash
find . -path ./build -prune -o \( -name "*.h" -o -name "*.cpp" \) -exec clang-format --style=file -i {} \;