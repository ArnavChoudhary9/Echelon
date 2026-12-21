/* dbus-arch-deps.h — hand-written from dbus-1.14.10's dbus-arch-deps.h.in for the
 * Echelon vendored headers. `long long` is 64-bit, `int` 32-bit and `short` 16-bit
 * on every Linux ABI we build for, so one file serves all architectures.
 * Licensed like the rest of D-Bus (AFL-2.1 OR GPL-2.0-or-later, see ../../COPYING). */
#if !defined (DBUS_INSIDE_DBUS_H) && !defined (DBUS_COMPILATION)
#error "Only <dbus/dbus.h> can be included directly, this file may disappear or change contents."
#endif

#ifndef DBUS_ARCH_DEPS_H
#define DBUS_ARCH_DEPS_H

#include <dbus/dbus-macros.h>

DBUS_BEGIN_DECLS

#define DBUS_HAVE_INT64 1
_DBUS_GNUC_EXTENSION typedef long long dbus_int64_t;
_DBUS_GNUC_EXTENSION typedef unsigned long long dbus_uint64_t;

#define DBUS_INT64_CONSTANT(val)  (_DBUS_GNUC_EXTENSION (val##LL))
#define DBUS_UINT64_CONSTANT(val) (_DBUS_GNUC_EXTENSION (val##ULL))

typedef int dbus_int32_t;
typedef unsigned int dbus_uint32_t;

typedef short dbus_int16_t;
typedef unsigned short dbus_uint16_t;

#define DBUS_MAJOR_VERSION 1
#define DBUS_MINOR_VERSION 14
#define DBUS_MICRO_VERSION 10

#define DBUS_VERSION_STRING "1.14.10"

#define DBUS_VERSION ((1 << 16) | (14 << 8) | (10))

DBUS_END_DECLS

#endif /* DBUS_ARCH_DEPS_H */
