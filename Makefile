# libvfs: what programs that use files need
C_CODE = file.c libc.c
CLEAN = libvfs.a

all: libvfs.a

LIB_NAME = libvfs
SHARED_LIB = libvfs
SHARED_DEPS = $(STAGING)/lib/libauth.so $(STAGING)/lib/libc.so

INSTALL_LIBS = libvfs.a

# (vfs/file.h is in lib)
CFLAGS += $(LIBC_CFLAGS)

include $(BUILD_HELPERS)/Makefile.common
