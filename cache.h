//              ---- cache.h ----
// this source code (making up part of libfsdriver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

#ifndef cache_h
#define cache_h

#include "vfs/driver.h"

// Reads from the disk itself, up to VFS_DISK_READ_MAX. The blocks are all on it
typedef bool (*cache_reader)(const fs_disk *disk, u64 block, u32 count, void *to);

// Read blocks (which are all on the disk, and up to VFS_DISK_READ_MAX), with read for what isn't here
bool cache_read(const fs_disk *disk, u64 block, u32 count, void *to, cache_reader read);
// These have been written, so what's here is out of date
void cache_wrote(const fs_disk *disk, u64 block, u32 count, const void *from);
// It's gone, or what's on it isn't known
void cache_forget(const fs_disk *disk);

#endif
