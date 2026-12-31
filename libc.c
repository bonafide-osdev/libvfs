//              ---- libc.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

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
	&& FILE_DIRECTORY == VFS_FILE_DIRECTORY && FILE_RENAME == VFS_FILE_RENAME && FILE_LINK == VFS_FILE_LINK && FILE_TIME == VFS_FILE_TIME
	&& FILE_MODE == VFS_FILE_MODE && FILE_OPEN == VFS_FILE_OPEN && FILE_OWNER == VFS_FILE_OWNER && FILE_UMASK == VFS_MODE_NOT
	&& FILE_IS_FILE == VFS_ENTRY_FILE && FILE_IS_DIRECTORY == VFS_ENTRY_DIRECTORY && FILE_IS_LINK == VFS_ENTRY_LINK, "these are given to VFS as they are");

int file_result(const vfs_file_answer *a, u64 *size){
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
		case vfs_file_link: // (it wasn't to be followed)
		case vfs_file_many_links:
			return -ELOOP;
		case vfs_file_no_links:
			return -EPERM;
		case vfs_file_long_path:
			return -ENAMETOOLONG;
		case vfs_file_not_allowed:
			return -EACCES;
		case vfs_file_no_owners:
			return -ENOTSUP;
		default:
			return -EIO;
	}
}

static int read_file(const char *path, u64 offset, void *to, size_t max, u32 flags, u64 *size){
	if(strlen(path) >= VFS_PATH_MAX){
		return -ENAMETOOLONG;
	}
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_READ, path, offset, NULL, max, flags);
	const int got = file_result(a, size);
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
	const bool new = (flags & FILE_CREATE) && !(flags & FILE_LINK) && count == 0;
	const int got = file_result(file_ask_mode(VFS_FILE_WRITE, path, new ? 0 : offset, from, count, flags,
		new ? VFS_MODE_KNOWN | offset : 0), size);
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

static bool file_find_about(const char *path, file_about *to){
	vfs_file_entry e;
	if(list_some(path, 0, &e, 1, VFS_FILE_NO_FOLLOW | VFS_FILE_ITSELF) != 1){
		return false;
	}
	*to = (file_about){ .changed = e.time, .owner = (e.mode & VFS_MODE_KNOWN) ? e.owner : 0, .mode = e.mode & VFS_MODE_ALL };
	return true;
}

static int read_link(const char *path, char *to, size_t max){
	int got = -EIO;
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_READ, path, 0, NULL, VFS_PATH_MAX, VFS_FILE_NO_FOLLOW);
	if(a != NULL && a->status == vfs_file_link){
		got = (a->count < max) ? a->count : max;
		memcpy(to, a->data, got);
	}else if(a != NULL){
		got = (a->status == vfs_file_ok || a->status == vfs_file_is_directory) ? -EINVAL : file_result(a, NULL);
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

static const file_hooks vfs_hooks = {
	.read = read_file,
	.write = write_file,
	.about = file_find_about,
	.who = vfs_who,
	.real = vfs_real_path,
	.read_link = read_link,
};

static int change_directory(const char *name, u32 how, u32 mode){
	char path[FILE_PATH_MAX];
	int got = __libc_full_path(name, path);
	if(got == 0){
		got = write_file(path, mode, NULL, 0, how | VFS_FILE_DIRECTORY, NULL);
	}
	if(got < 0){
		errno = -got;
		return -1;
	}
	return 0;
}

int mkdir(const char *path, mode_t mode){
	return change_directory(path, VFS_FILE_CREATE | VFS_FILE_NEW, __libc_new_mode(mode));
}

int rmdir(const char *path){
	return change_directory(path, VFS_FILE_DELETE, 0);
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
