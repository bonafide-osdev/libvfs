// SPDX-FileCopyrightText: 2026 Scott Parlane
// SPDX-License-Identifier: LGPL-3.0-only

/*
 * What starts a program that's from somewhere else, and so doesn't know that it has to connect to
 * auth and the file systems first. The compiler for BFOS puts this in crt0.o, and lib's cstart.c
 * calls it before anything of the program's
 */

#include "string.h"

#include "auth/auth.h"
#include "sys/os.h"
#include "vfs/file.h"

void __start_posix(const char *name);

void __start_posix(const char *name){
	const char *slash = strrchr(name, '/');
	set_description((slash != NULL) ? slash + 1 : name);
	if(auth_init_connect()){
		vfs_files_for_libc();
	}
}
