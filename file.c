//              ---- file.c ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

#include "string.h"
#include "sys/os.h"
#include "auth/auth.h"
#include "vfs/file.h"

#define WAIT 3000 // (in 100ths of a second: floppies are slow)

static cap_id vfs_cap = { CAP_ALL };

// Wait for the answer to a request. NULL: there wasn't one
static const vfs_file_read_reply *wait_for(u32 uid){
	static union {
		vfs_file_read_reply reply;
		char data[sizeof(vfs_file_read_reply) + VFS_FILE_READ_MAX];
	} r;
	u64 start, now;
	get_time(&start);
	do{
		cap_id from = vfs_cap;
		size_t size = ipc_recv(&from, &r, sizeof(r), NULL, 0, true);
		if(size >= sizeof(r.reply) && r.reply.header.type == VFS_FILE_READ && r.reply.uid == uid
		   && r.reply.count == size - sizeof(r.reply)){
			return &r.reply;
		}
		if(size == 0){
			yield(); // (NPM's doesn't wait, and MM's doesn't if VFS is gone)
		}
		get_time(&now);
	}while(now - start < WAIT);
	return NULL;
}

int vfs_read(const char *path, u64 offset, void *to, size_t max, u64 *size){
	static u32 uid = 0;
	vfs_file_read vfr = {
		.header = { VFS_FILE_READ, sizeof(vfr) - sizeof(vfs_packet) },
		.offset = offset,
		.uid = ++uid,
		.count = (max < VFS_FILE_READ_MAX) ? max : VFS_FILE_READ_MAX,
	};
	if(strlen(path) >= sizeof(vfr.path)){
		return -1;
	}
	strcpy(vfr.path, path);
	if(vfs_cap.id == CAP_ALL){
		vfs_cap = auth_get_service("vfs");
	}
	if(vfs_cap.id == CAP_ALL || !ipc_reply(vfs_cap, &vfr, sizeof(vfr), NULL, 0)){
		return -1;
	}
	const vfs_file_read_reply *r = wait_for(uid);
	if(r == NULL || r->status != vfs_file_ok || r->count > vfr.count){
		return -1;
	}
	memcpy(to, r->data, r->count);
	if(size != NULL){
		*size = r->size;
	}
	return r->count;
}

void *vfs_load(const char *path, size_t *size, size_t max){
	u64 whole;
	char nothing;
	if(vfs_read(path, 0, &nothing, 0, &whole) != 0 || whole == 0 || whole > max){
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
