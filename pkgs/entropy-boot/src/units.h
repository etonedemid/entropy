/* Author: etonedemid
 * The shell's files, compiled ahead of time and kept in one file ("units"), so Qt doesn't parse them again at every start.
 * Layout: struct units_head, `count` struct units_entry sorted by name, the names, then the units themselves, each at a
 * multiple of 16. A unit counts only while its source still has the size and the time (in seconds) noted here. */
#pragma once
#include <stdint.h>
#define UNITS_MAGIC "entunit1"
struct units_head { char magic[8]; uint32_t count, name_bytes; char root[496]; };
struct units_entry { uint64_t at, size; int64_t mtime; uint64_t source; uint32_t name, name_length; };
