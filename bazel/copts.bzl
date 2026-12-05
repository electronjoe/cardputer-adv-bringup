"""Compiler options shared by our own (non-third-party) targets."""

# -ffp-contract=off: never fuse a*b+c into one FMA instruction. arm64 macOS
# would fuse and x86-64 Linux would not, so float results (the mic spectrum)
# would differ in the last bits and golden images could differ between them.
WARNINGS = ["-Wall", "-Wextra", "-Werror", "-ffp-contract=off"]
