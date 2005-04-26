#include "threads.h"
#include "os.h"
#include "types.h"
#include "vfs/vfs.h"
#include "string.h"
#include "errno.h"
#include "malloc.h"

vfs_object *vfs_open(const char *file, const mimetype_t mimetype, u8 mode)
{
	thread_num vfs = get_vfs();
	size_t name_length = strlen(file);
	if(name_length >= MAX_PATH){
		errno = ENAMETOOLONG;
		return NULL;
	}

	// (the request carries the name, with its terminator)
	vfs_file_open *vfo = malloc(sizeof(vfs_file_open) + name_length + 1);
	vfs_object *object = malloc(sizeof(vfs_object));
	if(vfo == NULL || object == NULL){
		free(vfo);
		free(object);
		errno = ENOMEM;
		return NULL;
	}
	vfo->name_length = (u16)name_length;
	vfo->mimetype = mimetype;
	vfo->mode = mode;
	memcpy(vfo->filename, file, name_length + 1);

	send_ipc(vfs, VFS_file_open, vfo, sizeof(vfs_file_open) + name_length + 1, NULL, 0);
	free(vfo);

	u32 code;
	vfs.tid = INVALID_TID;	// (any of the VFS's threads may answer)
	receive_ipc_from(vfs, &code, object, sizeof(vfs_object), NULL, 0);

	switch(code)
	{
		case VFS_file_open: // operation successful
			object->data = NULL; // no file data
			return object;
		case VFS_err_no_file:
			errno = ENOENT;
			break;
		case VFS_err_no_write:
			errno = EROFS;
			break;
		default:
			errno = EUNKNOWN;
			break;
	}
	free(object); // returning NULL means there was a problem
	return NULL;
}
