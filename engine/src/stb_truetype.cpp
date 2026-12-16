// stb_rect_pack first, so stb_truetype packs with it rather than with its own row-by-row fallback:
// a skyline packer fits more into an atlas, and its rect is the one `Font` hands icons to the packer
// in, beside the glyphs.
#define STB_RECT_PACK_IMPLEMENTATION
#include <stb_rect_pack.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
