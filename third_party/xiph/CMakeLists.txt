add_library(omc_theora STATIC
  libogg/src/bitwise.c
  libogg/src/framing.c
  libtheora/lib/bitpack.c
  libtheora/lib/decinfo.c
  libtheora/lib/decode.c
  libtheora/lib/dequant.c
  libtheora/lib/fragment.c
  libtheora/lib/huffdec.c
  libtheora/lib/idct.c
  libtheora/lib/info.c
  libtheora/lib/internal.c
  libtheora/lib/quant.c
  libtheora/lib/state.c
)
target_include_directories(omc_theora SYSTEM PUBLIC libogg/include libtheora/include config)
target_compile_options(omc_theora PRIVATE -w)
