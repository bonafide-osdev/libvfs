//              ---- file.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

#include <errno.h>
#include <pthread.h>

#include "stdio.h"
#include "string.h"
#include "sys/os.h"
#include "auth/auth.h"
#include "extra/file_hooks.h"
#include "vfs/file.h"

#include "internal.h"

_Static_assert(FILE_PATH_MAX == VFS_PATH_MAX, "libc makes the paths");

#define WAIT 3000 // (in 100ths of a second: floppies are slow)

static cap_id vfs_cap = { CAP_ALL };
static u32 for_user = 0;

// There's only room for one answer: whoever uses file_ask has this until they've copied it
pthread_mutex_t vfs_lock = PTHREAD_MUTEX_INITIALIZER;

void vfs_for_user(u32 user){
	for_user = user;
}

// Wait for the answer to a request. NULL: there wasn't one
static const vfs_file_answer *wait_for(u32 type, u32 uid){
	static union {
		vfs_file_answer answer;
		char data[sizeof(vfs_file_answer) + VFS_FILE_READ_MAX];
	} r;
	u64 start, now;
	get_time(&start);
	do{
		cap_id from = vfs_cap;
		size_t size = ipc_recv(&from, &r, sizeof(r), NULL, 0, true);
		if(size >= sizeof(r.answer) && r.answer.header.type == type && r.answer.uid == uid
		   && size - sizeof(r.answer) == ((type != VFS_FILE_WRITE) ? r.answer.count : 0)){
			return &r.answer;
		}
		if(size == 0){
			yield(); // (NPM's doesn't wait, and MM's doesn't if VFS is gone)
		}
		get_time(&now);
	}while(now - start < WAIT);
	return NULL;
}

const vfs_file_answer *file_ask(u32 type, const char *path, u64 offset, const void *data, size_t count, u32 flags){
	return file_ask_mode(type, path, offset, data, count, flags, 0);
}

const vfs_file_answer *file_ask_mode(u32 type, const char *path, u64 offset, const void *data, size_t count, u32 flags, u32 mode){
	static u32 uid = 0;
	static union {
		vfs_file_ask ask;
		char data[sizeof(vfs_file_ask) + VFS_FILE_READ_MAX];
	} m;
	if(strlen(path) >= sizeof(m.ask.path)){
		return NULL;
	}
	count = (count < VFS_FILE_READ_MAX) ? count : VFS_FILE_READ_MAX;
	const size_t size = sizeof(m.ask) + ((data != NULL) ? count : 0);
	m.ask = (vfs_file_ask){
		.header = { type, size - sizeof(vfs_packet) },
		.offset = offset,
		.uid = ++uid,
		.count = count,
		.flags = flags,
		.user = for_user,
		.mode = mode,
	};
	strcpy(m.ask.path, path);
	if(data != NULL){
		memcpy(m.ask.data, data, count);
	}
	if(vfs_cap.id == CAP_ALL){
		vfs_cap = auth_get_service("vfs");
	}
	if(vfs_cap.id == CAP_ALL || !ipc_reply(vfs_cap, &m, size, NULL, 0)){
		return NULL;
	}
	const vfs_file_answer *a = wait_for(type, uid);
	// (what's in an answer about a link, or a path, has to fit too)
	return (a != NULL && a->count > count) ? NULL : a;
}

int vfs_read(const char *name, u64 offset, void *to, size_t max, u64 *size){
	int got = -1;
	char path[VFS_PATH_MAX];
	if(__libc_full_path(name, path) != 0){
		return -1;
	}
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_READ, path, offset, NULL, max, 0);
	if(a != NULL && a->status == vfs_file_ok){
		memcpy(to, a->data, a->count);
		if(size != NULL){
			*size = a->size;
		}
		got = a->count;
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

int vfs_write(const char *name, u64 offset, const void *from, size_t count, u32 flags, u64 *size){
	int got = -1;
	char path[VFS_PATH_MAX];
	if(__libc_full_path(name, path) != 0){
		return -1;
	}
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_WRITE, path, offset, from, count, flags);
	if(a != NULL && a->status == vfs_file_ok){
		if(size != NULL){
			*size = a->size;
		}
		got = a->count;
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

bool vfs_delete(const char *path){
	return vfs_write(path, 0, NULL, 0, VFS_FILE_DELETE, NULL) == 0;
}

bool vfs_rename(const char *path, const char *new_path){
	char to[VFS_PATH_MAX];
	return __libc_full_path(new_path, to) == 0 && vfs_write(path, 0, to, strlen(to) + 1, VFS_FILE_RENAME, NULL) >= 0;
}

int vfs_real_path(const char *name, bool follow, char to[VFS_PATH_MAX], u64 *size){
	char path[VFS_PATH_MAX];
	int got = __libc_full_path(name, path);
	if(got != 0){
		return got;
	}
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(VFS_FILE_PATH, path, 0, NULL, VFS_PATH_MAX, follow ? 0 : VFS_FILE_NO_FOLLOW);
	got = file_result(a, size);
	if(a != NULL && (a->status == vfs_file_ok || a->status == vfs_file_is_directory || a->status == vfs_file_link)){
		if(a->count == 0 || a->data[a->count - 1] != '\0'){
			got = -EIO;
		}else{
			strcpy(to, a->data);
			got = (a->status == vfs_file_ok) ? VFS_ENTRY_FILE : (a->status == vfs_file_link) ? VFS_ENTRY_LINK : VFS_ENTRY_DIRECTORY;
		}
		if(size != NULL){
			*size = a->size;
		}
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

// Get an array of things that are this big
static int get_list(u32 type, const char *path, u32 first, void *to, size_t max, size_t each, u32 flags){
	const size_t most = VFS_FILE_READ_MAX / each;
	int got = -1;
	pthread_mutex_lock(&vfs_lock);
	const vfs_file_answer *a = file_ask(type, path, first, NULL, ((max < most) ? max : most) * each, flags);
	if(a != NULL && a->status == vfs_file_ok && a->count % each == 0){
		memcpy(to, a->data, a->count);
		got = a->count / each;
	}
	pthread_mutex_unlock(&vfs_lock);
	return got;
}

int list_some(const char *name, u32 first, vfs_file_entry *entries, size_t max, u32 flags){
	char path[VFS_PATH_MAX];
	return (__libc_full_path(name, path) != 0) ? -1 : get_list(VFS_FILE_LIST, path, first, entries, max, sizeof(vfs_file_entry), flags);
}

int vfs_list(const char *name, u32 first, vfs_file_entry *entries, size_t max){
	return list_some(name, first, entries, max, 0);
}

int vfs_mounts(u32 first, vfs_mount *mounts, size_t max){
	return get_list(VFS_MOUNTS, "", first, mounts, max, sizeof(vfs_mount), 0);
}

int vfs_get_shares(const char *name, vfs_share *to, size_t max){
	char path[VFS_PATH_MAX];
	int got = __libc_full_path(name, path);
	if(got == 0){
		pthread_mutex_lock(&vfs_lock);
		const vfs_file_answer *a = file_ask(VFS_FILE_READ, path, 0, NULL, VFS_SHARES_MAX * sizeof(vfs_share), VFS_FILE_SHARES);
		got = file_result(a, NULL);
		if(got >= 0){
			got /= sizeof(vfs_share);
			memcpy(to, a->data, (((size_t)got < max) ? (size_t)got : max) * sizeof(vfs_share));
		}
		pthread_mutex_unlock(&vfs_lock);
	}
	errno = (got < 0) ? -got : errno;
	return (got < 0) ? -1 : got;
}

bool vfs_set_shares(const char *name, const vfs_share *shares, size_t count){
	char path[VFS_PATH_MAX];
	int got = (count > VFS_SHARES_MAX) ? -EINVAL : __libc_full_path(name, path);
	if(got == 0){
		pthread_mutex_lock(&vfs_lock);
		got = file_result(file_ask(VFS_FILE_WRITE, path, 0, shares, count * sizeof(vfs_share), VFS_FILE_SHARES), NULL);
		pthread_mutex_unlock(&vfs_lock);
	}
	errno = (got < 0) ? -got : errno;
	return got >= 0;
}

u32 vfs_who(void){
	static u32 who = 0; // (once someone's logged in to a program, it's always theirs)
	pthread_mutex_lock(&vfs_lock);
	if(who == 0){
		const vfs_file_answer *a = file_ask(VFS_FILE_LIST, "/", 0, NULL, 0, VFS_FILE_ITSELF);
		who = (a != NULL) ? a->user : 0;
	}
	const u32 now = who;
	pthread_mutex_unlock(&vfs_lock);
	return now;
}

bool vfs_sync(void){
	vfs_mount mount;
	bool ok = true;
	int got;
	for(u32 i = 0; (got = vfs_mounts(i, &mount, 1)) == 1; i++){
		if(mount.writable){
			char path[sizeof(mount.name) + 4];
			snprintf(path, sizeof(path), ":%s:/", mount.name);
			pthread_mutex_lock(&vfs_lock);
			const vfs_file_answer *a = file_ask(VFS_FILE_SYNC, path, 0, NULL, 0, 0);
			ok = (a != NULL && a->status == vfs_file_ok) && ok;
			pthread_mutex_unlock(&vfs_lock);
		}
	}
	return ok && got == 0;
}

void *vfs_load(const char *path, size_t *size, size_t max){
	u64 whole;
	char nothing;
	if(vfs_read(path, 0, &nothing, 0, &whole) != 0 || whole == 0){
		return NULL;
	}
	if(whole > max){
		printf("%s is too big (%llu bytes)\n", path, whole);
		return NULL;
	}
	char *data = balloc(whole);
	if(data == NULL){
		return NULL;
	}
	size_t done = 0;
	while(done < whole){
		int got = vfs_read(path, done, data + done, whole - done, NULL);
		if(got <= 0){
			bunalloc((pointer)data, whole);
			return NULL;
		}
		done += got;
	}
	*size = whole;
	return data;
}
