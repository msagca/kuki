// The one place nanosvg's parser and rasteriser are compiled, as `stb_truetype.cpp` is for stb's: in
// C, which they are written in.
#include <math.h>
#include <stdio.h>
#include <string.h>
#define NANOSVG_IMPLEMENTATION
#include <nanosvg.h>
#define NANOSVGRAST_IMPLEMENTATION
#include <nanosvgrast.h>
