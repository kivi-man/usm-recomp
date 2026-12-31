The decompressor of Zstandard v1.5.7 (https://github.com/facebook/zstd, the release's zstd-1.5.7.tar.gz) as one file, made by the
release's own script: `python combine.py -r ../../lib -x legacy/zstd_legacy.h -o zstddeclib.c zstddeclib-in.c` in its
build/single_file_libs. BSD licence: LICENSE. Used by runtime/gpu/ui_pack.cpp to read the packs of tools/tex_pack.py.
