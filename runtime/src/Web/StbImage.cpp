// stb_image's one implementation for the browser build, where WIC isn't there to decode the PNGs and JPEGs that
// game files and their reader hand over. Callers include ext/stb/stb_image.h with the same STBI_ options.
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "ext/stb/stb_image.h"
