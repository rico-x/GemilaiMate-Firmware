#ifndef FSUTIL_H
#define FSUTIL_H

#include <FS.h>

namespace fs_util {

// True for dot-files like macOS "._x.json" / ".DS_Store"; GaggiMate never writes those.
bool isHiddenPath(const String &path);

// True when the root holds nothing but hidden entries and OS bookkeeping folders.
bool isEmptyVolume(fs::FS &fs);

// Size of a closed file as stored, or -1 when it cannot be opened. Write and flush() can report success while a
// buffered write still fails on close, so a replacement checks the stored size of its temp file first.
long storedSize(fs::FS &fs, const String &path);

// Recursively copies non-hidden files under dir from src to dst, overwriting existing files.
bool copyTree(fs::FS &src, fs::FS &dst, const String &dir = "/");

} // namespace fs_util

#endif
