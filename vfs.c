#include "threads.h"
#include "os.h"
#include "types.h"
#include "vfs/vfs.h"
#include "string.h"
#include "errno.h"
#include "malloc.h"

// The errno for a VFS error code
static int vfs_errno(u32 code){
	switch (code) {
		case VFS_err_no_file:
			return ENOENT;
		case VFS_err_no_write:
			return EROFS;
		case VFS_err_invalid_path:
			return EBADPATH;
		case VFS_err_invalid_mp:
			return EBADMOUNT;
		default:
			return EUNKNOWN;
	}
}

vfs_object *vfs_open(const char *file, const mimetype_t mimetype, u8 mode)
{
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

	struct ipc_mesg ipc_out = { .to = get_vfs(), .message = VFS_file_open,
		.copy_data = vfo, .copy_length = sizeof(vfs_file_open) + name_length + 1 };
	struct ipc_mesg ipc_in = { .copy_data = object, .copy_length = sizeof(vfs_object) };
	send_ipc(&ipc_out, &ipc_in);
	free(vfo);

	if(ipc_in.message == VFS_file_open){ // operation successful
		object->data = NULL; // no file data
		object->data_offset = 0;
		object->data_length = 0;
		return object;
	}
	errno = vfs_errno(ipc_in.message);
	free(object); // returning NULL means there was a problem
	return NULL;
}

// The size of vo's file, from the VFS: (u64)-1 when it can't say, with errno
// set
u64 vfs_get_file_size(vfs_object *vo){
	if(vo == NULL){
		errno = EINVAL; // a NULL vfs_object
		return (u64)-1;
	}
	vfs_file_size vfs_size;
	vfs_size.vfs_id = vo->vfs_id;
	vfs_size.file_size = 0;
	struct ipc_mesg ipc_out = { .to = get_vfs(), .message = VFS_file_size,
		.copy_data = &vfs_size, .copy_length = sizeof(vfs_file_size) };
	struct ipc_mesg ipc_in = { .copy_data = &vfs_size, .copy_length = sizeof(vfs_file_size) };
	send_ipc(&ipc_out, &ipc_in);
	if(ipc_in.message != VFS_file_size){
		errno = vfs_errno(ipc_in.message);
		return (u64)-1;
	}
	return vfs_size.file_size;
}

// Reads data_length bytes at data_offset in vo's file into data, from vo's
// buffer when it holds them, else from the VFS (which fills the buffer).
// Returns how many bytes it read: 0 when it couldn't, with errno set.
int vfs_read(vfs_object *vo, void *data, u64 data_offset, u64 data_length){
	if(vo == NULL || data == NULL || data_length == 0){
		errno = EINVAL; // a NULL vfs_object or data, or nothing to read
		return 0;
	}
	if(vo->data != NULL && vo->data_offset <= data_offset){ // data may already be in buffer
		if(vo->data_length >= data_length + (data_offset - vo->data_offset)){ // data is
			// already have data (cool no need to request it)
			memcpy(data,(char *)vo->data + (data_offset - vo->data_offset),data_length);
			return (int)data_length;
		}
	}
	u64 dl = (((data_length - 1) >> 12) + 1) << 12; // (whole pages, for sharing)
	if(vo->data != NULL){
		virt_free(vo->data,vo->data_length); // free the old data
		vo->data = NULL;
		vo->data_length = 0;
	}
	void *buffer = virt_alloc(dl); // new data
	if(buffer == NULL){
		errno = ENOMEM;
		return 0;
	}
	vfs_file_read vfr;
	vfr.vfs_id = vo->vfs_id;
	vfr.data_offset = data_offset;
	vfr.data_length = dl;
	struct ipc_mesg ipc_out = { .to = get_vfs(), .message = VFS_file_read,
		.copy_data = &vfr, .copy_length = sizeof(vfs_file_read) };
	struct ipc_mesg ipc_in = { .copy_data = &vfr, .copy_length = sizeof(vfs_file_read),
		.map_data = buffer, .map_length = dl };
	send_ipc(&ipc_out, &ipc_in);
	if(ipc_in.message != VFS_file_read){
		virt_free(buffer, dl);
		errno = vfs_errno(ipc_in.message);
		return 0;
	}
	// (the answer says what it holds: the pages past that are given back, so
	// freeing data_length bytes frees what is kept)
	u64 length = vfr.data_length < dl ? vfr.data_length : dl;
	u64 kept = length == 0 ? 0 : (((length - 1) >> 12) + 1) << 12;
	if(kept < dl){
		virt_free((char *)buffer + kept, dl - kept);
	}
	if(kept == 0){
		return 0; // (nothing there: the end of the file)
	}
	vo->data = buffer;
	vo->data_offset = vfr.data_offset;
	vo->data_length = length;
	if(vo->data_offset > data_offset || vo->data_offset + vo->data_length <= data_offset){
		return 0; // (nothing there: the end of the file)
	}
	u64 have = vo->data_offset + vo->data_length - data_offset;
	if(have > data_length){
		have = data_length;
	}
	memcpy(data,(char *)vo->data + (data_offset - vo->data_offset),have);
	return (int)have;
}

// Done with vo's file: its buffer is freed (the VFS isn't told yet, and vo
// itself is the caller's to free)
void vfs_close(vfs_object *vo){
	if(vo != NULL && vo->data != NULL){
		virt_free(vo->data, vo->data_length);
		vo->data = NULL;
		vo->data_length = 0;
	}
}
