//              ---- internal.h ----
// this source code (making up part of libvfs (the user-space library for the VFS engine))
// is copyright 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

#ifndef vfs_internal_h
#define vfs_internal_h

#include <pthread.h>

#include "vfs/file.h"

// Ask VFS to read or write (data is NULL if there isn't any to write). It does VFS_FILE_READ_MAX
// at most. The answer's there until the next one, so lock vfs_lock first. NULL: there wasn't one
extern pthread_mutex_t vfs_lock;
const vfs_file_answer *file_ask(u32 type, const char *path, u64 offset, const void *data, size_t count, u32 flags);
// (the same, and who can use it if it's made)
const vfs_file_answer *file_ask_mode(u32 type, const char *path, u64 offset, const void *data, size_t count, u32 flags, u32 mode);

// vfs_list, with VFS_FILE_NO_FOLLOW or 0
int list_some(const char *path, u32 first, vfs_file_entry *entries, size_t max, u32 flags);

// What libc's hooks return for an answer: how many bytes, or -ENOENT and so on
int file_result(const vfs_file_answer *a, u64 *size);

#endif
