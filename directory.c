//              ---- directory.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// opendir and readdir

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>

#include "stdlib.h"
#include "string.h"
#include "extra/file_hooks.h"
#include "vfs/file.h"

#define SOME 16 // how many to ask for at once

struct __directory {
	char path[VFS_PATH_MAX]; // (all of it, as the program could go to another directory)
	u32 first; // which one entries starts with
	u32 next, count; // (in entries)
	struct dirent entry; // what readdir returns
	vfs_file_entry entries[SOME];
};

_Static_assert(sizeof(((struct dirent *)NULL)->d_name) == sizeof(((vfs_file_entry *)NULL)->name), "all of a name fits");

DIR *opendir(const char *name){
	struct stat s;
	if(stat(name, &s) != 0){
		return NULL;
	}
	if(!S_ISDIR(s.st_mode)){
		errno = ENOTDIR;
		return NULL;
	}
	DIR *d = calloc(1, sizeof(*d));
	if(d == NULL){
		return NULL;
	}
	const int bad = __libc_full_path(name, d->path);
	if(bad != 0){
		free(d);
		errno = -bad;
		return NULL;
	}
	return d;
}

struct dirent *readdir(DIR *d){
	if(d->next == d->count){
		const int got = vfs_list(d->path, d->first + d->count, d->entries, SOME);
		if(got < 0){
			errno = EIO;
		}
		if(got <= 0){
			return NULL;
		}
		d->first += d->count;
		d->next = 0;
		d->count = got;
	}
	const vfs_file_entry *e = &d->entries[d->next++];
	d->entry.d_ino = d->first + d->next;
	d->entry.d_type = e->directory ? DT_DIR : DT_REG;
	strcpy(d->entry.d_name, e->name);
	return &d->entry;
}

long telldir(DIR *d){
	return d->first + d->next;
}

void seekdir(DIR *d, long place){
	d->first = place;
	d->next = d->count = 0;
}

void rewinddir(DIR *d){
	seekdir(d, 0);
}

int closedir(DIR *d){
	free(d);
	return 0;
}
