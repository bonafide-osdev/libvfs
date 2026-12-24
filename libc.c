//              ---- libc.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

#include "extra/file_hooks.h"
#include "vfs/file.h"

static const file_hooks vfs_hooks = { .read = vfs_read };

void vfs_files_for_libc(void){
	__libc_set_files(&vfs_hooks);
}
