//              ---- driver.c ----
// this source code (making up part of libfsdriver)
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "sys/os.h"
#include "devmgr/devmgr.h"
#include "vfs/driver.h"

#include "cache.h"

#define WAIT 1000 // how long a disk's driver has to answer (in 100ths of a second, as all of these are)
#define WAIT_AGAIN 2000 // and how long it can take to be started again, if it crashes
#define TIDY_AFTER 100
#define TIDY_AT_LEAST 500 // how long it can wait if there's always something else to do
#define BUSY_FOR 5 // how long after the last request that another is likely to be soon

static const fs_driver *us;
static cap_id vfs = { 0 }; // (once it has us)
static fs_disk *disks = NULL;

static u64 now(void){
	u64 time = 0;
	get_time(&time);
	return time;
}

// ---- the disk's driver ----

static u32 last_uid = 0;

// Messages from VFS that came while we waited for something else
struct kept {
	struct kept *next;
	cap_id cap; // what came with it
	size_t size;
	char data[];
};
static struct kept *kept = NULL;

static bool keep(const void *message, size_t size, cap_id cap){
	struct kept *k = malloc(sizeof(*k) + size), **last = &kept;
	if(k == NULL){
		printf("%s: no memory for what VFS wants\n", us->name);
		return false;
	}
	*k = (struct kept){ .cap = cap, .size = size };
	memcpy(k->data, message, size);
	while(*last != NULL){
		last = &(*last)->next;
	}
	*last = k;
	return true;
}

// A disk has a new driver. (starting: one that isn't in the list yet, or NULL)
static void has_driver(u32 id, cap_id cap, fs_disk *starting){
	for(fs_disk *disk = (starting != NULL && starting->id == id) ? starting : disks; disk != NULL; disk = disk->next){
		if(disk->id == id){
			if(disk->driver.id != CAP_ALL){
				cap_destroy(disk->driver);
			}
			disk->driver = cap;
			disk->lost = false;
			return;
		}
	}
	cap_destroy(cap);
}

static void no_driver(fs_disk *disk){
	if(disk->driver.id != CAP_ALL){
		cap_destroy(disk->driver);
		disk->driver.id = CAP_ALL;
	}
}

// The disk's driver has ended: wait for VFS to say that there's another. false: there isn't, or it's been too long
static bool wait_for_driver(fs_disk *disk){
	const u64 start = now();
	no_driver(disk);
	while(!disk->lost && disk->driver.id == CAP_ALL && now() - start < WAIT_AGAIN){
		static union {
			vfs_fs_is_disk is_disk;
			char data[sizeof(vfs_file_ask) + VFS_FILE_READ_MAX]; // (the biggest)
		} p;
		cap_id from = vfs, cap = { 0 };
		const size_t size = ipc_recv(&from, &p, sizeof(p), &cap, 1, false);
		const bool about = (size == sizeof(p.is_disk) && p.is_disk.header.type == VFS_FS_IS_DISK);
		if(size == 0){
			thread_sleep(10);
		}else if(about && p.is_disk.state == vfs_fs_is_disk_again && cap.id != 0){
			has_driver(p.is_disk.id, cap, disk);
		}else{
			keep(&p, size, cap);
			disk->lost = disk->lost || (about && p.is_disk.state == vfs_fs_is_disk_gone && p.is_disk.id == disk->id);
		}
	}
	disk->lost = (disk->driver.id == CAP_ALL); // (don't wait that long for each request)
	return !disk->lost;
}

// Send it something, and wait for the answer that's for this. Returns its size (0: there wasn't one). If the driver ends
// before it answers, its next one is asked: doing any of these twice is the same as once
static size_t ask_disk(fs_disk *disk, const void *ask, size_t size, u32 type, vfs_disk_read_reply *reply, size_t max){
	while(!disk->lost){
		bool there = disk->driver.id != CAP_ALL && ipc_reply(disk->driver, (void *)ask, size, NULL, 0);
		const u64 start = now();
		while(there && now() - start < WAIT){
			cap_id from = disk->driver;
			const size_t got = ipc_recv(&from, reply, max, NULL, 0, true);
			if(got >= sizeof(*reply) && reply->header.type == type && reply->uid == last_uid){
				return got;
			}
			there = (got != 0);
		}
		if(there || !wait_for_driver(disk)){
			break;
		}
	}
	return 0;
}

static bool read_some(fs_disk *disk, u64 block, u32 count, void *to){
	static union {
		vfs_disk_read_reply reply;
		char data[sizeof(vfs_disk_read_reply) + VFS_DISK_READ_MAX];
	} r;
	const size_t length = (size_t)count * disk->block_size;
	const vfs_disk_read vdr = {
		.header = { VFS_DISK_READ, sizeof(vdr) - sizeof(vfs_packet) },
		.localid = disk->localid,
		.uid = ++last_uid,
		.block = disk->first + block,
		.count = count,
	};
	if(ask_disk(disk, &vdr, sizeof(vdr), VFS_DISK_READ, &r.reply, sizeof(r)) != sizeof(r.reply) + length || r.reply.count != count){
		return false;
	}
	memcpy(to, r.reply.data, length);
	return true;
}

bool fs_disk_read(fs_disk *disk, u64 block, u32 count, void *to){
	const u32 max = VFS_DISK_READ_MAX / disk->block_size;
	for(u32 done = 0, some; done < count; done += some){
		some = (count - done < max) ? count - done : max;
		if(block + count > disk->blocks || !cache_read(disk, block + done, some, (char *)to + (size_t)done * disk->block_size, read_some)){
			printf("%s: couldn't read from the disk\n", us->name);
			return false;
		}
	}
	return true;
}

static bool write_some(fs_disk *disk, u64 block, u32 count, const void *from){
	static union {
		vfs_disk_write write;
		char data[sizeof(vfs_disk_write) + VFS_DISK_READ_MAX];
	} m;
	vfs_disk_read_reply reply;
	const size_t length = (size_t)count * disk->block_size;
	m.write = (vfs_disk_write){
		.header = { VFS_DISK_WRITE, sizeof(vfs_disk_write) - sizeof(vfs_packet) + length },
		.localid = disk->localid,
		.uid = ++last_uid,
		.block = disk->first + block,
		.count = count,
	};
	memcpy(m.write.data, from, length);
	return ask_disk(disk, &m, sizeof(m.write) + length, VFS_DISK_WRITE, &reply, sizeof(reply)) == sizeof(reply)
		&& reply.count == count;
}

bool fs_disk_write(fs_disk *disk, u64 block, u32 count, const void *from){
	const u32 max = VFS_DISK_READ_MAX / disk->block_size;
	if(!disk->writable){
		return false;
	}
	for(u32 done = 0, some; done < count; done += some){
		some = (count - done < max) ? count - done : max;
		if(block + count > disk->blocks || !write_some(disk, block + done, some, (const char *)from + (size_t)done * disk->block_size)){
			// (what's here might not be what's there now, so writing more could make it worse)
			printf("%s: couldn't write to the disk, so it's read-only from now on\n", us->name);
			disk->writable = false;
			cache_forget(disk);
			return false;
		}
		cache_wrote(disk, block + done, some, (const char *)from + (size_t)done * disk->block_size);
	}
	return true;
}

bool fs_disk_sync(fs_disk *disk){
	const vfs_disk_sync vds = {
		.header = { VFS_DISK_SYNC, sizeof(vds) - sizeof(vfs_packet) },
		.localid = disk->localid,
		.uid = ++last_uid,
	};
	vfs_disk_read_reply reply;
	return ask_disk(disk, &vds, sizeof(vds), VFS_DISK_SYNC, &reply, sizeof(reply)) == sizeof(reply) && reply.count == 1;
}

// ---- VFS ----

static void send_vfs(const void *data, size_t size){
	if(!ipc_reply(vfs, (void *)data, size, NULL, 0)){
		printf("%s: couldn't talk to VFS\n", us->name);
	}
}

static void engine_connected(cap_id engine){
	vfs = engine;
	vfs_fs_register vfr = {
		.header = { VFS_FS_REGISTER, sizeof(vfr) - sizeof(vfs_packet) },
		.read = true,
		.write = us->write != NULL,
		.disk = true,
	};
	strncpy(vfr.type, us->type, sizeof(vfr.type) - 1);
	send_vfs(&vfr, sizeof(vfr));
}

// Say something about this disk. (start and count are only for a request, and label for a yes)
static void answer(const vfs_fs_is_disk *about, vfs_fs_is_disk_state state, u64 start, u32 count, const char *label){
	vfs_fs_is_disk vfid = {
		.header = { VFS_FS_IS_DISK, sizeof(vfid) - sizeof(vfs_packet) },
		.state = state,
		.id = about->id,
		.start = start,
		.count = count,
	};
	strncpy(vfid.label, label, sizeof(vfid.label) - 1);
	send_vfs(&vfid, sizeof(vfid));
}

static void got_disk(const vfs_fs_is_disk *vfid, cap_id cap){
	fs_disk *disk = malloc(sizeof(*disk));
	if(disk == NULL){
		printf("%s: no memory for a disk\n", us->name);
		return;
	}
	*disk = (fs_disk){
		.id = vfid->id,
		.driver = cap,
		.localid = vfid->localid,
		.first = vfid->start,
		.blocks = vfid->blocks,
		.block_size = vfid->block_size,
		.writable = vfid->writable && us->write != NULL,
	};
	if(!us->start(disk)){
		printf("%s: can't use this disk\n", us->name);
		cap_destroy(cap);
		free(disk);
		return;
	}
	disk->next = disks;
	disks = disk;
}

static void lost_disk(u32 id){
	for(fs_disk **p = &disks; *p != NULL; p = &(*p)->next){
		fs_disk *disk = *p;
		if(disk->id == id){
			*p = disk->next;
			if(us->stop != NULL){
				us->stop(disk);
			}
			cache_forget(disk);
			no_driver(disk); // (there's a cap for each disk)
			free(disk);
			return;
		}
	}
}

static void is_disk(const vfs_fs_is_disk *vfid, size_t size, cap_id cap){
	const u32 block_size = vfid->block_size;
	const bool ok = (block_size >= 512 && block_size <= VFS_DISK_READ_MAX);
	const u64 start = ok ? us->check_at / block_size : 0;
	const u32 skip = ok ? us->check_at % block_size : 0;
	const u32 count = ok ? (skip + us->check_size + block_size - 1) / block_size : 0;
	if(vfid->state == vfs_fs_is_disk_inform && ok && start + count <= vfid->blocks){
		answer(vfid, vfs_fs_is_disk_req, start, count, "");
	}else if(vfid->state == vfs_fs_is_disk_inform){
		answer(vfid, vfs_fs_is_disk_reject, 0, 0, "");
	}else if(vfid->state == vfs_fs_is_disk_data){
		static u64 data[FS_CHECK_MAX / sizeof(u64)]; // (so it's aligned)
		const fs_disk about = { .blocks = vfid->blocks, .block_size = block_size };
		char label[16] = "";
		bool ours = (ok && vfid->start == start && vfid->count == count && size == sizeof(*vfid) + (size_t)count * block_size);
		if(ours){
			memcpy(data, vfid->data + skip, us->check_size);
			ours = us->is_ours(&about, data, label);
		}
		answer(vfid, ours ? vfs_fs_is_disk_accept : vfs_fs_is_disk_reject, 0, 0, label);
	}else if(vfid->state == vfs_fs_is_disk_accept && cap.id != 0){
		got_disk(vfid, cap);
	}else if(vfid->state == vfs_fs_is_disk_again && cap.id != 0){
		has_driver(vfid->id, cap, NULL);
	}else if(vfid->state == vfs_fs_is_disk_gone){
		lost_disk(vfid->id);
	}else{
		printf("%s: Unknown state (%u) of vfs_fs_is_disk message\n", us->name, (unsigned)vfid->state);
	}
}

static bool tidy(fs_disk *disk){
	const bool ok = !disk->changed || us->tidy == NULL || us->tidy(disk);
	disk->changed = false;
	return ok;
}

// The link that's in the path of the request that we're doing (end is 0: there isn't one)
static struct {
	size_t end, length;
	char to[VFS_PATH_MAX];
} link;

vfs_file_status fs_link(size_t end, const char *to, size_t length){
	if(length == 0 || length >= sizeof(link.to)){
		return vfs_file_long_path; // (VFS couldn't have it in a path)
	}
	link.end = end;
	link.length = length;
	memcpy(link.to, to, length);
	return vfs_file_link;
}

static bool is_directory(fs_disk *disk, const char *path){
	char nothing;
	u32 count = 0;
	u64 size;
	return us->read(disk, path, 0, &nothing, &count, &size) == vfs_file_is_directory;
}

// VFS wants something done with a file, for a program
static void file_request(vfs_file_ask *ask){
	static union {
		vfs_file_answer answer;
		char data[sizeof(vfs_file_answer) + VFS_FILE_READ_MAX];
	} r;
	const u32 type = ask->header.type, max = (ask->count < VFS_FILE_READ_MAX) ? ask->count : VFS_FILE_READ_MAX;
	fs_disk *disk = disks;
	while(disk != NULL && disk->id != ask->disk){
		disk = disk->next;
	}
	r.answer = (vfs_file_answer){ .uid = ask->uid, .status = vfs_file_not_found };
	if(disk != NULL){
		disk->user = ask->user;
		disk->flags = ask->flags;
	}
	size_t length = 0;
	link.end = 0;
	if(disk == NULL || memchr(ask->path, '\0', sizeof(ask->path)) == NULL){
		// (it's not found)
	}else if((ask->flags & VFS_FILE_SHARES) && !us->owners){
		r.answer.status = vfs_file_no_owners;
	}else if(type == VFS_FILE_READ){
		u32 count = max;
		u64 size = 0;
		r.answer.status = us->read(disk, ask->path, ask->offset, r.answer.data, &count, &size);
		if(r.answer.status == vfs_file_ok){
			r.answer.size = size;
			r.answer.count = length = count;
		}
	}else if(type == VFS_FILE_LIST){
		vfs_file_entry *entries = (vfs_file_entry *)r.answer.data;
		const size_t most = max / sizeof(vfs_file_entry);
		int count;
		if((ask->flags & VFS_FILE_ITSELF) && !us->owners && most > 0 && is_directory(disk, ask->path)){
			count = (ask->offset == 0);
			entries[0] = (vfs_file_entry){ .directory = VFS_ENTRY_DIRECTORY };
		}else{
			count = us->list(disk, ask->path, ask->offset, entries, most);
		}
		if((ask->flags & VFS_FILE_NO_FOLLOW) && link.end == strlen(ask->path)){
			link.end = 0; // (it's the link that they want to know about)
		}
		if(count >= 0){
			r.answer.status = vfs_file_ok;
			r.answer.count = length = count * sizeof(vfs_file_entry);
		}else if(count == -2){
			r.answer.status = vfs_file_not_allowed;
		}
	}else if(type == VFS_FILE_WRITE){
		u64 size = 0;
		if(us->write == NULL){
			r.answer.status = vfs_file_read_only;
		}else if((ask->flags & VFS_FILE_LINK) && !us->links){
			r.answer.status = vfs_file_no_links;
		}else if((ask->flags & (VFS_FILE_MODE | VFS_FILE_OWNER)) && !us->owners){
			// (nothing changes, but it isn't wrong to ask)
			char nothing;
			u32 none = 0;
			r.answer.status = us->read(disk, ask->path, 0, &nothing, &none, &size);
			r.answer.status = (r.answer.status == vfs_file_is_directory) ? vfs_file_ok : r.answer.status;
		}else{
			r.answer.status = us->write(disk, ask, &size);
		}
		if(r.answer.status == vfs_file_ok){
			r.answer.size = size;
			r.answer.count = ask->count;
		}
		disk->changed = true;
	}else{ // (VFS_FILE_SYNC)
		const bool tidied = tidy(disk);
		r.answer.status = (fs_disk_sync(disk) && tidied) ? vfs_file_ok : vfs_file_error;
	}
	if(link.end != 0){
		r.answer.status = vfs_file_link;
		r.answer.size = link.end;
		r.answer.count = length = link.length;
		memcpy(r.answer.data, link.to, length);
	}
	r.answer.header = (vfs_packet){ type, sizeof(r.answer) - sizeof(vfs_packet) + length };
	send_vfs(&r, sizeof(r.answer) + length);
}

// Get the next message. If there's something to tidy, that's done once there hasn't been one for a while. (Or
// when it has waited for too long)
static size_t next_message(cap_id *from, void *to, size_t max, cap_id *cap){
	static u64 changed_at = 0; // (0: it hasn't)
	if(kept != NULL){
		struct kept *k = kept;
		const size_t size = k->size; // (it fitted in one that's as big)
		kept = k->next;
		*from = vfs;
		*cap = k->cap;
		memcpy(to, k->data, size);
		free(k);
		return size;
	}
	bool changed = false;
	for(const fs_disk *disk = disks; disk != NULL; disk = disk->next){
		changed = changed || (disk->changed && us->tidy != NULL);
	}
	const u64 start = now();
	if(!changed){
		changed_at = 0;
	}else if(changed_at == 0){
		changed_at = start;
	}
	while(changed){
		const u64 waited = now() - start;
		if(waited >= TIDY_AFTER || start - changed_at >= TIDY_AT_LEAST){
			for(fs_disk *disk = disks; disk != NULL; disk = disk->next){
				tidy(disk);
			}
			changed_at = 0;
			break;
		}
		*from = (cap_id){ CAP_ALL };
		const size_t size = ipc_recv(from, to, max, cap, 1, false);
		if(size != 0 || from->id != CAP_ALL){
			return size;
		}
		if(waited < BUSY_FOR){
			yield();
		}else{
			thread_sleep(10);
		}
	}
	*from = (cap_id){ CAP_ALL };
	return ipc_recv(from, to, max, cap, 1, true);
}

int fs_driver_main(const fs_driver *fs){
	us = fs;
	if(!devmgr_driv_init(fs->name, "FS", "DISK")){
		printf("%s: FAILED TO INIT DevMgr\n", fs->name);
		return 1;
	}
	if(devmgr_dev_add_nonPnP(1) == 0){
		printf("%s: devmgr doesn't want us\n", fs->name);
		return 1;
	}
	while(1){
		static union {
			devmgr_packet header; // (VFS's is the same)
			devmgr_driver_engine_connect engine;
			vfs_fs_is_disk is_disk;
			vfs_file_ask file;
			char data[sizeof(vfs_file_ask) + VFS_FILE_READ_MAX]; // (the biggest)
		} p;
		cap_id from, cap = { 0 };
		const size_t size = next_message(&from, &p, sizeof(p), &cap);
		const u32 type = p.header.type;
		if(size == 0){ // (someone's gone)
			for(fs_disk *disk = disks; disk != NULL && from.id != CAP_ALL; disk = disk->next){
				if(disk->driver.id == from.id){
					no_driver(disk);
					break;
				}
			}
			continue;
		}else if(from.id == devmgr_get_cap().id && size == sizeof(p.engine) && type == DEVMGR_DRIVER_ENGINE_CONNECT){
			engine_connected(p.engine.cap);
		}else if(from.id == vfs.id && size >= sizeof(p.is_disk) && type == VFS_FS_IS_DISK){
			is_disk(&p.is_disk, size, cap);
		}else if(from.id == vfs.id && size == sizeof(p.file) && (type == VFS_FILE_READ || type == VFS_FILE_LIST || type == VFS_FILE_SYNC)){
			file_request(&p.file);
		}else if(from.id == vfs.id && size >= sizeof(p.file) && type == VFS_FILE_WRITE && size - sizeof(p.file) == p.file.count){
			file_request(&p.file);
		}else{
			printf("%s: not sure what to do with 0x%x (%u bytes)\n", fs->name, (unsigned)type, (unsigned)size);
		}
	}
}
