// Single translation unit for the bundled miniz implementation.
// PBF blobs use zlib streams; keeping miniz private to this plugin avoids a
// zlib build/runtime dependency and keeps the parser self-contained.
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_STDIO
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.h"
