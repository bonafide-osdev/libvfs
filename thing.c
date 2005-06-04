// A VFS file as a libthing thing, which stdio's fopen uses (svn r696)
#include "vfs/vfs.h"
#include "thing/libthing_backend.h"
#include "malloc.h"

typedef struct {
	vfs_object* obj;
	u64 offset;
} *cookie;

void __vfs_startup(void);	// (cstart.c calls it)

static bool buffered(cookie c) {
	(void)c;
	return true;
}

static size_t size(cookie c) {
	u64 s = vfs_get_file_size(c->obj);
	return s > (size_t)-1 ? (size_t)-1 : (size_t)s;	// -1: can't say
}

static bool seek(cookie c, off_t pos) {
	c->offset = pos;
	return true;
}

// (unlike svn's, the offset moves on past what was read)
static size_t read(cookie c, void * buffer, size_t length) {
	int result = vfs_read(c->obj, buffer, c->offset, length);
	if (result <= 0)
		return 0;
	c->offset += (unsigned)result;
	return (size_t)result;
}

// (vfs_close frees the object's buffer, and the object is ours to free)
static void close(cookie c) {
	vfs_close(c->obj);
	free(c->obj);
	free(c);
}

static struct thing_operations ops = {
	.buffered = (void *)buffered,
	.size = (void *)size,
	.seek = (void *)seek,
	.read = (void *)read,
	.close = (void *)close
};

thing * vfs_to_thing(vfs_object* vo) {
	if (!vo) return NULL;
	cookie c = (cookie)malloc(sizeof(*c));
	if (!c) return NULL;
	c->obj = vo;
	c->offset = 0;

	thing * t = make_thing(thing_vfs, c);
	if (!t)
		free(c);
	return t;
}

vfs_object* thing_to_vfs(thing * t) {
	cookie c = get_thing_data(t, thing_vfs);

	if (c)
		return c->obj;
	else
		return NULL;
}

void __vfs_startup(void) {
	register_thing_type(thing_vfs, &ops);
}
