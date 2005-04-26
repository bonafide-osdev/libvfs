#include "threads.h"
#include "os.h"
#include "types.h"
#include "vfs/vfs.h"
#include "string.h"
#include "errno.h"
#include "malloc.h"

vfs_object *vfs_open(const char *file,mimetype_t mimetype,u8 mode){
	u32 code;
	size_t name_length = strlen(file);
	vfs_file_open vfo;
	if(name_length >= MAX_PATH){
		errno = ENAMETOOLONG;
		return NULL;
	}
	vfs_object *object = malloc(sizeof(vfs_object));
	if(object == NULL){
		errno = ENOMEM;
		return NULL;
	}
	vfo.name_length = (u16)name_length;
	vfo.mimetype = mimetype;
	vfo.mode = mode;
	send_ipc(get_vfs(),VFS_file_open,&vfo,sizeof(vfs_file_open),NULL,0);
	send_ipc(get_vfs(),VFS_file_open,(void *)file,name_length + 1,NULL,0);	// (with its terminator)
	receive_ipc_from(get_vfs(),&code,object,sizeof(vfs_object),NULL,0);
	if(code == VFS_file_open){ // operation successful
		object->data = NULL; // no file data
	}else{
		free(object); // no object so free it
		object = NULL; // returning NULL means there was a problem
		switch (code) {
			case VFS_err_no_file:
				errno = ENOENT;
				break;
			case VFS_err_ro:
				errno = EROFS;
				break;
			default:
				errno = EUNKNOWN;
				break;
		}
	}	
	return object; // send back the object (or NULL)
}
