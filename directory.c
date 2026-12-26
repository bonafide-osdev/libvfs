//              ---- directory.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// opendir and readdir

#include <dirent.h>
#include <errno.h>

#include "stdlib.h"
#include "string.h"
#include "vfs/file.h"

#define SOME 16 // how many to ask for at once

// All of the entries are read when it's opened. VFS counts them from the first, so if the program deleted
// some as it went (as rm -r does) others would be missed
struct __directory {
	char path[VFS_PATH_MAX]; // (all of it, as the program could go to another directory)
	size_t next, count; // (in entries)
	struct dirent entry; // what readdir returns
	vfs_file_entry *entries;
};

_Static_assert(sizeof(((struct dirent *)NULL)->d_name) == sizeof(((vfs_file_entry *)NULL)->name), "all of a name fits");

// 0, or one of errno's
static int read_all(DIR *d){
	size_t room = 0;
	int got;
	d->next = d->count = 0;
	do{
		if(room - d->count < SOME){
			room = room * 2 + SOME;
			vfs_file_entry *more = realloc(d->entries, room * sizeof(*more));
			if(more == NULL){
				return ENOMEM;
			}
			d->entries = more;
		}
		got = vfs_list(d->path, d->count, &d->entries[d->count], SOME);
		if(got < 0){
			return EIO;
		}
		d->count += got;
	}while(got > 0);
	return 0;
}

DIR *opendir(const char *name){
	DIR *d = calloc(1, sizeof(*d));
	if(d == NULL){
		return NULL;
	}
	const int got = vfs_real_path(name, true, d->path, NULL);
	const int bad = (got < 0) ? -got : (got != VFS_ENTRY_DIRECTORY) ? ENOTDIR : read_all(d);
	if(bad != 0){
		closedir(d);
		errno = bad;
		return NULL;
	}
	return d;
}

struct dirent *readdir(DIR *d){
	if(d->next >= d->count){
		return NULL;
	}
	const vfs_file_entry *e = &d->entries[d->next++];
	d->entry.d_ino = d->next;
	d->entry.d_type = (e->directory == VFS_ENTRY_LINK) ? DT_LNK : (e->directory == VFS_ENTRY_DIRECTORY) ? DT_DIR : DT_REG;
	strcpy(d->entry.d_name, e->name);
	return &d->entry;
}

long telldir(DIR *d){
	return d->next;
}

void seekdir(DIR *d, long place){
	d->next = place;
}

// (this is how a program finds out what's changed since)
void rewinddir(DIR *d){
	const int bad = read_all(d);
	if(bad != 0){
		errno = bad;
	}
}

int closedir(DIR *d){
	free(d->entries);
	free(d);
	return 0;
}
