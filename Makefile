# libvfs: asking the VFS for files, a library programs link
C_CODE = vfs.c
CLEAN = libvfs.a

all: libvfs.a

LIB_NAME = libvfs

INSTALL_LIBS = libvfs.a
# vfs/vfs.h is in lib's include (svn r531)
INSTALL_HEADERS =

CFLAGS += -I$(STAGING)/include

include $(BUILD_HELPERS)/Makefile.common
