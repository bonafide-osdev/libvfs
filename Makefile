# libvfs: what programs that use files need
C_CODE = file.c directory.c libc.c
CLEAN = libvfs.a libfsdriver.a driver.o driver.deps cache.o cache.deps start_posix.o start_posix.deps

# and libfsdriver: what drivers for file systems need (it isn't a shared library)
all: libvfs.a libfsdriver.a start_posix.o

LIB_NAME = libvfs
SHARED_LIB = libvfs
SHARED_DEPS = $(STAGING)/lib/libauth.so $(STAGING)/lib/libc.so

INSTALL_LIBS = libvfs.a libfsdriver.a start_posix.o

# (vfs/file.h and vfs/driver.h are in lib)
CFLAGS += $(LIBC_CFLAGS)

include $(BUILD_HELPERS)/Makefile.common

-include driver.deps cache.deps start_posix.deps

libfsdriver.a: driver.o cache.o
	$(Q)rm -f $(@)
	$(Q)$(AR) rc $(@) $(^)
	$(Q)$(RANLIB) $(@)
