//              ---- libc.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "string.h"
#include "extra/file_hooks.h"
#include "vfs/file.h"

#include "internal.h"

_Static_assert(FILE_CREATE == VFS_FILE_CREATE && FILE_NEW == VFS_FILE_NEW && FILE_TRUNCATE == VFS_FILE_TRUNCATE
	&& FILE_APPEND == VFS_FILE_APPEND && FILE_DELETE == VFS_FILE_DELETE
	&& FILE_DIRECTORY == VFS_FILE_DIRECTORY && FILE_RENAME == VFS_FILE_RENAME, "these are given to VFS as they are");

// What the hooks return for an answer
static int result(const vfs_file_answer *a, u64 *size){
	if(a == NULL){
		return -EIO;
	}
	switch(a->status){
		case vfs_file_ok:
			if(size != NULL){
				*size = a->size;
			}
			return a->count;
		case vfs_file_not_found:
			return -ENOENT;
		case vfs_file_read_only:
			return -EROFS;
		case vfs_file_exists:
			return -EEXIST;
		case vfs_file_full:
			return -ENOSPC;
		case vfs_file_bad_name:
			return -EINVAL;
		case vfs_file_is_directory:
			return -EISDIR;
		case vfs_file_not_directory:
			return -ENOTDIR;
		case vfs_file_not_empty:
			return -ENOTEMPTY;
		case vfs_file_other_disk:
			return -EXDEV;
		default:
			return -EIO;
	}
}

static int read_file(const char *path, u64 offset, void *to, size_t max, u64 *size){
	if(strlen(path) >= VFS_PATH_MAX){
		return -ENAMETOOLONG;
	}
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_READ, path, offset, NULL, max, 0);
	const int got = result(a, size);
	if(got > 0){
		memcpy(to, a->data, got);
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

static int write_file(const char *path, u64 offset, const void *from, size_t count, u32 flags, u64 *size){
	if(strlen(path) >= VFS_PATH_MAX){
		return -ENAMETOOLONG;
	}
	pthread_mutex_lock(&vfs_lock);
	const int got = result(file_ask(VFS_FILE_WRITE, path, offset, from, count, flags), size);
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

static u32 file_changed(const char *path){
	vfs_file_entry e;
	return (vfs_list(path, 0, &e, 1) == 1) ? e.time : 0;
}

static const file_hooks vfs_hooks = { .read = read_file, .write = write_file, .changed = file_changed };

static int change_directory(const char *name, u32 how){
	char path[FILE_PATH_MAX];
	int got = __libc_full_path(name, path);
	if(got == 0){
		got = write_file(path, 0, NULL, 0, how | VFS_FILE_DIRECTORY, NULL);
	}
	if(got < 0){
		errno = -got;
		return -1;
	}
	return 0;
}

int mkdir(const char *path, mode_t mode){
	(void)mode; // (files don't have them yet)
	return change_directory(path, VFS_FILE_CREATE | VFS_FILE_NEW);
}

int rmdir(const char *path){
	return change_directory(path, VFS_FILE_DELETE);
}

void sync(void){
	vfs_sync();
}

// (this does all of them)
int fsync(int fd){
	if(fcntl(fd, F_GETFL) < 0){
		return -1;
	}
	if(!vfs_sync()){
		errno = EIO;
		return -1;
	}
	return 0;
}

void vfs_files_for_libc(void){
	__libc_set_files(&vfs_hooks);
}
