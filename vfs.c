#include "threads.h"
#include "os.h"
#include "types.h"
#include "uvfs.h"
#include "string.h"
#include "errno.h"
#include "diag.h"
#include "vfs/vfs.h"

// Each call sends its path with its terminator, and returns the VFS's answer:
// non-zero when it worked. When it can't be sent it returns 0, with errno set
// (ERANGE for a path too long, ENOMEM for no memory).

static thread_num vfs_thread(void)
{
	return find_ipc_name("VFS");
}

// The path in a page-aligned buffer of its own, for sending shared
static char *shared_path(const char *path)
{
	size_t len = strlen(path);
	if (len >= MAX_PATH) {
		errno = ERANGE;
		return NULL;
	}
	char *buffer = virt_alloc(MAX_PATH);
	if (buffer == NULL) {
		errno = ENOMEM;
		return NULL;
	}
	memcpy(buffer, path, len + 1);
	return buffer;
}

int vfs_mkdir(const char *path)
{
	u32 code;
	thread_num vfs = vfs_thread();
	char *buffer = shared_path(path);
	if (buffer == NULL)
		return 0;
	send_ipc(vfs, CODE_vfs_mkdir, NULL, 0, buffer, strlen(buffer) + 1);
	receive_ipc_from(vfs, &code, NULL, 0, NULL, 0);
	virt_free(buffer, MAX_PATH);
	return code;
}

int vfs_delete(const char *path)
{
	u32 code;
	thread_num vfs = vfs_thread();
	char *buffer = shared_path(path);
	if (buffer == NULL)
		return 0;
	send_ipc(vfs, CODE_vfs_delete, NULL, 0, buffer, strlen(buffer) + 1);
	receive_ipc_from(vfs, &code, NULL, 0, NULL, 0);
	virt_free(buffer, MAX_PATH);
	return code;
}

int vfs_rename(const char *path, const char *path2)
{
	u32 code;
	thread_num vfs = vfs_thread();
	char *buffer = shared_path(path2);
	if (buffer == NULL)
		return 0;
	send_ipc(vfs, CODE_vfs_rename, (char*)path, strlen(path) + 1, buffer, strlen(buffer) + 1);
	receive_ipc_from(vfs, &code, NULL, 0, NULL, 0);
	virt_free(buffer, MAX_PATH);
	return code;
}

int vfs_list(const char *path, char *listing, int maxlength)
{
	u32 code;
	thread_num vfs = vfs_thread();
	if (maxlength <= 0) {
		errno = ERANGE;
		return 0;
	}
	char *buffer = virt_alloc(maxlength);
	if (buffer == NULL) {
		errno = ENOMEM;
		return 0;
	}
	send_ipc(vfs, CODE_vfs_list, (char*)path, strlen(path) + 1, NULL, 0);
	receive_ipc_from(vfs, &code, NULL, 0, buffer, maxlength);
	// (no more than listing holds, terminated)
	strncpy(listing, buffer, maxlength);
	listing[maxlength - 1] = '\0';
	virt_free(buffer, maxlength);
	return code;
}

int vfs_create(const char *path)
{
	char temp_buffer[1];
	dprintf("vfs_create started\n");
	if (vfs_read(path, temp_buffer, 0, 1))		// the file exists
	{
		errno = EEXIST;
		dprintf("vfs_create: the file exists\n");
		return 0;
	}
	temp_buffer[0] = '\0';
	if (!vfs_write(path, temp_buffer, 0, 1))		// couldn't write somehow
	{
		errno = EPERM;
		dprintf("vfs_create couldn't write\n");
		return 0;
	}
	dprintf("vfs_create done\n");
	return 1;
}

int vfs_read(const char *path, void *data, int offset, int length)
{
	u32 code;
	thread_num vfs = vfs_thread();
	if (length < 0) {
		errno = ERANGE;
		return 0;
	}
	char *buffer = virt_alloc(length + 8);	// make sure we have at least 8 bytes of space
	if (buffer == NULL) {
		errno = ENOMEM;
		return 0;
	}
	memcpy(&buffer[0], &offset, 4);
	memcpy(&buffer[4], &length, 4);
	send_ipc(vfs, CODE_vfs_read, (char*)path, strlen(path) + 1, buffer, 8);
	receive_ipc_from(vfs, &code, NULL, 0, buffer, length);
	memcpy(data, buffer, length);
	virt_free(buffer, length + 8);
	return code;
}

int vfs_write(const char *path, const void *data, int offset, int length)
{
	u32 code;
	thread_num vfs = vfs_thread();
	if (length < 0) {
		errno = ERANGE;
		return 0;
	}
	char *buffer = virt_alloc(length + 8);
	if (buffer == NULL) {
		errno = ENOMEM;
		return 0;
	}
	memcpy(&buffer[0], &offset, 4);
	memcpy(&buffer[4], &length, 4);
	memcpy(&buffer[8], data, length);
	send_ipc(vfs, CODE_vfs_write, (char*)path, strlen(path) + 1, buffer, length + 8);
	receive_ipc_from(vfs, &code, NULL, 0, NULL, 0);
	virt_free(buffer, length + 8);
	return code;
}
