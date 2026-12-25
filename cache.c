//              ---- cache.c ----
// this source code (making up part of libfsdriver)
// is copyright 2008 ScottNZ LTD, ALL RIGHTS RESERVED
// this code is covered by the BGL (BFOS Global License)

// Keep what's been read from disks, as it's likely to be read again. (The FS driver that has a disk is the only one
// that writes to it, so nothing else can change what's here.) It's at most a quarter of the memory that there would be
// without it, and gets smaller if programs need more

#include "stdlib.h"
#include "string.h"
#include "sys/os.h"
#include "vfs/driver.h"

#include "cache.h"

#define PIECE VFS_DISK_READ_MAX // how much is read at once
#define PAGE 4096
#define LISTS 1024
#define MOST 8192 // how many pieces there can be

typedef struct piece_s {
	struct piece_s *next; // in its list
	struct piece_s *older, *newer; // when they were used
	u32 disk; // (VFS's id)
	u32 blocks; // how many are here (fewer at the end of the disk)
	u64 number; // which piece of the disk it is
	char *data; // (from balloc, so that it can be given back)
} piece;

static piece *lists[LISTS];
static piece *newest = NULL, *oldest = NULL;
static size_t pieces = 0;

static piece **list_for(u32 disk, u64 number){
	return &lists[(number + disk * 61) % LISTS];
}

static piece *find(u32 disk, u64 number){
	piece *p = *list_for(disk, number);
	while(p != NULL && (p->disk != disk || p->number != number)){
		p = p->next;
	}
	return p;
}

static void add_newest(piece *p){
	p->newer = NULL;
	p->older = newest;
	*((newest != NULL) ? &newest->newer : &oldest) = p;
	newest = p;
}

static void take_out(piece *p){
	*((p->newer != NULL) ? &p->newer->older : &newest) = p->older;
	*((p->older != NULL) ? &p->older->newer : &oldest) = p->newer;
}

static void forget(piece *p){
	piece **from = list_for(p->disk, p->number);
	while(*from != p){
		from = &(*from)->next;
	}
	*from = p->next;
	take_out(p);
}

static void give_back(piece *p){
	bunalloc((pointer)p->data, PIECE);
	free(p);
	pieces--;
}

static piece *add_piece(void){
	piece *p = malloc(sizeof(piece));
	if(p != NULL && (p->data = balloc(PIECE)) == NULL){
		free(p);
		p = NULL;
	}
	pieces += (p != NULL);
	return p;
}

// One to put something in: the oldest, if there can't be any more
static piece *get_empty(void){
	const size_t most = memory_unused() / 3 / (PIECE / PAGE); // (when it's a quarter, the rest is 3 times this)
	piece *p = (pieces < MOST && pieces < most) ? add_piece() : NULL;
	if(p == NULL && oldest != NULL){
		p = oldest;
		forget(p);
		if(pieces > most && oldest != NULL){
			piece *other = oldest;
			forget(other);
			give_back(other);
		}
	}
	return p;
}

bool cache_read(const fs_disk *disk, u64 block, u32 count, void *to, cache_reader read){
	const u32 each = PIECE / disk->block_size;
	while(count > 0){
		const u64 number = block / each;
		const u32 skip = block % each, some = (count < each - skip) ? count : each - skip;
		piece *p = find(disk->id, number);
		if(p != NULL){
			take_out(p);
		}else{
			const u64 left = disk->blocks - number * each;
			p = get_empty();
			if(p == NULL){
				return read(disk, block, count, to);
			}
			p->disk = disk->id;
			p->number = number;
			p->blocks = (left < each) ? left : each;
			if(!read(disk, number * each, p->blocks, p->data)){
				give_back(p);
				// (what's wrong could be in the part that isn't needed)
				return read(disk, block, count, to);
			}
			piece **list = list_for(disk->id, number);
			p->next = *list;
			*list = p;
		}
		add_newest(p);
		memcpy(to, p->data + (size_t)skip * disk->block_size, (size_t)some * disk->block_size);
		to = (char *)to + (size_t)some * disk->block_size;
		block += some;
		count -= some;
	}
	return true;
}

void cache_wrote(const fs_disk *disk, u64 block, u32 count, const void *from){
	const u32 each = PIECE / disk->block_size;
	while(count > 0){
		const u32 skip = block % each, some = (count < each - skip) ? count : each - skip;
		piece *p = find(disk->id, block / each);
		if(p != NULL){
			memcpy(p->data + (size_t)skip * disk->block_size, from, (size_t)some * disk->block_size);
		}
		from = (const char *)from + (size_t)some * disk->block_size;
		block += some;
		count -= some;
	}
}

void cache_forget(const fs_disk *disk){
	for(piece *p = oldest, *next; p != NULL; p = next){
		next = p->newer;
		if(p->disk == disk->id){
			forget(p);
			give_back(p);
		}
	}
}
